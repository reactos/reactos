/*
 * PROJECT:     ReactOS System Libraries
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Slim Reader/Writer (SRW) Routines
 * COPYRIGHT:   Copyright 2006 Thomas Weidenmueller <w3seek@reactos.com>
 *              Copyright 2026 Gleb Surikov <glebs.surikovs@gmail.com>
 */

/*
 * The SRW lock implementation is based on the push lock algorithm
 * in ntoskrnl/ex/pushlock.c. Keep the two implementations in sync
 * where possible.
 */

#include <rtl_vista.h>
#include "srwpriv.h"

#define NDEBUG
#include <debug.h>

#define RTL_SRWLOCK_SPIN_COUNT              1024
#define RTL_SRWLOCK_MAX_BACKOFF             64
#define RTL_SRWLOCK_BACKOFF_UNINITIALIZED   MAXULONG

#ifdef _WIN64
#define RtlpSrwDecrementShareCount InterlockedDecrement64
#define InterlockedAndPointer(Ptr, Value) InterlockedAnd64((PLONGLONG)(Ptr), (LONGLONG)(Value))
#else
#define RtlpSrwDecrementShareCount InterlockedDecrement
#define InterlockedAndPointer(Ptr, Value) InterlockedAnd((PLONG)(Ptr), (LONG)(Value))
#endif

static DECLSPEC_NORETURN
VOID
RtlpSrwKeyedEventFailure(_In_ NTSTATUS Status)
{
    for (;;)
    {
        NtTerminateProcess(NtCurrentProcess(), Status);
    }
}

/**
 * @brief Wait until our wait block is removed from the wait list.
 */
static VOID
RtlpWaitForSRWLock(
    _Inout_ PRTL_SRWLOCK_WAIT_BLOCK WaitBlock,
    _In_ BOOLEAN Multiprocessor)
{
    ULONG SpinCount;
    NTSTATUS Status;

    /* Spin for a short time on MP systems */
    SpinCount = Multiprocessor ? RTL_SRWLOCK_SPIN_COUNT : 0;
    while (SpinCount && (ReadAcquire(&WaitBlock->Flags) & RTL_SRWLOCK_FLAGS_WAIT))
    {
        SpinCount -= 1;
        YieldProcessor();
    }

    /*
     * If the wait bit was set, wait for the corresponding NtReleaseKeyedEvent
     * from the waking thread
     */
    if (InterlockedBitTestAndReset(&WaitBlock->Flags, RTL_SRWLOCK_FLAGS_WAIT_V))
    {
        Status = NtWaitForKeyedEvent(NULL, WaitBlock, FALSE, NULL);
        if (Status != STATUS_SUCCESS)
        {
            /*
             * We already cleared the wait bit. Returning without completing
             * the wait would leave the waking thread blocked in NtReleaseKeyedEvent
             */
            RtlpSrwKeyedEventFailure(Status);
        }
    }
}

/**
 * @brief Signal wait blocks in order from oldest to newest.
 */
static VOID
RtlpSignalSRWLockWaiters(_In_ PRTL_SRWLOCK_WAIT_BLOCK WaitBlock)
{
    PRTL_SRWLOCK_WAIT_BLOCK PreviousWaitBlock;
    NTSTATUS Status;

    do
    {
        /* Save Previous before waking the thread whose stack holds this block */
        PreviousWaitBlock = WaitBlock->Previous;

        if (!InterlockedBitTestAndReset(&WaitBlock->Flags, RTL_SRWLOCK_FLAGS_WAIT_V))
        {
            Status = NtReleaseKeyedEvent(NULL, WaitBlock, FALSE, NULL);
            if (Status != STATUS_SUCCESS)
            {
                /*
                 * The waiter cleared the wait bit and must complete its keyed
                 * event wait
                 */
                RtlpSrwKeyedEventFailure(Status);
            }
        }
        WaitBlock = PreviousWaitBlock;
    } while (WaitBlock);
}

/**
 * @brief Build the missing Previous links and return the tail of the wait list.
 */
