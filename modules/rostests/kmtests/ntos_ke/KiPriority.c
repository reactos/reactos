/*
 * PROJECT:     ReactOS kernel tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Priority policy tests
 * COPYRIGHT:   Copyright 2026 Gleb Surikov <glebs.surikovs@gmail.com>
 */

#include <kmt_test.h>

typedef struct KPRIORITY_TUPLE
{
    KPRIORITY Base;
    KPRIORITY Foreground;
    KPRIORITY Unusual;
    KPRIORITY Priority;
} KPRIORITY_TUPLE;

static const struct
{
    PCSTR Name;
    BOOLEAN Foreground;
    KPRIORITY_TUPLE Before;
    KPRIORITY Increment;
    KPRIORITY_TUPLE After;
} UnwaitTests[] =
{
    /*
     * B = BasePriority     F = ForegroundBoost   U = UnusualBoost
     * P = Priority         I = Increment         FG = Foreground process
     *
     * I is relative to B. F is the amount already included in P.
     *
     * FG cases use a priority separation of 2.
     *
     *                                             Before             Expected
     * Case                               FG       B  F  U   P    I    B  F  U   P  */
    { "Background wake",                  FALSE,  {8, 0, 0,  8},  4,  {8, 0, 0, 12} },
    { "Requested priority 15 at 15",      FALSE,  {8, 0, 0, 15},  7,  {8, 0, 0, 15} },
    { "Requested priority 16 at 15",      FALSE,  {8, 0, 0, 15},  8,  {8, 0, 0, 15} },
    { "Below base on entry",              FALSE,  {8, 0, 0,  6},  0,  {8, 0, 0,  8} },
    { "Foreground wake",                  TRUE,   {8, 0, 0,  8},  0,  {8, 2, 0, 10} },
    { "Wake with foreground boost",       TRUE,   {8, 2, 0, 10},  4,  {8, 2, 0, 14} },
    { "Second foreground wake",           TRUE,   {8, 2, 0, 10},  0,  {8, 2, 0, 10} },
    { "Existing boost at priority 15",    TRUE,   {8, 2, 0, 14},  6,  {8, 1, 0, 15} },
    { "Unwait priority reaches 15",       TRUE,   {8, 2, 0, 14},  7,  {8, 0, 0, 15} },
    { "Unwait priority exceeds 15",       TRUE,   {8, 1, 0, 15},  8,  {8, 0, 0, 15} },
    { "Partial foreground boost",         TRUE,   {8, 0, 0,  8},  6,  {8, 1, 0, 15} },
    { "Second wake after partial boost",  TRUE,   {8, 1, 0, 15},  2,  {8, 1, 0, 15} },
    { "Foreground wake at 15",            TRUE,   {8, 0, 0, 15},  6,  {8, 1, 0, 15} },
    { "Base plus increment reaches 15",   TRUE,   {8, 0, 0, 14},  7,  {8, 0, 0, 15} },
    { "Request below current priority",   TRUE,   {8, 0, 0, 13},  2,  {8, 0, 0, 13} },
};

typedef struct PRIORITY_WORKER
{
    KEVENT Armed;
    KEVENT Wake;
    KAFFINITY Affinity;
    BOOLEAN Attach;
    BOOLEAN Stop;
} PRIORITY_WORKER;

static VOID NTAPI
PriorityWorker(_In_ PVOID Parameter)
{
    PRIORITY_WORKER *Worker = Parameter;
    KAPC_STATE ApcState;
    BOOLEAN Attached;

    KeSetSystemAffinityThread(Worker->Affinity);

    do
    {
        Attached = Worker->Attach;
        if (Attached)
        {
            KeStackAttachProcess((PKPROCESS)PsInitialSystemProcess, &ApcState);
        }

        /* Queue the wait on Wake before the test thread resumes */
        KeSetEvent(&Worker->Armed, IO_NO_INCREMENT, TRUE);
        KeWaitForSingleObject(&Worker->Wake, Executive, KernelMode, FALSE, NULL);

        if (Attached)
        {
            KeUnstackDetachProcess(&ApcState);
        }
    } while (!Worker->Stop);

    KeRevertToUserAffinityThread();

    PsTerminateSystemThread(STATUS_SUCCESS);
}

