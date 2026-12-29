/*
 * PROJECT:     ReactOS API tests
 * LICENSE:     GPL-2.0-or-later
 * PURPOSE:     IPv4 local delivery on an isolated Ethernet segment
 * COPYRIGHT:   Copyright 2026 Samuel Serapion
 */

#include "ws2_32.h"

/*
 * The peer receives a UDP cookie and sends ICMP Echo requests to the
 * sender's MAC. It brackets five nonlocal unicast probes with two local
 * controls, all carrying the cookie. It returns the four cookie bytes
 * followed by the local and nonlocal reply counts (one byte each).
 */
START_TEST(ipv4_local)
{
    WSADATA Data;
    SOCKET s;
    SOCKADDR_IN Peer = {AF_INET}, From = {0};
    int Ret, Length = sizeof(From);
    char **Argv, *End;
    int Argc = winetest_get_mainargs(&Argv);
    ULONG Port, Cookie = GetTickCount();
    BYTE Reply[6];
    struct timeval Timeout = {5, 0};
    fd_set Read;

    if (Argc == 2)
    {
        skip("Run ipv4_local <peer IPv4> <port> on an isolated network\n");
        return;
    }
    if (Argc != 4)
    {
        ok(0, "Expected ipv4_local <peer IPv4> <port>\n");
        return;
    }

    Ret = WSAStartup(MAKEWORD(2, 2), &Data);
    ok(!Ret, "WSAStartup returned %d\n", Ret);
    if (Ret)
        return;

    Peer.sin_addr.s_addr = inet_addr(Argv[2]);
    Port = strtoul(Argv[3], &End, 10);
    if (!Peer.sin_addr.s_addr || Peer.sin_addr.s_addr == INADDR_NONE || !Port ||
        Port > 65535 || *End)
    {
        ok(0, "Invalid peer address or port\n");
        goto Cleanup;
    }
    Peer.sin_port = htons((USHORT)Port);

    s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    ok(s != INVALID_SOCKET, "socket failed, error %d\n", WSAGetLastError());
    if (s == INVALID_SOCKET)
        goto Cleanup;
    Ret = sendto(s, (char *)&Cookie, sizeof(Cookie), 0, (SOCKADDR *)&Peer, sizeof(Peer));
    ok(Ret == sizeof(Cookie), "sendto returned %d, error %d\n", Ret, WSAGetLastError());
    if (Ret != sizeof(Cookie))
        goto Close;
    FD_ZERO(&Read);
    FD_SET(s, &Read);
    Ret = select(0, &Read, NULL, NULL, &Timeout);
    ok(Ret == 1, "Missing peer report, select returned %d\n", Ret);
    if (Ret != 1)
        goto Close;

    Ret = recvfrom(s, (char *)Reply, sizeof(Reply), 0, (SOCKADDR *)&From, &Length);
    ok(Ret == sizeof(Reply), "recvfrom returned %d, error %d\n", Ret, WSAGetLastError());
    if (Ret == sizeof(Reply))
    {
        ok(From.sin_addr.s_addr == Peer.sin_addr.s_addr && From.sin_port == Peer.sin_port,
           "Unexpected UDP peer\n");
        ok(!memcmp(Reply, &Cookie, sizeof(Cookie)), "Wrong probe cookie\n");
        ok(Reply[4] == 2, "Expected both local replies, got %u\n", Reply[4]);
        ok(Reply[5] == 0, "Replied to %u nonlocal Echo requests\n", Reply[5]);
    }
Close:
    closesocket(s);
Cleanup:
    WSACleanup();
}
