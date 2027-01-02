/*
 * PROJECT:     ReactOS USB Attached SCSI Miniport Driver
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Device start and stop
 * COPYRIGHT:   Copyright 2026 Justin Miller <justin.miller@reactos.org>
 */

/* INCLUDES *******************************************************************/

#include "uaspstor.h"

#define NDEBUG
#include <debug.h>

/* GLOBALS ********************************************************************/

#define UASP_NO_PIPE    0xFF

/* FUNCTIONS ******************************************************************/

/**
 * @brief Reads the configuration descriptor with everything that follows it.
 */
static
NTSTATUS
NTAPI
UaspLoadConfiguration(
    _Inout_ PUASP_ADAPTER Adapter)
{
    PUSB_CONFIGURATION_DESCRIPTOR Header;
    PUSB_DEVICE_DESCRIPTOR Device;
    USHORT TotalLength;
    NTSTATUS Status;

    Status = UaspReadDescriptor(Adapter,
                                USB_DEVICE_DESCRIPTOR_TYPE,
                                sizeof(*Device),
                                (PVOID *)&Device);
    if (!NT_SUCCESS(Status))
        return Status;

    DPRINT1("USB device %04x:%04x, USB %x.%02x\n",
            Device->idVendor, Device->idProduct, Device->bcdUSB >> 8, Device->bcdUSB & 0xFF);
    ExFreePoolWithTag(Device, TAG_UASP);

    Status = UaspReadDescriptor(Adapter,
                                USB_CONFIGURATION_DESCRIPTOR_TYPE,
                                sizeof(*Header),
                                (PVOID *)&Header);
    if (!NT_SUCCESS(Status))
        return Status;

    TotalLength = Header->wTotalLength;
    ExFreePoolWithTag(Header, TAG_UASP);

    if (TotalLength < sizeof(*Header))
        return STATUS_DEVICE_DATA_ERROR;

    Status = UaspReadDescriptor(Adapter,
                                USB_CONFIGURATION_DESCRIPTOR_TYPE,
                                TotalLength,
                                (PVOID *)&Adapter->Configuration);
    if (!NT_SUCCESS(Status))
        return Status;

    /* The length must not have grown between the two reads */
    if (Adapter->Configuration->wTotalLength > TotalLength)
        return STATUS_DEVICE_DATA_ERROR;

    return STATUS_SUCCESS;
}

static
BOOLEAN
NTAPI
UaspIsUasInterface(
    _In_ PUSB_INTERFACE_DESCRIPTOR Interface)
{
    return Interface->bLength >= sizeof(*Interface) &&
           Interface->bInterfaceClass == USB_DEVICE_CLASS_STORAGE &&
           Interface->bInterfaceSubClass == UAS_INTERFACE_SUBCLASS &&
           Interface->bInterfaceProtocol == UAS_INTERFACE_PROTOCOL;
}

/**
 * @brief Returns how many streams the endpoints of the status and data pipes all offer.
 */
static
USHORT
NTAPI
UaspCountOfferedStreams(
    _In_ PUASP_ADAPTER Adapter,
    _In_reads_(UASP_MAX_ENDPOINTS) const UCHAR *StreamExponents)
{
    UCHAR Lowest = 16;
    UCHAR PipeId;

    /* The command pipe never has streams */
    for (PipeId = UAS_PIPE_ID_STATUS; PipeId <= UAS_PIPE_ID_DATA_OUT; PipeId++)
        Lowest = min(Lowest, StreamExponents[Adapter->PipeIndex[PipeId]]);

    return (USHORT)((1UL << Lowest) - 1);
}

/**
 * @brief Finds the UAS interface and the endpoint behind each of its four pipes.
 */