static NTSTATUS
SetForeground(_In_ BOOLEAN Foreground)
{
    PROCESS_FOREGROUND_BACKGROUND Policy;

    Policy.Foreground = Foreground;
    return ZwSetInformationProcess(NtCurrentProcess(),
                                   ProcessForegroundInformation,
                                   &Policy,
                                   sizeof(Policy));
}

static VOID
CheckPriority(
    _In_ PCSTR Name,
    _In_ PKTHREAD Thread,
    _In_ const KPRIORITY_TUPLE *Expected)
{
    ok(Thread->BasePriority == Expected->Base &&
       Thread->ForegroundBoost == Expected->Foreground &&
       Thread->UnusualBoost == Expected->Unusual &&
       Thread->Priority == Expected->Priority,
       "%s: (B, F, U, P) = (%d, %u, %u, %d), expected (%ld, %ld, %ld, %ld)\n",
       Name,
       Thread->BasePriority,
       Thread->ForegroundBoost,
       Thread->UnusualBoost,
       Thread->Priority,
       Expected->Base,
       Expected->Foreground,
       Expected->Unusual,
       Expected->Priority);
}

static VOID
TestUnwaitPriority(
    _Inout_ PRIORITY_WORKER *Worker,
    _In_ PKTHREAD Thread,
    _In_ BOOLEAN TestForeground)
{
    ULONG Index;
    NTSTATUS Status;
    const KPRIORITY_TUPLE *Before;

    for (Index = 0; Index < RTL_NUMBER_OF(UnwaitTests); Index += 1)
    {
        if (UnwaitTests[Index].Foreground && !TestForeground)
        {
            continue;
        }

        Status = SetForeground(UnwaitTests[Index].Foreground);
        ok_eq_hex(Status, STATUS_SUCCESS);
        if (!NT_SUCCESS(Status))
        {
            return;
        }

        Before = &UnwaitTests[Index].Before;
        if (Before->Foreground)
        {
            /* Establish the initial boost with a wake at base priority */
            KeSetPriorityThread(Thread, Before->Base);
            KeSetEvent(&Worker->Wake, Before->Priority - Before->Base - Before->Foreground, FALSE);
            KeWaitForSingleObject(&Worker->Armed, Executive, KernelMode, FALSE, NULL);
        }
        else
        {
            KeSetPriorityThread(Thread, Before->Priority);
        }

        CheckPriority(UnwaitTests[Index].Name, Thread, Before);
        KeSetEvent(&Worker->Wake, UnwaitTests[Index].Increment, FALSE);
        ok_eq_uint(Thread->State, Ready);

        CheckPriority(UnwaitTests[Index].Name, Thread, &UnwaitTests[Index].After);
        KeWaitForSingleObject(&Worker->Armed, Executive, KernelMode, FALSE, NULL);
    }
}

static VOID
TestExplicitBoost(
    _In_ PKTHREAD Thread,
    _In_ ULONG Increment,
    _In_ KPRIORITY ExpectedPriority,
    _In_ SCHAR ExpectedQuantum)
{
    NTSTATUS Status;

    /* ProcessRaisePriority calls KeBoostPriorityThread for each thread */
    Status = ZwSetInformationProcess(NtCurrentProcess(),
                                     ProcessRaisePriority,
                                     &Increment,
                                     sizeof(Increment));
    ok_eq_hex(Status, STATUS_SUCCESS);
    ok_eq_long(Thread->Priority, ExpectedPriority);

    /* A clock int can charge the running thread during the system service */
    if (Thread != KeGetCurrentThread())
    {
        ok_eq_long(Thread->Quantum, ExpectedQuantum);
    }
}

