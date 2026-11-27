/*
 * PROJECT:     ReactOS kernel tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Process foreground/background quantum tests
 * COPYRIGHT:   Copyright 2026 Gleb Surikov <glebs.surikovs@gmail.com>
 */

#include <kmt_test.h>

typedef struct KERNEL_LAYOUT
{
    ULONG BuildNumber;
    USHORT ServicePack;
    USHORT ProcessQuantumReset;
    USHORT ThreadQuantumReset;
    USHORT ThreadBasePriority;
    USHORT ThreadState;
    USHORT ProcessMemoryPriority;
} KERNEL_LAYOUT;

static const KERNEL_LAYOUT ReactOSLayout =
{
    0,
    0,
    FIELD_OFFSET(KPROCESS, QuantumReset),
    FIELD_OFFSET(KTHREAD, QuantumReset),
    FIELD_OFFSET(KTHREAD, BasePriority),
    FIELD_OFFSET(KTHREAD, State),
    0 /* MemoryPriority is accessed directly on ReactOS */
};

#if defined(_M_IX86) || defined(_M_AMD64)
static const KERNEL_LAYOUT WindowsLayouts[] =
{
    /* Build  SP  KPROCESS      KTHREAD                             EPROCESS
     *            QuantumReset  QuantumReset  BasePriority  State   MemoryPriority
     */
#if defined(_M_IX86)
    { 3790,   1,  0x065,        0x15F,        0x121,        0x04C,  0x1F9 }, /* Server 2003 SP1 */
    { 3790,   2,  0x065,        0x15F,        0x121,        0x04C,  0x1F9 }, /* Server 2003 SP2 */
    { 6000,   0,  0x065,        0x17B,        0x131,        0x05C,  0x1DE }, /* Vista RTM */
    { 6001,   1,  0x065,        0x17B,        0x131,        0x05C,  0x1DE }, /* Vista SP1 */
    { 6002,   2,  0x065,        0x17B,        0x131,        0x05C,  0x1DE }, /* Vista SP2 */
    { 6003,   2,  0x065,        0x17B,        0x131,        0x05C,  0x1DE }, /* Server 2008 SP2 */
    { 7600,   0,  0x061,        0x197,        0x135,        0x068,  0x25A }, /* Windows 7 RTM */
    { 7601,   1,  0x061,        0x197,        0x135,        0x068,  0x25A }, /* Windows 7 SP1 */
    { 9600,   0,  0x061,        0x193,        0x15B,        0x090,  0x25E }, /* Windows 8.1 */
    { 14393,  0,  0x069,        0x193,        0x15B,        0x090,  0x256 }, /* Windows 10 1607 */
#elif defined(_M_AMD64)
    { 3790,   1,  0x095,        0x263,        0x1F5,        0x154,  0x339 }, /* Server 2003 SP1 */
    { 3790,   2,  0x095,        0x24B,        0x1DD,        0x154,  0x339 }, /* Server 2003 SP2 */
    { 6000,   0,  0x095,        0x25B,        0x1E1,        0x154,  0x306 }, /* Vista RTM */
    { 6001,   1,  0x095,        0x25B,        0x1E1,        0x154,  0x306 }, /* Vista SP1 */
    { 6002,   2,  0x095,        0x25B,        0x1E1,        0x154,  0x306 }, /* Vista SP2 */
    { 6003,   2,  0x095,        0x25B,        0x1E1,        0x154,  0x306 }, /* Server 2008 SP2 */
    { 7600,   0,  0x0B5,        0x283,        0x1F1,        0x164,  0x41E }, /* Windows 7 RTM */
    { 7601,   1,  0x0B5,        0x283,        0x1F1,        0x164,  0x41E }, /* Windows 7 SP1 */
    { 9600,   0,  0x1B5,        0x28B,        0x233,        0x184,  0x5B2 }, /* Windows 8.1 */
    { 14393,  0,  0x1BD,        0x28B,        0x233,        0x184,  0x5BA }, /* Windows 10 1607 */
#endif
};
#endif