static
NTSTATUS
NTAPI
UaspFindInterface(
    _Inout_ PUASP_ADAPTER Adapter)
{
    UCHAR StreamExponents[UASP_MAX_ENDPOINTS] = {0};
    PUSB_SUPERSPEED_ENDPOINT_COMPANION_DESCRIPTOR Companion;
    PUAS_PIPE_USAGE_DESCRIPTOR Usage;
    PUSB_COMMON_DESCRIPTOR Descriptor;
    PUCHAR Current, End;
    UCHAR EndpointCount = 0;
    UCHAR PipeId;

    RtlFillMemory(Adapter->PipeIndex, sizeof(Adapter->PipeIndex), UASP_NO_PIPE);
    Adapter->Interface = NULL;

    Current = (PUCHAR)Adapter->Configuration;
    End = Current + Adapter->Configuration->wTotalLength;

    for (; Current + sizeof(*Descriptor) <= End; Current += Descriptor->bLength)
    {
        Descriptor = (PUSB_COMMON_DESCRIPTOR)Current;
        if (Descriptor->bLength < sizeof(*Descriptor) || Current + Descriptor->bLength > End)
            break;

        if (Descriptor->bDescriptorType == USB_INTERFACE_DESCRIPTOR_TYPE)
        {
            /* The next interface ends the one we want */
            if (Adapter->Interface != NULL)
                break;

            if (UaspIsUasInterface((PUSB_INTERFACE_DESCRIPTOR)Descriptor))
                Adapter->Interface = (PUSB_INTERFACE_DESCRIPTOR)Descriptor;
            continue;
        }

        if (Adapter->Interface == NULL)
            continue;

        if (Descriptor->bDescriptorType == USB_ENDPOINT_DESCRIPTOR_TYPE)
        {
            if (EndpointCount == UASP_MAX_ENDPOINTS)
                return STATUS_DEVICE_DATA_ERROR;

            EndpointCount++;
            continue;
        }

        /* Everything else of interest belongs to the endpoint before it */
        if (EndpointCount == 0)
            continue;

        if (Descriptor->bDescriptorType == UAS_PIPE_USAGE_DESCRIPTOR_TYPE &&
            Descriptor->bLength >= sizeof(*Usage))
        {
            Usage = (PUAS_PIPE_USAGE_DESCRIPTOR)Descriptor;
            if (Usage->bPipeId >= UAS_PIPE_ID_COMMAND && Usage->bPipeId <= UAS_PIPE_ID_DATA_OUT)
                Adapter->PipeIndex[Usage->bPipeId] = EndpointCount - 1;
        }
        else if (Descriptor->bDescriptorType == USB_SUPERSPEED_ENDPOINT_COMPANION_DESCRIPTOR_TYPE &&
                 Descriptor->bLength >= sizeof(*Companion))
        {
            Companion = (PUSB_SUPERSPEED_ENDPOINT_COMPANION_DESCRIPTOR)Descriptor;
            StreamExponents[EndpointCount - 1] = Companion->bmAttributes.Bulk.MaxStreams;
        }
    }

    if (Adapter->Interface == NULL)
    {
        DPRINT1("No UAS interface in the configuration\n");
        return STATUS_NO_SUCH_DEVICE;
    }

    for (PipeId = UAS_PIPE_ID_COMMAND; PipeId <= UAS_PIPE_ID_DATA_OUT; PipeId++)
    {
        if (Adapter->PipeIndex[PipeId] == UASP_NO_PIPE)
        {
            DPRINT1("The UAS interface has no pipe %u\n", PipeId);
            return STATUS_NO_SUCH_DEVICE;
        }
    }

    Adapter->StreamsOffered = UaspCountOfferedStreams(Adapter, StreamExponents);

    DPRINT1("UAS interface %u alternate %u, %u streams offered\n",
            Adapter->Interface->bInterfaceNumber,
            Adapter->Interface->bAlternateSetting,
            Adapter->StreamsOffered);

    return STATUS_SUCCESS;
}

/**
 * @brief Selects the UAS interface and keeps the pipe handles the stack returns.
 */
