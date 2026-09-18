/*
 * PROJECT:     ReactOS USB Attached SCSI Miniport Driver
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Request and tag management
 * COPYRIGHT:   Copyright 2026 Justin Miller <justin.miller@reactos.org>
 */

/* INCLUDES *******************************************************************/

#include "uaspstor.h"

#define NDEBUG
#include <debug.h>

/* FUNCTIONS ******************************************************************/

/**
 * @brief Allocates one request per tag, with all the memory its transfers need.
 *
 * On failure the caller cleans up with UaspDeleteRequests.
 */
NTSTATUS
NTAPI
UaspCreateRequests(
    _Inout_ PUASP_ADAPTER Adapter)
{
    PUASP_TRANSFER Transfer;
    PUASP_REQUEST Request;
    PUCHAR Buffer;
    ULONG Length;
    NTSTATUS Status;
    USHORT Index;
    ULONG Kind;

    ASSERT(Adapter->RequestCount != 0);

    Adapter->NextFreeTag = 0;

    Length = Adapter->RequestCount * sizeof(*Adapter->Requests);
    Adapter->Requests = ExAllocatePoolWithTag(NonPagedPool, Length, TAG_UASP);
    if (Adapter->Requests == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;

    RtlZeroMemory(Adapter->Requests, Length);

    Length = Adapter->RequestCount * (sizeof(*Request->CommandIu) + 2 * UASP_STATUS_IU_LENGTH);
    Adapter->IuBuffer = ExAllocatePoolWithTag(NonPagedPool, Length, TAG_UASP);
    if (Adapter->IuBuffer == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;

    RtlZeroMemory(Adapter->IuBuffer, Length);
    Buffer = Adapter->IuBuffer;

    for (Index = 0; Index < Adapter->RequestCount; Index++)
    {
        Request = &Adapter->Requests[Index];
        Request->Adapter = Adapter;
        Request->Tag = Index + UASP_FIRST_TAG;

        Request->CommandIu = (PUAS_COMMAND_IU)Buffer;
        Buffer += sizeof(*Request->CommandIu);
        Request->StatusIu = Buffer;
        Buffer += UASP_STATUS_IU_LENGTH;
        Request->ReadyIu = Buffer;
        Buffer += UASP_STATUS_IU_LENGTH;

        for (Kind = 0; Kind < UaspTransferMax; Kind++)
        {
            Transfer = &Request->Transfer[Kind];
            Transfer->Request = Request;

            Transfer->Irp = IoAllocateIrp(Adapter->LowerDeviceObject->StackSize, FALSE);
            if (Transfer->Irp == NULL)
                return STATUS_INSUFFICIENT_RESOURCES;

            Status = USBD_UrbAllocate(Adapter->UsbdHandle, &Transfer->Urb);
            if (!NT_SUCCESS(Status))
                return Status;
        }
    }

    return STATUS_SUCCESS;
}

/**
 * @brief Frees the requests, including partly built ones.
 */
VOID
NTAPI
UaspDeleteRequests(
    _Inout_ PUASP_ADAPTER Adapter)
{
    PUASP_TRANSFER Transfer;
    USHORT Index;
    ULONG Kind;

    if (Adapter->Requests != NULL)
    {
        for (Index = 0; Index < Adapter->RequestCount; Index++)
        {
            for (Kind = 0; Kind < UaspTransferMax; Kind++)
            {
                Transfer = &Adapter->Requests[Index].Transfer[Kind];

                if (Transfer->Urb != NULL)
                    USBD_UrbFree(Adapter->UsbdHandle, Transfer->Urb);

                if (Transfer->Irp != NULL)
                    IoFreeIrp(Transfer->Irp);
            }
        }

        ExFreePoolWithTag(Adapter->Requests, TAG_UASP);
        Adapter->Requests = NULL;
    }

    if (Adapter->IuBuffer != NULL)
    {
        ExFreePoolWithTag(Adapter->IuBuffer, TAG_UASP);
        Adapter->IuBuffer = NULL;
    }
}

/**
 * @brief Hands out a free tag.
 *
 * @param[in] IsInternal
 * TRUE for recovery, which may take a tag while the queue is frozen.
 *
 * @return The request, or NULL when none can be handed out.
 */
_IRQL_requires_max_(DISPATCH_LEVEL)
_Must_inspect_result_
PUASP_REQUEST
NTAPI
UaspAcquireRequest(
    _Inout_ PUASP_ADAPTER Adapter,
    _In_ BOOLEAN IsInternal)
{
    PUASP_REQUEST Request = NULL;
    KIRQL OldIrql;
    USHORT Count;
    USHORT Index;

    KeAcquireSpinLock(&Adapter->QueueLock, &OldIrql);

    if (Adapter->IsQueueRunning || IsInternal)
    {
        for (Count = 0; Count < Adapter->RequestCount; Count++)
        {
            Index = (Adapter->NextFreeTag + Count) % Adapter->RequestCount;
            if (Adapter->Requests[Index].IsBusy)
                continue;

            Request = &Adapter->Requests[Index];
            Request->IsBusy = TRUE;
            Adapter->NextFreeTag = (Index + 1) % Adapter->RequestCount;
            break;
        }
    }

    KeReleaseSpinLock(&Adapter->QueueLock, OldIrql);

    return Request;
}

_IRQL_requires_max_(DISPATCH_LEVEL)
VOID
NTAPI
UaspReleaseRequest(
    _Inout_ PUASP_REQUEST Request)
{
    PUASP_ADAPTER Adapter = Request->Adapter;
    KIRQL OldIrql;

    KeAcquireSpinLock(&Adapter->QueueLock, &OldIrql);
    Request->Srb = NULL;
    Request->SecondsLeft = 0;
    Request->IsBusy = FALSE;
    KeReleaseSpinLock(&Adapter->QueueLock, OldIrql);
}

_IRQL_requires_max_(DISPATCH_LEVEL)
ULONG
NTAPI
UaspCountBusyRequests(
    _In_ PUASP_ADAPTER Adapter)
{
    KIRQL OldIrql;
    ULONG Count = 0;
    USHORT Index;

    if (Adapter->Requests == NULL)
        return 0;

    KeAcquireSpinLock(&Adapter->QueueLock, &OldIrql);

    for (Index = 0; Index < Adapter->RequestCount; Index++)
    {
        if (Adapter->Requests[Index].IsBusy)
            Count++;
    }

    KeReleaseSpinLock(&Adapter->QueueLock, OldIrql);

    return Count;
}

/**
 * @brief Stops handing out tags. Commands already in flight still complete.
 */
_IRQL_requires_max_(DISPATCH_LEVEL)
VOID
NTAPI
UaspFreezeQueue(
    _Inout_ PUASP_ADAPTER Adapter)
{
    KIRQL OldIrql;

    KeAcquireSpinLock(&Adapter->QueueLock, &OldIrql);
    Adapter->IsQueueRunning = FALSE;
    KeReleaseSpinLock(&Adapter->QueueLock, OldIrql);
}

/**
 * @brief Hands out tags again, unless the device is stopped or going away.
 */
_IRQL_requires_max_(DISPATCH_LEVEL)
VOID
NTAPI
UaspThawQueue(
    _Inout_ PUASP_ADAPTER Adapter)
{
    KIRQL OldIrql;

    KeAcquireSpinLock(&Adapter->QueueLock, &OldIrql);
    if (Adapter->IsStarted && !Adapter->IsRemoving)
        Adapter->IsQueueRunning = TRUE;
    KeReleaseSpinLock(&Adapter->QueueLock, OldIrql);
}
