/*
 * PROJECT:     ReactOS system libraries
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     User mode access to WMI data blocks
 * COPYRIGHT:   Copyright 2026 Justin Miller <justin.miller@reactos.org>
 */

#include <advapi32.h>
#include <winioctl.h>
#include <ndk/ldrfuncs.h>
#include <wmium.h>
#include <wmiioctl.h>

static HANDLE WmiDevice;

static
ULONG
GetWmiDevice(
    _Out_ PHANDLE Device)
{
    HANDLE NewDevice;

    if (!WmiDevice)
    {
        NewDevice = CreateFileW(L"\\\\.\\WMIDataDevice",
                                GENERIC_READ | GENERIC_WRITE,
                                0,
                                NULL,
                                OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED,
                                NULL);
        if (NewDevice == INVALID_HANDLE_VALUE)
            return GetLastError();

        /* Another thread may have been faster */
        if (InterlockedCompareExchangePointer(&WmiDevice, NewDevice, NULL))
            CloseHandle(NewDevice);
    }

    *Device = WmiDevice;
    return ERROR_SUCCESS;
}

VOID
CloseWmiDevice(VOID)
{
    if (WmiDevice)
    {
        CloseHandle(WmiDevice);
        WmiDevice = NULL;
    }
}

/**
 * @brief Sends a request to the WMI device and waits. The answer replaces the request in Buffer.
 */
static
ULONG
SendWmiRequest(
    _In_ ULONG IoControlCode,
    _Inout_updates_bytes_(OutputSize) PVOID Buffer,
    _In_ ULONG InputSize,
    _In_ ULONG OutputSize,
    _Out_ PULONG ReturnSize)
{
    OVERLAPPED Overlapped = { 0 };
    ULONG Error = ERROR_SUCCESS;
    HANDLE Device;

    *ReturnSize = 0;

    Error = GetWmiDevice(&Device);
    if (Error != ERROR_SUCCESS)
        return Error;

    Overlapped.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!Overlapped.hEvent)
        return GetLastError();

    if (!DeviceIoControl(Device,
                         IoControlCode,
                         Buffer,
                         InputSize,
                         Buffer,
                         OutputSize,
                         ReturnSize,
                         &Overlapped))
    {
        Error = GetLastError();
        if (Error == ERROR_IO_PENDING)
        {
            Error = ERROR_SUCCESS;
            if (!GetOverlappedResult(Device, &Overlapped, ReturnSize, TRUE))
                Error = GetLastError();
        }
    }

    CloseHandle(Overlapped.hEvent);
    return Error;
}

/*
 * @implemented
 */
ULONG
WINAPI
WmiOpenBlock(
    _In_ GUID *Guid,
    _In_ ULONG DesiredAccess,
    _Out_ WMIHANDLE *DataBlockHandle)
{
    static const ULONG QuerySetAccess = WMIGUID_QUERY | WMIGUID_SET | WMIGUID_EXECUTE;
    WCHAR NameBuffer[RTL_NUMBER_OF(L"\\WmiGuid\\00000000-0000-0000-0000-000000000000")];
    OBJECT_ATTRIBUTES ObjectAttributes;
    WMI_OPEN_DATA_BLOCK_REQUEST OpenBlock;
    UNICODE_STRING ObjectName;
    ULONG IoControlCode, ReturnSize, Error;

    if (RtlDllShutdownInProgress())
    {
        SetLastError(ERROR_PROCESS_ABORTED);
        return ERROR_PROCESS_ABORTED;
    }

    /* A handle is either for events or for the data, never for both */
    if (!Guid || !DataBlockHandle ||
        ((DesiredAccess & WMIGUID_NOTIFICATION) && (DesiredAccess & QuerySetAccess)))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return ERROR_INVALID_PARAMETER;
    }

    *DataBlockHandle = NULL;

    if (!DesiredAccess)
        DesiredAccess = QuerySetAccess;

    if (DesiredAccess & WMIGUID_NOTIFICATION)
        IoControlCode = IOCTL_WMI_OPEN_DATA_BLOCK_FOR_EVENTS;
    else
        IoControlCode = IOCTL_WMI_OPEN_DATA_BLOCK_FOR_QUERY;

    swprintf(NameBuffer,
             RTL_NUMBER_OF(NameBuffer),
             L"\\WmiGuid\\%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             Guid->Data1, Guid->Data2, Guid->Data3,
             Guid->Data4[0], Guid->Data4[1], Guid->Data4[2], Guid->Data4[3],
             Guid->Data4[4], Guid->Data4[5], Guid->Data4[6], Guid->Data4[7]);

    RtlInitUnicodeString(&ObjectName, NameBuffer);
    InitializeObjectAttributes(&ObjectAttributes, &ObjectName, 0, NULL, NULL);

    ZeroMemory(&OpenBlock, sizeof(OpenBlock));
    OpenBlock.ObjectAttributes = &ObjectAttributes;
    OpenBlock.DesiredAccess = DesiredAccess;

    Error = SendWmiRequest(IoControlCode,
                           &OpenBlock,
                           sizeof(OpenBlock),
                           sizeof(OpenBlock),
                           &ReturnSize);
    if (Error == ERROR_SUCCESS)
        *DataBlockHandle = OpenBlock.Handle;

    SetLastError(Error);
    return Error;
}

/*
 * @implemented
 */
