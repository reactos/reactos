/*
 * PROJECT:    ReactOS NetSh
 * LICENSE:    GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:    Network Shell alias management functions
 * COPYRIGHT:  Copyright 2025 Eric Kohl <eric.kohl@reactos.org>
 */

/* INCLUDES *******************************************************************/

#include "precomp.h"

#define NDEBUG
#include <debug.h>

/* GLOBALS ********************************************************************/

PALIAS_ENTRY AliasListHead = NULL;
PALIAS_ENTRY AliasListTail = NULL;


/* FUNCTIONS ******************************************************************/

static
VOID
DeleteAliasEntry(
    PALIAS_ENTRY pAliasEntry)
{
    DWORD i;

    for (i = 0; i < pAliasEntry->dwAliasVector; i++)
        HeapFree(GetProcessHeap(), 0, pAliasEntry->pAliasVector[i]);
    HeapFree(GetProcessHeap(), 0, pAliasEntry->pAliasVector);
    HeapFree(GetProcessHeap(), 0, pAliasEntry->pszAliasName);
    HeapFree(GetProcessHeap(), 0, pAliasEntry);
}


static
VOID
UnlinkAliasEntry(
    PALIAS_ENTRY pAliasEntry)
{
    if (pAliasEntry->pNext != NULL)
        pAliasEntry->pNext->pPrev = pAliasEntry->pPrev;
    else
        AliasListTail = pAliasEntry->pPrev;

    if (pAliasEntry->pPrev != NULL)
        pAliasEntry->pPrev->pNext = pAliasEntry->pNext;
    else
        AliasListHead = pAliasEntry->pNext;
}


static
VOID
ShowAliases(VOID)
{
    PALIAS_ENTRY pAliasEntry = NULL;
    DWORD i;

    DPRINT1("ShowAliases()\n");

    pAliasEntry = AliasListHead;
    while (pAliasEntry)
    {
        ConPrintf(StdOut, L"%s\t", pAliasEntry->pszAliasName);
        for (i = 0; i < pAliasEntry->dwAliasVector; i++)
            ConPrintf(StdOut, L"%s ", pAliasEntry->pAliasVector[i]);
        ConPrintf(StdOut, L"\n");
        pAliasEntry = pAliasEntry->pNext;
    }
}


static
VOID
ShowAlias(
    PWSTR pszAliasName)
{
    PALIAS_ENTRY pAliasEntry = NULL;
    DWORD i;

    DPRINT1("ShowAlias(%S)\n", pszAliasName);

    pAliasEntry = AliasListHead;
    while (pAliasEntry)
    {
        if (wcscmp(pAliasEntry->pszAliasName, pszAliasName) == 0)
        {
            for (i = 0; i < pAliasEntry->dwAliasVector; i++)
                ConPrintf(StdOut, L"%s ", pAliasEntry->pAliasVector[i]);
            ConPrintf(StdOut, L"\n");
            return;
        }

        pAliasEntry = pAliasEntry->pNext;
    }

    ConResPrintf(StdOut, IDS_ALIAS_NOT_FOUND, pszAliasName);
}


PALIAS_ENTRY
GetAliasEntry(
    PWSTR pszAliasName)
{
    PALIAS_ENTRY pAliasEntry = NULL;

    pAliasEntry = AliasListHead;
    while (pAliasEntry)
    {
        if (wcscmp(pAliasEntry->pszAliasName, pszAliasName) == 0)
            return pAliasEntry;

        pAliasEntry = pAliasEntry->pNext;
    }

    return NULL;
}


VOID
InitAliases(VOID)
{
    AliasListHead = NULL;
    AliasListTail = NULL;
}


VOID
DestroyAliases(VOID)
{
    PALIAS_ENTRY pAliasEntry;

    while (AliasListHead != NULL)
    {
        pAliasEntry = AliasListHead;
        AliasListHead = AliasListHead->pNext;

        DeleteAliasEntry(pAliasEntry);
    }

    AliasListTail = NULL;
}


