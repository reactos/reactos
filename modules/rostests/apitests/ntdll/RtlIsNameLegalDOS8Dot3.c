/*
 * PROJECT:         ReactOS API tests
 * LICENSE:         LGPLv2.1+ - See COPYING.LIB in the top level directory
 * PURPOSE:         Test for RtlIsNameLegalDOS8Dot3
 * PROGRAMMER:      Thomas Faber <thomas.faber@reactos.org>
 *                  Carl Bialorucki <carl.bialorucki@reactos.org>
 */

#include "precomp.h"

#define UNSET 0x55

#define CheckIsLegal(Test, Actual)                                                                                   \
    ok_(__FILE__, (Test).Line)((Actual) == (Test).IsLegal,                                                           \
        "IsLegal = %u, expected %u\n", (Actual), (Test).IsLegal)
#define CheckContainsSpaces(Test, Actual)                                                                            \
    ok_(__FILE__, (Test).Line)((Actual) == (Test).ContainsSpaces,                                                    \
        "ContainsSpaces = %u, expected %u\n", (Actual), (Test).ContainsSpaces)
#define CheckOemOutput(Test, ReturnedString, CallerBuffer)                                                           \
do {                                                                                                                 \
    if (!(Test).OemName.Buffer)                                                                                      \
        break;                                                                                                       \
    ok_(__FILE__, (Test).Line)((ReturnedString).Length == (Test).OemName.Length,                                     \
        "Length = %u, expected %u\n", (ReturnedString).Length, (Test).OemName.Length);                               \
    if ((Test).OemName.Length) {                                                                                     \
        ok_(__FILE__, (Test).Line)((ReturnedString).MaximumLength == sizeof(CallerBuffer),                           \
            "MaximumLength = %u, expected %u\n",                                                                     \
            (ReturnedString).MaximumLength, sizeof(CallerBuffer));                                                   \
        ok_(__FILE__, (Test).Line)((ReturnedString).Buffer == (CallerBuffer),                                        \
            "Buffer = %p, expected %p\n", (ReturnedString).Buffer, (CallerBuffer));                                  \
        ok_(__FILE__, (Test).Line)(                                                                                  \
            (Test).OemName.Length <= sizeof(CallerBuffer) &&                                                         \
            RtlCompareMemory((CallerBuffer), (Test).OemName.Buffer, (Test).OemName.Length) == (Test).OemName.Length, \
            "Unexpected OEM buffer contents\n");                                                                     \
    } else {                                                                                                         \
        ok_(__FILE__, (Test).Line)((ReturnedString).MaximumLength == 0,                                              \
            "MaximumLength = %u, expected 0\n", (ReturnedString).MaximumLength);                                     \
        ok_(__FILE__, (Test).Line)((ReturnedString).Buffer == NULL,                                                  \
            "Buffer = %p, expected NULL\n", (ReturnedString).Buffer);                                                \
    }                                                                                                                \
} while (0)