static PRTL_SRWLOCK_WAIT_BLOCK
RtlpLinkSRWLockWaiters(_Inout_ PRTL_SRWLOCK_WAIT_BLOCK FirstWaitBlock)
{
    PRTL_SRWLOCK_WAIT_BLOCK WaitBlock = FirstWaitBlock;
    PRTL_SRWLOCK_WAIT_BLOCK PreviousWaitBlock;
    PRTL_SRWLOCK_WAIT_BLOCK LastWaitBlock;

    /*
     * Newly inserted wait blocks have Last set to NULL. Fill in Previous
     * links up to the first block with Last set
     */
    for (;;)
    {
        LastWaitBlock = ReadPointerAcquire((PVOID volatile *)&WaitBlock->Last);
        if (LastWaitBlock)
        {
            return LastWaitBlock;
        }

        PreviousWaitBlock = WaitBlock;
        WaitBlock = WaitBlock->Next;
        WaitBlock->Previous = PreviousWaitBlock;
    }
}

/**
 * @brief Wake queued waiters following lock release.
 *
 * @pre WAKING set.
 */
static VOID
RtlpWakeSRWLock(
    _Inout_ PRTL_SRWLOCK Lock,
    _In_ RTL_SRWLOCK_INTERNAL OldValue)
{
    PRTL_SRWLOCK_WAIT_BLOCK FirstWaitBlock;
    PRTL_SRWLOCK_WAIT_BLOCK LastWaitBlock;
    PRTL_SRWLOCK_WAIT_BLOCK PreviousWaitBlock;
    RTL_SRWLOCK_INTERNAL NewValue, Observed;

    for (;;)
    {
        ASSERT(OldValue.Waking);
        ASSERT(OldValue.Waiting);
        ASSERT(!OldValue.MultipleShared);

        if (OldValue.Locked)
        {
            /* Leave wakeup to the new owner */
            NewValue = OldValue;
            NewValue.Waking = FALSE;
            Observed.Ptr = InterlockedCompareExchangePointer(&Lock->Ptr,
                                                             NewValue.Ptr,
                                                             OldValue.Ptr);
            if (Observed.Value == OldValue.Value)
            {
                return;
            }
        }
        else
        {
            FirstWaitBlock = (PRTL_SRWLOCK_WAIT_BLOCK)(OldValue.Value & ~RTL_SRWLOCK_MASK);
            LastWaitBlock = RtlpLinkSRWLockWaiters(FirstWaitBlock);
            PreviousWaitBlock = LastWaitBlock->Previous;

            if ((ReadAcquire(&LastWaitBlock->Flags) & RTL_SRWLOCK_FLAGS_EXCLUSIVE) &&
                PreviousWaitBlock)
            {
                /*
                 * Wait blocks inserted ahead of FirstWaitBlock find the new
                 * tail through FirstWaitBlock->Last. The new tail's Next is
                 * left unchanged
                 */
                WritePointerRelease((PVOID volatile *)&FirstWaitBlock->Last, PreviousWaitBlock);
                LastWaitBlock->Previous = NULL;
                InterlockedAndPointer(&Lock->Ptr, ~RTL_SRWLOCK_WAKING);
                break;
            }

            /* Wake all waiters if the oldest waiter is shared or alone */
            Observed.Ptr = InterlockedCompareExchangePointer(&Lock->Ptr,
                                                             NULL,
                                                             OldValue.Ptr);
            if (Observed.Value == OldValue.Value)
            {
                break;
            }
        }

        OldValue = Observed;
    }

    /* NtReleaseKeyedEvent may wait for the acquiring thread */
    RtlpSignalSRWLockWaiters(LastWaitBlock);
}

/**
 * @brief Set up the Previous links for newly inserted wait blocks and
 *        update the head's Last pointer.
 *
 * @pre WAKING set.
 */
static VOID
RtlpOptimizeSRWLockList(
    _Inout_ PRTL_SRWLOCK Lock,
    _In_ RTL_SRWLOCK_INTERNAL OldValue)
{
    PRTL_SRWLOCK_WAIT_BLOCK FirstWaitBlock;
    PRTL_SRWLOCK_WAIT_BLOCK LastWaitBlock;
    RTL_SRWLOCK_INTERNAL NewValue, Observed;

    while (OldValue.Locked)
    {
        ASSERT(OldValue.Waiting);
        ASSERT(OldValue.Waking);

        FirstWaitBlock = (PRTL_SRWLOCK_WAIT_BLOCK)(OldValue.Value & ~RTL_SRWLOCK_MASK);
        LastWaitBlock = RtlpLinkSRWLockWaiters(FirstWaitBlock);
        WritePointerRelease((PVOID volatile *)&FirstWaitBlock->Last, LastWaitBlock);

        NewValue = OldValue;
        NewValue.Waking = FALSE;
        Observed.Ptr = InterlockedCompareExchangePointer(&Lock->Ptr,
                                                         NewValue.Ptr,
                                                         OldValue.Ptr);
        if (Observed.Value == OldValue.Value)
        {
            return;
        }

        OldValue = Observed;
    }

    /* The lock is free with waiters on the list */
    RtlpWakeSRWLock(Lock, OldValue);
}