ULONG
WINAPI
WmiCloseBlock(
    _In_ WMIHANDLE DataBlockHandle)
{
    if (RtlDllShutdownInProgress())
    {
        SetLastError(ERROR_PROCESS_ABORTED);
        return ERROR_PROCESS_ABORTED;
    }

    if (!CloseHandle(DataBlockHandle))
        return GetLastError();

    return ERROR_SUCCESS;
}

/*
 * @implemented
 */
ULONG
WINAPI
WmiQueryAllDataW(
    _In_ WMIHANDLE DataBlockHandle,
    _Inout_ ULONG *BufferSize,
    _Out_writes_bytes_opt_(*BufferSize) PVOID Buffer)
{
    PWNODE_ALL_DATA Wnode;
    ULONG Size, ReturnSize, Error;

    if (RtlDllShutdownInProgress())
    {
        SetLastError(ERROR_PROCESS_ABORTED);
        return ERROR_PROCESS_ABORTED;
    }

    Size = *BufferSize;
    if (Buffer && (Size > MAXLONG))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return ERROR_INVALID_PARAMETER;
    }

    /* The kernel refuses anything smaller, even when only the size is asked for */
    if (!Buffer || (Size < WMIP_MIN_ALL_DATA_SIZE))
    {
        Buffer = NULL;
        Size = WMIP_MIN_ALL_DATA_SIZE;
    }

    /* The caller's buffer stays untouched unless the query works out */
    Wnode = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Size);
    if (!Wnode)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return ERROR_NOT_ENOUGH_MEMORY;
    }

    Wnode->WnodeHeader.BufferSize = sizeof(Wnode->WnodeHeader);
    Wnode->WnodeHeader.Flags = WNODE_FLAG_ALL_DATA;
    Wnode->WnodeHeader.KernelHandle = DataBlockHandle;

    Error = SendWmiRequest(IOCTL_WMI_READ_DATA_BLOCK,
                           Wnode,
                           sizeof(Wnode->WnodeHeader),
                           Size,
                           &ReturnSize);
    if (Error == ERROR_SUCCESS)
    {
        if (Wnode->WnodeHeader.Flags & WNODE_FLAG_TOO_SMALL)
        {
            ReturnSize = ((PWNODE_TOO_SMALL)Wnode)->SizeNeeded;
            Error = ERROR_INSUFFICIENT_BUFFER;
        }
        else if (!Buffer)
        {
            Error = ERROR_INSUFFICIENT_BUFFER;
        }
        else
        {
            CopyMemory(Buffer, Wnode, ReturnSize);
        }

        *BufferSize = ReturnSize;
    }

    HeapFree(GetProcessHeap(), 0, Wnode);
    SetLastError(Error);
    return Error;
}

/**
 * @brief Converts a name with a leading byte count to ANSI, in place.
 */
static
ULONG
CountedNameToAnsi(
    _Inout_ PUSHORT CountedName)
{
    ULONG Length = *CountedName;
    ULONG AnsiLength;
    NTSTATUS Status;
    PCHAR Ansi;

    if (!Length)
        return ERROR_SUCCESS;

    Ansi = HeapAlloc(GetProcessHeap(), 0, Length);
    if (!Ansi)
        return ERROR_NOT_ENOUGH_MEMORY;

    Status = RtlUnicodeToMultiByteN(Ansi, Length, &AnsiLength, (PWCH)(CountedName + 1), Length);
    if (NT_SUCCESS(Status))
    {
        CopyMemory(CountedName + 1, Ansi, AnsiLength);
        *CountedName = (USHORT)AnsiLength;
    }

    HeapFree(GetProcessHeap(), 0, Ansi);
    return RtlNtStatusToDosError(Status);
}

static
ULONG
InstanceNamesToAnsi(
    _Inout_ PWNODE_ALL_DATA Wnode)
{
    ULONG Error = ERROR_SUCCESS;
    PULONG NameOffsets;
    ULONG i;

    /* Our SMBIOS node has no names yet */
    if (!Wnode->OffsetInstanceNameOffsets)
        return ERROR_SUCCESS;

    NameOffsets = (PULONG)((PUCHAR)Wnode + Wnode->OffsetInstanceNameOffsets);
    for (i = 0; (i < Wnode->InstanceCount) && (Error == ERROR_SUCCESS); i++)
        Error = CountedNameToAnsi((PUSHORT)((PUCHAR)Wnode + NameOffsets[i]));

    return Error;
}

/*
 * @implemented
 */
ULONG
WINAPI
WmiQueryAllDataA(
    _In_ WMIHANDLE DataBlockHandle,
    _Inout_ ULONG *BufferSize,
    _Out_writes_bytes_opt_(*BufferSize) PVOID Buffer)
{
    PWNODE_ALL_DATA Wnode = Buffer;
    ULONG Error;

    Error = WmiQueryAllDataW(DataBlockHandle, BufferSize, Buffer);
    if (Error != ERROR_SUCCESS)
        return Error;

    /* Every provider adds its own node with its own names */
    for (;;)
    {
        Wnode->WnodeHeader.Flags |= WNODE_FLAG_ANSI_INSTANCENAMES;

        Error = InstanceNamesToAnsi(Wnode);
        if ((Error != ERROR_SUCCESS) || !Wnode->WnodeHeader.Linkage)
            break;

        Wnode = (PWNODE_ALL_DATA)((PUCHAR)Wnode + Wnode->WnodeHeader.Linkage);
    }

    SetLastError(Error);
    return Error;
}