static
NTSTATUS
NTAPI
UaspOpenInterface(
    _Inout_ PUASP_ADAPTER Adapter)
{
    USBD_INTERFACE_LIST_ENTRY InterfaceList[2];
    PUSBD_INTERFACE_INFORMATION Information;
    NTSTATUS Status;
    PURB Urb;

    RtlZeroMemory(InterfaceList, sizeof(InterfaceList));
    InterfaceList[0].InterfaceDescriptor = Adapter->Interface;

    /* Only the UAS interface is opened */
    Adapter->Configuration->bNumInterfaces = 1;

    Status = USBD_SelectConfigUrbAllocateAndBuild(Adapter->UsbdHandle,
                                                  Adapter->Configuration,
                                                  InterfaceList,
                                                  &Urb);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("Building the select configuration URB failed (Status 0x%08lx)\n", Status);
        return Status;
    }

    Status = UaspSendUrbAndWait(Adapter, Urb, TRUE);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("Selecting the configuration failed (Status 0x%08lx, USBD 0x%08lx)\n",
                Status, Urb->UrbHeader.Status);
        goto Cleanup;
    }

    Information = InterfaceList[0].Interface;
    Adapter->OpenInterface = ExAllocatePoolWithTag(NonPagedPool, Information->Length, TAG_UASP);
    if (Adapter->OpenInterface == NULL)
    {
        Status = STATUS_INSUFFICIENT_RESOURCES;
        goto Cleanup;
    }

    RtlCopyMemory(Adapter->OpenInterface, Information, Information->Length);

Cleanup:
    USBD_UrbFree(Adapter->UsbdHandle, Urb);

    return Status;
}

/**
 * @brief Looks up the handle of one pipe and checks that it is bulk in the right direction.
 */
