/*
 * PROJECT:     ReactOS Kernel32
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Setting and querying process information by class
 * COPYRIGHT:   Copyright 2026 Justin Miller <justin.miller@reactos.org>
 */

#include <k32.h>

#include <ndk/rtlfuncs.h>
#include <ndk/psfuncs.h>

#define NDEBUG
#include <debug.h>

/* Process class the DDK enumeration does not list */
#define KbpProcessJobMemoryInformation ((PROCESSINFOCLASS)69)

/*
 * Commit use of a process and the commit still open to it. A process in a job is measured
 * against the job limits, any other against the system commit limit.
 */
static
NTSTATUS
KbpQueryAppMemoryInformation(
    _In_ HANDLE hProcess,
    _Out_ PAPP_MEMORY_INFORMATION MemoryInfo)
{
    SYSTEM_BASIC_PERFORMANCE_INFORMATION Performance;
    PROCESS_JOB_MEMORY_INFO JobMemory;
    VM_COUNTERS_EX2 Counters;
    ULONG64 PrivateCommit;
    ULONG64 PeakCommit;
    ULONG64 TotalCommit;
    ULONG64 Available;
    NTSTATUS Status;

    RtlZeroMemory(&JobMemory, sizeof(JobMemory));
    Status = NtQueryInformationProcess(hProcess,
                                       KbpProcessJobMemoryInformation,
                                       &JobMemory,
                                       sizeof(JobMemory),
                                       NULL);
    if (NT_SUCCESS(Status))
    {
        PrivateCommit = JobMemory.PrivateCommitUsage;
        PeakCommit = JobMemory.PeakPrivateCommitUsage;
        TotalCommit = PrivateCommit + JobMemory.SharedCommitUsage;
    }
    else if (Status == STATUS_ERROR_PROCESS_NOT_IN_JOB)
    {
        RtlZeroMemory(&Counters, sizeof(Counters));
        Status = NtQueryInformationProcess(hProcess,
                                           ProcessVmCounters,
                                           &Counters,
                                           sizeof(Counters),
                                           NULL);
        if (!NT_SUCCESS(Status))
            return Status;

        PrivateCommit = Counters.CountersEx.PagefileUsage;
        PeakCommit = Counters.CountersEx.PeakPagefileUsage;
        TotalCommit = PrivateCommit + Counters.SharedCommitUsage;
    }
    else
    {
        return Status;
    }

    /* The total limit wins over the private one; with neither the system limit applies */
    if (JobMemory.TotalCommitLimit != 0)
    {
        Available = JobMemory.TotalCommitLimit - TotalCommit;
    }
    else if (JobMemory.PrivateCommitLimit != 0)
    {
        Available = JobMemory.PrivateCommitLimit - PrivateCommit;
    }
    else
    {
        RtlZeroMemory(&Performance, sizeof(Performance));
        Status = NtQuerySystemInformation(SystemBasicPerformanceInformation,
                                          &Performance,
                                          sizeof(Performance),
                                          NULL);
        if (!NT_SUCCESS(Status))
            return Status;

        Available = (ULONG64)BaseStaticServerData->SysInfo.PageSize *
                    (Performance.CommitLimit - Performance.CommittedPages);
    }

    MemoryInfo->AvailableCommit = Available;
    MemoryInfo->PrivateCommitUsage = PrivateCommit;
    MemoryInfo->PeakPrivateCommitUsage = PeakCommit;
    MemoryInfo->TotalCommitUsage = TotalCommit;
    return STATUS_SUCCESS;
}

/*
 * @implemented
 */
BOOL
WINAPI
DECLSPEC_HOTPATCH
SetProcessInformation(
    _In_ HANDLE hProcess,
    _In_ PROCESS_INFORMATION_CLASS ProcessInformationClass,
    _In_reads_bytes_(ProcessInformationSize) LPVOID ProcessInformation,
    _In_ DWORD ProcessInformationSize)
{
    NTSTATUS Status;

    if (ProcessInformation == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    switch (ProcessInformationClass)
    {
        case ProcessMemoryPriority:
        {
            if (ProcessInformationSize != sizeof(MEMORY_PRIORITY_INFORMATION))
            {
                SetLastError(ERROR_BAD_LENGTH);
                return FALSE;
            }

            Status = NtSetInformationProcess(hProcess,
                                             ProcessPagePriority,
                                             ProcessInformation,
                                             ProcessInformationSize);
            break;
        }

        case ProcessPowerThrottling:
        {
            /* A hint about how eagerly the scheduler may throttle this
               process. There is nothing here to throttle it with, and
               Windows accepts this on hardware that cannot do it either, so
               take it and let it have no effect rather than failing a caller
               that only ever asks for it as an optimisation. */
            PPROCESS_POWER_THROTTLING_STATE State = ProcessInformation;

            if (ProcessInformationSize != sizeof(PROCESS_POWER_THROTTLING_STATE))
            {
                SetLastError(ERROR_BAD_LENGTH);
                return FALSE;
            }

            if (State->Version != PROCESS_POWER_THROTTLING_CURRENT_VERSION)
            {
                SetLastError(ERROR_INVALID_PARAMETER);
                return FALSE;
            }

            Status = STATUS_SUCCESS;
            break;
        }

        default:
        {
            DPRINT1("Unsupported class %d\n", ProcessInformationClass);
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
    }

    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}

/*
 * @implemented
 */
BOOL
WINAPI
DECLSPEC_HOTPATCH
GetProcessInformation(
    _In_ HANDLE hProcess,
    _In_ PROCESS_INFORMATION_CLASS ProcessInformationClass,
    _Out_writes_bytes_(ProcessInformationSize) LPVOID ProcessInformation,
    _In_ DWORD ProcessInformationSize)
{
    NTSTATUS Status;

    if (ProcessInformation == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    switch (ProcessInformationClass)
    {
        case ProcessMemoryPriority:
        {
            if (ProcessInformationSize != sizeof(MEMORY_PRIORITY_INFORMATION))
            {
                SetLastError(ERROR_BAD_LENGTH);
                return FALSE;
            }

            Status = NtQueryInformationProcess(hProcess,
                                               ProcessPagePriority,
                                               ProcessInformation,
                                               ProcessInformationSize,
                                               NULL);
            break;
        }

        case ProcessAppMemoryInfo:
        {
            if (ProcessInformationSize != sizeof(APP_MEMORY_INFORMATION))
            {
                SetLastError(ERROR_BAD_LENGTH);
                return FALSE;
            }

            Status = KbpQueryAppMemoryInformation(hProcess, ProcessInformation);
            break;
        }

        default:
        {
            /* Windows does not answer the throttling state either */
            DPRINT1("Unsupported class %d\n", ProcessInformationClass);
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
    }

    if (!NT_SUCCESS(Status))
    {
        SetLastError(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}