/**
 * @brief Determine the initial backoff count on the first retry.
 */
static inline ULONG
RtlpInitializeSRWLockBackoff(_In_ ULONG Backoff)
{
    if (Backoff == RTL_SRWLOCK_BACKOFF_UNINITIALIZED)
    {
        return NtCurrentPeb()->NumberOfProcessors > 1 ? 1 : 0;
    }

    return Backoff;
}

/**
 * @brief Perform bounded exponential backoff after a failed CMPXCHG.
 */
static inline VOID
RtlpBackoffSRWLock(
    _In_ PRTL_SRWLOCK Lock,
    _Inout_ PRTL_SRWLOCK_INTERNAL LockValue,
    _Inout_ PULONG Backoff)
{
    ULONG Spins;

    *Backoff = RtlpInitializeSRWLockBackoff(*Backoff);
    if (*Backoff == 0)
    {
        return;
    }

    for (Spins = *Backoff; Spins != 0; Spins -= 1)
    {
        YieldProcessor();
    }

    if (*Backoff < RTL_SRWLOCK_MAX_BACKOFF)
    {
        *Backoff *= 2;
    }

    /* Recheck the lock after giving the other processors time to update it */
    LockValue->Ptr = ReadPointerAcquire(&Lock->Ptr);
}

/**
 * @brief Attempt acquisition without queuing a wait block.
 *
 * @param[in,out] LockValue
 *     Initial lock value. Receives the last observed value on failure.
 * @param[in,out] Backoff
 *     Number of processor pauses before the next retry.
 *     MAXULONG defers initialization until the first failed CMPXCHG.
 *     Zero denotes a UP system.
 *     NULL disables backoff.
 */
static inline
BOOLEAN
RtlpTryAcquireSRWLock(
    _Inout_ PRTL_SRWLOCK Lock,
    _In_ BOOLEAN Exclusive,
    _Inout_ PRTL_SRWLOCK_INTERNAL LockValue,
    _Inout_opt_ PULONG Backoff)
{
    RTL_SRWLOCK_INTERNAL OldValue = *LockValue;
    RTL_SRWLOCK_INTERNAL NewValue, Observed;

    for (;;)
    {
        if (Exclusive ? OldValue.Locked :
            (OldValue.Waiting || OldValue.Value == RTL_SRWLOCK_LOCKED))
        {
            break;
        }

        NewValue = OldValue;
        NewValue.Locked = TRUE;
        if (!Exclusive)
        {
            NewValue.Shared += 1;
        }

        Observed.Ptr = InterlockedCompareExchangePointer(&Lock->Ptr,
                                                         NewValue.Ptr,
                                                         OldValue.Ptr);
        if (Observed.Value == OldValue.Value)
        {
            return TRUE;
        }

        OldValue = Observed;

        if (Backoff)
        {
            RtlpBackoffSRWLock(Lock, &OldValue, Backoff);
        }
    }

    *LockValue = OldValue;

    return FALSE;
}

/**
 * @brief Slow path for shared and exclusive acquisitions.
 */
