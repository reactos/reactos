/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Test for NtQuerySystemInformation
 * COPYRIGHT:   Copyright 2019 Thomas Faber (thomas.faber@reactos.org)
 */

#include "precomp.h"

static
VOID
TestProcessList(
    SYSTEM_INFORMATION_CLASS InfoClass,
    DWORD ExpectedProcess)
{
    PSYSTEM_PROCESS_INFORMATION Info;
    PSYSTEM_THREAD_INFORMATION ThreadInfo;
    PVOID Buffer, NewBuffer;
    ULONG Size = 0x10000;
    ULONG Length, Offset = 0, NextOffset = 0;
    ULONG EntrySize, ThreadIndex;
    ULONG ThreadInfoSize = InfoClass == SystemExtendedProcessInformation ?
        sizeof(SYSTEM_EXTENDED_THREAD_INFORMATION) :
        sizeof(SYSTEM_THREAD_INFORMATION);
    NTSTATUS Status;
    BOOL Terminated = FALSE, FoundProcess = FALSE;
    BOOL ValidThreads = TRUE;

    Buffer = HeapAlloc(GetProcessHeap(), 0, Size);
    if (!Buffer)
    {
        skip("Failed to HeapAlloc the process information buffer\n");
        return;
    }

    for (;;)
    {
        Length = 0;
        Status = NtQuerySystemInformation(InfoClass, Buffer, Size, &Length);
        if (Status != STATUS_INFO_LENGTH_MISMATCH)
            break;

        Size = max(Size * 2, Length);
        if (Size > 0x1000000)
        {
            skip("Process information requires more than 16 MiB\n");
            HeapFree(GetProcessHeap(), 0, Buffer);
            return;
        }

        NewBuffer = HeapReAlloc(GetProcessHeap(), 0, Buffer, Size);
        if (!NewBuffer)
        {
            skip("Failed to HeapReAlloc the process information buffer\n");
            HeapFree(GetProcessHeap(), 0, Buffer);
            return;
        }

        Buffer = NewBuffer;
    }

    if (InfoClass == SystemExtendedProcessInformation &&
        (Status == STATUS_INVALID_INFO_CLASS || Status == STATUS_NOT_IMPLEMENTED))
    {
        win_skip("Extended process information is not supported\n");
        goto Cleanup;
    }
    ok_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
    {
        goto Cleanup;
    }

    ok(Length >= sizeof(*Info) && Length <= Size,
       "Class %u: invalid returned length %lu (buffer size %lu)\n",
       InfoClass,
       Length,
       Size);
    if (Length < sizeof(*Info) || Length > Size)
    {
        goto Cleanup;
    }

    for (;;)
    {
        Info = (PSYSTEM_PROCESS_INFORMATION)((PUCHAR)Buffer + Offset);

        if ((ULONG_PTR)Info->UniqueProcessId == ExpectedProcess)
        {
            FoundProcess = TRUE;
        }

        NextOffset = Info->NextEntryOffset;

        EntrySize = NextOffset ? NextOffset : Length - Offset;
        if (EntrySize < sizeof(*Info) || EntrySize > Length - Offset)
        {
            break;
        }

        if (Info->NumberOfThreads > (EntrySize - sizeof(*Info)) / ThreadInfoSize)
        {
            ValidThreads = FALSE;
            break;
        }

        if (Info->UniqueProcessId != NULL)
        {
            ThreadInfo = (PSYSTEM_THREAD_INFORMATION)(Info + 1);
            for (ThreadIndex = 0; ThreadIndex < Info->NumberOfThreads; ThreadIndex += 1)
            {
                if (ThreadInfo->ClientId.UniqueProcess != Info->UniqueProcessId ||
                    ThreadInfo->ClientId.UniqueThread == NULL)
                {
                    ValidThreads = FALSE;
                    break;
                }

                ThreadInfo = (PSYSTEM_THREAD_INFORMATION)((PUCHAR)ThreadInfo + ThreadInfoSize);
            }
        }

        if (NextOffset == 0)
        {
            Terminated = TRUE;
            break;
        }

        if (NextOffset < sizeof(*Info) ||
            NextOffset > Length - Offset - sizeof(*Info))
        {
            break;
        }

        Offset += NextOffset;
    }
    ok(Terminated,
       "Class %u: unterminated process list, offset %lu, next offset %lu, length %lu\n",
       InfoClass,
       Offset,
       NextOffset,
       Length);
    ok(FoundProcess, "Class %u: process %lu was not found\n", InfoClass, ExpectedProcess);
    ok(ValidThreads, "Class %u: invalid thread records at offset %lu\n", InfoClass, Offset);

Cleanup:
    HeapFree(GetProcessHeap(), 0, Buffer);
}

static
BOOL
StartChild(
    PPROCESS_INFORMATION Process,
    DWORD Flags)
{
    WCHAR Image[MAX_PATH];
    WCHAR Command[MAX_PATH + 64];
    STARTUPINFOW Startup = { sizeof(Startup) };
    DWORD Length;
    BOOL Created;

    Length = GetModuleFileNameW(NULL, Image, RTL_NUMBER_OF(Image));
    ok(Length != 0 && Length < RTL_NUMBER_OF(Image),
       "GetModuleFileNameW returned %lu, error %lu\n",
       Length,
       GetLastError());
    if (Length == 0 || Length >= RTL_NUMBER_OF(Image))
    {
        return FALSE;
    }

    StringCchPrintfW(Command,
                     RTL_NUMBER_OF(Command),
                     L"\"%s\" NtQuerySystemInformation child",
                     Image);
    Created = CreateProcessW(Image,
                             Command,
                             NULL,
                             NULL,
                             FALSE,
                             Flags | CREATE_NO_WINDOW,
                             NULL,
                             NULL,
                             &Startup,
                             Process);
    ok(Created, "CreateProcessW failed with error %lu\n", GetLastError());

    return Created;
}

