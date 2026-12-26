/*
 * PROJECT:     ReactOS API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for WmiOpenBlock, WmiQueryAllData and WmiCloseBlock
 * COPYRIGHT:   Copyright 2026 Justin Miller <justin.miller@reactos.org>
 */

#include "precomp.h"

#include <wmium.h>

static GUID SMBiosGuid =
    { 0x8f680850, 0xa584, 0x11d1, { 0xbf, 0x38, 0x00, 0xa0, 0xc9, 0x06, 0x29, 0x10 } };
static GUID UnknownGuid =
    { 0x5c1f7a3e, 0x92d4, 0x4b06, { 0x8e, 0x17, 0x3a, 0x60, 0xd2, 0x4b, 0x91, 0xc5 } };

/* What the SMBIOS data block holds, ahead of the tables */
typedef struct _SMBIOS_BLOCK_HEADER
{
    UCHAR Used20CallingMethod;
    UCHAR MajorVersion;
    UCHAR MinorVersion;
    UCHAR DmiRevision;
    ULONG Size;
} SMBIOS_BLOCK_HEADER, *PSMBIOS_BLOCK_HEADER;

static
void
Test_Open(void)
{
    WMIHANDLE Handle;
    ULONG Error;

    Error = WmiOpenBlock(NULL, WMIGUID_QUERY, &Handle);
    ok_long(Error, ERROR_INVALID_PARAMETER);

    Error = WmiOpenBlock(&SMBiosGuid, WMIGUID_QUERY, NULL);
    ok_long(Error, ERROR_INVALID_PARAMETER);

    Error = WmiOpenBlock(&SMBiosGuid, WMIGUID_QUERY | WMIGUID_NOTIFICATION, &Handle);
    ok_long(Error, ERROR_INVALID_PARAMETER);

    Handle = (WMIHANDLE)(ULONG_PTR)0xdeadbeef;
    SetLastError(0xdeadbeef);
    Error = WmiOpenBlock(&UnknownGuid, WMIGUID_QUERY, &Handle);
    ok_long(Error, ERROR_WMI_GUID_NOT_FOUND);
    ok_long(GetLastError(), ERROR_WMI_GUID_NOT_FOUND);
    ok_ptr(Handle, NULL);
}

static
void
Test_Query(
    _In_ BOOL Ansi)
{
    ULONG (WMIAPI *Query)(WMIHANDLE, ULONG *, PVOID) = Ansi ? WmiQueryAllDataA : WmiQueryAllDataW;
    PSMBIOS_BLOCK_HEADER Block;
    ULONG Error, Size, Needed, Offset, Length;
    PWNODE_ALL_DATA Wnode;
    WMIHANDLE Handle;
    UCHAR Small[16];

    Error = WmiOpenBlock(&SMBiosGuid, WMIGUID_QUERY, &Handle);
    ok_long(Error, ERROR_SUCCESS);
    if (Error != ERROR_SUCCESS)
    {
        skip("Cannot open the SMBIOS data block\n");
        return;
    }

    Needed = 0;
    Error = Query(Handle, &Needed, NULL);
    ok_long(Error, ERROR_INSUFFICIENT_BUFFER);
    ok(Needed > sizeof(*Wnode) + sizeof(*Block), "Needed = %lu\n", Needed);

    /* A short buffer is left alone */
    Size = sizeof(Small);
    FillMemory(Small, sizeof(Small), 0xcc);
    Error = Query(Handle, &Size, Small);
    ok_long(Error, ERROR_INSUFFICIENT_BUFFER);
    ok_long(Size, Needed);
    ok(Small[0] == 0xcc, "Small[0] = 0x%x\n", Small[0]);

    Wnode = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Needed);
    if (!Wnode)
    {
        skip("Out of memory\n");
        WmiCloseBlock(Handle);
        return;
    }

    Size = Needed;
    Error = Query(Handle, &Size, Wnode);
    ok_long(Error, ERROR_SUCCESS);
    if (Error == ERROR_SUCCESS)
    {
        ok(Size <= Needed, "Size = %lu, Needed = %lu\n", Size, Needed);
        ok(IsEqualGUID(&Wnode->WnodeHeader.Guid, &SMBiosGuid), "Wrong GUID\n");
        ok(Wnode->WnodeHeader.Flags & WNODE_FLAG_ALL_DATA,
           "Flags = 0x%lx\n", Wnode->WnodeHeader.Flags);
        ok_long(!!(Wnode->WnodeHeader.Flags & WNODE_FLAG_ANSI_INSTANCENAMES), Ansi);
        ok_long(Wnode->InstanceCount, 1);

        if (Wnode->WnodeHeader.Flags & WNODE_FLAG_FIXED_INSTANCE_SIZE)
        {
            Offset = Wnode->DataBlockOffset;
            Length = Wnode->FixedInstanceSize;
        }
        else
        {
            Offset = Wnode->OffsetInstanceDataAndLength[0].OffsetInstanceData;
            Length = Wnode->OffsetInstanceDataAndLength[0].LengthInstanceData;
        }

        ok((Length > sizeof(*Block)) && (Length <= Size) && (Offset <= Size - Length),
           "Offset = %lu, Length = %lu, Size = %lu\n", Offset, Length, Size);
        if ((Length > sizeof(*Block)) && (Length <= Size) && (Offset <= Size - Length))
        {
            Block = (PSMBIOS_BLOCK_HEADER)((PUCHAR)Wnode + Offset);
            ok(Block->MajorVersion >= 2, "MajorVersion = %u\n", Block->MajorVersion);
            ok((Block->Size != 0) && (Block->Size <= Length - sizeof(*Block)),
               "Block->Size = %lu, Length = %lu\n", Block->Size, Length);
        }
    }

    HeapFree(GetProcessHeap(), 0, Wnode);

    Error = WmiCloseBlock(Handle);
    ok_long(Error, ERROR_SUCCESS);
}

START_TEST(WmiDataBlock)
{
    Test_Open();
    Test_Query(FALSE);
    Test_Query(TRUE);
}