DWORD
WINAPI
AliasCommand(
    LPCWSTR pwszMachine,
    LPWSTR *argv,
    DWORD dwCurrentIndex,
    DWORD dwArgCount,
    DWORD dwFlags,
    LPCVOID pvData,
    BOOL *pbDone)
{
    PALIAS_ENTRY pAliasEntry = NULL;
    DWORD i;
    DWORD dwError = ERROR_OKAY;

    DPRINT("AliasCommand(dwCurrentIndex %lu dwArgCount %lu)\n",
           dwCurrentIndex, dwArgCount);

    /* Show aliases */
    if (dwArgCount - dwCurrentIndex == 0)
    {
        ShowAliases();
        return ERROR_SUCCESS;
    }

    if (dwArgCount - dwCurrentIndex == 1)
    {
        ShowAlias(argv[dwCurrentIndex]);
        return ERROR_SUCCESS;
    }

    /* Check builtin commands */
    if (IsRootContextCommand(argv[dwCurrentIndex]))
    {
        ConResPrintf(StdOut, IDS_ALIAS_NO_BUILTIN);
        return ERROR_SUPPRESS_OUTPUT;
    }

    pAliasEntry = GetAliasEntry(argv[dwCurrentIndex]);
    if (pAliasEntry)
    {
        if (pAliasEntry->pAliasVector)
        {
            for (i = 0; i < pAliasEntry->dwAliasVector; i++)
                HeapFree(GetProcessHeap(), 0, pAliasEntry->pAliasVector[i]);

            HeapFree(GetProcessHeap(), 0, pAliasEntry->pAliasVector);
            pAliasEntry->dwAliasVector = 0;
            pAliasEntry->pAliasVector = NULL;
        }
    }
    else
    {
        pAliasEntry = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(ALIAS_ENTRY));
        if (pAliasEntry == NULL)
            return ERROR_NOT_ENOUGH_MEMORY;

        pAliasEntry->pszAliasName = HeapAlloc(GetProcessHeap(), 0,
                                              (wcslen(argv[dwCurrentIndex]) + 1) * sizeof(WCHAR));
        if (pAliasEntry->pszAliasName == NULL)
        {
            HeapFree(GetProcessHeap(), 0, pAliasEntry);
            return ERROR_NOT_ENOUGH_MEMORY;
        }

        wcscpy(pAliasEntry->pszAliasName, argv[dwCurrentIndex]);
        DPRINT("AliasName: %S\n", pAliasEntry->pszAliasName);

        if (AliasListHead == NULL)
        {
            AliasListHead = pAliasEntry;
            AliasListTail = pAliasEntry;
        }
        else
        {
            pAliasEntry->pPrev = AliasListTail;
            AliasListTail->pNext = pAliasEntry;
            AliasListTail = pAliasEntry;
        }
    }

    pAliasEntry->dwAliasVector = dwArgCount - dwCurrentIndex - 1;
    pAliasEntry->pAliasVector = HeapAlloc(GetProcessHeap(),
                                          HEAP_ZERO_MEMORY,
                                          pAliasEntry->dwAliasVector * sizeof(PWSTR));
    if (pAliasEntry->pAliasVector == NULL)
    {
        UnlinkAliasEntry(pAliasEntry);
        DeleteAliasEntry(pAliasEntry);
        return ERROR_NOT_ENOUGH_MEMORY;
    }

    for (i = 0; i < pAliasEntry->dwAliasVector; i++)
    {
        DWORD dwIndex = dwCurrentIndex + 1 + i;
        pAliasEntry->pAliasVector[i] = HeapAlloc(GetProcessHeap(),
                                                 0,
                                                 (wcslen(argv[dwIndex]) + 1) * sizeof(WCHAR));
        if (pAliasEntry->pAliasVector[i] == NULL)
        {
            dwError = ERROR_NOT_ENOUGH_MEMORY;
            break;
        }

        wcscpy(pAliasEntry->pAliasVector[i], argv[dwIndex]);
    }

    if (dwError != ERROR_OKAY)
    {
        UnlinkAliasEntry(pAliasEntry);
        DeleteAliasEntry(pAliasEntry);
    }

    DPRINT("Done %lu\n", dwError);

    return dwError;
}


DWORD
WINAPI
ShowAliasCommand(
    LPCWSTR pwszMachine,
    LPWSTR *argv,
    DWORD dwCurrentIndex,
    DWORD dwArgCount,
    DWORD dwFlags,
    LPCVOID pvData,
    BOOL *pbDone)
{
    DPRINT("ShowAliasCommand()\n");

    ShowAliases();

    return ERROR_SUCCESS;
}


DWORD
WINAPI
UnaliasCommand(
    LPCWSTR pwszMachine,
    LPWSTR *argv,
    DWORD dwCurrentIndex,
    DWORD dwArgCount,
    DWORD dwFlags,
    LPCVOID pvData,
    BOOL *pbDone)
{
    PALIAS_ENTRY pAliasEntry = NULL;

    DPRINT("UnaliasCommand()\n");

    if (dwArgCount - dwCurrentIndex != 1)
        return ERROR_INVALID_SYNTAX;

    DPRINT("Alias %S\n", argv[dwCurrentIndex]);

    pAliasEntry = AliasListHead;
    while (pAliasEntry)
    {
        if (wcscmp(pAliasEntry->pszAliasName, argv[dwCurrentIndex]) == 0)
        {
            DPRINT("Alias found %S\n", argv[dwCurrentIndex]);

            UnlinkAliasEntry(pAliasEntry);
            DeleteAliasEntry(pAliasEntry);

            return ERROR_OKAY;
        }

        pAliasEntry = pAliasEntry->pNext;
    }

    ConResPrintf(StdOut, IDS_ALIAS_NOT_FOUND, argv[dwCurrentIndex]);

    return ERROR_SUCCESS;
}