static
NTSTATUS
NTAPI
UaspLookupPipe(
    _In_ PUASP_ADAPTER Adapter,
    _In_ UCHAR PipeId,
    _In_ BOOLEAN IsIn,
    _Out_ USBD_PIPE_HANDLE *Handle)
{
    PUSBD_PIPE_INFORMATION Pipe;
    UCHAR Index = Adapter->PipeIndex[PipeId];

    *Handle = NULL;

    if (Index >= Adapter->OpenInterface->NumberOfPipes)
        return STATUS_DEVICE_CONFIGURATION_ERROR;

    Pipe = &Adapter->OpenInterface->Pipes[Index];
    if (Pipe->PipeType != UsbdPipeTypeBulk ||
        (USB_ENDPOINT_DIRECTION_IN(Pipe->EndpointAddress) != 0) != IsIn)
    {
        DPRINT1("Endpoint 0x%02x does not fit pipe %u\n", Pipe->EndpointAddress, PipeId);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    *Handle = Pipe->PipeHandle;

    return STATUS_SUCCESS;
}

static
NTSTATUS
NTAPI
UaspLookupPipes(
    _Inout_ PUASP_ADAPTER Adapter)
{
    NTSTATUS Status;

    Status = UaspLookupPipe(Adapter, UAS_PIPE_ID_COMMAND, FALSE, &Adapter->CommandPipe);
    if (!NT_SUCCESS(Status))
        return Status;

    Status = UaspLookupPipe(Adapter, UAS_PIPE_ID_STATUS, TRUE, &Adapter->StatusPipe);
    if (!NT_SUCCESS(Status))
        return Status;

    Status = UaspLookupPipe(Adapter, UAS_PIPE_ID_DATA_IN, TRUE, &Adapter->DataInPipe);
    if (!NT_SUCCESS(Status))
        return Status;

    return UaspLookupPipe(Adapter, UAS_PIPE_ID_DATA_OUT, FALSE, &Adapter->DataOutPipe);
}

/**
 * @brief Sets how many commands may be in flight.
 *
 * A device that offers streams only works with them, so it is refused when
 * the controller has none. One without streams gets one command at a time.
 */
static
NTSTATUS
NTAPI
UaspSetQueueDepth(
    _Inout_ PUASP_ADAPTER Adapter)
{
    USHORT Granted = 0;
    NTSTATUS Status;

    Adapter->HasStreams = FALSE;
    Adapter->StreamCount = 0;
    Adapter->RequestCount = UASP_NO_STREAM_REQUESTS;

    if (Adapter->StreamsOffered == 0)
        return STATUS_SUCCESS;

    Status = USBD_QueryUsbCapability(Adapter->UsbdHandle,
                                     &GUID_USB_CAPABILITY_STATIC_STREAMS,
                                     sizeof(Granted),
                                     (PUCHAR)&Granted,
                                     NULL);
    if (!NT_SUCCESS(Status) || Granted == 0)
    {
        DPRINT1("The USB stack grants no streams (Status 0x%08lx)\n", Status);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    Adapter->StreamCount = min(Granted, Adapter->StreamsOffered);
    Adapter->StreamCount = min(Adapter->StreamCount, UASP_MAX_REQUESTS);
    Adapter->RequestCount = Adapter->StreamCount;

    return STATUS_SUCCESS;
}

/**
 * @brief Opens one stream per request on a pipe.
 *
 * @param[in] Offset
 * Offset in UASP_REQUEST of the field that receives the stream handle.
 */
static
NTSTATUS
NTAPI
UaspOpenPipeStreams(
    _Inout_ PUASP_ADAPTER Adapter,
    _In_ USBD_PIPE_HANDLE Pipe,
    _In_ ULONG Offset)
{
    struct _URB_OPEN_STATIC_STREAMS *Open;
    PUSBD_STREAM_INFORMATION Streams;
    NTSTATUS Status;
    USHORT Index;
    ULONG Length;
    PURB Urb;

    Length = Adapter->StreamCount * sizeof(*Streams);
    Streams = ExAllocatePoolWithTag(NonPagedPool, Length, TAG_UASP);
    if (Streams == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;

    RtlZeroMemory(Streams, Length);

    Status = USBD_UrbAllocate(Adapter->UsbdHandle, &Urb);
    if (!NT_SUCCESS(Status))
    {
        ExFreePoolWithTag(Streams, TAG_UASP);
        return Status;
    }

    Open = &Urb->UrbOpenStaticStreams;
    RtlZeroMemory(Open, sizeof(*Open));
    Open->Hdr.Length = sizeof(*Open);
    Open->Hdr.Function = URB_FUNCTION_OPEN_STATIC_STREAMS;
    Open->PipeHandle = Pipe;
    Open->NumberOfStreams = Adapter->StreamCount;
    Open->StreamInfoVersion = 1;
    Open->StreamInfoSize = sizeof(*Streams);
    Open->Streams = Streams;

    Status = UaspSendUrbAndWait(Adapter, Urb, TRUE);
    if (NT_SUCCESS(Status) && Open->NumberOfStreams != Adapter->StreamCount)
        Status = STATUS_DEVICE_CONFIGURATION_ERROR;

    if (!NT_SUCCESS(Status))
    {
        DPRINT1("Opening %u streams on pipe %p failed (Status 0x%08lx, USBD 0x%08lx)\n",
                Adapter->StreamCount, Pipe, Status, Urb->UrbHeader.Status);
        goto Cleanup;
    }

    for (Index = 0; Index < Adapter->StreamCount; Index++)
    {
        *(USBD_PIPE_HANDLE *)((PUCHAR)&Adapter->Requests[Index] + Offset) =
            Streams[Index].PipeHandle;
    }

Cleanup:
    USBD_UrbFree(Adapter->UsbdHandle, Urb);
    ExFreePoolWithTag(Streams, TAG_UASP);

    return Status;
}

static
NTSTATUS
NTAPI
UaspOpenStreams(
    _Inout_ PUASP_ADAPTER Adapter)
{
    NTSTATUS Status;

    Status = UaspOpenPipeStreams(Adapter,
                                 Adapter->DataInPipe,
                                 FIELD_OFFSET(UASP_REQUEST, DataInStream));
    if (!NT_SUCCESS(Status))
        return Status;

    Status = UaspOpenPipeStreams(Adapter,
                                 Adapter->DataOutPipe,
                                 FIELD_OFFSET(UASP_REQUEST, DataOutStream));
    if (!NT_SUCCESS(Status))
        return Status;

    Status = UaspOpenPipeStreams(Adapter,
                                 Adapter->StatusPipe,
                                 FIELD_OFFSET(UASP_REQUEST, StatusStream));
    if (!NT_SUCCESS(Status))
        return Status;

    Adapter->HasStreams = TRUE;

    return STATUS_SUCCESS;
}

/**
 * @brief Configures the device and starts the queue.
 *
 * On failure the caller cleans up with UaspStopDevice.
 */
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS
NTAPI
UaspStartDevice(
    _Inout_ PUASP_ADAPTER Adapter)
{
    NTSTATUS Status;

    ASSERT(KeGetCurrentIrql() == PASSIVE_LEVEL);

    Adapter->IsRemoving = FALSE;
    Adapter->IsGone = FALSE;

    Status = USBD_CreateHandle(Adapter->DeviceObject,
                               Adapter->LowerDeviceObject,
                               USBD_CLIENT_CONTRACT_VERSION_602,
                               TAG_UASP,
                               &Adapter->UsbdHandle);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("USBD_CreateHandle() failed (Status 0x%08lx)\n", Status);
        return Status;
    }

    Status = UaspLoadConfiguration(Adapter);
    if (!NT_SUCCESS(Status))
        return Status;

    Status = UaspFindInterface(Adapter);
    if (!NT_SUCCESS(Status))
        return Status;

    Status = UaspOpenInterface(Adapter);
    if (!NT_SUCCESS(Status))
        return Status;

    Status = UaspLookupPipes(Adapter);
    if (!NT_SUCCESS(Status))
        return Status;

    Status = UaspSetQueueDepth(Adapter);
    if (!NT_SUCCESS(Status))
        return Status;

    Status = UaspCreateRequests(Adapter);
    if (!NT_SUCCESS(Status))
        return Status;

    if (Adapter->StreamCount != 0)
    {
        Status = UaspOpenStreams(Adapter);
        if (!NT_SUCCESS(Status))
            return Status;
    }

    Adapter->IsStarted = TRUE;
    UaspThawQueue(Adapter);
    UaspStartWatchdog(Adapter);

    DPRINT1("UAS device ready, %u command(s) at a time, streams %s\n",
            Adapter->RequestCount, Adapter->HasStreams ? "on" : "off");

    return STATUS_SUCCESS;
}

/**
 * @brief Cancels what is in flight and frees everything UaspStartDevice set up.
 */
_IRQL_requires_(PASSIVE_LEVEL)
VOID
NTAPI
UaspStopDevice(
    _Inout_ PUASP_ADAPTER Adapter)
{
    ASSERT(KeGetCurrentIrql() == PASSIVE_LEVEL);

    DPRINT1("Stopping the UAS device, %lu command(s) in flight\n", UaspCountBusyRequests(Adapter));

    Adapter->IsRemoving = TRUE;
    Adapter->IsStarted = FALSE;
    UaspFreezeQueue(Adapter);
    UaspStopWatchdog(Adapter);

    /* Work items use the requests, so they have to finish first */
    if (UaspDrainRequests(Adapter))
    {
        UaspWaitForWork(Adapter);
        KeFlushQueuedDpcs();
        UaspDeleteRequests(Adapter);

        if (Adapter->UsbdHandle != NULL)
        {
            USBD_CloseHandle(Adapter->UsbdHandle);
            Adapter->UsbdHandle = NULL;
        }
    }
    else
    {
        /* Leaked on purpose, the USB stack still owns the transfers */
        DPRINT1("%lu command(s) never completed\n", UaspCountBusyRequests(Adapter));
        UaspWaitForWork(Adapter);
    }

    if (Adapter->OpenInterface != NULL)
    {
        ExFreePoolWithTag(Adapter->OpenInterface, TAG_UASP);
        Adapter->OpenInterface = NULL;
    }

    if (Adapter->Configuration != NULL)
    {
        ExFreePoolWithTag(Adapter->Configuration, TAG_UASP);
        Adapter->Configuration = NULL;
        Adapter->Interface = NULL;
    }
}
