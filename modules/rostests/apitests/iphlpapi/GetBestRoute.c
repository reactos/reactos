/*
 * PROJECT:     ReactOS API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for GetBestRoute and GetBestInterface
 * COPYRIGHT:   Copyright 2026 Samuel Serapion <samcharly@hotmail.com>
 */

#include <apitest.h>

#define WIN32_NO_STATUS
#include <winsock2.h>
#include <iphlpapi.h>

static VOID
CheckRoute(DWORD Address, DWORD Expected)
{
    MIB_IPFORWARDROW Route;
    DWORD Index = 0xdeadbeef;
    DWORD RouteError, IfError;

    RouteError = GetBestRoute(Address, 0, &Route);
    IfError = GetBestInterface(Address, &Index);
    ok(RouteError == Expected, "GetBestRoute returned %lu, expected %lu\n", RouteError, Expected);
    ok(IfError == Expected, "GetBestInterface returned %lu, expected %lu\n", IfError, Expected);

    if (Expected == NO_ERROR && RouteError == NO_ERROR && IfError == NO_ERROR)
    {
        ok((Address & Route.dwForwardMask) == (Route.dwForwardDest & Route.dwForwardMask),
           "Route %#lx mask %#lx does not cover %#lx\n",
           Route.dwForwardDest, Route.dwForwardMask, Address);
        ok_hex(Index, Route.dwForwardIfIndex);
    }
    else if (IfError == ERROR_CAN_NOT_COMPLETE)
    {
        ok_hex(Index, 0xdeadbeef);
    }
}

START_TEST(GetBestRoute)
{
    PMIB_IPFORWARDTABLE Table;
    DWORD Size = 0, Error, i;
    DWORD Address = inet_addr("203.0.113.7");
    DWORD Expected = ERROR_CAN_NOT_COMPLETE;

    CheckRoute(htonl(INADDR_LOOPBACK), NO_ERROR);

    Error = GetIpForwardTable(NULL, &Size, FALSE);
    if (Error != ERROR_INSUFFICIENT_BUFFER)
    {
        skip("Cannot get routing table size, error %lu\n", Error);
        return;
    }

    Table = HeapAlloc(GetProcessHeap(), 0, Size);
    if (!Table)
    {
        skip("Cannot allocate routing table\n");
        return;
    }

    Error = GetIpForwardTable(Table, &Size, FALSE);
    if (Error != NO_ERROR)
    {
        HeapFree(GetProcessHeap(), 0, Table);
        skip("Cannot read routing table, error %lu\n", Error);
        return;
    }

    /* A default or more specific route may cover this documentation address. */
    for (i = 0; i < Table->dwNumEntries; i++)
    {
        PMIB_IPFORWARDROW Row = &Table->table[i];

        if (Row->dwForwardType != MIB_IPROUTE_TYPE_INVALID &&
            (Address & Row->dwForwardMask) == (Row->dwForwardDest & Row->dwForwardMask))
        {
            Expected = NO_ERROR;
            break;
        }
    }
    HeapFree(GetProcessHeap(), 0, Table);

    trace("203.0.113.7: %s route found\n", Expected == NO_ERROR ? "matching" : "no");
    CheckRoute(Address, Expected);
}
