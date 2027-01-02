/*
 * PROJECT:     ReactOS USB Attached SCSI Miniport Driver
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Requests to the USB stack
 * COPYRIGHT:   Copyright 2026 Justin Miller <justin.miller@reactos.org>
 */

/* INCLUDES *******************************************************************/

#include "uaspstor.h"

#define NDEBUG
#include <debug.h>

/* TYPES **********************************************************************/

typedef struct _UASP_PIPE_RESET_WORK
{
    PIO_WORKITEM WorkItem;
    PUASP_ADAPTER Adapter;
    USBD_PIPE_HANDLE Pipe;
} UASP_PIPE_RESET_WORK, *PUASP_PIPE_RESET_WORK;

/* FUNCTIONS ******************************************************************/

static
NTSTATUS
NTAPI
UaspWaitCompletion(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIRP Irp,
    _In_ PVOID Context)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Irp);

    KeSetEvent((PKEVENT)Context, IO_NO_INCREMENT, FALSE);

    return STATUS_MORE_PROCESSING_REQUIRED;
}

/**
 * @brief Sends an internal device control request and waits for it.
 *
 * @param[in] IsHandleUrb
 * TRUE when Argument is a URB that came from USBD_UrbAllocate.
 */
static
NTSTATUS
NTAPI
UaspSendAndWait(
    _In_ PUASP_ADAPTER Adapter,
    _In_ ULONG IoControlCode,
    _In_opt_ PVOID Argument,
    _In_ BOOLEAN IsHandleUrb)
{
    PIO_STACK_LOCATION IoStack;
    LARGE_INTEGER Timeout;
    KEVENT Event;
    NTSTATUS Status;
    PIRP Irp;

    ASSERT(KeGetCurrentIrql() == PASSIVE_LEVEL);

    Irp = IoAllocateIrp(Adapter->LowerDeviceObject->StackSize, FALSE);
    if (Irp == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;

    Irp->IoStatus.Status = STATUS_NOT_SUPPORTED;

    IoStack = IoGetNextIrpStackLocation(Irp);
    IoStack->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    IoStack->Parameters.DeviceIoControl.IoControlCode = IoControlCode;

    if (IsHandleUrb)
        USBD_AssignUrbToIoStackLocation(Adapter->UsbdHandle, IoStack, Argument);
    else
        IoStack->Parameters.Others.Argument1 = Argument;

    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    IoSetCompletionRoutine(Irp, UaspWaitCompletion, &Event, TRUE, TRUE, TRUE);

    IoCallDriver(Adapter->LowerDeviceObject, Irp);

    Timeout.QuadPart = -10000LL * UASP_USB_TIMEOUT_MS;
    Status = KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, &Timeout);
    if (Status == STATUS_TIMEOUT)
    {
        IoCancelIrp(Irp);
        KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
        Status = STATUS_IO_TIMEOUT;
    }
    else
    {
        Status = Irp->IoStatus.Status;
    }

    IoFreeIrp(Irp);

    return Status;
}

/**
 * @brief Sends a URB and waits for it, turning a USB error into a failure status.
 */
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS
NTAPI
UaspSendUrbAndWait(
    _In_ PUASP_ADAPTER Adapter,
    _Inout_ PURB Urb,
    _In_ BOOLEAN IsHandleUrb)
{
    NTSTATUS Status;

    Status = UaspSendAndWait(Adapter, IOCTL_INTERNAL_USB_SUBMIT_URB, Urb, IsHandleUrb);
    if (NT_SUCCESS(Status) && !USBD_SUCCESS(Urb->UrbHeader.Status))
        Status = STATUS_UNSUCCESSFUL;

    return Status;
}

_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS
NTAPI
UaspSendIoctlAndWait(
    _In_ PUASP_ADAPTER Adapter,
    _In_ ULONG IoControlCode,
    _In_opt_ PVOID Argument)
{
    return UaspSendAndWait(Adapter, IoControlCode, Argument, FALSE);
}