static const KERNEL_LAYOUT *
GetKernelLayout(VOID)
{
#if defined(_M_IX86) || defined(_M_AMD64)
    RTL_OSVERSIONINFOEXW Version;
    NTSTATUS Status;
    ULONG Index;
#endif

    if (*(PULONG)(KI_USER_SHARED_DATA + PAGE_SIZE - sizeof(ULONG)) == 0x8eac705)
        return &ReactOSLayout;

#if defined(_M_IX86) || defined(_M_AMD64)
    RtlZeroMemory(&Version, sizeof(Version));
    Version.dwOSVersionInfoSize = sizeof(Version);

    Status = RtlGetVersion((PRTL_OSVERSIONINFOW)&Version);
    if (!NT_SUCCESS(Status))
    {
        skip(0, "RtlGetVersion failed: 0x%08lx\n", Status);
        return NULL;
    }

    for (Index = 0; Index < RTL_NUMBER_OF(WindowsLayouts); Index += 1)
    {
        if (WindowsLayouts[Index].BuildNumber == Version.dwBuildNumber &&
            WindowsLayouts[Index].ServicePack == Version.wServicePackMajor)
        {
            return &WindowsLayouts[Index];
        }
    }

    skip(0, "Unsupported Windows version %lu.%lu.%lu SP%u\n",
         Version.dwMajorVersion, Version.dwMinorVersion,
         Version.dwBuildNumber, Version.wServicePackMajor);
#else
    skip(0, "Unsupported architecture\n");
#endif

    return NULL;
}

static const volatile UCHAR *
ByteField(
    const VOID *Object,
    USHORT Offset)
{
    return (const volatile UCHAR *)Object + Offset;
}

static VOID NTAPI
QuantumWorker(PVOID Parameter)
{
    KeWaitForSingleObject(Parameter, Executive, KernelMode, FALSE, NULL);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static NTSTATUS
SetProcessClass(
    HANDLE Process,
    UCHAR Class,
    BOOLEAN Foreground)
{
    PROCESS_PRIORITY_CLASS PriorityClass;
    PriorityClass.Foreground = Foreground;
    PriorityClass.PriorityClass = Class;
    return ZwSetInformationProcess(Process,
                                   ProcessPriorityClass,
                                   &PriorityClass,
                                   sizeof(PriorityClass));
}

static VOID
TestForegroundApi(VOID)
{
    PROCESS_FOREGROUND_BACKGROUND Foreground;
    PROCESS_BASIC_INFORMATION BeforeProcess, AfterProcess;
    THREAD_BASIC_INFORMATION BeforeThread, AfterThread;
    NTSTATUS Status;
    ULONG Index;

    Status = ZwQueryInformationProcess(NtCurrentProcess(),
                                       ProcessBasicInformation,
                                       &BeforeProcess,
                                       sizeof(BeforeProcess),
                                       NULL);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status)) return;

    Status = ZwQueryInformationThread(NtCurrentThread(),
                                      ThreadBasicInformation,
                                      &BeforeThread,
                                      sizeof(BeforeThread),
                                      NULL);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status)) return;

    for (Index = 0; Index < 2; Index += 1)
    {
        Foreground.Foreground = Index == 0;
        Status = ZwSetInformationProcess(NtCurrentProcess(),
                                         ProcessForegroundInformation,
                                         &Foreground,
                                         sizeof(Foreground));
        ok_eq_hex(Status, STATUS_SUCCESS);

        Status = ZwQueryInformationProcess(NtCurrentProcess(),
                                           ProcessBasicInformation,
                                           &AfterProcess,
                                           sizeof(AfterProcess),
                                           NULL);
        ok_eq_hex(Status, STATUS_SUCCESS);
        if (NT_SUCCESS(Status))
            ok_eq_long(AfterProcess.BasePriority, BeforeProcess.BasePriority);

        Status = ZwQueryInformationThread(NtCurrentThread(),
                                          ThreadBasicInformation,
                                          &AfterThread,
                                          sizeof(AfterThread),
                                          NULL);
        ok_eq_hex(Status, STATUS_SUCCESS);
        if (NT_SUCCESS(Status))
            ok_eq_long(AfterThread.BasePriority, BeforeThread.BasePriority);
    }
}