static
VOID
TestProcessListTermination(VOID)
{
    PROCESS_INFORMATION Exited, Suspended;
    HANDLE Handles[2];
    DWORD WaitStatus;

    TestProcessList(SystemProcessInformation, GetCurrentProcessId());
    TestProcessList(SystemExtendedProcessInformation, GetCurrentProcessId());

    if (!StartChild(&Exited, 0))
    {
        return;
    }

    /* The process can be signaled before its last thread finishes terminating */
    Handles[0] = Exited.hProcess;
    Handles[1] = Exited.hThread;
    WaitStatus = WaitForMultipleObjects(RTL_NUMBER_OF(Handles),
                                        Handles,
                                        TRUE,
                                        10000);
    ok(WaitStatus == WAIT_OBJECT_0, "Child wait returned %lu\n", WaitStatus);
    if (WaitStatus != WAIT_OBJECT_0)
    {
        TerminateProcess(Exited.hProcess, 1);
        WaitForMultipleObjects(RTL_NUMBER_OF(Handles), Handles, TRUE, INFINITE);
        goto Cleanup;
    }

    /* Keep the exited process referenced while querying the end of the list */
    TestProcessList(SystemProcessInformation, GetCurrentProcessId());
    TestProcessList(SystemExtendedProcessInformation, GetCurrentProcessId());

    if (StartChild(&Suspended, CREATE_SUSPENDED))
    {
        /* The exited process is now followed by a process that must be reported */
        TestProcessList(SystemProcessInformation, Suspended.dwProcessId);
        TestProcessList(SystemExtendedProcessInformation, Suspended.dwProcessId);

        ResumeThread(Suspended.hThread);
        WaitStatus = WaitForSingleObject(Suspended.hProcess, 10000);
        ok(WaitStatus == WAIT_OBJECT_0, "Suspended child wait returned %lu\n", WaitStatus);
        if (WaitStatus != WAIT_OBJECT_0)
        {
            TerminateProcess(Suspended.hProcess, 1);
            WaitForSingleObject(Suspended.hProcess, INFINITE);
        }
        CloseHandle(Suspended.hThread);
        CloseHandle(Suspended.hProcess);
    }

Cleanup:
    CloseHandle(Exited.hThread);
    CloseHandle(Exited.hProcess);
}

static
DWORD
WINAPI
ThreadExitRoutine(PVOID Start)
{
    WaitForSingleObject(Start, INFINITE);
    return 0;
}

static
VOID
TestProcessThreadExit(VOID)
{
    HANDLE Start, Threads[16];
    ULONG Round, Index, Started, Query;
    DWORD WaitStatus;

    Start = CreateEventW(NULL, TRUE, FALSE, NULL);
    ok(Start != NULL, "CreateEventW failed with error %lu\n", GetLastError());
    if (!Start)
    {
        return;
    }

    for (Round = 0; Round < 4; Round += 1)
    {
        ResetEvent(Start);
        Started = 0;
        for (Index = 0; Index < RTL_NUMBER_OF(Threads); Index += 1)
        {
            Threads[Started] = CreateThread(NULL,
                                            0,
                                            ThreadExitRoutine,
                                            Start,
                                            0,
                                            NULL);
            if (!Threads[Started])
            {
                break;
            }
            Started += 1;
        }
        ok_eq_ulong(Started, RTL_NUMBER_OF(Threads));

        /* Query while the threads leave the kernel thread list */
        SetEvent(Start);
        for (Query = 0; Query < 32; Query += 1)
        {
            TestProcessList(SystemProcessInformation, GetCurrentProcessId());
            TestProcessList(SystemExtendedProcessInformation, GetCurrentProcessId());
        }

        if (Started)
        {
            WaitStatus = WaitForMultipleObjects(Started, Threads, TRUE, 10000);
            ok(WaitStatus == WAIT_OBJECT_0, "Thread wait returned %lu\n", WaitStatus);
            if (WaitStatus != WAIT_OBJECT_0)
            {
                WaitForMultipleObjects(Started, Threads, TRUE, INFINITE);
            }
        }

        for (Index = 0; Index < Started; Index += 1)
        {
            CloseHandle(Threads[Index]);
        }
    }
    CloseHandle(Start);
}

START_TEST(NtQuerySystemInformation)
{
    NTSTATUS Status;
    int argc;
    char **argv;

    argc = winetest_get_mainargs(&argv);
    if (argc >= 3 && !strcmp(argv[2], "child"))
    {
        return;
    }

    Status = NtQuerySystemInformation(0, NULL, 0, NULL);
    ok_hex(Status, STATUS_INFO_LENGTH_MISMATCH);

    Status = NtQuerySystemInformation(0x80000000, NULL, 0, NULL);
    ok_hex(Status, STATUS_INVALID_INFO_CLASS);

    TestProcessListTermination();
    TestProcessThreadExit();
}
