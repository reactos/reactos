/*
 * PROJECT:     ReactOS USB Attached SCSI Miniport Driver
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     SCSI command processing
 * COPYRIGHT:   Copyright 2026 Justin Miller <justin.miller@reactos.org>
 */

/* INCLUDES *******************************************************************/

#include "uaspstor.h"

#define NDEBUG
#include <debug.h>

/* FUNCTIONS ******************************************************************/

_IRQL_requires_max_(DISPATCH_LEVEL)
VOID
NTAPI
UaspCompleteSrb(
    _In_ PUASP_ADAPTER Adapter,
    _Inout_ PVOID Srb,
    _In_ UCHAR SrbStatus)
{
    SrbSetSrbStatus(Srb, SrbStatus);
    StorPortNotification(RequestComplete, Adapter, Srb);
}

/**
 * @brief Records a transfer error. The first error of a request is the one reported.
 */
static
VOID
NTAPI
UaspRecordError(
    _Inout_ PUASP_REQUEST Request,
    _In_ NTSTATUS Status)
{
    if (Request->SrbStatus == SRB_STATUS_PENDING || Request->SrbStatus == SRB_STATUS_SUCCESS)
        Request->SrbStatus = UaspSrbStatusFromNtStatus(Status);
}

/**
 * @brief Records the final status from the device, which outranks a transfer error if it failed.
 */
static
VOID
NTAPI
UaspRecordAnswer(
    _Inout_ PUASP_REQUEST Request,
    _In_ UCHAR SrbStatus)
{
    Request->IsAnswered = TRUE;

    if (SrbStatus != SRB_STATUS_SUCCESS || Request->SrbStatus == SRB_STATUS_PENDING)
        Request->SrbStatus = SrbStatus;
}

/**
 * @brief Cancels every transfer of a request but the one that just completed.
 */
static
VOID
NTAPI
UaspCancelOthers(
    _In_ PUASP_REQUEST Request,
    _In_ UASP_TRANSFER_KIND Completed)
{
    ULONG Kind;

    for (Kind = 0; Kind < UaspTransferMax; Kind++)
    {
        if (Kind != Completed)
            IoCancelIrp(Request->Transfer[Kind].Irp);
    }
}

static
VOID
NTAPI
UaspLogFailure(
    _In_ PUASP_REQUEST Request,
    _In_ UCHAR SrbStatus)
{
    PCDB Cdb = SrbGetCdb(Request->Srb);
    PUCHAR Sense = SrbGetSenseInfoBuffer(Request->Srb);
    UCHAR Opcode = (Cdb != NULL) ? Cdb->CDB6GENERIC.OperationCode : 0;

    if ((SrbStatus & SRB_STATUS_AUTOSENSE_VALID) && Sense != NULL &&
        SrbGetSenseInfoBufferLength(Request->Srb) >= 14)
    {
        DPRINT1("Tag %u opcode 0x%02x failed, SRB 0x%02x SCSI 0x%02x sense %x/%02x/%02x\n",
                Request->Tag, Opcode, SrbStatus, SrbGetScsiStatus(Request->Srb),
                Sense[2] & 0x0F, Sense[12], Sense[13]);
    }
    else
    {
        DPRINT1("Tag %u opcode 0x%02x failed, SRB 0x%02x, %lu of %lu bytes\n",
                Request->Tag, Opcode, SrbStatus,
                Request->DataTransferred, Request->DataLength);
    }
}

/**
 * @brief Retires one transfer and completes the request after the last one.
 */
static
VOID
NTAPI
UaspFinishTransfer(
    _Inout_ PUASP_REQUEST Request)
{
    PUASP_ADAPTER Adapter = Request->Adapter;
    PVOID Srb = Request->Srb;
    UCHAR SrbStatus;

    if (InterlockedDecrement(&Request->Outstanding) != 0)
        return;

    SrbStatus = Request->SrbStatus;
    if (SrbStatus == SRB_STATUS_PENDING)
        SrbStatus = SRB_STATUS_ERROR;

    if (SrbStatus != SRB_STATUS_SUCCESS)
        UaspLogFailure(Request, SrbStatus);

    if (Request->HasData)
    {
        SrbSetDataTransferLength(Srb, Request->DataTransferred);

        /* The class drivers expect a short transfer as an overrun with the real length */
        if (SrbStatus == SRB_STATUS_SUCCESS && Request->DataTransferred != Request->DataLength)
            SrbStatus = SRB_STATUS_DATA_OVERRUN;
    }

    UaspReleaseRequest(Request);
    UaspCompleteSrb(Adapter, Srb, SrbStatus);
}

