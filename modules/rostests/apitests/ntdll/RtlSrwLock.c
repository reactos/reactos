/*
 * PROJECT:     ReactOS API tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     SRW lock tests
 * COPYRIGHT:   Copyright 2026 Gleb Surikov <glebs.surikovs@gmail.com>
 */

/*
 * Adapted from the ExPushLock kernel tests.
 */

#include "precomp.h"
#include <srwpriv.h>
#include <versionhelpers.h>

#define SRW_LOCK_TIMEOUT_MS        5000
#define SRW_LOCK_POLL_INTERVAL_MS  1

#define SRW_LOCK_MAX_WAITERS   10

#define SRW_LOCK_RACE_ITERATIONS       64
#define SRW_LOCK_CONTENTION_THREADS    15
#define SRW_LOCK_CONTENTION_ITERATIONS 2048

#define SRW_LOCK_CHECKSUM_XOR  0xA5A5A5A5UL

typedef VOID (NTAPI *SRW_ROUTINE)(PRTL_SRWLOCK);
typedef BOOLEAN (NTAPI *SRW_TRY_ROUTINE)(PRTL_SRWLOCK);

static SRW_ROUTINE InitializeLock;
static SRW_ROUTINE AcquireLock[2];
static SRW_ROUTINE ReleaseLock[2];
static SRW_TRY_ROUTINE TryAcquireLock[2];
static BOOLEAN CheckWaitChain;

typedef enum SRW_LOCK_MODE
{
    SrwLockModeShared,
    SrwLockModeExclusive
} SRW_LOCK_MODE;

typedef enum SRW_LOCK_WAIT_CHAIN_STATE
{
    SrwLockWaitChainInProgress,
    SrwLockWaitChainStable,
    SrwLockWaitChainInvalid
} SRW_LOCK_WAIT_CHAIN_STATE;

typedef struct SRW_LOCK_TEST_STATE
{
    RTL_SRWLOCK Lock;

    volatile LONG ActiveReaders;
    volatile LONG ActiveWriters;
    volatile LONG Violations;

    volatile LONG SharedAcquisitions;
    volatile LONG ExclusiveAcquisitions;
    volatile LONG CompletedOperations;

    /* These fields form one protected value. Writers deliberately update the
       fields separately so that a reader can detect any overlap with a writer. */
    volatile ULONG Sequence;
    volatile ULONG SequenceInverse;
    volatile ULONG Checksum;
} SRW_LOCK_TEST_STATE, *PSRW_LOCK_TEST_STATE;

typedef struct SRW_LOCK_THREAD_CONTEXT
{
    PSRW_LOCK_TEST_STATE State;
    SRW_LOCK_MODE Mode;
    HANDLE StartGate;
    HANDLE ReadyEvent;
    HANDLE AcquiredEvent;
    HANDLE ReleaseGate;
    HANDLE Thread;
    ULONG Iterations;
} SRW_LOCK_THREAD_CONTEXT, *PSRW_LOCK_THREAD_CONTEXT;

static HANDLE
SrwLockCreateEvent(VOID)
{
    HANDLE Event = CreateEventW(NULL, TRUE, FALSE, NULL);

    if (!Event)
    {
        ok(FALSE, "CreateEvent failed: %lu\n", GetLastError());
        TerminateProcess(GetCurrentProcess(), 1);
    }
    return Event;
}

static VOID
SrwLockWaitForEvent(HANDLE Event, DWORD Timeout, PCSTR Name)
{
    DWORD Result = WaitForSingleObject(Event, Timeout);

    if (Result != WAIT_OBJECT_0)
    {
        /* Workers may still be using the lock and contexts */
        ok(FALSE, "%s wait returned %#lx\n", Name, Result);
        TerminateProcess(GetCurrentProcess(), 1);
    }
}

static DWORD WINAPI
SrwLockWatchdog(PVOID Parameter)
{
    SrwLockWaitForEvent(Parameter, 60000, "SRW tests");
    return 0;
}

static ULONG_PTR
SrwLockReadValue(PSRW_LOCK_TEST_STATE State)
{
    return (ULONG_PTR)ReadPointerAcquire(&State->Lock.Ptr);
}

/*
 * This checks only relationships that are valid for every externally visible
 * SRW lock state. In particular, an unlocked lock may still have Waiting set
 * while a selected waiter is becoming ready.
 */
static BOOLEAN
SrwLockValueIsPlausible(ULONG_PTR Value)
{
    /* When Waiting is set, the upper bits contain the address of the newest wait
       block while the low bits retain the SRW lock flags */
    if (Value & RTL_SRWLOCK_WAITING)
    {
        return (Value & ~RTL_SRWLOCK_MASK) &&
               (!(Value & RTL_SRWLOCK_MULTIPLE_SHARED) || (Value & RTL_SRWLOCK_LOCKED));
    }

    return !(Value & (RTL_SRWLOCK_WAKING | RTL_SRWLOCK_MULTIPLE_SHARED)) &&
           (!Value || (Value & RTL_SRWLOCK_LOCKED));
}

static VOID
SrwLockInitializeState(PSRW_LOCK_TEST_STATE State)
{
    ZeroMemory(State, sizeof(*State));
    InitializeLock(&State->Lock);
    State->SequenceInverse = ~0UL;
    State->Checksum = SRW_LOCK_CHECKSUM_XOR;
}

