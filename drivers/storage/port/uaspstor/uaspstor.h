/*
 * PROJECT:     ReactOS USB Attached SCSI Miniport Driver
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Common header file
 * COPYRIGHT:   Copyright 2026 Justin Miller <justin.miller@reactos.org>
 */

#pragma once

#include <ntddk.h>
#include <storport.h>
#include <srbhelper.h>
#include <usb.h>
#include <usbdlib.h>
#include <usbioctl.h>
#include <usb200.h>

#include "uas.h"

/* Memory tag */
#define TAG_UASP                    'psaU'

/* Tags equal stream identifiers, and stream 0 is reserved */
#define UASP_FIRST_TAG              1

/* Commands in flight, with and without streams */
#define UASP_MAX_REQUESTS           32
#define UASP_NO_STREAM_REQUESTS     1

/* Size of each status pipe read */
#define UASP_STATUS_IU_LENGTH       1024

#define UASP_MAX_TRANSFER_LENGTH    (128 * 1024)
#define UASP_MAX_LUN                16

/* Endpoints one interface can have */
#define UASP_MAX_ENDPOINTS          30

/* Attempts at a port reset before the device counts as gone */
#define UASP_PORT_RESET_ATTEMPTS    3

/* Timeouts */
#define UASP_TASK_TIMEOUT_MS        10000
#define UASP_USB_TIMEOUT_MS         5000
#define UASP_DRAIN_TIMEOUT_MS       5000
#define UASP_POLL_INTERVAL_MS       10
#define UASP_WATCHDOG_PERIOD_US     1000000
#define UASP_DEFAULT_TIMEOUT_S      10

/* Inquiry page many UAS bridges hang on */
#define UASP_VPD_THIRD_PARTY_COPY   0x8F

typedef enum _UASP_RECOVERY_KIND
{
    UaspRecoverLun = 0,
    UaspRecoverTarget,
    UaspRecoverBus
} UASP_RECOVERY_KIND;

typedef enum _UASP_TRANSFER_KIND
{
    UaspTransferCommand = 0,
    UaspTransferData,
    UaspTransferStatus,
    UaspTransferReady,
    UaspTransferMax
} UASP_TRANSFER_KIND;

struct _UASP_ADAPTER;
struct _UASP_REQUEST;

typedef
VOID
(NTAPI *PUASP_TRANSFER_COMPLETION)(
    _In_ struct _UASP_REQUEST *Request,
    _In_ NTSTATUS Status);

/* One reusable USB transfer */
typedef struct _UASP_TRANSFER
{
    struct _UASP_REQUEST *Request;
    PIRP Irp;
    PURB Urb;

    /* Pipe to reset on a stall, never a stream */
    USBD_PIPE_HANDLE ResetPipe;

    PUASP_TRANSFER_COMPLETION Completion;
} UASP_TRANSFER, *PUASP_TRANSFER;

/* One command in flight, there is one of these per tag */
typedef struct _UASP_REQUEST
{
    struct _UASP_ADAPTER *Adapter;
    USHORT Tag;
    BOOLEAN IsBusy;

    /* NULL for task management sent by the driver itself */
    PVOID Srb;

    /* SRB_STATUS_PENDING until the outcome is known */
    UCHAR SrbStatus;

    /* Set once the device has given the final status */
    BOOLEAN IsAnswered;

    /* Transfers left before the request completes */
    LONG Outstanding;

    /* Watchdog countdown, 0 when not timed */
    ULONG SecondsLeft;

    BOOLEAN HasData;
    BOOLEAN IsDataIn;
    PVOID DataBuffer;
    PMDL DataMdl;
    ULONG DataLength;
    ULONG DataTransferred;

    UASP_TRANSFER Transfer[UaspTransferMax];

    /* Streams that carry this tag */
    USBD_PIPE_HANDLE DataInStream;
    USBD_PIPE_HANDLE DataOutStream;
    USBD_PIPE_HANDLE StatusStream;

    PUAS_COMMAND_IU CommandIu;
    PVOID StatusIu;
    PVOID ReadyIu;
} UASP_REQUEST, *PUASP_REQUEST;

/* Device extension */
typedef struct _UASP_ADAPTER
{
    PDEVICE_OBJECT DeviceObject;
    PDEVICE_OBJECT LowerDeviceObject;
    USBD_HANDLE UsbdHandle;

    PUSB_CONFIGURATION_DESCRIPTOR Configuration;

    /* Points into Configuration */
    PUSB_INTERFACE_DESCRIPTOR Interface;
    PUSBD_INTERFACE_INFORMATION OpenInterface;

    /* Endpoint index of each pipe, by UAS_PIPE_ID_* */
    UCHAR PipeIndex[UAS_PIPE_ID_DATA_OUT + 1];

    USBD_PIPE_HANDLE CommandPipe;
    USBD_PIPE_HANDLE StatusPipe;
    USBD_PIPE_HANDLE DataInPipe;
    USBD_PIPE_HANDLE DataOutPipe;

    USHORT StreamsOffered;
    USHORT StreamCount;
    BOOLEAN HasStreams;

    /* QueueLock guards the queue state and the tags */
    KSPIN_LOCK QueueLock;
    BOOLEAN IsQueueRunning;
    USHORT NextFreeTag;
    USHORT RequestCount;
    PUASP_REQUEST Requests;
    PVOID IuBuffer;

    BOOLEAN IsStarted;
    BOOLEAN IsRemoving;
    BOOLEAN IsGone;
    BOOLEAN IsWatchdogArmed;

    /* Nonzero while a reset runs */
    LONG Recovering;

    /* Work items not finished yet */
    LONG WorkCount;
} UASP_ADAPTER, *PUASP_ADAPTER;