static
NTSTATUS
NTAPI
UaspTransferCompletion(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIRP Irp,
    _In_ PVOID Context)
{
    PUASP_TRANSFER Transfer = Context;
    PUASP_ADAPTER Adapter = Transfer->Request->Adapter;
    USBD_STATUS UsbdStatus = Transfer->Urb->UrbHeader.Status;
    NTSTATUS Status = Irp->IoStatus.Status;

    UNREFERENCED_PARAMETER(DeviceObject);

    if (UsbdStatus == USBD_STATUS_DEVICE_GONE)
        Status = STATUS_NO_SUCH_DEVICE;
    else if (NT_SUCCESS(Status) && !USBD_SUCCESS(UsbdStatus))
        Status = STATUS_UNSUCCESSFUL;

    if (!NT_SUCCESS(Status) && Status != STATUS_CANCELLED)
    {
        if (UaspIsPipeStalled(UsbdStatus))
            UaspQueuePipeReset(Adapter, Transfer->ResetPipe);
        else if (UaspSrbStatusFromNtStatus(Status) == SRB_STATUS_NO_DEVICE)
            UaspScheduleRecovery(Adapter, UaspRecoverBus, NULL);
    }

    Transfer->Completion(Transfer->Request, Status);

    return STATUS_MORE_PROCESSING_REQUIRED;
}

static
VOID
NTAPI
UaspDataTransferDone(
    _In_ PUASP_REQUEST Request,
    _In_ NTSTATUS Status)
{
    PURB Urb = Request->Transfer[UaspTransferData].Urb;

    if (NT_SUCCESS(Status))
    {
        Request->DataTransferred = Urb->UrbBulkOrInterruptTransfer.TransferBufferLength;
    }
    else
    {
        UaspRecordError(Request, Status);

        /* No status can be expected after a stall */
        if (UaspIsPipeStalled(Urb->UrbHeader.Status))
            UaspCancelOthers(Request, UaspTransferData);
    }

    UaspFinishTransfer(Request);
}

static
VOID
NTAPI
UaspStartDataTransfer(
    _In_ PUASP_REQUEST Request)
{
    PUASP_ADAPTER Adapter = Request->Adapter;
    PUASP_TRANSFER Transfer = &Request->Transfer[UaspTransferData];
    USBD_PIPE_HANDLE Pipe;
    ULONG Flags;

    if (Request->IsDataIn)
    {
        Transfer->ResetPipe = Adapter->DataInPipe;
        Pipe = Adapter->HasStreams ? Request->DataInStream : Adapter->DataInPipe;
        Flags = USBD_TRANSFER_DIRECTION_IN | USBD_SHORT_TRANSFER_OK;
    }
    else
    {
        Transfer->ResetPipe = Adapter->DataOutPipe;
        Pipe = Adapter->HasStreams ? Request->DataOutStream : Adapter->DataOutPipe;
        Flags = USBD_TRANSFER_DIRECTION_OUT;
    }

    Transfer->Completion = UaspDataTransferDone;
    UaspStartBulkTransfer(Adapter,
                          Transfer,
                          Pipe,
                          Request->DataBuffer,
                          Request->DataMdl,
                          Request->DataLength,
                          Flags,
                          UaspTransferCompletion,
                          Transfer);
}

static
VOID
NTAPI
UaspStartStatusRead(
    _In_ PUASP_REQUEST Request,
    _In_ UASP_TRANSFER_KIND Kind,
    _Out_writes_bytes_(UASP_STATUS_IU_LENGTH) PVOID Buffer,
    _In_ PUASP_TRANSFER_COMPLETION Completion)
{
    PUASP_ADAPTER Adapter = Request->Adapter;
    PUASP_TRANSFER Transfer = &Request->Transfer[Kind];

    Transfer->ResetPipe = Adapter->StatusPipe;
    Transfer->Completion = Completion;
    UaspStartBulkTransfer(Adapter,
                          Transfer,
                          Adapter->HasStreams ? Request->StatusStream : Adapter->StatusPipe,
                          Buffer,
                          NULL,
                          UASP_STATUS_IU_LENGTH,
                          USBD_TRANSFER_DIRECTION_IN | USBD_SHORT_TRANSFER_OK,
                          UaspTransferCompletion,
                          Transfer);
}

