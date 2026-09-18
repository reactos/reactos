/*
 * PROJECT:     ReactOS USB Attached SCSI Miniport Driver
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Resets and command timeouts
 * COPYRIGHT:   Copyright 2026 Justin Miller <justin.miller@reactos.org>
 */

/* INCLUDES *******************************************************************/

#include "uaspstor.h"

#define NDEBUG
#include <debug.h>

/* TYPES **********************************************************************/

typedef struct _UASP_RECOVERY_WORK
{
    PIO_WORKITEM WorkItem;
    PUASP_ADAPTER Adapter;
    UASP_RECOVERY_KIND Kind;
    PVOID Srb;
} UASP_RECOVERY_WORK, *PUASP_RECOVERY_WORK;

/* FUNCTIONS ******************************************************************/

static
VOID
NTAPI
UaspSleep(
    _In_ ULONG Milliseconds)
{
    LARGE_INTEGER Interval;

    Interval.QuadPart = -10000LL * Milliseconds;
    KeDelayExecutionThread(KernelMode, FALSE, &Interval);
}

/**
 * @brief Cancels every transfer in flight. The queue must be frozen.
 */
static
VOID
NTAPI
UaspCancelBusyRequests(
    _In_ PUASP_ADAPTER Adapter)
{
    ULONG BusyMask = 0;
    KIRQL OldIrql;
    USHORT Index;
    ULONG Kind;

    C_ASSERT(UASP_MAX_REQUESTS <= 32);

    KeAcquireSpinLock(&Adapter->QueueLock, &OldIrql);
    for (Index = 0; Index < Adapter->RequestCount; Index++)
    {
        if (Adapter->Requests[Index].IsBusy)
            BusyMask |= 1UL << Index;
    }
    KeReleaseSpinLock(&Adapter->QueueLock, OldIrql);

    /* Completion routines take the lock, so it cannot be held here */
    for (Index = 0; Index < Adapter->RequestCount; Index++)
    {
        if (!(BusyMask & (1UL << Index)))
            continue;

        for (Kind = 0; Kind < UaspTransferMax; Kind++)
            IoCancelIrp(Adapter->Requests[Index].Transfer[Kind].Irp);
    }
}

/**
 * @brief Cancels every command and waits for the tags to come back.
 *
 * @return FALSE when some command did not complete in time.
 */
_IRQL_requires_(PASSIVE_LEVEL)
BOOLEAN
NTAPI
UaspDrainRequests(
    _In_ PUASP_ADAPTER Adapter)
{
    ULONG Waited;

    for (Waited = 0; UaspCountBusyRequests(Adapter) != 0; Waited += UASP_POLL_INTERVAL_MS)
    {
        if (Waited >= UASP_DRAIN_TIMEOUT_MS)
            return FALSE;

        /* Repeated because a data transfer can start after the first cancel */
        UaspCancelBusyRequests(Adapter);
        UaspSleep(UASP_POLL_INTERVAL_MS);
    }

    return TRUE;
}

_IRQL_requires_(PASSIVE_LEVEL)
VOID
NTAPI
UaspWaitForWork(
    _In_ PUASP_ADAPTER Adapter)
{
    while (InterlockedCompareExchange(&Adapter->WorkCount, 0, 0) != 0)
        UaspSleep(UASP_POLL_INTERVAL_MS);
}