FORCEINLINE
VOID
NTAPI
UaspStoreBigEndian16(
    _Out_writes_bytes_(2) PUCHAR Destination,
    _In_ USHORT Value)
{
    Destination[0] = (UCHAR)(Value >> 8);
    Destination[1] = (UCHAR)Value;
}

FORCEINLINE
USHORT
NTAPI
UaspReadBigEndian16(
    _In_reads_bytes_(2) const UCHAR *Source)
{
    return (USHORT)((Source[0] << 8) | Source[1]);
}

/* uasdev.c */

_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS
NTAPI
UaspStartDevice(
    _Inout_ PUASP_ADAPTER Adapter);

_IRQL_requires_(PASSIVE_LEVEL)
VOID
NTAPI
UaspStopDevice(
    _Inout_ PUASP_ADAPTER Adapter);

/* uasurb.c */

_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS
NTAPI
UaspSendUrbAndWait(
    _In_ PUASP_ADAPTER Adapter,
    _Inout_ PURB Urb,
    _In_ BOOLEAN IsHandleUrb);

_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS
NTAPI
UaspSendIoctlAndWait(
    _In_ PUASP_ADAPTER Adapter,
    _In_ ULONG IoControlCode,
    _In_opt_ PVOID Argument);

_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS
NTAPI
UaspReadDescriptor(
    _In_ PUASP_ADAPTER Adapter,
    _In_ UCHAR DescriptorType,
    _In_ ULONG Length,
    _Outptr_result_maybenull_ PVOID *Descriptor);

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
    _In_ PVOID Context);

_IRQL_requires_max_(DISPATCH_LEVEL)
VOID
NTAPI
UaspQueuePipeReset(
    _In_ PUASP_ADAPTER Adapter,
    _In_ USBD_PIPE_HANDLE Pipe);

BOOLEAN
NTAPI
UaspIsPipeStalled(
    _In_ USBD_STATUS UsbdStatus);

UCHAR
NTAPI
UaspSrbStatusFromNtStatus(
    _In_ NTSTATUS Status);

/* uasqueue.c */

NTSTATUS
NTAPI
UaspCreateRequests(
    _Inout_ PUASP_ADAPTER Adapter);

VOID
NTAPI
UaspDeleteRequests(
    _Inout_ PUASP_ADAPTER Adapter);

_IRQL_requires_max_(DISPATCH_LEVEL)
_Must_inspect_result_
PUASP_REQUEST
NTAPI
UaspAcquireRequest(
    _Inout_ PUASP_ADAPTER Adapter,
    _In_ BOOLEAN IsInternal);

_IRQL_requires_max_(DISPATCH_LEVEL)
VOID
NTAPI
UaspReleaseRequest(
    _Inout_ PUASP_REQUEST Request);

_IRQL_requires_max_(DISPATCH_LEVEL)
ULONG
NTAPI
UaspCountBusyRequests(
    _In_ PUASP_ADAPTER Adapter);

_IRQL_requires_max_(DISPATCH_LEVEL)
VOID
NTAPI
UaspFreezeQueue(
    _Inout_ PUASP_ADAPTER Adapter);

_IRQL_requires_max_(DISPATCH_LEVEL)
VOID
NTAPI
UaspThawQueue(
    _Inout_ PUASP_ADAPTER Adapter);

/* uasrecov.c */

_IRQL_requires_max_(DISPATCH_LEVEL)
BOOLEAN
NTAPI
UaspScheduleRecovery(
    _Inout_ PUASP_ADAPTER Adapter,
    _In_ UASP_RECOVERY_KIND Kind,
    _In_opt_ PVOID Srb);

_IRQL_requires_(PASSIVE_LEVEL)
BOOLEAN
NTAPI
UaspDrainRequests(
    _In_ PUASP_ADAPTER Adapter);

_IRQL_requires_(PASSIVE_LEVEL)
VOID
NTAPI
UaspWaitForWork(
    _In_ PUASP_ADAPTER Adapter);

VOID
NTAPI
UaspStartWatchdog(
    _Inout_ PUASP_ADAPTER Adapter);

VOID
NTAPI
UaspStopWatchdog(
    _Inout_ PUASP_ADAPTER Adapter);

/* uasio.c */

_IRQL_requires_max_(DISPATCH_LEVEL)
VOID
NTAPI
UaspIssueCommand(
    _Inout_ PUASP_ADAPTER Adapter,
    _Inout_ PVOID Srb);

_IRQL_requires_max_(DISPATCH_LEVEL)
VOID
NTAPI
UaspCompleteSrb(
    _In_ PUASP_ADAPTER Adapter,
    _Inout_ PVOID Srb,
    _In_ UCHAR SrbStatus);