static
UCHAR
NTAPI
UaspSrbStatusFromResponse(
    _In_ UCHAR ResponseCode)
{
    switch (ResponseCode)
    {
        case UAS_RESPONSE_TMF_COMPLETE:
        case UAS_RESPONSE_TMF_SUCCEEDED:
            return SRB_STATUS_SUCCESS;

        case UAS_RESPONSE_INCORRECT_LUN:
            return SRB_STATUS_INVALID_LUN;

        case UAS_RESPONSE_INVALID_IU:
        case UAS_RESPONSE_TMF_NOT_SUPPORTED:
        case UAS_RESPONSE_TMF_FAILED:
            return SRB_STATUS_INVALID_REQUEST;

        default:
            return SRB_STATUS_ERROR;
    }
}

/**
 * @brief Finds the status and sense data in a sense unit of either layout.
 *
 * The layouts differ in where the sense length sits, so the one that agrees
 * with the received size is taken.
 *
 * @return FALSE when neither layout fits.
 */
static
BOOLEAN
NTAPI
UaspParseSense(
    _In_reads_bytes_(Received) PVOID Iu,
    _In_ ULONG Received,
    _Out_ PUCHAR ScsiStatus,
    _Out_ PUCHAR *SenseData,
    _Out_ PUSHORT SenseLength)
{
    const ULONG HeaderSize = FIELD_OFFSET(UAS_SENSE_IU, SenseData);
    const ULONG DraftHeaderSize = FIELD_OFFSET(UAS_SENSE_IU_DRAFT, SenseData);
    PUAS_SENSE_IU_DRAFT Draft = Iu;
    PUAS_SENSE_IU Sense = Iu;

    *ScsiStatus = SCSISTAT_GOOD;
    *SenseData = NULL;
    *SenseLength = 0;

    if (Received < DraftHeaderSize)
        return FALSE;

    /* Good status in both layouts, some devices leave the length wrong here */
    if (Draft->Status == SCSISTAT_GOOD && Sense->Status == SCSISTAT_GOOD)
        return TRUE;

    if (Received >= HeaderSize && UaspReadBigEndian16(Sense->Length) == Received - HeaderSize)
    {
        *ScsiStatus = Sense->Status;
        *SenseData = Sense->SenseData;
        *SenseLength = UaspReadBigEndian16(Sense->Length);
        return TRUE;
    }

    if (UaspReadBigEndian16(Draft->Length) == Received - DraftHeaderSize)
    {
        *ScsiStatus = Draft->Status;
        *SenseData = Draft->SenseData;
        *SenseLength = UaspReadBigEndian16(Draft->Length);
        return TRUE;
    }

    return FALSE;
}

/**
 * @brief Turns the final information unit of a command into an SRB status.
 */
static
UCHAR
NTAPI
UaspProcessAnswer(
    _In_ PUASP_REQUEST Request,
    _In_reads_bytes_(Received) PVOID Iu,
    _In_ ULONG Received)
{
    PUAS_IU_HEADER Header = Iu;
    PVOID Srb = Request->Srb;
    PVOID SenseBuffer;
    PUCHAR SenseData;
    USHORT SenseLength;
    UCHAR ScsiStatus;

    if (Received < sizeof(*Header) || UaspReadBigEndian16(Header->Tag) != Request->Tag)
    {
        DPRINT1("Unexpected answer of %lu bytes for tag %u\n", Received, Request->Tag);
        return SRB_STATUS_ERROR;
    }

    if (Header->Id == UAS_IU_RESPONSE && Received >= sizeof(UAS_RESPONSE_IU))
        return UaspSrbStatusFromResponse(((PUAS_RESPONSE_IU)Iu)->ResponseCode);

    if (Header->Id != UAS_IU_SENSE ||
        !UaspParseSense(Iu, Received, &ScsiStatus, &SenseData, &SenseLength))
    {
        DPRINT1("Bad information unit %u of %lu bytes for tag %u\n",
                Header->Id, Received, Request->Tag);
        return SRB_STATUS_ERROR;
    }

    SrbSetScsiStatus(Srb, ScsiStatus);

    if (ScsiStatus == SCSISTAT_GOOD)
        return SRB_STATUS_SUCCESS;

    if (ScsiStatus == SCSISTAT_BUSY || ScsiStatus == SCSISTAT_QUEUE_FULL)
        return SRB_STATUS_BUSY;

    SenseBuffer = SrbGetSenseInfoBuffer(Srb);
    SenseLength = min(SenseLength, SrbGetSenseInfoBufferLength(Srb));

    if (ScsiStatus != SCSISTAT_CHECK_CONDITION || SenseBuffer == NULL || SenseLength == 0)
        return SRB_STATUS_ERROR;

    RtlCopyMemory(SenseBuffer, SenseData, SenseLength);
    SrbSetSenseInfoBufferLength(Srb, (UCHAR)SenseLength);

    return SRB_STATUS_ERROR | SRB_STATUS_AUTOSENSE_VALID;
}