static
NTSTATUS
NTAPI
UaspTaskCompletion(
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
 * @brief Waits for a transfer and cancels it when it takes too long.
 */
static
NTSTATUS
NTAPI
UaspWaitTransfer(
    _In_ PUASP_TRANSFER Transfer,
    _In_ PKEVENT Event,
    _In_ ULONG TimeoutMs)
{
    LARGE_INTEGER Timeout;
    NTSTATUS Status;

    Timeout.QuadPart = -10000LL * TimeoutMs;

    Status = KeWaitForSingleObject(Event, Executive, KernelMode, FALSE, &Timeout);
    if (Status == STATUS_TIMEOUT)
    {
        IoCancelIrp(Transfer->Irp);
        KeWaitForSingleObject(Event, Executive, KernelMode, FALSE, NULL);
        return STATUS_IO_TIMEOUT;
    }

    Status = Transfer->Irp->IoStatus.Status;
    if (NT_SUCCESS(Status) && !USBD_SUCCESS(Transfer->Urb->UrbHeader.Status))
        Status = STATUS_UNSUCCESSFUL;

    return Status;
}

/**
 * @brief Sends a task management function and waits for the response.
 *
 * @param[in] Function
 * One of UAS_TMF_*.
 *
 * @return TRUE when the device carried it out.
 */
static
BOOLEAN
NTAPI
UaspSendTaskManagement(
    _In_ PUASP_ADAPTER Adapter,
    _In_ UCHAR Function,
    _In_ UCHAR Lun)
{
    PUASP_TRANSFER CommandTransfer, StatusTransfer;
    PUAS_TASK_MANAGEMENT_IU Task;
    PUAS_RESPONSE_IU Response;
    PUASP_REQUEST Request;
    KEVENT CommandEvent, StatusEvent;
    NTSTATUS CommandStatus, Status;
    BOOLEAN IsDone = FALSE;

    Request = UaspAcquireRequest(Adapter, TRUE);
    if (Request == NULL)
        return FALSE;

    CommandTransfer = &Request->Transfer[UaspTransferCommand];
    StatusTransfer = &Request->Transfer[UaspTransferStatus];
    KeInitializeEvent(&CommandEvent, NotificationEvent, FALSE);
    KeInitializeEvent(&StatusEvent, NotificationEvent, FALSE);

    C_ASSERT(sizeof(*Task) <= sizeof(*Request->CommandIu));
    Task = (PUAS_TASK_MANAGEMENT_IU)Request->CommandIu;
    RtlZeroMemory(Task, sizeof(*Task));
    Task->Header.Id = UAS_IU_TASK_MANAGEMENT;
    UaspStoreBigEndian16(Task->Header.Tag, Request->Tag);
    Task->Function = Function;
    Task->Lun[1] = Lun;

    Response = Request->StatusIu;
    RtlZeroMemory(Response, sizeof(*Response));

    UaspStartBulkTransfer(Adapter,
                          StatusTransfer,
                          Adapter->HasStreams ? Request->StatusStream : Adapter->StatusPipe,
                          Response,
                          NULL,
                          UASP_STATUS_IU_LENGTH,
                          USBD_TRANSFER_DIRECTION_IN | USBD_SHORT_TRANSFER_OK,
                          UaspTaskCompletion,
                          &StatusEvent);

    UaspStartBulkTransfer(Adapter,
                          CommandTransfer,
                          Adapter->CommandPipe,
                          Task,
                          NULL,
                          sizeof(*Task),
                          USBD_TRANSFER_DIRECTION_OUT,
                          UaspTaskCompletion,
                          &CommandEvent);

    CommandStatus = UaspWaitTransfer(CommandTransfer, &CommandEvent, UASP_USB_TIMEOUT_MS);
    if (!NT_SUCCESS(CommandStatus))
        IoCancelIrp(StatusTransfer->Irp);

    Status = UaspWaitTransfer(StatusTransfer, &StatusEvent, UASP_TASK_TIMEOUT_MS);
    if (NT_SUCCESS(CommandStatus) && NT_SUCCESS(Status) &&
        Response->Header.Id == UAS_IU_RESPONSE &&
        UaspReadBigEndian16(Response->Header.Tag) == Request->Tag)
    {
        IsDone = (Response->ResponseCode == UAS_RESPONSE_TMF_COMPLETE ||
                  Response->ResponseCode == UAS_RESPONSE_TMF_SUCCEEDED);
    }

    DPRINT1("Task management 0x%02x for LUN %u %s (Status 0x%08lx 0x%08lx, response 0x%02x)\n",
            Function, Lun, IsDone ? "done" : "failed",
            CommandStatus, Status, Response->ResponseCode);

    UaspReleaseRequest(Request);

    return IsDone;
}

/**
 * @brief Resets the USB port, and gives the device up if that does not work.
 */
static
BOOLEAN
NTAPI
UaspResetPort(
    _Inout_ PUASP_ADAPTER Adapter)
{
    NTSTATUS Status;
    ULONG PortStatus;
    ULONG Attempt;

    for (Attempt = 0; Attempt < UASP_PORT_RESET_ATTEMPTS && !Adapter->IsRemoving; Attempt++)
    {
        PortStatus = 0;
        Status = UaspSendIoctlAndWait(Adapter, IOCTL_INTERNAL_USB_GET_PORT_STATUS, &PortStatus);
        if (NT_SUCCESS(Status) && !(PortStatus & USBD_PORT_CONNECTED))
        {
            DPRINT1("The device is no longer connected\n");
            break;
        }

        Status = UaspSendIoctlAndWait(Adapter, IOCTL_INTERNAL_USB_RESET_PORT, NULL);
        if (NT_SUCCESS(Status))
            return TRUE;

        DPRINT1("Port reset failed (Status 0x%08lx)\n", Status);
    }

    Adapter->IsGone = TRUE;

    return FALSE;
}

static
BOOLEAN
NTAPI
UaspRecover(
    _Inout_ PUASP_ADAPTER Adapter,
    _In_ UASP_RECOVERY_KIND Kind,
    _In_ UCHAR Lun)
{
    if (!UaspDrainRequests(Adapter))
        DPRINT1("%lu command(s) did not react to the cancel\n", UaspCountBusyRequests(Adapter));

    if (Kind == UaspRecoverLun &&
        UaspSendTaskManagement(Adapter, UAS_TMF_LOGICAL_UNIT_RESET, Lun))
    {
        return TRUE;
    }

    if (Kind == UaspRecoverTarget &&
        UaspSendTaskManagement(Adapter, UAS_TMF_I_T_NEXUS_RESET, Lun))
    {
        return TRUE;
    }

    return UaspResetPort(Adapter);
}

static
VOID
NTAPI
UaspRecoveryWorker(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_opt_ PVOID Context)
{
    PUASP_RECOVERY_WORK Work = Context;
    PUASP_ADAPTER Adapter = Work->Adapter;
    PIO_WORKITEM WorkItem = Work->WorkItem;
    BOOLEAN IsRecovered = FALSE;
    UCHAR Lun = 0;

    UNREFERENCED_PARAMETER(DeviceObject);

    if (Work->Srb != NULL)
        Lun = SrbGetLun(Work->Srb);

    DPRINT1("Reset kind %u starts, %lu command(s) in flight\n",
            Work->Kind, UaspCountBusyRequests(Adapter));

    UaspFreezeQueue(Adapter);
    if (!Adapter->IsRemoving)
        IsRecovered = UaspRecover(Adapter, Work->Kind, Lun);
    UaspThawQueue(Adapter);

    DPRINT1("Reset %s\n", IsRecovered ? "done" : "failed");

    InterlockedExchange(&Adapter->Recovering, 0);

    if (Work->Srb != NULL)
        UaspCompleteSrb(Adapter, Work->Srb, IsRecovered ? SRB_STATUS_SUCCESS : SRB_STATUS_ERROR);

    ExFreePoolWithTag(Work, TAG_UASP);
    IoFreeWorkItem(WorkItem);
    InterlockedDecrement(&Adapter->WorkCount);
}

/**
 * @brief Queues a reset to run at PASSIVE_LEVEL.
 *
 * @param[in] Srb
 * Reset request to complete afterwards, NULL for a reset the driver started.
 *
 * @return FALSE when a reset already runs or none can be queued.
 */
_IRQL_requires_max_(DISPATCH_LEVEL)
BOOLEAN
NTAPI
UaspScheduleRecovery(
    _Inout_ PUASP_ADAPTER Adapter,
    _In_ UASP_RECOVERY_KIND Kind,
    _In_opt_ PVOID Srb)
{
    PUASP_RECOVERY_WORK Work;

    if (!Adapter->IsStarted || Adapter->IsRemoving || Adapter->IsGone)
        return FALSE;

    if (InterlockedCompareExchange(&Adapter->Recovering, 1, 0) != 0)
        return FALSE;

    Work = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Work), TAG_UASP);
    if (Work == NULL)
        goto Failure;

    Work->WorkItem = IoAllocateWorkItem(Adapter->DeviceObject);
    if (Work->WorkItem == NULL)
    {
        ExFreePoolWithTag(Work, TAG_UASP);
        goto Failure;
    }

    Work->Adapter = Adapter;
    Work->Kind = Kind;
    Work->Srb = Srb;

    InterlockedIncrement(&Adapter->WorkCount);
    IoQueueWorkItem(Work->WorkItem, UaspRecoveryWorker, DelayedWorkQueue, Work);

    return TRUE;