static DECLSPEC_NOINLINE
VOID
RtlpAcquireSRWLockContended(
    _Inout_ PRTL_SRWLOCK Lock,
    _In_ BOOLEAN Exclusive,
    _In_ RTL_SRWLOCK_INTERNAL OldValue,
    _In_ ULONG Backoff)
{
    RTL_SRWLOCK_WAIT_BLOCK WaitBlock;
    RTL_SRWLOCK_INTERNAL NewValue, Observed;
    BOOLEAN Mp;

    ASSERT(!((ULONG_PTR)&WaitBlock & RTL_SRWLOCK_MASK));

    Backoff = RtlpInitializeSRWLockBackoff(Backoff);
    Mp = Backoff != 0;

    while (!RtlpTryAcquireSRWLock(Lock, Exclusive, &OldValue, &Backoff))
    {
        WaitBlock.Previous = NULL;
        WaitBlock.ShareCount = 0;
        WaitBlock.Flags = RTL_SRWLOCK_FLAGS_WAIT |
                          (Exclusive ? RTL_SRWLOCK_FLAGS_EXCLUSIVE : 0);

        /* Shared waiters also queue on unlocked locks */
        NewValue.Ptr = &WaitBlock;
        NewValue.Waiting = TRUE;
        NewValue.Locked = OldValue.Locked;
        if (OldValue.Waiting)
        {
            WaitBlock.Next = (PRTL_SRWLOCK_WAIT_BLOCK)(OldValue.Value & ~RTL_SRWLOCK_MASK);
            WaitBlock.Last = NULL;
            NewValue.Waking = TRUE;
            NewValue.MultipleShared = OldValue.MultipleShared;
        }
        else
        {
            WaitBlock.Next = NULL;
            WaitBlock.Last = &WaitBlock;

            /* Move the shared count into the first wait block */
            if (OldValue.Shared > 1)
            {
                ASSERT(Exclusive);
                WaitBlock.ShareCount = (LONG_PTR)OldValue.Shared;
                NewValue.MultipleShared = TRUE;
            }
        }

        Observed.Ptr = InterlockedCompareExchangePointer(&Lock->Ptr,
                                                         NewValue.Ptr,
                                                         OldValue.Ptr);
        if (Observed.Value != OldValue.Value)
        {
            OldValue = Observed;
            RtlpBackoffSRWLock(Lock, &OldValue, &Backoff);
            continue;
        }

        /* Only the thread setting WAKING updates the wait list links */
        if (NewValue.Waking && !OldValue.Waking)
        {
            RtlpOptimizeSRWLockList(Lock, NewValue);
        }

        RtlpWaitForSRWLock(&WaitBlock, Mp);
        ASSERT(WaitBlock.ShareCount == 0);

        Backoff = Mp ? 1 : 0;
        OldValue.Ptr = ReadPointerAcquire(&Lock->Ptr);
    }
}

/**
 * @brief Common release routine for shared and exclusive owners.
 */
static inline
VOID
RtlpReleaseSRWLock(
    _Inout_ PRTL_SRWLOCK Lock,
    _In_ BOOLEAN Exclusive)
{
    RTL_SRWLOCK_INTERNAL OldValue, NewValue, Observed;
    PRTL_SRWLOCK_WAIT_BLOCK WaitBlock;
    PRTL_SRWLOCK_WAIT_BLOCK LastWaitBlock;
    LONG_PTR ShareCount;

    OldValue.Ptr = ReadPointerAcquire(&Lock->Ptr);
    while (!OldValue.Waiting)
    {
        if (!OldValue.Locked || Exclusive != (OldValue.Shared == 0))
        {
            RtlRaiseStatus(STATUS_RESOURCE_NOT_OWNED);
        }

        NewValue.Value = 0;
        if (OldValue.Shared > 1)
        {
            NewValue = OldValue;
            NewValue.Shared -= 1;
        }

        Observed.Ptr = InterlockedCompareExchangePointer(&Lock->Ptr,
                                                         NewValue.Ptr,
                                                         OldValue.Ptr);
        if (Observed.Value == OldValue.Value)
        {
            return;
        }

        OldValue = Observed;
    }

    if (!OldValue.Locked || (Exclusive && OldValue.MultipleShared))
    {
        RtlRaiseStatus(STATUS_RESOURCE_NOT_OWNED);
    }

    if (OldValue.MultipleShared)
    {
        /*
         * All wait blocks remain on the list until the last shared
         * owner clears LOCKED
         */
        WaitBlock = (PRTL_SRWLOCK_WAIT_BLOCK)(OldValue.Value & ~RTL_SRWLOCK_MASK);
        while (!(LastWaitBlock = ReadPointerAcquire((PVOID volatile *)&WaitBlock->Last)))
        {
            WaitBlock = WaitBlock->Next;
        }

        ASSERT(ReadAcquire(&LastWaitBlock->Flags) & RTL_SRWLOCK_FLAGS_EXCLUSIVE);

        ShareCount = RtlpSrwDecrementShareCount(&LastWaitBlock->ShareCount);
        ASSERT(ShareCount >= 0);

        if (ShareCount != 0)
        {
            return;
        }
    }

    /* Release the lock */
    for (;;)
    {
        NewValue = OldValue;
        NewValue.Locked = FALSE;
        NewValue.MultipleShared = FALSE;
        NewValue.Waking = TRUE;

        Observed.Ptr = InterlockedCompareExchangePointer(&Lock->Ptr,
                                                         NewValue.Ptr,
                                                         OldValue.Ptr);
        if (Observed.Value == OldValue.Value)
        {
            if (!OldValue.Waking)
            {
                RtlpWakeSRWLock(Lock, NewValue);
            }

            return;
        }

        OldValue = Observed;
    }
}