/*
 * The counters below are independent of the SRW lock implementation. They
 * detect overlapping writers and any reader that enters while a writer owns
 * the protected region.
 */
static VOID
SrwLockEnterProtectedRegion(PSRW_LOCK_TEST_STATE State, SRW_LOCK_MODE Mode)
{
    if (Mode == SrwLockModeExclusive)
    {
        if (InterlockedIncrement(&State->ActiveWriters) != 1 || State->ActiveReaders)
        {
            InterlockedIncrement(&State->Violations);
        }

        InterlockedIncrement(&State->ExclusiveAcquisitions);
    }
    else
    {
        /* Check on both sides of the reader increment. The second check detects a
           writer that entered after the first load but before this reader published
           itself. */
        if (State->ActiveWriters)
        {
            InterlockedIncrement(&State->Violations);
        }

        InterlockedIncrement(&State->ActiveReaders);
        if (State->ActiveWriters)
        {
            InterlockedIncrement(&State->Violations);
        }

        InterlockedIncrement(&State->SharedAcquisitions);
    }
}

static VOID
SrwLockLeaveProtectedRegion(PSRW_LOCK_TEST_STATE State, SRW_LOCK_MODE Mode)
{
    if (Mode == SrwLockModeExclusive)
    {
        if (InterlockedDecrement(&State->ActiveWriters) != 0)
        {
            InterlockedIncrement(&State->Violations);
        }
    }
    else if (InterlockedDecrement(&State->ActiveReaders) < 0)
    {
        InterlockedIncrement(&State->Violations);
    }
}

static VOID
SrwLockWaitForStart(PSRW_LOCK_THREAD_CONTEXT Context)
{
    /* ReadyEvent reports only that the thread is running. It may still be held
       behind StartGate and hasn't yet attempted to acquire the SRW lock. */
    SetEvent(Context->ReadyEvent);
    if (Context->StartGate)
    {
        SrwLockWaitForEvent(Context->StartGate, SRW_LOCK_TIMEOUT_MS, "start gate");
    }
}

/*
 * A controlled waiter acquires once and then remains in the protected region
 * until the test releases it. This makes queue construction and waking
 * observable without relying on timing after acquisition.
 */
static DWORD WINAPI
SrwLockControlledThread(PVOID Parameter)
{
    PSRW_LOCK_THREAD_CONTEXT Context = Parameter;
    PSRW_LOCK_TEST_STATE State = Context->State;
    SRW_LOCK_MODE Mode = Context->Mode;

    SrwLockWaitForStart(Context);
    AcquireLock[Mode](&State->Lock);
    SrwLockEnterProtectedRegion(State, Mode);

    /* Publish acquisition only after updating the ownership counters,
       so the controlling thread can inspect a consistent protected
       state after this event is signaled */
    SetEvent(Context->AcquiredEvent);

    /* Remain inside the protected region until the test has inspected the lock
       word and waiter chain for this acquisition */
    SrwLockWaitForEvent(Context->ReleaseGate, SRW_LOCK_TIMEOUT_MS, "release gate");

    SrwLockLeaveProtectedRegion(State, Mode);
    ReleaseLock[Mode](&State->Lock);
    InterlockedIncrement(&State->CompletedOperations);
    return 0;
}

static VOID
SrwLockReadProtectedValue(PSRW_LOCK_TEST_STATE State)
{
    ULONG Sequence;
    ULONG SequenceInverse;
    ULONG Checksum;

    /* A reader must observe all 3 fields from the same completed writer
       update. Any mixture of old and new fields indicates overlap with an
       x owner. */
    Sequence = State->Sequence;
    SequenceInverse = State->SequenceInverse;
    Checksum = State->Checksum;

    if (SequenceInverse != ~Sequence ||
        Checksum != (Sequence ^ SRW_LOCK_CHECKSUM_XOR))
    {
        InterlockedIncrement(&State->Violations);
    }
}

static VOID
SrwLockWriteProtectedValue(PSRW_LOCK_TEST_STATE State)
{
    ULONG Sequence;

    /* Publish an intentionally inconsistent value while the update is in
       progress. A reader entering concurrently is likely to observe
       either an invalid inverse or an invalid checksum. */
    Sequence = State->Sequence + 1;
    State->Sequence = Sequence;
    /* Keep the 3 stores ordered. N.B. The barriers aren't intended to replace
       the synchronization supplied by the SRW lock. */
    MemoryBarrier();
    State->SequenceInverse = ~Sequence;
    MemoryBarrier();
    State->Checksum = Sequence ^ SRW_LOCK_CHECKSUM_XOR;
}