/**
 * @brief Reads descriptor 0 of a type into pool memory the caller frees.
 */
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS
NTAPI
UaspReadDescriptor(
    _In_ PUASP_ADAPTER Adapter,
    _In_ UCHAR DescriptorType,
    _In_ ULONG Length,
    _Outptr_result_maybenull_ PVOID *Descriptor)
{
    struct _URB_CONTROL_DESCRIPTOR_REQUEST Urb;
    NTSTATUS Status;
    PVOID Buffer;

    *Descriptor = NULL;

    Buffer = ExAllocatePoolWithTag(NonPagedPool, Length, TAG_UASP);
    if (Buffer == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;

    RtlZeroMemory(Buffer, Length);
    RtlZeroMemory(&Urb, sizeof(Urb));

    UsbBuildGetDescriptorRequest((PURB)&Urb,
                                 sizeof(Urb),
                                 DescriptorType,
                                 0,
                                 0,
                                 Buffer,
                                 NULL,
                                 Length,
                                 NULL);

    Status = UaspSendUrbAndWait(Adapter, (PURB)&Urb, FALSE);
    if (NT_SUCCESS(Status) && Urb.TransferBufferLength < Length)
        Status = STATUS_DEVICE_DATA_ERROR;

    if (!NT_SUCCESS(Status))
    {
        DPRINT1("Reading descriptor type %u failed (Status 0x%08lx, USBD 0x%08lx)\n",
                DescriptorType, Status, Urb.Hdr.Status);
        ExFreePoolWithTag(Buffer, TAG_UASP);
        return Status;
    }

    *Descriptor = Buffer;

    return STATUS_SUCCESS;
}

/**
 * @brief Starts a bulk transfer. The completion routine always runs, even on failure.
 */
_IRQL_requires_max_(DISPATCH_LEVEL)
VOID
NTAPI
UaspStartBulkTransfer(
    _In_ PUASP_ADAPTER Adapter,
    _Inout_ PUASP_TRANSFER Transfer,
    _In_ USBD_PIPE_HANDLE Pipe,
    _In_opt_ PVOID Buffer,
    _In_opt_ PMDL Mdl,
    _In_ ULONG Length,
    _In_ ULONG TransferFlags,
    _In_ PIO_COMPLETION_ROUTINE CompletionRoutine,
    _In_ PVOID Context)
{
    struct _URB_BULK_OR_INTERRUPT_TRANSFER *Bulk = &Transfer->Urb->UrbBulkOrInterruptTransfer;
    PIO_STACK_LOCATION IoStack;

    RtlZeroMemory(Bulk, sizeof(*Bulk));
    UsbBuildInterruptOrBulkTransferRequest(Transfer->Urb,
                                           sizeof(*Bulk),
                                           Pipe,
                                           Buffer,
                                           Mdl,
                                           Length,
                                           TransferFlags,
                                           NULL);

    IoReuseIrp(Transfer->Irp, STATUS_SUCCESS);

    IoStack = IoGetNextIrpStackLocation(Transfer->Irp);
    IoStack->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    IoStack->Parameters.DeviceIoControl.IoControlCode = IOCTL_INTERNAL_USB_SUBMIT_URB;
    USBD_AssignUrbToIoStackLocation(Adapter->UsbdHandle, IoStack, Transfer->Urb);

    IoSetCompletionRoutine(Transfer->Irp, CompletionRoutine, Context, TRUE, TRUE, TRUE);

    IoCallDriver(Adapter->LowerDeviceObject, Transfer->Irp);
}

static
NTSTATUS
NTAPI
UaspSendPipeRequest(
    _In_ PUASP_ADAPTER Adapter,
    _In_ USBD_PIPE_HANDLE Pipe,
    _In_ USHORT Function)
{
    struct _URB_PIPE_REQUEST Urb;
    NTSTATUS Status;

    RtlZeroMemory(&Urb, sizeof(Urb));
    Urb.Hdr.Length = sizeof(Urb);
    Urb.Hdr.Function = Function;
    Urb.PipeHandle = Pipe;

    Status = UaspSendUrbAndWait(Adapter, (PURB)&Urb, FALSE);
    if (!NT_SUCCESS(Status))
        DPRINT1("Pipe %p function 0x%x failed (Status 0x%08lx)\n", Pipe, Function, Status);

    return Status;
}

static
VOID
NTAPI
UaspPipeResetWorker(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_opt_ PVOID Context)
{
    PUASP_PIPE_RESET_WORK Work = Context;
    PUASP_ADAPTER Adapter = Work->Adapter;
    PIO_WORKITEM WorkItem = Work->WorkItem;

    UNREFERENCED_PARAMETER(DeviceObject);

    if (!Adapter->IsRemoving)
    {
        DPRINT1("Clearing the halt on pipe %p\n", Work->Pipe);

        /* A stall halts every stream of the pipe, so flush the other transfers first */
        if (Work->Pipe != Adapter->CommandPipe)
            UaspSendPipeRequest(Adapter, Work->Pipe, URB_FUNCTION_ABORT_PIPE);

        UaspSendPipeRequest(Adapter, Work->Pipe, URB_FUNCTION_SYNC_RESET_PIPE_AND_CLEAR_STALL);
    }

    ExFreePoolWithTag(Work, TAG_UASP);
    IoFreeWorkItem(WorkItem);
    InterlockedDecrement(&Adapter->WorkCount);
}

/**
 * @brief Queues a pipe reset to run at PASSIVE_LEVEL.
 */
_IRQL_requires_max_(DISPATCH_LEVEL)
VOID
NTAPI
UaspQueuePipeReset(
    _In_ PUASP_ADAPTER Adapter,
    _In_ USBD_PIPE_HANDLE Pipe)
{
    PUASP_PIPE_RESET_WORK Work;

    if (Adapter->IsRemoving)
        return;

    Work = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Work), TAG_UASP);
    if (Work == NULL)
        return;

    Work->WorkItem = IoAllocateWorkItem(Adapter->DeviceObject);
    if (Work->WorkItem == NULL)
    {
        ExFreePoolWithTag(Work, TAG_UASP);
        return;
    }

    Work->Adapter = Adapter;
    Work->Pipe = Pipe;

    InterlockedIncrement(&Adapter->WorkCount);
    IoQueueWorkItem(Work->WorkItem, UaspPipeResetWorker, DelayedWorkQueue, Work);
}

