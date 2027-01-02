/*
 * PROJECT:     ReactOS API Tests
 * LICENSE:     GPL-2.0-or-later
 * PURPOSE:     Use the adapter map from GetInterfaceInfo to release and renew a DHCP lease
 * COPYRIGHT:   Copyright 2026 Samuel Serapion
 */

#include <apitest.h>
#include <iphlpapi.h>

/* The opt-in fixture has one DHCP adapter and reoffers the same address. */
static BOOL
WaitForLease(PIP_ADAPTER_INFO Adapter, DWORD Index, PCSTR Address, BOOL Present)
{
    DWORD Start = GetTickCount(), Error;
    ULONG Size;

    do
    {
        Size = sizeof(*Adapter);
        Error = GetAdaptersInfo(Adapter, &Size);
        if (Error == NO_ERROR && !Adapter->Next && Adapter->DhcpEnabled &&
            Adapter->Index == Index &&
            ((strcmp(Adapter->IpAddressList.IpAddress.String, Address) == 0) == Present))
            return TRUE;
        Sleep(250);
    } while (GetTickCount() - Start < (Present ? 20000 : 5000));

    trace("GetAdaptersInfo returned %lu, expected %s %s\n",
          Error, Address, Present ? "present" : "absent");
    return FALSE;
}

static void
TestLease(PIP_ADAPTER_INDEX_MAP Map, PCSTR Address)
{
    IP_ADAPTER_INFO Adapter;
    DWORD Error;

    if (!strcmp(Address, "0.0.0.0") || !WaitForLease(&Adapter, Map->Index, Address, TRUE))
    {
        ok(0, "Expected a single DHCP adapter with lease %s\n", Address);
        return;
    }

    trace("Adapter %lu: %s\n", Map->Index, wine_dbgstr_w(Map->Name));
    Error = IpReleaseAddress(Map);
    ok(Error == NO_ERROR, "IpReleaseAddress returned %lu\n", Error);
    if (Error == NO_ERROR)
    {
        BOOL Released = WaitForLease(&Adapter, Map->Index, Address, FALSE);
        ok(Released, "Lease remained active\n");
        if (Released)
        {
            /* A repeated release must leave the DHCP client available for renewal. */
            Error = IpReleaseAddress(Map);
            trace("Repeated IpReleaseAddress returned %lu\n", Error);
            ok(WaitForLease(&Adapter, Map->Index, Address, FALSE), "Lease reappeared\n");
        }
    }

    Error = IpRenewAddress(Map);
    ok(Error == NO_ERROR, "IpRenewAddress returned %lu\n", Error);
    if (Error == NO_ERROR)
        ok(WaitForLease(&Adapter, Map->Index, Address, TRUE), "Lease was not restored\n");
}

START_TEST(IpReleaseAddress)
{
    char **Argv;
    int Argc = winetest_get_mainargs(&Argv);
    PIP_INTERFACE_INFO Info;
    ULONG Size = 0;
    DWORD Error;

    Error = GetInterfaceInfo(NULL, &Size);
    if (Error == ERROR_NO_DATA && Argc == 2)
    {
        skip("No IPv4 adapter available\n");
        return;
    }
    ok(Error == ERROR_INSUFFICIENT_BUFFER, "GetInterfaceInfo returned %lu\n", Error);
    if (Error != ERROR_INSUFFICIENT_BUFFER)
        return;

    Info = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Size);
    ok(Info != NULL, "Unable to allocate adapter map\n");
    if (!Info)
        return;

    Error = GetInterfaceInfo(Info, &Size);
    ok(Error == NO_ERROR, "GetInterfaceInfo returned %lu\n", Error);
    if (Error == NO_ERROR)
    {
        if (Argc == 2)
            skip("Use --cycle <leased IPv4> only in an isolated disposable DHCP guest\n");
        else if (Argc == 4 && !strcmp(Argv[2], "--cycle") && Info->NumAdapters == 1)
            TestLease(&Info->Adapter[0], Argv[3]);
        else
            ok(0, "Expected --cycle <leased IPv4> and exactly one adapter\n");
    }
    HeapFree(GetProcessHeap(), 0, Info);
}