static DWORD WINAPI
SrwLockContentionThread(PVOID Parameter)
{
    PSRW_LOCK_THREAD_CONTEXT Context = Parameter;
    PSRW_LOCK_TEST_STATE State = Context->State;
    SRW_LOCK_MODE Mode = Context->Mode;
    ULONG Iteration;

    SrwLockWaitForStart(Context);

    for (Iteration = 0; Iteration < Context->Iterations; Iteration += 1)
    {
        AcquireLock[Mode](&State->Lock);
        /* The ownership counters and protected value checks validate the
           exclusion contract without relying on the internal SRW lock fields */
        SrwLockEnterProtectedRegion(State, Mode);

        if (Mode == SrwLockModeExclusive)
        {
            SrwLockWriteProtectedValue(State);
        }
        else
        {
            SrwLockReadProtectedValue(State);
        }

        SrwLockLeaveProtectedRegion(State, Mode);
        ReleaseLock[Mode](&State->Lock);
        InterlockedIncrement(&State->CompletedOperations);

        /* Occasionally sample the encoded lock state and yield to increase useful nterleavings */
        if ((Iteration & 0x3f) == 0)
        {
            if (CheckWaitChain && !SrwLockValueIsPlausible(SrwLockReadValue(State)))
            {
                InterlockedIncrement(&State->Violations);
            }
            YieldProcessor();
        }
    }
    return 0;
}

static VOID
SrwLockStartThread(
    PSRW_LOCK_THREAD_CONTEXT Context,
    PSRW_LOCK_TEST_STATE State,
    SRW_LOCK_MODE Mode,
    HANDLE StartGate,
    ULONG Iterations)
{
    ZeroMemory(Context, sizeof(*Context));
    Context->State = State;
    Context->Mode = Mode;
    Context->StartGate = StartGate;
    Context->Iterations = Iterations;
    Context->ReadyEvent = SrwLockCreateEvent();
    if (Iterations == 1)
    {
        Context->AcquiredEvent = SrwLockCreateEvent();
        Context->ReleaseGate = SrwLockCreateEvent();
    }
    Context->Thread = CreateThread(NULL, 0,
                                   Iterations == 1 ? SrwLockControlledThread : SrwLockContentionThread,
                                   Context, 0, NULL);
    if (!Context->Thread)
    {
        ok(FALSE, "CreateThread failed: %lu\n", GetLastError());
        TerminateProcess(GetCurrentProcess(), 1);
    }
    SrwLockWaitForEvent(Context->ReadyEvent, SRW_LOCK_TIMEOUT_MS, "worker ready");
}

static VOID
SrwLockWaitForAcquisition(PSRW_LOCK_THREAD_CONTEXT Context)
{
    SrwLockWaitForEvent(Context->AcquiredEvent, SRW_LOCK_TIMEOUT_MS, "acquisition");
}

static VOID
SrwLockReleaseAndFinishThread(PSRW_LOCK_THREAD_CONTEXT Context)
{
    if (Context->ReleaseGate)
    {
        SetEvent(Context->ReleaseGate);
    }
    SrwLockWaitForEvent(Context->Thread, SRW_LOCK_TIMEOUT_MS, "worker exit");
    CloseHandle(Context->Thread);
    CloseHandle(Context->ReadyEvent);
    if (Context->AcquiredEvent)
    {
        CloseHandle(Context->AcquiredEvent);
        CloseHandle(Context->ReleaseGate);
    }
}

static VOID
SrwLockCheckFinished(PSRW_LOCK_TEST_STATE State, LONG Operations)
{
    ok_eq_long(State->ActiveReaders, 0);
    ok_eq_long(State->ActiveWriters, 0);
    ok_eq_long(State->Violations, 0);
    ok_eq_long(State->CompletedOperations, Operations);
    if (CheckWaitChain)
    {
        ok_eq_ulongptr(SrwLockReadValue(State), 0);
    }
}

/*
 * Wait blocks are inserted in the newest-first manner. Once list optimization completes,
 * Head->Last points to the oldest waiter and Previous links point toward newer
 * waiters. The oldest block's Next field isn't a list terminator and isn't
 * inspected.
 *
 * ExpectedNewestFirst describes the expected waiter modes starting at the
 * wait block stored in the SRW lock and ending with the oldest waiter.
 *
 * The lock must remain owned while the chain is examined. InProgress is
 * returned while an expected waiter hasn't yet been inserted or while list
 * optimization is still in progress.
 */