static
VOID
NTAPI
UaspStatusTransferDone(
    _In_ PUASP_REQUEST Request,
    _In_ NTSTATUS Status)
{
    PURB Urb = Request->Transfer[UaspTransferStatus].Urb;

    /* The ready read already got the answer and cancelled this one */
    if (Request->IsAnswered)
    {
        UaspFinishTransfer(Request);
        return;
    }

    if (NT_SUCCESS(Status))
    {
        UaspRecordAnswer(Request,
                         UaspProcessAnswer(Request,
                                           Request->StatusIu,
                                           Urb->UrbBulkOrInterruptTransfer.TransferBufferLength));
    }
    else
    {
        UaspRecordError(Request, Status);
    }

    /* Nothing more comes from the device after a failure */
    if (Request->SrbStatus != SRB_STATUS_SUCCESS)
        UaspCancelOthers(Request, UaspTransferStatus);

    UaspFinishTransfer(Request);
}

/**
 * @brief Handles the first status pipe read of a data command on a device without streams.
 *
 * It holds either a ready unit asking for the data or already the final status.
 */
static
VOID
NTAPI
UaspReadyTransferDone(
    _In_ PUASP_REQUEST Request,
    _In_ NTSTATUS Status)
{
    PURB Urb = Request->Transfer[UaspTransferReady].Urb;
    ULONG Received = Urb->UrbBulkOrInterruptTransfer.TransferBufferLength;
    PUAS_IU_HEADER Header = Request->ReadyIu;

    if (!NT_SUCCESS(Status))
    {
        UaspRecordError(Request, Status);
        UaspCancelOthers(Request, UaspTransferReady);
    }
    else if (Received >= sizeof(*Header) &&
             UaspReadBigEndian16(Header->Tag) == Request->Tag &&
             Header->Id == (Request->IsDataIn ? UAS_IU_READ_READY : UAS_IU_WRITE_READY))
    {
        if (Request->SrbStatus == SRB_STATUS_PENDING)
        {
            InterlockedIncrement(&Request->Outstanding);
            UaspStartDataTransfer(Request);
        }
    }
    else
    {
        UaspRecordAnswer(Request, UaspProcessAnswer(Request, Request->ReadyIu, Received));
        IoCancelIrp(Request->Transfer[UaspTransferStatus].Irp);
    }

    UaspFinishTransfer(Request);
}

static
VOID
NTAPI
UaspCommandTransferDone(
    _In_ PUASP_REQUEST Request,
    _In_ NTSTATUS Status)
{
    if (!NT_SUCCESS(Status))
    {
        UaspRecordError(Request, Status);
        UaspCancelOthers(Request, UaspTransferCommand);
    }

    UaspFinishTransfer(Request);
}

static
VOID
NTAPI
UaspStartCommandTransfer(
    _In_ PUASP_REQUEST Request)
{
    PUASP_ADAPTER Adapter = Request->Adapter;
    PUASP_TRANSFER Transfer = &Request->Transfer[UaspTransferCommand];
    PUAS_COMMAND_IU Command = Request->CommandIu;

    RtlZeroMemory(Command, sizeof(*Command));
    Command->Header.Id = UAS_IU_COMMAND;
    UaspStoreBigEndian16(Command->Header.Tag, Request->Tag);
    Command->Attributes = UAS_TASK_ATTRIBUTE_SIMPLE;

    /* Single level LUN addressing */
    Command->Lun[1] = SrbGetLun(Request->Srb);

    RtlCopyMemory(Command->Cdb, SrbGetCdb(Request->Srb), SrbGetCdbLength(Request->Srb));

    Transfer->ResetPipe = Adapter->CommandPipe;
    Transfer->Completion = UaspCommandTransferDone;
    UaspStartBulkTransfer(Adapter,
                          Transfer,
                          Adapter->CommandPipe,
                          Command,
                          NULL,
                          sizeof(*Command),
                          USBD_TRANSFER_DIRECTION_OUT,
                          UaspTransferCompletion,
                          Transfer);
}