static VOID
TestForegroundRemoval(
    _Inout_ PRIORITY_WORKER *Worker,
    _In_ HANDLE Handle,
    _In_ PKTHREAD Tcb,
    _In_ BOOLEAN DisableBoost)
{
    NTSTATUS Status;
    ULONG_PTR Disable = TRUE;
    SCHAR Quantum;
    ULONG Index;

    Status = SetForeground(TRUE);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
    {
        return;
    }

    KeSetPriorityThread(Tcb, Tcb->BasePriority);
    KeSetEvent(&Worker->Wake, 2, FALSE);
    ok_eq_uint(Tcb->State, Ready);
    ok(Tcb->Quantum < Tcb->QuantumReset, "Expected a partial quantum\n");

    ok_eq_long(Tcb->Priority, 12);
    ok_eq_long(Tcb->ForegroundBoost, 2);
    ok_eq_long(Tcb->UnusualBoost, 0);

    TestExplicitBoost(Tcb, 4, 14, Tcb->QuantumReset);
    ok_eq_long(Tcb->ForegroundBoost, 2);
    ok_eq_long(Tcb->UnusualBoost, 0);

    /* 1st request should lower the priority */
    Quantum = Tcb->Quantum;
    for (Index = 0; Index < 2; Index += 1)
    {
        if (DisableBoost)
        {
            Status = ZwSetInformationThread(Handle,
                                            ThreadPriorityBoost,
                                            &Disable,
                                            sizeof(Disable));
        }
        else
        {
            Status = SetForeground(FALSE);
        }
        ok_eq_hex(Status, STATUS_SUCCESS);
        ok_eq_uint(Tcb->State, Ready);
        ok_eq_long(Tcb->Priority, 12);
        ok_eq_long(Tcb->PriorityDecrement, 0);
        ok_eq_long(Tcb->Quantum, Quantum);
    }

    KeWaitForSingleObject(&Worker->Armed, Executive, KernelMode, FALSE, NULL);
}

static VOID
TestPartialForegroundRemoval(
    _Inout_ PRIORITY_WORKER *Worker,
    _In_ PKTHREAD Thread,
    _In_ BOOLEAN ExplicitBoost)
{
    NTSTATUS Status;
    SCHAR Quantum;

    Status = SetForeground(TRUE);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
    {
        return;
    }

    /* At priority 14, the scheduler limits the foreground increment to 1 */
    KeSetPriorityThread(Thread, 8);
    if (ExplicitBoost)
    {
        KeSetEvent(&Worker->Wake, 4, FALSE);
        ok_eq_long(Thread->ForegroundBoost, 2);
        TestExplicitBoost(Thread, 6, 15, Thread->QuantumReset);
    }
    else
    {
        KeSetEvent(&Worker->Wake, 6, FALSE);
    }
    ok_eq_long(Thread->Priority, 15);
    ok_eq_long(Thread->ForegroundBoost, 1);
    Quantum = Thread->Quantum;

    Status = SetForeground(FALSE);
    ok_eq_hex(Status, STATUS_SUCCESS);
    ok_eq_long(Thread->Priority, 14);
    ok_eq_long(Thread->PriorityDecrement, 0);
    ok_eq_long(Thread->Quantum, Quantum);
    KeWaitForSingleObject(&Worker->Armed, Executive, KernelMode, FALSE, NULL);
}

static VOID
TestAttachedThread(
    _Inout_ PRIORITY_WORKER *Worker,
    _In_ PKTHREAD Thread)
{
    NTSTATUS Status;

    Status = SetForeground(TRUE);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
    {
        return;
    }

    /* Wait in the System process on the next iteration */
    Worker->Attach = TRUE;
    KeSetEvent(&Worker->Wake, IO_NO_INCREMENT, FALSE);
    KeWaitForSingleObject(&Worker->Armed, Executive, KernelMode, FALSE, NULL);
    ok_eq_pointer(Thread->ApcState.Process, (PKPROCESS)PsInitialSystemProcess);
    Worker->Attach = FALSE;

    KeSetPriorityThread(Thread, 8);
    KeSetEvent(&Worker->Wake, IO_NO_INCREMENT, FALSE);
    ok_eq_long(Thread->Priority, 10);
    ok_eq_long(Thread->ForegroundBoost, 2);

    /* An explicit priority change clears both increments */
    KeSetPriorityThread(Thread, LOW_REALTIME_PRIORITY);
    ok_eq_long(Thread->PriorityDecrement, 0);
    KeWaitForSingleObject(&Worker->Armed, Executive, KernelMode, FALSE, NULL);
    KeSetEvent(&Worker->Wake, 4, FALSE);
    ok_eq_long(Thread->Priority, LOW_REALTIME_PRIORITY);
    ok_eq_long(Thread->PriorityDecrement, 0);
    KeWaitForSingleObject(&Worker->Armed, Executive, KernelMode, FALSE, NULL);
    KeSetPriorityThread(Thread, 8);
}