static SRW_LOCK_WAIT_CHAIN_STATE
SrwLockValidateWaitChain(
    _In_ PSRW_LOCK_TEST_STATE State,
    _In_reads_(ExpectedCount) const SRW_LOCK_MODE *ExpectedNewestFirst,
    _In_ ULONG ExpectedCount,
    _Out_ PRTL_SRWLOCK_WAIT_BLOCK *OldestWaitBlock)
{
    ULONG_PTR Value;
    PVOID Seen[SRW_LOCK_MAX_WAITERS];
    SRW_LOCK_MODE ActualNewestFirst[SRW_LOCK_MAX_WAITERS];
    PRTL_SRWLOCK_WAIT_BLOCK Head;
    PRTL_SRWLOCK_WAIT_BLOCK Current;
    PRTL_SRWLOCK_WAIT_BLOCK Previous;
    PRTL_SRWLOCK_WAIT_BLOCK Last;
    ULONG ActualCount;
    ULONG Index;
    ULONG SeenIndex;
    LONG Flags;

    if (ExpectedCount == 0 || ExpectedCount > SRW_LOCK_MAX_WAITERS)
    {
        return SrwLockWaitChainInvalid;
    }

    Value = SrwLockReadValue(State);
    if (!SrwLockValueIsPlausible(Value))
    {
        return SrwLockWaitChainInvalid;
    }

    /* The tests keep an owner in place while constructing the queue.
       Waiting may still be clear until the expected waiter is inserted,
       and Waking remains set while the list links are being optimized. */
    if (!(Value & RTL_SRWLOCK_LOCKED))
    {
        return SrwLockWaitChainInvalid;
    }

    if (!(Value & RTL_SRWLOCK_WAITING) || (Value & RTL_SRWLOCK_WAKING))
    {
        return SrwLockWaitChainInProgress;
    }

    Head = (PRTL_SRWLOCK_WAIT_BLOCK)(Value & ~RTL_SRWLOCK_MASK);
    Last = ReadPointerAcquire((PVOID volatile *)&Head->Last);
    if (!Last)
    {
        goto CheckForConcurrentChange;
    }

    if ((ULONG_PTR)Last & RTL_SRWLOCK_MASK)
    {
        return SrwLockWaitChainInvalid;
    }

    Current = Head;
    Previous = NULL;
    ActualCount = 0;
    for (Index = 0; Index < SRW_LOCK_MAX_WAITERS; Index += 1)
    {
        if (!Current || ((ULONG_PTR)Current & RTL_SRWLOCK_MASK))
        {
            return SrwLockWaitChainInvalid;
        }

        for (SeenIndex = 0; SeenIndex < ActualCount; SeenIndex += 1)
        {
            if (Seen[SeenIndex] == Current)
            {
                return SrwLockWaitChainInvalid;
            }
        }
        Seen[ActualCount] = Current;

        /* Previous links are built by RtlpOptimizeSRWLockList. If the
           SRW lock value changed while examining them, retry after the
           concurrent insertion/optimization completes. */
        if (Current->Previous != Previous)
        {
            goto CheckForConcurrentChange;
        }

        Flags = ReadAcquire(&Current->Flags);

        /* WAIT is the wake/sleep handshake bit and may already be clear.
           EXCLUSIVE records the acquisition mode. No other flag bits are
           valid for these wait blocks. */
        if (Flags & ~(RTL_SRWLOCK_FLAGS_EXCLUSIVE | RTL_SRWLOCK_FLAGS_WAIT))
        {
            return SrwLockWaitChainInvalid;
        }

        ActualNewestFirst[ActualCount] = (Flags & RTL_SRWLOCK_FLAGS_EXCLUSIVE) ?
                                         SrwLockModeExclusive : SrwLockModeShared;
        ActualCount += 1;
        if (Current == Last)
        {
            break;
        }

        Previous = Current;
        Current = Current->Next;
    }

    if (Seen[ActualCount - 1] != Last)
    {
        return SrwLockWaitChainInvalid;
    }

    /* Make sure the lock word didn't change while the non-atomic wait block
       links were being examined */
    if (SrwLockReadValue(State) != Value)
    {
        return SrwLockWaitChainInProgress;
    }

    /* A shorter chain means that not all expected waiters have been queued yet.
       Additional waiters are invalid because the tests construct the queue in
       controlled steps. */
    if (ActualCount < ExpectedCount)
    {
        return SrwLockWaitChainInProgress;
    }

    if (ActualCount > ExpectedCount)
    {
        return SrwLockWaitChainInvalid;
    }

    for (Index = 0; Index < ExpectedCount; Index += 1)
    {
        /* EXCLUSIVE is the persistent mode bit, so the stable chain must
           match the acquisition modes requested by the test */
        if (ActualNewestFirst[Index] != ExpectedNewestFirst[Index])
        {
            return SrwLockWaitChainInvalid;
        }
    }

    *OldestWaitBlock = Last;
    return SrwLockWaitChainStable;

CheckForConcurrentChange:
    if (SrwLockReadValue(State) != Value)
    {
        return SrwLockWaitChainInProgress;
    }

    return SrwLockWaitChainInvalid;
}

/*
 * ExpectedNewestFirst describes the expected mode of each waiter,
 * starting with the wait block encoded in the SRW lock and ending
 * with the oldest wait block.
 */