static
BOOLEAN
NTAPI
UaspMapDataBuffer(
    _In_ PUASP_ADAPTER Adapter,
    _Inout_ PUASP_REQUEST Request)
{
    PVOID Address;
    PVOID Mdl;

    Request->DataBuffer = NULL;
    Request->DataMdl = NULL;

    if (StorPortGetOriginalMdl(Adapter, Request->Srb, &Mdl) == STOR_STATUS_SUCCESS)
    {
        Request->DataMdl = Mdl;
        return TRUE;
    }

    if (StorPortGetSystemAddress(Adapter, Request->Srb, &Address) == STOR_STATUS_SUCCESS)
    {
        Request->DataBuffer = Address;
        return TRUE;
    }

    DPRINT1("No buffer behind a request of %lu bytes\n", Request->DataLength);

    return FALSE;
}

/**
 * @brief Sends one SCSI command to the device.
 *
 * With streams the data transfer is posted up front. Without them it starts
 * once the device sends a ready unit.
 */
_IRQL_requires_max_(DISPATCH_LEVEL)
VOID
NTAPI
UaspIssueCommand(
    _Inout_ PUASP_ADAPTER Adapter,
    _Inout_ PVOID Srb)
{
    PUASP_REQUEST Request;
    ULONG SrbFlags = SrbGetSrbFlags(Srb);
    ULONG Timeout = SrbGetTimeOutValue(Srb);

    if (SrbGetCdb(Srb) == NULL || SrbGetCdbLength(Srb) > RTL_FIELD_SIZE(UAS_COMMAND_IU, Cdb))
    {
        DPRINT1("CDB of %u bytes is not supported\n", SrbGetCdbLength(Srb));
        UaspCompleteSrb(Adapter, Srb, SRB_STATUS_INVALID_REQUEST);
        return;
    }

    Request = UaspAcquireRequest(Adapter, FALSE);
    if (Request == NULL)
    {
        UaspCompleteSrb(Adapter, Srb, SRB_STATUS_BUSY);
        return;
    }

    Request->SrbStatus = SRB_STATUS_PENDING;
    Request->IsAnswered = FALSE;
    Request->DataTransferred = 0;
    Request->DataLength = SrbGetDataTransferLength(Srb);
    Request->IsDataIn = (SrbFlags & SRB_FLAGS_DATA_IN) != 0;
    Request->HasData = (SrbFlags & (SRB_FLAGS_DATA_IN | SRB_FLAGS_DATA_OUT)) != 0 &&
                       Request->DataLength != 0;
    Request->SecondsLeft = (Timeout != 0) ? Timeout : UASP_DEFAULT_TIMEOUT_S;

    /* Command and status, plus the data or the ready read */
    Request->Outstanding = Request->HasData ? 3 : 2;

    /* The watchdog looks at the request from here on */
    Request->Srb = Srb;

    if (Request->HasData && !UaspMapDataBuffer(Adapter, Request))
    {
        UaspReleaseRequest(Request);
        UaspCompleteSrb(Adapter, Srb, SRB_STATUS_ERROR);
        return;
    }

    /* The ready read shares the status pipe and has to be queued first */
    if (Request->HasData && Adapter->HasStreams)
        UaspStartDataTransfer(Request);
    else if (Request->HasData)
        UaspStartStatusRead(Request, UaspTransferReady, Request->ReadyIu, UaspReadyTransferDone);

    UaspStartStatusRead(Request, UaspTransferStatus, Request->StatusIu, UaspStatusTransferDone);

    /* Do not send the command if one of its reads failed already */
    if (Request->SrbStatus != SRB_STATUS_PENDING)
    {
        UaspCancelOthers(Request, UaspTransferCommand);
        UaspFinishTransfer(Request);
        return;
    }

    UaspStartCommandTransfer(Request);
}