/**
 * @brief Checks for the USB errors that leave a pipe halted.
 */
BOOLEAN
NTAPI
UaspIsPipeStalled(
    _In_ USBD_STATUS UsbdStatus)
{
    switch (UsbdStatus)
    {
        case USBD_STATUS_STALL_PID:
        case USBD_STATUS_ENDPOINT_HALTED:
        case USBD_STATUS_BABBLE_DETECTED:
        case USBD_STATUS_DATA_OVERRUN:
        case USBD_STATUS_XACT_ERROR:
            return TRUE;

        default:
            return FALSE;
    }
}

UCHAR
NTAPI
UaspSrbStatusFromNtStatus(
    _In_ NTSTATUS Status)
{
    if (NT_SUCCESS(Status))
        return SRB_STATUS_SUCCESS;

    switch (Status)
    {
        case STATUS_DEVICE_NOT_CONNECTED:
        case STATUS_NO_SUCH_DEVICE:
        case STATUS_DEVICE_DOES_NOT_EXIST:
            return SRB_STATUS_NO_DEVICE;

        case STATUS_CANCELLED:
            return SRB_STATUS_ABORTED;

        case STATUS_IO_TIMEOUT:
            return SRB_STATUS_TIMEOUT;

        case STATUS_INSUFFICIENT_RESOURCES:
            return SRB_STATUS_BUSY;

        default:
            return SRB_STATUS_ERROR;
    }
}
