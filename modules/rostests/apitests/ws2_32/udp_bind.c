/*
 * PROJECT:     ReactOS API tests
 * LICENSE:     GPL-2.0-or-later
 * PURPOSE:     UDP port reservations on distinct local IPv4 addresses
 * COPYRIGHT:   Copyright 2026 Samuel Serapion
 */

#include "ws2_32.h"
#include <iphlpapi.h>

static SOCKET
BindUdp(SOCKADDR_IN *Address, BOOL Reuse, int ExpectedError)
{
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    SOCKADDR_IN Actual;
    int Length = sizeof(Actual), Ret, Error;

    ok(s != INVALID_SOCKET, "socket failed: %d\n", WSAGetLastError());
    if (s == INVALID_SOCKET)
        return s;

    if (Reuse)
    {
        Ret = setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (char *)&Reuse, sizeof(Reuse));
        ok(!Ret, "SO_REUSEADDR failed: %d\n", WSAGetLastError());
    }
    Ret = bind(s, (SOCKADDR *)Address, sizeof(*Address));
    Error = Ret ? WSAGetLastError() : 0;
    ok(Error == ExpectedError, "bind %08lx:%u returned error %d, expected %d\n",
       ntohl(Address->sin_addr.s_addr), ntohs(Address->sin_port), Error, ExpectedError);
    if (!Ret && !ExpectedError)
    {
        Ret = getsockname(s, (SOCKADDR *)&Actual, &Length);
        ok(!Ret, "getsockname failed: %d\n", WSAGetLastError());
        if (!Ret)
        {
            ok(Actual.sin_addr.s_addr == Address->sin_addr.s_addr, "Wrong local address\n");
            ok(Actual.sin_port && (!Address->sin_port || Actual.sin_port == Address->sin_port),
               "Unexpected port %u\n", ntohs(Actual.sin_port));
            Address->sin_port = Actual.sin_port;
            return s;
        }
    }
    closesocket(s);
    return INVALID_SOCKET;
}

static void
CheckDelivery(SOCKET Target, SOCKET Other, const SOCKADDR_IN *Address)
{
    struct timeval Timeout = {2, 0};
    fd_set Read;
    ULONG Value;
    int Ret;

    Ret = sendto(Target, (const char *)&Address->sin_addr, sizeof(Value), 0,
                 (const SOCKADDR *)Address, sizeof(*Address));
    ok(Ret == sizeof(Value), "sendto failed: %d\n", WSAGetLastError());
    if (Ret != sizeof(Value))
        return;
    FD_ZERO(&Read);
    FD_SET(Target, &Read);
    FD_SET(Other, &Read);
    Ret = select(0, &Read, NULL, NULL, &Timeout);
    ok(Ret == 1 && FD_ISSET(Target, &Read), "Unexpected receivers for %08lx, select %d\n",
       ntohl(Address->sin_addr.s_addr), Ret);
    if (Ret > 0 && FD_ISSET(Target, &Read))
    {
        Ret = recv(Target, (char *)&Value, sizeof(Value), 0);
        ok(Ret == sizeof(Value) && Value == Address->sin_addr.s_addr, "Wrong datagram\n");
    }
}

static void
TestPair(ULONG First, ULONG Second, BOOL Reuse)
{
    SOCKADDR_IN A = {AF_INET}, B = {AF_INET}, Any = {AF_INET};
    SOCKET Left, Right, Other;

    A.sin_addr.s_addr = First;
    B.sin_addr.s_addr = Second;
    Left = BindUdp(&A, Reuse, 0);
    if (Left == INVALID_SOCKET)
        return;
    B.sin_port = A.sin_port;
    Right = BindUdp(&B, Reuse, 0);
    if (Right != INVALID_SOCKET)
    {
        CheckDelivery(Left, Right, &A);
        CheckDelivery(Right, Left, &B);
        closesocket(Left);
        BindUdp(&B, FALSE, WSAEADDRINUSE);
        Other = BindUdp(&Any, FALSE, 0);
        if (Other != INVALID_SOCKET)
        {
            ok(Any.sin_port != B.sin_port, "Automatic bind reused a live port\n");
            closesocket(Other);
        }
        Left = BindUdp(&A, FALSE, 0);
        if (Left != INVALID_SOCKET)
            CheckDelivery(Right, Left, &B);
        closesocket(Right);
    }
    if (Left != INVALID_SOCKET)
        closesocket(Left);

    /* The last close must release the port for a new wildcard listener. */
    Any.sin_port = B.sin_port;
    Other = BindUdp(&Any, FALSE, 0);
    if (Other != INVALID_SOCKET)
        closesocket(Other);
}

START_TEST(udp_bind)
{
    WSADATA Data;
    PMIB_IPADDRTABLE Table;
    DWORD Size = 0, i;
    ULONG First = 0, Second = htonl(INADDR_LOOPBACK);
    SOCKADDR_IN Any = {AF_INET};
    SOCKET s;
    int Ret = WSAStartup(MAKEWORD(2, 2), &Data);

    ok(!Ret, "WSAStartup failed: %d\n", Ret);
    if (Ret)
        return;
    s = BindUdp(&Any, FALSE, 0);
    if (s != INVALID_SOCKET)
    {
        BindUdp(&Any, FALSE, WSAEADDRINUSE);
        closesocket(s);
    }

    if (GetIpAddrTable(NULL, &Size, FALSE) == ERROR_INSUFFICIENT_BUFFER)
    {
        Table = HeapAlloc(GetProcessHeap(), 0, Size);
        if (Table && GetIpAddrTable(Table, &Size, FALSE) == NO_ERROR)
        {
            for (i = 0; i < Table->dwNumEntries; ++i)
            {
                ULONG Address = Table->table[i].dwAddr;
                if (!Address || Address == First || (ntohl(Address) >> 24) == 127)
                    continue;
                if (!First)
                    First = Address;
                else
                {
                    Second = Address;
                    break;
                }
            }
        }
        if (Table)
            HeapFree(GetProcessHeap(), 0, Table);
    }
    if (First)
    {
        trace("Local addresses %08lx and %08lx\n", ntohl(First), ntohl(Second));
        TestPair(First, Second, FALSE);
        TestPair(Second, First, FALSE);
        TestPair(First, Second, TRUE);
    }
    else
        skip("A configured IPv4 adapter is required for distinct local addresses\n");
    WSACleanup();
}