Failure:
    InterlockedExchange(&Adapter->Recovering, 0);

    return FALSE;
}

/**
 * @brief Runs once a second and resets the bus when a command times out.
 *
 * Storport does not time out the requests of a virtual miniport.
 */
static
VOID
NTAPI
UaspWatchdog(
    _In_ PVOID DeviceExtension)
{
    PUASP_ADAPTER Adapter = DeviceExtension;
    PUASP_REQUEST Request;
    USHORT ExpiredTag = 0;
    KIRQL OldIrql;
    USHORT Index;

    if (!Adapter->IsWatchdogArmed)
        return;

    KeAcquireSpinLock(&Adapter->QueueLock, &OldIrql);
    for (Index = 0; Index < Adapter->RequestCount; Index++)
    {
        Request = &Adapter->Requests[Index];
        if (!Request->IsBusy || Request->Srb == NULL || Request->SecondsLeft == 0)
            continue;

        Request->SecondsLeft--;
        if (Request->SecondsLeft == 0)
            ExpiredTag = Request->Tag;
    }
    KeReleaseSpinLock(&Adapter->QueueLock, OldIrql);

    if (ExpiredTag != 0)
    {
        DPRINT1("Tag %u timed out, resetting the bus\n", ExpiredTag);
        UaspScheduleRecovery(Adapter, UaspRecoverBus, NULL);
    }

    StorPortNotification(RequestTimerCall, Adapter, UaspWatchdog, UASP_WATCHDOG_PERIOD_US);
}

VOID
NTAPI
UaspStartWatchdog(
    _Inout_ PUASP_ADAPTER Adapter)
{
    Adapter->IsWatchdogArmed = TRUE;
    StorPortNotification(RequestTimerCall, Adapter, UaspWatchdog, UASP_WATCHDOG_PERIOD_US);
}

VOID
NTAPI
UaspStopWatchdog(
    _Inout_ PUASP_ADAPTER Adapter)
{
    if (!Adapter->IsWatchdogArmed)
        return;

    Adapter->IsWatchdogArmed = FALSE;
    StorPortNotification(RequestTimerCall, Adapter, UaspWatchdog, 0);
}