/**
 * @brief Initialize a slim reader/writer lock.
 *
 * @param[out] SRWLock
 *     Pointer to the SRW lock to initialize.
 */
VOID
NTAPI
RtlInitializeSRWLock(_Out_ PRTL_SRWLOCK SRWLock)
{
    SRWLock->Ptr = NULL;
}

/**
 * @brief Acquire an SRW lock for exclusive access.
 *
 * @param[in,out] SRWLock
 *     Pointer to an initialized SRW lock.
 */
VOID
NTAPI
RtlAcquireSRWLockExclusive(_Inout_ PRTL_SRWLOCK SRWLock)
{
    RTL_SRWLOCK_INTERNAL OldValue;
    ULONG Backoff = RTL_SRWLOCK_BACKOFF_UNINITIALIZED;

    OldValue.Ptr = ReadPointerAcquire(&SRWLock->Ptr);
    if (!RtlpTryAcquireSRWLock(SRWLock, TRUE, &OldValue, &Backoff))
    {
        RtlpAcquireSRWLockContended(SRWLock, TRUE, OldValue, Backoff);
    }
}

/**
 * @brief Acquire an SRW lock for shared access.
 *
 * @param[in,out] SRWLock
 *     Pointer to an initialized SRW lock.
 */
VOID
NTAPI
RtlAcquireSRWLockShared(_Inout_ PRTL_SRWLOCK SRWLock)
{
    RTL_SRWLOCK_INTERNAL OldValue;
    ULONG Backoff = RTL_SRWLOCK_BACKOFF_UNINITIALIZED;

    OldValue.Ptr = ReadPointerAcquire(&SRWLock->Ptr);
    if (!RtlpTryAcquireSRWLock(SRWLock, FALSE, &OldValue, &Backoff))
    {
        RtlpAcquireSRWLockContended(SRWLock, FALSE, OldValue, Backoff);
    }
}

/**
 * @brief Attempt to acquire an SRW lock exclusively without waiting.
 *
 * @param[in,out] SRWLock
 *     Pointer to an initialized SRW lock.
 *
 * @return TRUE if the lock was acquired, FALSE otherwise.
 */
BOOLEAN
NTAPI
RtlTryAcquireSRWLockExclusive(_Inout_ PRTL_SRWLOCK SRWLock)
{
    RTL_SRWLOCK_INTERNAL OldValue;

    OldValue.Ptr = ReadPointerAcquire(&SRWLock->Ptr);
    return RtlpTryAcquireSRWLock(SRWLock, TRUE, &OldValue, NULL);
}

/**
 * @brief Attempt to acquire an SRW lock in shared mode without waiting.
 *
 * @param[in,out] SRWLock
 *     Pointer to an initialized SRW lock.
 *
 * @return TRUE if the lock was acquired, FALSE otherwise.
 */
BOOLEAN
NTAPI
RtlTryAcquireSRWLockShared(_Inout_ PRTL_SRWLOCK SRWLock)
{
    RTL_SRWLOCK_INTERNAL OldValue;

    OldValue.Ptr = ReadPointerAcquire(&SRWLock->Ptr);
    return RtlpTryAcquireSRWLock(SRWLock, FALSE, &OldValue, NULL);
}

/**
 * @brief Release an exclusively acquired SRW lock.
 *
 * @param[in,out] SRWLock
 *     Pointer to the SRW lock held exclusively by the calling thread.
 */
VOID
NTAPI
RtlReleaseSRWLockExclusive(_Inout_ PRTL_SRWLOCK SRWLock)
{
    RtlpReleaseSRWLock(SRWLock, TRUE);
}

/**
 * @brief Release a shared acquisition of an SRW lock.
 *
 * @param[in,out] SRWLock
 *     Pointer to the SRW lock held shared by the calling thread.
 */
VOID
NTAPI
RtlReleaseSRWLockShared(_Inout_ PRTL_SRWLOCK SRWLock)
{
    RtlpReleaseSRWLock(SRWLock, FALSE);
}