static VOID
SrwLockWaitForStableWaitChain(
    _In_ PSRW_LOCK_TEST_STATE State,
    _In_reads_(ExpectedCount) const SRW_LOCK_MODE *ExpectedNewestFirst,
    _In_ ULONG ExpectedCount,
    _In_ LONG Shares)
{
    SRW_LOCK_WAIT_CHAIN_STATE ChainState;
    PRTL_SRWLOCK_WAIT_BLOCK OldestWaitBlock = NULL;
    DWORD Start;

    if (!CheckWaitChain)
    {
        return;
    }

    /* Queue insertion and list optimization are separate operations. Poll until
       the waiter chain reaches the backward linked form required by the
       structural checks below. */
    Start = GetTickCount();
    do
    {
        _SEH2_TRY
        {
            ChainState = SrwLockValidateWaitChain(State,
                                                   ExpectedNewestFirst,
                                                   ExpectedCount,
                                                   &OldestWaitBlock);
        }
        _SEH2_EXCEPT(_SEH2_GetExceptionCode() == STATUS_ACCESS_VIOLATION ?
                     EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
        {
            ChainState = SrwLockWaitChainInvalid;
        }
        _SEH2_END;

        if (ChainState == SrwLockWaitChainStable)
        {
            ok_eq_long(!!(SrwLockReadValue(State) & RTL_SRWLOCK_MULTIPLE_SHARED), Shares != 0);
            ok_eq_ulongptr((ULONG_PTR)OldestWaitBlock->ShareCount, (ULONG_PTR)Shares);
            return;
        }

        if (ChainState == SrwLockWaitChainInvalid)
        {
            ok(FALSE, "Invalid wait chain for %lu waiters\n", ExpectedCount);
            return;
        }

        Sleep(SRW_LOCK_POLL_INTERVAL_MS);
    } while (GetTickCount() - Start < SRW_LOCK_TIMEOUT_MS);

    ok(FALSE, "No stable queue of %lu waiters\n", ExpectedCount);
}

/* Verify the exact lock word encodings used by uncontended operations. */
static VOID
TestSrwLockUncontended(VOID)
{
    SRW_LOCK_TEST_STATE State;
    SRW_LOCK_THREAD_CONTEXT Readers[4];
    SRW_LOCK_THREAD_CONTEXT Writer;
    BOOLEAN Acquired;
    ULONG Index;

    SrwLockInitializeState(&State);
    if (CheckWaitChain)
    {
        ok_eq_ulongptr(SrwLockReadValue(&State), 0);
    }

    if (TryAcquireLock[SrwLockModeShared])
    {
        Acquired = TryAcquireLock[SrwLockModeShared](&State.Lock);
        ok(Acquired, "Try-shared failed on an empty lock\n");
        if (Acquired)
        {
            ReleaseLock[SrwLockModeShared](&State.Lock);
        }
    }

    SrwLockStartThread(&Writer, &State, SrwLockModeExclusive, NULL, 1);
    SrwLockWaitForAcquisition(&Writer);
    if (TryAcquireLock[SrwLockModeShared])
    {
        ok(!TryAcquireLock[SrwLockModeShared](&State.Lock), "Try-shared passed a writer\n");
    }
    if (TryAcquireLock[SrwLockModeExclusive])
    {
        ok(!TryAcquireLock[SrwLockModeExclusive](&State.Lock), "Try-exclusive passed a writer\n");
    }
    if (CheckWaitChain)
    {
        /* An uncontended exclusive acquisition is represented by the Locked bit alone */
        ok_eq_ulongptr(SrwLockReadValue(&State), RTL_SRWLOCK_LOCKED);
    }
    SrwLockReleaseAndFinishThread(&Writer);
    if (CheckWaitChain)
    {
        ok_eq_ulongptr(SrwLockReadValue(&State), 0);
    }

    /* In the uncontended shared form, the lock word contains Locked plus one
       RTL_SRWLOCK_SHARE_INC for each shared acquisition */
    for (Index = 0; Index < ARRAYSIZE(Readers); Index += 1)
    {
        SrwLockStartThread(&Readers[Index], &State, SrwLockModeShared, NULL, 1);
        SrwLockWaitForAcquisition(&Readers[Index]);
        if (CheckWaitChain)
        {
            ok_eq_ulongptr(SrwLockReadValue(&State),
                           RTL_SRWLOCK_LOCKED + (Index + 1) * RTL_SRWLOCK_SHARE_INC);
        }
    }
    if (TryAcquireLock[SrwLockModeShared])
    {
        Acquired = TryAcquireLock[SrwLockModeShared](&State.Lock);
        ok(Acquired, "Try-shared failed with uncontended readers\n");
        if (Acquired)
        {
            ReleaseLock[SrwLockModeShared](&State.Lock);
        }
    }
    if (TryAcquireLock[SrwLockModeExclusive])
    {
        ok(!TryAcquireLock[SrwLockModeExclusive](&State.Lock), "Try-exclusive passed readers\n");
    }
    /* Verify every intermediate shared count, including the transition from the
       final shared owner back to the zero lock word */
    for (Index = 0; Index < ARRAYSIZE(Readers); Index += 1)
    {
        SrwLockReleaseAndFinishThread(&Readers[Index]);
        if (CheckWaitChain)
        {
            ULONG Remaining = ARRAYSIZE(Readers) - Index - 1;
            ok_eq_ulongptr(SrwLockReadValue(&State),
                           Remaining ? RTL_SRWLOCK_LOCKED + Remaining * RTL_SRWLOCK_SHARE_INC : 0);
        }
    }
    SrwLockCheckFinished(&State, 1 + ARRAYSIZE(Readers));
}

/*
 * Queue one exclusive waiter followed by two shared waiters. The oldest
 * exclusive waiter must be selected alone. After it releases, the two readers
 * may acquire together. The shared-only case wakes ten readers together.
 */
static VOID
TestSrwLockWaiterSelection(BOOLEAN SharedOnly)
{
    static const SRW_LOCK_MODE ExpectedReaders[] = {SrwLockModeShared, SrwLockModeShared};
    SRW_LOCK_TEST_STATE State;
    SRW_LOCK_THREAD_CONTEXT Waiters[SRW_LOCK_MAX_WAITERS];
    SRW_LOCK_MODE ExpectedNewestFirst[ARRAYSIZE(Waiters)];
    ULONG Count = SharedOnly ? ARRAYSIZE(Waiters) : 3;
    ULONG First = 0;
    ULONG Index;

    SrwLockInitializeState(&State);

    /* Hold the lock while constructing the waiter chain. Starting each waiter
       separately makes the newest-to-oldest order deterministic. */
    AcquireLock[SrwLockModeExclusive](&State.Lock);
    for (Index = 0; Index < Count; Index += 1)
    {
        ULONG Newest = Count - Index - 1;
        ExpectedNewestFirst[Newest] = (Index == 0 && !SharedOnly) ?
                                      SrwLockModeExclusive : SrwLockModeShared;
        SrwLockStartThread(&Waiters[Index], &State, ExpectedNewestFirst[Newest], NULL, 1);
        SrwLockWaitForStableWaitChain(&State, &ExpectedNewestFirst[Newest], Index + 1, 0);
        ok_eq_ulong(WaitForSingleObject(Waiters[Index].AcquiredEvent, 0), WAIT_TIMEOUT);
    }
    if (!CheckWaitChain)
    {
        /* Windows may acquire in a different order */
        for (Index = 0; Index < Count; Index += 1)
        {
            SetEvent(Waiters[Index].ReleaseGate);
        }
    }
    ReleaseLock[SrwLockModeExclusive](&State.Lock);

    if (SharedOnly)
    {
        for (Index = 0; Index < Count; Index += 1)
        {
            SrwLockWaitForAcquisition(&Waiters[Index]);
        }
    }
    else if (CheckWaitChain)
    {
        SrwLockWaitForAcquisition(&Waiters[0]);
        for (Index = 1; Index < Count; Index += 1)
        {
            ok_eq_ulong(WaitForSingleObject(Waiters[Index].AcquiredEvent, 0), WAIT_TIMEOUT);
        }

        /* Once the x waiter owns the lock, the two newer s waiters must
           still form the complete remaining wait chain */
        SrwLockWaitForStableWaitChain(&State, ExpectedReaders, ARRAYSIZE(ExpectedReaders), 0);

        /* Releasing the oldest x waiter permits the remaining s batch to acquire together */
        SrwLockReleaseAndFinishThread(&Waiters[0]);
        First = 1;
        for (Index = First; Index < Count; Index += 1)
        {
            SrwLockWaitForAcquisition(&Waiters[Index]);
        }
        ok_eq_long(State.ActiveReaders, ARRAYSIZE(ExpectedReaders));
        ok_eq_long(State.ActiveWriters, 0);
        ok_eq_ulongptr(SrwLockReadValue(&State),
                       RTL_SRWLOCK_LOCKED + ARRAYSIZE(ExpectedReaders) * RTL_SRWLOCK_SHARE_INC);
    }
    for (Index = First; Index < Count; Index += 1)
    {
        SrwLockReleaseAndFinishThread(&Waiters[Index]);
    }
    SrwLockCheckFinished(&State, Count);
}

/*
 * When an x waiter is queued behind several s acquisitions, the
 * oldest wait block stores the number of outstanding shares.
 * A newer s waiter must remain queued until the x waiter has acquired and
 * released the lock.
 */
static VOID
TestSrwLockSharedOwnerDrain(VOID)
{
    static const SRW_LOCK_MODE ExpectedExclusive[] = {SrwLockModeExclusive};
    static const SRW_LOCK_MODE ExpectedBoth[] = {SrwLockModeShared, SrwLockModeExclusive};
    static const SRW_LOCK_MODE ExpectedShared[] = {SrwLockModeShared};
    static const SRW_LOCK_MODE Modes[] = {SrwLockModeExclusive, SrwLockModeShared};
    const SRW_LOCK_MODE *Expected[] = {ExpectedExclusive, ExpectedBoth};
    SRW_LOCK_TEST_STATE State;
    SRW_LOCK_THREAD_CONTEXT Readers[2];
    SRW_LOCK_THREAD_CONTEXT Waiters[ARRAYSIZE(Modes)];
    ULONG Index;

    SrwLockInitializeState(&State);

    /* 3 shared acquisitions force the 1st x waiter to use
       MultipleShared and store the outstanding count in its wait block */
    AcquireLock[SrwLockModeShared](&State.Lock);
    for (Index = 0; Index < ARRAYSIZE(Readers); Index += 1)
    {
        SrwLockStartThread(&Readers[Index], &State, SrwLockModeShared, NULL, 1);
        SrwLockWaitForAcquisition(&Readers[Index]);
    }
    for (Index = 0; Index < ARRAYSIZE(Modes); Index += 1)
    {
        SrwLockStartThread(&Waiters[Index], &State, Modes[Index], NULL, 1);
        SrwLockWaitForStableWaitChain(&State, Expected[Index], Index + 1, 3);
    }
    /* The first 2 releases only decrement the saved shared count.
       Neither waiter may acquire while an existing s owner remains. */
    for (Index = 0; Index < ARRAYSIZE(Readers); Index += 1)
    {
        SrwLockReleaseAndFinishThread(&Readers[Index]);
        SrwLockWaitForStableWaitChain(&State, ExpectedBoth, ARRAYSIZE(ExpectedBoth), 2 - Index);
        ok_eq_ulong(WaitForSingleObject(Waiters[0].AcquiredEvent, 0), WAIT_TIMEOUT);
        if (CheckWaitChain)
        {
            ok_eq_ulong(WaitForSingleObject(Waiters[1].AcquiredEvent, 0), WAIT_TIMEOUT);
        }
    }
    if (!CheckWaitChain)
    {
        SetEvent(Waiters[1].ReleaseGate);
    }

    /* The final s release must select the oldest x waiter.
       The newer s waiter must remain queued behind it. */
    ReleaseLock[SrwLockModeShared](&State.Lock);
    if (CheckWaitChain)
    {
        SrwLockWaitForAcquisition(&Waiters[0]);
        ok_eq_ulong(WaitForSingleObject(Waiters[1].AcquiredEvent, 0), WAIT_TIMEOUT);
        ok_eq_long(State.ActiveWriters, 1);
        ok_eq_long(State.ActiveReaders, 0);

        /* While the x waiter owns the lock, the newer s waiter must still be
           the complete remaining wait chain */
        SrwLockWaitForStableWaitChain(&State, ExpectedShared, ARRAYSIZE(ExpectedShared), 0);
    }

    /* Releasing the x owner now permits the remaining s waiter to acquire */
    SrwLockReleaseAndFinishThread(&Waiters[0]);
    if (CheckWaitChain)
    {
        SrwLockWaitForAcquisition(&Waiters[1]);
        ok_eq_long(State.ActiveWriters, 0);
        ok_eq_long(State.ActiveReaders, 1);
    }
    SrwLockReleaseAndFinishThread(&Waiters[1]);
    SrwLockCheckFinished(&State, 4);
}

static VOID
TestSrwLockWaiterArrivalDuringRelease(VOID)
{
    static const SRW_LOCK_MODE Mode = SrwLockModeExclusive;
    SRW_LOCK_TEST_STATE State;
    SRW_LOCK_THREAD_CONTEXT Waiters[2];
    HANDLE StartGate = SrwLockCreateEvent();
    ULONG Iteration;

    for (Iteration = 0; Iteration < SRW_LOCK_RACE_ITERATIONS; Iteration += 1)
    {
        ResetEvent(StartGate);
        SrwLockInitializeState(&State);
        AcquireLock[SrwLockModeShared](&State.Lock);
        SrwLockStartThread(&Waiters[0], &State, Mode, NULL, 1);
        SrwLockWaitForStableWaitChain(&State, &Mode, 1, 0);
        SrwLockStartThread(&Waiters[1], &State, Mode, StartGate, 1);
        /* Don't hold either waiter after acquisition. The test is interested in
           completion of the entire queue, not in inspecting an intermediate owner... */
        SetEvent(Waiters[0].ReleaseGate);
        SetEvent(Waiters[1].ReleaseGate);

        /* Make the new waiter ready immediately before the final shared release.
           The scheduler may insert it before or during the release. This can't
           force the exact load/CAS interleaving, but repeatedly exposes the
           implementation to the execution found by the tla */
        SetEvent(StartGate);
        ReleaseLock[SrwLockModeShared](&State.Lock);
        SrwLockReleaseAndFinishThread(&Waiters[0]);
        SrwLockReleaseAndFinishThread(&Waiters[1]);
        SrwLockCheckFinished(&State, 2);
    }
    CloseHandle(StartGate);
}

static VOID
TestSrwLockContention(ULONG Writers, ULONG Readers)
{
    SRW_LOCK_TEST_STATE State;
    SRW_LOCK_THREAD_CONTEXT Workers[SRW_LOCK_CONTENTION_THREADS];
    HANDLE StartGate = SrwLockCreateEvent();
    ULONG Index;

    SrwLockInitializeState(&State);
    for (Index = 0; Index < Writers + Readers; Index += 1)
    {
        SrwLockStartThread(&Workers[Index],
                           &State,
                           Index < Writers ? SrwLockModeExclusive : SrwLockModeShared,
                           StartGate,
                           SRW_LOCK_CONTENTION_ITERATIONS);
    }

    /* Release all successfully created workers together so their first
       acquisitions contend on the same initially unlocked SRW lock */
    SetEvent(StartGate);
    for (Index = 0; Index < Writers + Readers; Index += 1)
    {
        SrwLockReleaseAndFinishThread(&Workers[Index]);
    }
    CloseHandle(StartGate);
    ok_eq_long(State.ExclusiveAcquisitions, Writers * SRW_LOCK_CONTENTION_ITERATIONS);
    ok_eq_long(State.SharedAcquisitions, Readers * SRW_LOCK_CONTENTION_ITERATIONS);
    SrwLockCheckFinished(&State, (Writers + Readers) * SRW_LOCK_CONTENTION_ITERATIONS);
}

static VOID
TestSrwLockParkedWaiter(VOID)
{
    static const SRW_LOCK_MODE Mode = SrwLockModeExclusive;
    SRW_LOCK_TEST_STATE State;
    SRW_LOCK_THREAD_CONTEXT Waiter;
    PRTL_SRWLOCK_WAIT_BLOCK Block;
    ULONG_PTR Value;
    DWORD Start;
    BOOLEAN Committed = FALSE;

    if (!CheckWaitChain)
    {
        return;
    }

    SrwLockInitializeState(&State);
    AcquireLock[Mode](&State.Lock);
    SrwLockStartThread(&Waiter, &State, Mode, NULL, 1);
    SrwLockWaitForStableWaitChain(&State, &Mode, 1, 0);

    Start = GetTickCount();
    do
    {
        Value = SrwLockReadValue(&State);
        if (Value & RTL_SRWLOCK_WAITING)
        {
            Block = (PRTL_SRWLOCK_WAIT_BLOCK)(Value & ~RTL_SRWLOCK_MASK);
            /* With the owner held, only the waiter can clear WAIT */
            if (!(ReadAcquire(&Block->Flags) & RTL_SRWLOCK_FLAGS_WAIT))
            {
                Committed = TRUE;
                break;
            }
        }
        Sleep(SRW_LOCK_POLL_INTERVAL_MS);
    } while (GetTickCount() - Start < SRW_LOCK_TIMEOUT_MS);
    ok(Committed, "Waiter did not commit to a keyed-event wait\n");

    ReleaseLock[Mode](&State.Lock);
    SrwLockWaitForAcquisition(&Waiter);
    SrwLockReleaseAndFinishThread(&Waiter);
    SrwLockCheckFinished(&State, 1);
}

static VOID
TestSrwLockSharedAcquireWithWaiters(VOID)
{
    SRW_LOCK_TEST_STATE State;
    SRW_LOCK_THREAD_CONTEXT Reader;
    RTL_SRWLOCK_WAIT_BLOCK Oldest;

    if (!CheckWaitChain)
    {
        return;
    }

    SrwLockInitializeState(&State);
    ZeroMemory(&Oldest, sizeof(Oldest));
    Oldest.Last = &Oldest;
    Oldest.Flags = RTL_SRWLOCK_FLAGS_WAIT;

    /*
     * Set up the state left after removing an exclusive waiter for wakeup.
     * The lock is free and the remaining wait list starts with a reader.
     */
    State.Lock.Ptr = (PVOID)((ULONG_PTR)&Oldest | RTL_SRWLOCK_WAITING);
    SrwLockStartThread(&Reader, &State, SrwLockModeShared, NULL, 1);
    SrwLockWaitForAcquisition(&Reader);

    ok_eq_long(ReadAcquire(&Oldest.Flags) & RTL_SRWLOCK_FLAGS_WAIT, 0);
    ok_eq_ulongptr(SrwLockReadValue(&State), RTL_SRWLOCK_LOCKED + RTL_SRWLOCK_SHARE_INC);

    SrwLockReleaseAndFinishThread(&Reader);
    SrwLockCheckFinished(&State, 1);
}

START_TEST(RtlSrwLock)
{
    HMODULE Ntdll = GetModuleHandleW(L"ntdll.dll");
    HANDLE DoneEvent;
    HANDLE Watchdog;

    InitializeLock = (SRW_ROUTINE)GetProcAddress(Ntdll, "RtlInitializeSRWLock");
    AcquireLock[SrwLockModeShared] = (SRW_ROUTINE)GetProcAddress(Ntdll, "RtlAcquireSRWLockShared");
    AcquireLock[SrwLockModeExclusive] = (SRW_ROUTINE)GetProcAddress(Ntdll, "RtlAcquireSRWLockExclusive");
    ReleaseLock[SrwLockModeShared] = (SRW_ROUTINE)GetProcAddress(Ntdll, "RtlReleaseSRWLockShared");
    ReleaseLock[SrwLockModeExclusive] = (SRW_ROUTINE)GetProcAddress(Ntdll, "RtlReleaseSRWLockExclusive");
    TryAcquireLock[SrwLockModeShared] = (SRW_TRY_ROUTINE)GetProcAddress(Ntdll, "RtlTryAcquireSRWLockShared");
    TryAcquireLock[SrwLockModeExclusive] = (SRW_TRY_ROUTINE)GetProcAddress(Ntdll, "RtlTryAcquireSRWLockExclusive");
    if (!InitializeLock ||
        !AcquireLock[SrwLockModeShared] || !AcquireLock[SrwLockModeExclusive] ||
        !ReleaseLock[SrwLockModeShared] || !ReleaseLock[SrwLockModeExclusive])
    {
        skip("SRW lock exports unavailable\n");
        return;
    }

    CheckWaitChain = IsReactOS();
    DoneEvent = SrwLockCreateEvent();
    Watchdog = CreateThread(NULL, 0, SrwLockWatchdog, DoneEvent, 0, NULL);
    if (!Watchdog)
    {
        skip("Could not start SRW watchdog\n");
        CloseHandle(DoneEvent);
        return;
    }

    TestSrwLockUncontended();
    TestSrwLockWaiterSelection(FALSE);
    TestSrwLockWaiterSelection(TRUE);
    TestSrwLockSharedOwnerDrain();
    TestSrwLockWaiterArrivalDuringRelease();
    TestSrwLockParkedWaiter();
    TestSrwLockSharedAcquireWithWaiters();
    TestSrwLockContention(2, 4);
    TestSrwLockContention(5, 10);

    SetEvent(DoneEvent);
    SrwLockWaitForEvent(Watchdog, SRW_LOCK_TIMEOUT_MS, "watchdog exit");
    CloseHandle(Watchdog);
    CloseHandle(DoneEvent);
}
