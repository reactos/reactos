/*
 * PROJECT:     ReactOS API tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Test for RtlUpcaseUnicodeToCustomCPN
 * COPYRIGHT:   Copyright 2026 Carl Bialorucki <carl.bialorucki@reactos.org>
 */

#include "precomp.h"

NTSYSAPI
NTSTATUS
NTAPI
RtlUpcaseUnicodeToCustomCPN(
    PCPTABLEINFO CustomCP,
    PCHAR CustomCPString,
    ULONG MaxBytesInCustomCPString,
    PULONG BytesInCustomCPString,
    PCWCH UnicodeString,
    ULONG BytesInUnicodeString);

static void Test_RtlUpcaseUnicodeToCustomCPN(void)
{
    static const struct
    {
        ULONG Line;
        ULONG CodePage;
        WCHAR Source;
        UCHAR Expected;
    } Tests[] =
    {
        {__LINE__,  437, L'a',   'A'},
        {__LINE__,  437, 0x00A9, 'C'},
        {__LINE__,  437, 0x00AE, 'R'},
        {__LINE__,  437, 0x00D7, 'X'},
        {__LINE__,  437, 0x00E9, 0x90},
        {__LINE__,  437, 0x0111, 'D'},
        {__LINE__, 1252, L'a',   'A'},
        {__LINE__, 1252, 0x00A9, 0xA9},
        {__LINE__, 1252, 0x00AE, 0xAE},
        {__LINE__, 1252, 0x00D7, 0xD7},
        {__LINE__, 1252, 0x00E9, 0xC9},
        {__LINE__, 1252, 0x0111, 'D'},
    };
    CPTABLEINFO Table;
    ULONG CodePage = 0;
    PVOID Data = NULL;

    for (ULONG Index = 0; Index < RTL_NUMBER_OF(Tests); Index++)
    {
        CHAR Result = 0;
        ULONG Size = 0;
        NTSTATUS Status;

        if (CodePage != Tests[Index].CodePage)
        {
            free(Data);
            CodePage = Tests[Index].CodePage;
            Data = LoadCodePageData(CodePage);
            if (Data)
                RtlInitCodePageTable(Data, &Table);
        }
        if (!Data)
            continue;

        Status = RtlUpcaseUnicodeToCustomCPN(&Table, &Result, sizeof(Result), &Size,
                                            &Tests[Index].Source, sizeof(WCHAR));
        ok_(__FILE__, Tests[Index].Line)(Status == STATUS_SUCCESS,
            "CP%lu: Status = 0x%08lx\n", CodePage, Status);
        ok_(__FILE__, Tests[Index].Line)(Size == sizeof(Result),
            "CP%lu: Size = %lu, expected 1\n", CodePage, Size);
        ok_(__FILE__, Tests[Index].Line)((UCHAR)Result == Tests[Index].Expected,
            "CP%lu U+%04X: got 0x%02X, expected 0x%02X\n",
            CodePage, Tests[Index].Source, (UCHAR)Result, Tests[Index].Expected);
    }
    free(Data);
}

START_TEST(RtlUpcaseUnicodeToCustomCPN)
{
    Test_RtlUpcaseUnicodeToCustomCPN();
}