START_TEST(PsProcessQuantum)
{
    OBJECT_ATTRIBUTES Attributes;
    HANDLE ProcessHandle = NULL, ThreadHandle[2] = {NULL, NULL};
    PEPROCESS Process = PsGetCurrentProcess();
    PKTHREAD Thread[2] = {NULL, NULL};
    const KERNEL_LAYOUT *Layout;
    const volatile CHAR *ProcessQuantum;
    const volatile UCHAR *ThreadQuantum[2];
    const volatile CHAR *ThreadBasePriority;
    const volatile UCHAR *ThreadState;
    KEVENT Stop;
    NTSTATUS Status;
    PROCESS_FOREGROUND_BACKGROUND Foreground;
    PROCESS_PRIORITY_CLASS OriginalClass;
    PROCESS_BASIC_INFORMATION ProcessInfo;
    UCHAR ForegroundQuantum, BackgroundQuantum, SavedQuantum;
    UCHAR MemoryPriority;
    BOOLEAN OriginalForeground;
    KPRIORITY BasePriority, RaisedPriority;
    ULONG BasePriorityInfo;
    ULONG Index, Attempt;
    LARGE_INTEGER Delay;

    Layout = GetKernelLayout();
    if (!Layout)
        return;

    /* Check the normal console process that submitted this test */
    Status = ZwQueryInformationProcess(NtCurrentProcess(),
                                       ProcessPriorityClass,
                                       &OriginalClass,
                                       sizeof(OriginalClass),
                                       NULL);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        return;

    if (Layout == &ReactOSLayout)
        MemoryPriority = Process->Vm.Flags.MemoryPriority;
    else
        MemoryPriority = *ByteField(Process, Layout->ProcessMemoryPriority);

    if (skip(MemoryPriority <= MEMORY_PRIORITY_FOREGROUND,
             "Unexpected memory priority %u\n", MemoryPriority))
        return;

    OriginalForeground = MemoryPriority == MEMORY_PRIORITY_FOREGROUND;
    ProcessQuantum = (const volatile CHAR *)ByteField(Process, Layout->ProcessQuantumReset);
    KeInitializeEvent(&Stop, NotificationEvent, FALSE);
    InitializeObjectAttributes(&Attributes, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    Status = ObOpenObjectByPointer(Process,
                                   OBJ_KERNEL_HANDLE,
                                   NULL,
                                   PROCESS_ALL_ACCESS,
                                   *PsProcessType,
                                   KernelMode,
                                   &ProcessHandle);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        return;

    TestForegroundApi();

    Status = PsCreateSystemThread(&ThreadHandle[0],
                                  THREAD_ALL_ACCESS,
                                  &Attributes,
                                  ProcessHandle,
                                  NULL,
                                  QuantumWorker,
                                  &Stop);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        goto Cleanup;

    Status = ObReferenceObjectByHandle(ThreadHandle[0],
                                       0,
                                       *PsThreadType,
                                       KernelMode,
                                       (PVOID *)&Thread[0],
                                       NULL);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        goto Cleanup;

    ThreadQuantum[0] = ByteField(Thread[0], Layout->ThreadQuantumReset);
    ThreadBasePriority = (const volatile CHAR *)ByteField(Thread[0], Layout->ThreadBasePriority);
    ThreadState = ByteField(Thread[0], Layout->ThreadState);

    Delay.QuadPart = -MILLISECOND;
    for (Attempt = 0;
         Attempt < 1000 && *ThreadState != Waiting;
         Attempt += 1)
    {
        KeDelayExecutionThread(KernelMode, FALSE, &Delay);
    }
    ok_eq_uint(*ThreadState, Waiting);
    if (*ThreadState != Waiting) goto Cleanup;

    /* Establish each policy's quantum with a change of priority class */
    Status = SetProcessClass(ProcessHandle, PROCESS_PRIORITY_CLASS_NORMAL, FALSE);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        goto Cleanup;
    Status = SetProcessClass(ProcessHandle, PROCESS_PRIORITY_CLASS_BELOW_NORMAL, TRUE);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        goto Cleanup;
    ForegroundQuantum = *ProcessQuantum;
    ok_eq_uint(*ThreadQuantum[0], ForegroundQuantum);
    Status = SetProcessClass(ProcessHandle, PROCESS_PRIORITY_CLASS_NORMAL, FALSE);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        goto Cleanup;
    BackgroundQuantum = *ProcessQuantum;
    ok_eq_uint(*ThreadQuantum[0], BackgroundQuantum);
    trace("FG quantum=%u BG quantum=%u\n", ForegroundQuantum, BackgroundQuantum);
    if (ForegroundQuantum == BackgroundQuantum)
        skip(0, "The configured policy uses the same FG/BG quantum\n");

    BasePriority = *ThreadBasePriority;
    RaisedPriority = BasePriority + 1;
    KeSetPriorityThread(Thread[0], RaisedPriority);
    ok_eq_int(KeQueryPriorityThread(Thread[0]), RaisedPriority);
    Status = ZwQueryInformationProcess(ProcessHandle,
                                       ProcessBasicInformation,
                                       &ProcessInfo,
                                       sizeof(ProcessInfo),
                                       NULL);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        goto Cleanup;

    /* A quantum only change */
    Foreground.Foreground = TRUE;
    Status = ZwSetInformationProcess(ProcessHandle,
                                     ProcessForegroundInformation,
                                     &Foreground,
                                     sizeof(Foreground));
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        goto Cleanup;
    ok_eq_uint(*ProcessQuantum, ForegroundQuantum);
    ok_eq_uint(*ThreadQuantum[0], ForegroundQuantum);
    ok_eq_int(*ThreadBasePriority, BasePriority);
    ok_eq_int(KeQueryPriorityThread(Thread[0]), RaisedPriority);

    /*
     * ProcessBasePriority passes zero for the quantum.
     * Keep the foreground flag while setting the same base priority.
     */
    SavedQuantum = *ProcessQuantum;
    BasePriorityInfo = (ULONG)ProcessInfo.BasePriority | 0x80000000;
    Status = ZwSetInformationProcess(ProcessHandle,
                                     ProcessBasePriority,
                                     &BasePriorityInfo,
                                     sizeof(BasePriorityInfo));
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        goto Cleanup;
    ok_eq_uint(*ProcessQuantum, SavedQuantum);
    ok_eq_uint(*ThreadQuantum[0], SavedQuantum);
    ok_eq_int(*ThreadBasePriority, BasePriority);
    ok_eq_int(KeQueryPriorityThread(Thread[0]), RaisedPriority);

    /* Threads created after the change must inherit the new quantum */
    Status = PsCreateSystemThread(&ThreadHandle[1],
                                  THREAD_ALL_ACCESS,
                                  &Attributes,
                                  ProcessHandle,
                                  NULL,
                                  QuantumWorker,
                                  &Stop);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        goto Cleanup;

    Status = ObReferenceObjectByHandle(ThreadHandle[1],
                                       0,
                                       *PsThreadType,
                                       KernelMode,
                                       (PVOID *)&Thread[1],
                                       NULL);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        goto Cleanup;
    ThreadQuantum[1] = ByteField(Thread[1], Layout->ThreadQuantumReset);
    ok_eq_uint(*ThreadQuantum[1], ForegroundQuantum);

    Foreground.Foreground = FALSE;
    Status = ZwSetInformationProcess(ProcessHandle,
                                     ProcessForegroundInformation,
                                     &Foreground,
                                     sizeof(Foreground));
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        goto Cleanup;
    ok_eq_uint(*ProcessQuantum, BackgroundQuantum);
    ok_eq_uint(*ThreadQuantum[0], BackgroundQuantum);
    ok_eq_uint(*ThreadQuantum[1], BackgroundQuantum);
    ok_eq_int(*ThreadBasePriority, BasePriority);
    ok_eq_int(KeQueryPriorityThread(Thread[0]), RaisedPriority);

Cleanup:
    KeSetEvent(&Stop, IO_NO_INCREMENT, FALSE);
    for (Index = 0; Index < RTL_NUMBER_OF(ThreadHandle); Index += 1)
    {
        if (ThreadHandle[Index])
        {
            Status = ZwWaitForSingleObject(ThreadHandle[Index], FALSE, NULL);
            ok_eq_hex(Status, STATUS_SUCCESS);
            ZwClose(ThreadHandle[Index]);
        }
        if (Thread[Index])
        {
            ObDereferenceObject(Thread[Index]);
        }
    }
    Status = SetProcessClass(ProcessHandle, OriginalClass.PriorityClass, OriginalForeground);
    ok_eq_hex(Status, STATUS_SUCCESS);
    ZwClose(ProcessHandle);
}