static VOID NTAPI
BoostSignalingThread(_In_ PVOID Parameter)
{
    PRIORITY_WORKER *Worker = Parameter;

    KeSetSystemAffinityThread(Worker->Affinity);

    KeSetPriorityThread(KeGetCurrentThread(), 9);

    KeWaitForSingleObject(&Worker->Wake, Executive, KernelMode, FALSE, NULL);
    KeSetEventBoostPriority(&Worker->Armed, NULL);

    KeRevertToUserAffinityThread();

    PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID
TestEventHandoff(
    _Inout_ PRIORITY_WORKER *Worker,
    _In_ PKTHREAD Waiter,
    _In_ BOOLEAN Boost)
{
    PRIORITY_WORKER Donor;
    PKTHREAD Thread = KeGetCurrentThread();
    PKTHREAD DonorThread = NULL;
    KPRIORITY OldPriority;
    KPRIORITY Before;
    KPRIORITY After;
    KPRIORITY UnusualBoost;
    KPRIORITY WaiterPriority;
    KIRQL OldIrql;

    if (Boost)
    {
        Donor.Affinity = Worker->Affinity;
        KeInitializeEvent(&Donor.Wake, SynchronizationEvent, FALSE);
        KeInitializeEvent(&Donor.Armed, SynchronizationEvent, FALSE);
        DonorThread = KmtStartThread(BoostSignalingThread, &Donor);
        if (!DonorThread)
        {
            return;
        }
    }

    /* Lower the signaling thread below its base priority of 8 */
    KeSetPriorityThread(Waiter, 5);
    OldPriority = KeSetPriorityThread(Thread, 6);
    if (Boost)
    {
        /* A handoff from priority 9 boosts us from 6 to 10 */
        KeSetEvent(&Donor.Wake, IO_NO_INCREMENT, TRUE);
        KeWaitForSingleObject(&Donor.Armed, Executive, KernelMode, FALSE, NULL);
    }

    /* At priority 7 the waiter would preempt the signaling thread at 6 */
    OldIrql = KeRaiseIrqlToDpcLevel();
    Before = Thread->Priority;
    UnusualBoost = Thread->UnusualBoost;
    KeSetEventBoostPriority(&Worker->Wake, NULL);
    After = Thread->Priority;
    WaiterPriority = Waiter->Priority;
    KeLowerIrql(OldIrql);

    KeSetPriorityThread(Thread, OldPriority);
    ok_eq_long(Before, (Boost ? 10 : 6));
    ok_eq_long(UnusualBoost, (Boost ? 4 : 0));
    ok_eq_long(After, 6);
    ok_eq_long(WaiterPriority, 7);
    KeWaitForSingleObject(&Worker->Armed, Executive, KernelMode, FALSE, NULL);
    if (DonorThread)
    {
        KmtFinishThread(DonorThread, NULL);
    }
}

static VOID
TestWorkerPriority(
    _In_ KAFFINITY Affinity,
    _In_ BOOLEAN TestForeground)
{
    OBJECT_ATTRIBUTES Attributes;
    PRIORITY_WORKER Worker;
    HANDLE Handle;
    PETHREAD Thread;
    PKTHREAD Tcb;
    NTSTATUS Status;

    Status = SetForeground(FALSE);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
    {
        return;
    }

    Worker.Affinity = Affinity;
    Worker.Attach = FALSE;
    Worker.Stop = FALSE;
    KeInitializeEvent(&Worker.Armed, SynchronizationEvent, FALSE);
    KeInitializeEvent(&Worker.Wake, SynchronizationEvent, FALSE);
    InitializeObjectAttributes(&Attributes,
                               NULL,
                               OBJ_KERNEL_HANDLE,
                               NULL,
                               NULL);
    Status = PsCreateSystemThread(&Handle,
                                  THREAD_ALL_ACCESS,
                                  &Attributes,
                                  NtCurrentProcess(),
                                  NULL,
                                  PriorityWorker,
                                  &Worker);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
    {
        return;
    }

    Status = ObReferenceObjectByHandle(Handle,
                                       0,
                                       *PsThreadType,
                                       KernelMode,
                                       (PVOID *)&Thread,
                                       NULL);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
    {
        goto Cleanup;
    }

    Tcb = &Thread->Tcb;
    KeWaitForSingleObject(&Worker.Armed, Executive, KernelMode, FALSE, NULL);
    ok_eq_long(Tcb->BasePriority, 8);

    KeSetEvent(&Worker.Wake, IO_NO_INCREMENT, FALSE);
    ok_eq_long(Tcb->Priority, 8);
    ok(Tcb->Quantum < Tcb->QuantumReset, "Expected a partial quantum\n");
    TestExplicitBoost(Tcb, 4, 12, Tcb->QuantumReset);
    KeWaitForSingleObject(&Worker.Armed, Executive, KernelMode, FALSE, NULL);

    /* A request for priority 16 resets the quantum at priority 15 */
    KeSetEvent(&Worker.Wake, 7, FALSE);
    ok_eq_long(Tcb->Priority, 15);
    ok(Tcb->Quantum < Tcb->QuantumReset, "Expected a partial quantum\n");
    TestExplicitBoost(Tcb, 7, 15, Tcb->Quantum);
    TestExplicitBoost(Tcb, 8, 15, Tcb->QuantumReset);
    KeWaitForSingleObject(&Worker.Armed, Executive, KernelMode, FALSE, NULL);

    TestEventHandoff(&Worker, Tcb, FALSE);
    TestEventHandoff(&Worker, Tcb, TRUE);

    /* An explicit boost during a handoff boost must leave the quantum unchanged */
    KeSetPriorityThread(Tcb, Tcb->BasePriority);
    KeSetEventBoostPriority(&Worker.Wake, NULL);
    ok_eq_uint(Tcb->State, Ready);
    ok_eq_long(Tcb->Priority, 13);
    ok_eq_long(Tcb->UnusualBoost, 5);
    ok(Tcb->Quantum < Tcb->QuantumReset, "Expected a partial quantum\n");
    TestExplicitBoost(Tcb, 7, 13, Tcb->Quantum);
    ok_eq_long(Tcb->UnusualBoost, 5);
    KeWaitForSingleObject(&Worker.Armed, Executive, KernelMode, FALSE, NULL);

    TestUnwaitPriority(&Worker, Tcb, TestForeground);
    if (TestForeground)
    {
        TestPartialForegroundRemoval(&Worker, Tcb, FALSE);
        TestPartialForegroundRemoval(&Worker, Tcb, TRUE);
        TestAttachedThread(&Worker, Tcb);
        TestForegroundRemoval(&Worker, Handle, Tcb, FALSE);
        TestForegroundRemoval(&Worker, Handle, Tcb, TRUE);
    }

    ObDereferenceObject(Thread);

Cleanup:
    Worker.Stop = TRUE;
    KeSetEvent(&Worker.Wake, IO_NO_INCREMENT, FALSE);
    ZwWaitForSingleObject(Handle, FALSE, NULL);
    ZwClose(Handle);
}

static VOID NTAPI
ResourceWaiter(_In_ PVOID Parameter)
{
    PERESOURCE Resource = Parameter;

    KeSetPriorityThread(KeGetCurrentThread(), LOW_REALTIME_PRIORITY - 1);

    KeEnterCriticalRegion();
    ExAcquireResourceExclusiveLite(Resource, TRUE);
    ExReleaseResourceLite(Resource);
    KeLeaveCriticalRegion();

    PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID
TestResourceBoost(_In_ BOOLEAN LoseForegroundFirst)
{
    ERESOURCE Resource;
    PKTHREAD Owner = KeGetCurrentThread();
    PKTHREAD Waiter;
    LARGE_INTEGER Delay;
    ULONG Attempt;
    NTSTATUS Status;
    KPRIORITY OldPriority;

    Status = SetForeground(TRUE);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
    {
        return;
    }

    Status = ExInitializeResourceLite(&Resource);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
    {
        return;
    }

    OldPriority = KeSetPriorityThread(Owner, 8);

    KeEnterCriticalRegion();
    ExAcquireResourceExclusiveLite(&Resource, TRUE);

    Waiter = KmtStartThread(ResourceWaiter, &Resource);
    if (Waiter)
    {
        /* The first resource wait timeout triggers the owner boost */
        Delay.QuadPart = -20LL * 10000;
        for (Attempt = 0; Attempt < 250 && Owner->Priority < 14; Attempt += 1)
        {
            KeDelayExecutionThread(KernelMode, FALSE, &Delay);
        }

        ok_eq_long(Owner->Priority, 14);
        ok_eq_long(Owner->ForegroundBoost, 2);
        ok_eq_long(Owner->UnusualBoost, 4);
        ok_eq_uint((UCHAR)Owner->PriorityDecrement, 0x42);
        TestExplicitBoost(Owner, 7, 14, 0);

        if (LoseForegroundFirst)
        {
            /* The resource boost must now account for the full increase from 8 to 14 */
            Status = SetForeground(FALSE);
            ok_eq_hex(Status, STATUS_SUCCESS);
            ok_eq_long(Owner->Priority, 14);
            ok_eq_long(Owner->ForegroundBoost, 0);
            ok_eq_long(Owner->UnusualBoost, 6);
        }
    }

    ExReleaseResourceLite(&Resource);
    KeLeaveCriticalRegion();

    if (Waiter)
    {
        ok_eq_long(Owner->UnusualBoost, 0);
        if (!LoseForegroundFirst)
        {
            /* Releasing the resource leaves the foreground boost in effect */
            ok_eq_long(Owner->Priority, 10);
            ok_eq_long(Owner->ForegroundBoost, 2);
            Status = SetForeground(FALSE);
            ok_eq_hex(Status, STATUS_SUCCESS);
        }
        ok_eq_long(Owner->Priority, 8);
        ok_eq_long(Owner->PriorityDecrement, 0);
        KmtFinishThread(Waiter, NULL);
    }

    KeSetPriorityThread(Owner, OldPriority);

    ExDeleteResourceLite(&Resource);
}

START_TEST(KiPriority)
{
    PEPROCESS Process = PsGetCurrentProcess();
    BOOLEAN Foreground;
    BOOLEAN TestForeground;
    SCHAR BackgroundQuantum;
    KAFFINITY Affinity;
    KPRIORITY OldPriority;
    NTSTATUS Status;

    /*
     * Priority boost policy is internal to the scheduler. The expected
     * priorities and quantum values follow the ReactOS specific rules.
     * The checks also depend on how ReactOS internally records boosts.
     */
    if (skip(is_reactos(),
             "KiPriority test checks the ReactOS internal priority policy\n"))
    {
        return;
    }

    if (skip(Process->Pcb.BasePriority == 8 && !Process->Pcb.DisableBoost,
             "Expected a normal priority process with boosts enabled\n"))
    {
        return;
    }

    Foreground = Process->Vm.Flags.MemoryPriority == MEMORY_PRIORITY_FOREGROUND;
    Status = SetForeground(FALSE);
    ok_eq_hex(Status, STATUS_SUCCESS);
    BackgroundQuantum = Process->Pcb.QuantumReset;
    Status = SetForeground(TRUE);
    ok_eq_hex(Status, STATUS_SUCCESS);

    TestForeground = !skip(BackgroundQuantum > 0 &&
                           Process->Pcb.QuantumReset == 3 * BackgroundQuantum &&
                           Process->Vm.Flags.MemoryPriority == MEMORY_PRIORITY_FOREGROUND,
                           "Foreground checks require variable quantum and separation 2\n");

    /* Run both threads on the same processor at different priorities so
       the test thread can check the worker's priority and quantum before it runs */
    Affinity = KeQueryActiveProcessors();
    Affinity &= ~(Affinity - 1);
    KeSetSystemAffinityThread(Affinity);
    OldPriority = KeSetPriorityThread(KeGetCurrentThread(), LOW_REALTIME_PRIORITY);

    TestWorkerPriority(Affinity, TestForeground);
    if (TestForeground)
    {
        TestResourceBoost(FALSE);
        TestResourceBoost(TRUE);
    }
    Status = SetForeground(Foreground);
    ok_eq_hex(Status, STATUS_SUCCESS);

    KeSetPriorityThread(KeGetCurrentThread(), OldPriority);
    KeRevertToUserAffinityThread();
}
