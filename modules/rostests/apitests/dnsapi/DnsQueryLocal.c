/*
 * PROJECT:     ReactOS API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check cached DNS replies against the requested record type
 * COPYRIGHT:   Copyright 2026 YourName <your_email@reactos.org>
 */

#include <winsock2.h>
#include <windns.h>
#include <stdio.h>
#include <apitest.h>

static BOOL
CacheMiss(DNS_STATUS Status)
{
    return Status == DNS_INFO_NO_RECORDS || Status == DNS_ERROR_RCODE_NAME_ERROR ||
           Status == DNS_ERROR_RECORD_DOES_NOT_EXIST;
}

static void
TestCacheRecordType(void)
{
    PDNS_RECORD Records = NULL, Record;
    DNS_STATUS Status;

    /* The default hosts file supplies a cached A record without a network query. */
    Status = DnsQuery_W(L"localhost", DNS_TYPE_A, DNS_QUERY_NO_WIRE_QUERY, NULL,
                        &Records, NULL);
    if (CacheMiss(Status))
    {
        skip("No cached localhost A record\n");
        if (Records)
            DnsRecordListFree(Records, DnsFreeRecordList);
        return;
    }

    ok(Status == ERROR_SUCCESS, "Cache-only localhost A returned %lu\n", Status);
    for (Record = Records; Record && Record->wType != DNS_TYPE_A; Record = Record->pNext)
        ;
    ok(Record != NULL, "Missing localhost A record\n");
    if (Records)
        DnsRecordListFree(Records, DnsFreeRecordList);

    Records = NULL;
    Status = DnsQuery_W(L"localhost", DNS_TYPE_MX, DNS_QUERY_NO_WIRE_QUERY, NULL,
                        &Records, NULL);
    if (Status == ERROR_SUCCESS)
    {
        /* A genuine MX answer may include additional address records. */
        for (Record = Records; Record && Record->wType != DNS_TYPE_MX; Record = Record->pNext)
            ;
        ok(Record != NULL, "Cache-only localhost MX succeeded without an MX record\n");
    }
    else
    {
        /* Server 2003 can reject the single-label MX name before a cache lookup. */
        ok(CacheMiss(Status) || Status == DNS_ERROR_NO_DNS_SERVERS ||
           Status == ERROR_INVALID_NAME,
           "Cache-only localhost MX returned %lu\n", Status);
        ok(!Records, "Unexpected records after a cache miss\n");
    }
    if (Records)
        DnsRecordListFree(Records, DnsFreeRecordList);
}

START_TEST(DnsQueryLocal)
{
    PDNS_RECORD Records = NULL;
    DNS_STATUS Status;
    CHAR Name[64];

    /* An IPv4 literal should resolve without a configured server or a cache entry. */
    Status = DnsQuery_A("192.0.2.30", DNS_TYPE_A, DNS_QUERY_NO_WIRE_QUERY, NULL,
                        &Records, NULL);
    ok(Status == ERROR_SUCCESS, "IPv4 literal query returned %lu\n", Status);
    ok(Records != NULL, "Missing IPv4 literal record\n");
    if (Records)
    {
        ok(Records->wType == DNS_TYPE_A, "Unexpected type %u\n", Records->wType);
        ok(Records->wDataLength == sizeof(DNS_A_DATA), "Length %u\n", Records->wDataLength);
        ok(Records->Data.A.IpAddress == inet_addr("192.0.2.30"),
           "Wrong IPv4 address %#lx\n", Records->Data.A.IpAddress);
        ok(!Records->pNext, "Unexpected additional records\n");
        DnsRecordListFree(Records, DnsFreeRecordList);
    }

    /* Exercise the resolver cache without relying on any particular upstream server. */
    sprintf(Name, "cache-%lu-%lu.test.", GetCurrentProcessId(), GetTickCount());
    Records = NULL;
    Status = DnsQuery_A(Name, DNS_TYPE_A, DNS_QUERY_NO_WIRE_QUERY, NULL, &Records, NULL);
    ok(CacheMiss(Status) || Status == DNS_ERROR_NO_DNS_SERVERS,
       "Cache-only query returned %lu\n", Status);
    ok(!Records, "Unexpected answer for %s\n", Name);
    if (Records)
        DnsRecordListFree(Records, DnsFreeRecordList);

    TestCacheRecordType();
}