static void Test_RtlIsNameLegalDOS8Dot3(void)
{
    static const struct
    {
        ULONG Line;
        UNICODE_STRING Name;
        BOOLEAN IsLegal;
        BOOLEAN ContainsSpaces;
        OEM_STRING OemName;
    } Tests[] =
    {
        {__LINE__, { 3 * sizeof(WCHAR), sizeof(L"abc?"), L"abc?"}, TRUE, FALSE, RTL_CONSTANT_STRING("ABC")},
        {__LINE__, { 0, 0, NULL},                         TRUE,  FALSE, RTL_CONSTANT_STRING("")},
        {__LINE__, RTL_CONSTANT_STRING(L""),              TRUE,  FALSE, RTL_CONSTANT_STRING("")},
        {__LINE__, { 0, sizeof(L"."), L"."},              TRUE,  FALSE, RTL_CONSTANT_STRING("")},
        {__LINE__, RTL_CONSTANT_STRING(L"."),             TRUE,  FALSE, RTL_CONSTANT_STRING(".")},
        {__LINE__, RTL_CONSTANT_STRING(L".."),            TRUE,  FALSE, RTL_CONSTANT_STRING("..")},
        {__LINE__, RTL_CONSTANT_STRING(L"..."),           FALSE, UNSET, RTL_CONSTANT_STRING("...")},
        {__LINE__, RTL_CONSTANT_STRING(L".abc"),          FALSE, UNSET, RTL_CONSTANT_STRING(".ABC")},
        {__LINE__, RTL_CONSTANT_STRING(L"a."),            FALSE, UNSET, RTL_CONSTANT_STRING("A.")},
        {__LINE__, RTL_CONSTANT_STRING(L"a.b.c"),         FALSE, UNSET, RTL_CONSTANT_STRING("A.B.C")},
        {__LINE__, RTL_CONSTANT_STRING(L"a.txt"),         TRUE,  FALSE, RTL_CONSTANT_STRING("A.TXT")},
        {__LINE__, RTL_CONSTANT_STRING(L"12345678"),      TRUE,  FALSE, RTL_CONSTANT_STRING("12345678")},
        {__LINE__, RTL_CONSTANT_STRING(L"123456789"),     FALSE, UNSET, RTL_CONSTANT_STRING("123456789")},
        {__LINE__, RTL_CONSTANT_STRING(L"12345678.abc"),  TRUE,  FALSE, RTL_CONSTANT_STRING("12345678.ABC")},
        {__LINE__, RTL_CONSTANT_STRING(L"123456789.a"),   FALSE, UNSET, RTL_CONSTANT_STRING("123456789.A")},
        {__LINE__, RTL_CONSTANT_STRING(L"12345.abcd"),    FALSE, UNSET, RTL_CONSTANT_STRING("12345.ABCD")},
        {__LINE__, RTL_CONSTANT_STRING(L"123456789.abc"), FALSE, UNSET, { 0 }},
        {__LINE__, RTL_CONSTANT_STRING(L"ab cd.txt"),     TRUE,  TRUE,  RTL_CONSTANT_STRING("AB CD.TXT")},
        {__LINE__, RTL_CONSTANT_STRING(L"a. bc"),         TRUE,  TRUE,  RTL_CONSTANT_STRING("A. BC")},
        {__LINE__, RTL_CONSTANT_STRING(L"ab.txt "),       FALSE, UNSET, RTL_CONSTANT_STRING("AB.TXT ")},
        {__LINE__, RTL_CONSTANT_STRING(L"ab .txt"),       FALSE, UNSET, RTL_CONSTANT_STRING("AB .TXT")},
        {__LINE__, RTL_CONSTANT_STRING(L"ab+cd.txt"),     FALSE, UNSET, RTL_CONSTANT_STRING("AB+CD.TXT")},
        {__LINE__, RTL_CONSTANT_STRING(L"ab/cd.txt"),     FALSE, UNSET, RTL_CONSTANT_STRING("AB/CD.TXT")},
        {__LINE__, RTL_CONSTANT_STRING(L"ab~1.txt"),      TRUE,  FALSE, RTL_CONSTANT_STRING("AB~1.TXT")},
        {__LINE__, RTL_CONSTANT_STRING(L"\x00ae"),        TRUE,  FALSE, RTL_CONSTANT_STRING("R")},
    };

    for (ULONG Index = 0; Index < RTL_NUMBER_OF(Tests); Index++)
    {
        {
            // Check name legality without either output.
            BOOLEAN IsLegal = RtlIsNameLegalDOS8Dot3(&Tests[Index].Name, NULL, NULL);
            CheckIsLegal(Tests[Index], IsLegal);
        }

        {
            // Check space detection without an OEM buffer.
            BOOLEAN ContainsSpaces = UNSET;
            BOOLEAN IsLegal = RtlIsNameLegalDOS8Dot3(&Tests[Index].Name, NULL, &ContainsSpaces);
            CheckIsLegal(Tests[Index], IsLegal);
            CheckContainsSpaces(Tests[Index], ContainsSpaces);
        }

        {
            // Check OEM conversion without the space flag.
            CHAR CallerBuffer[16];
            OEM_STRING OemName = { 3, sizeof(CallerBuffer), CallerBuffer };
            RtlFillMemory(CallerBuffer, sizeof(CallerBuffer), UNSET);
            BOOLEAN IsLegal = RtlIsNameLegalDOS8Dot3(&Tests[Index].Name, &OemName, NULL);
            CheckIsLegal(Tests[Index], IsLegal);
            CheckOemOutput(Tests[Index], OemName, CallerBuffer);
        }

        {
            // Check that requesting both outputs gives the same results.
            BOOLEAN ContainsSpaces = UNSET;
            CHAR CallerBuffer[16];
            OEM_STRING OemName = { 3, sizeof(CallerBuffer), CallerBuffer };
            RtlFillMemory(CallerBuffer, sizeof(CallerBuffer), UNSET);
            BOOLEAN IsLegal = RtlIsNameLegalDOS8Dot3(&Tests[Index].Name, &OemName, &ContainsSpaces);
            CheckIsLegal(Tests[Index], IsLegal);
            CheckContainsSpaces(Tests[Index], ContainsSpaces);
            CheckOemOutput(Tests[Index], OemName, CallerBuffer);
        }
    }
}

START_TEST(RtlIsNameLegalDOS8Dot3)
{
    Test_RtlIsNameLegalDOS8Dot3();
}
