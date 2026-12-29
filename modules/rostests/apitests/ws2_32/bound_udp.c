/*
 * PROJECT:     ReactOS API tests
 * LICENSE:     GPL-2.0-or-later
 * PURPOSE:     IPv4 UDP delivery from a socket bound to a local address
 * COPYRIGHT:   Copyright 2026 Samuel Serapion
 */

#include "ws2_32.h"

/* Port zero selects a local self-send. A separate echo peer is required to
 * exercise neighbor selection, since local delivery never reaches the wire. */
static void
TestDelivery(ULONG Local, ULONG Destination, USHORT Port)
{
    SOCKET Socket;
    SOCKADDR_IN Source = {0}, Peer = {0}, From;
    int Length = sizeof(Source), Ret;
    struct timeval Timeout = {3, 0};
    fd_set Read;
    ULONG Message[2], Reply[2];

    Socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    ok(Socket != INVALID_SOCKET, "socket failed, error %d\n", WSAGetLastError());
    if (Socket == INVALID_SOCKET)
        return;

    Source.sin_family = AF_INET;
    Source.sin_addr.s_addr = Local;
    Ret = bind(Socket, (SOCKADDR *)&Source, sizeof(Source));
    ok(!Ret, "bind failed, error %d\n", WSAGetLastError());
    if (Ret)
        goto Done;

    Ret = getsockname(Socket, (SOCKADDR *)&Source, &Length);
    ok(!Ret, "getsockname failed, error %d\n", WSAGetLastError());
    if (Ret)
        goto Done;
    ok(Source.sin_port != 0, "Missing local port\n");
    ok(Source.sin_addr.s_addr == Local, "Unexpected bound address %08lx\n",
       ntohl(Source.sin_addr.s_addr));

    Peer.sin_family = AF_INET;
    Peer.sin_addr.s_addr = Destination;
    Peer.sin_port = Port ? htons(Port) : Source.sin_port;
    Message[0] = Local;
    Message[1] = GetTickCount();
    trace("UDP %08lx:%u -> %08lx:%u\n", ntohl(Local), ntohs(Source.sin_port),
          ntohl(Destination), ntohs(Peer.sin_port));
    Ret = sendto(Socket, (char *)Message, sizeof(Message), 0, (SOCKADDR *)&Peer, sizeof(Peer));
    ok(Ret == sizeof(Message), "sendto returned %d, error %d\n", Ret, WSAGetLastError());
    if (Ret != sizeof(Message))
        goto Done;

    FD_ZERO(&Read);
    FD_SET(Socket, &Read);
    Ret = select(0, &Read, NULL, NULL, &Timeout);
    ok(Ret == 1, "No UDP reply for %08lx -> %08lx, select returned %d\n",
       ntohl(Local), ntohl(Destination), Ret);
    if (Ret != 1)
        goto Done;

    Length = sizeof(From);
    Ret = recvfrom(Socket, (char *)Reply, sizeof(Reply), 0, (SOCKADDR *)&From, &Length);
    ok(Ret == sizeof(Reply), "recvfrom returned %d, error %d\n", Ret, WSAGetLastError());
    if (Ret == sizeof(Reply))
    {
        ok(!memcmp(Message, Reply, sizeof(Reply)), "Incorrect echo payload\n");
        ok(Length == sizeof(From) && From.sin_family == AF_INET &&
           From.sin_addr.s_addr == Destination && From.sin_port == Peer.sin_port,
           "Unexpected UDP echo source\n");
    }

Done:
    closesocket(Socket);
}

START_TEST(bound_udp)
{
    WSADATA Data;
    char **Argv, *End;
    int Argc = winetest_get_mainargs(&Argv);
    ULONG Local, Peer, Port;
    int Ret = WSAStartup(MAKEWORD(2, 2), &Data);

    ok(!Ret, "WSAStartup returned %d\n", Ret);
    if (Ret)
        return;

    TestDelivery(htonl(INADDR_LOOPBACK), htonl(INADDR_LOOPBACK), 0);
    if (Argc == 2)
    {
        skip("For remote delivery run bound_udp <local IPv4> <echo IPv4> <port>\n");
    }
    else if (Argc == 5)
    {
        Local = inet_addr(Argv[2]);
        Peer = inet_addr(Argv[3]);
        Port = strtoul(Argv[4], &End, 10);
        if (!Local || Local == INADDR_NONE || !Peer || Peer == INADDR_NONE ||
            Peer == Local || !Port || Port > 65535 || *End)
        {
            ok(0, "Invalid local address, peer or UDP port\n");
        }
        else
        {
            TestDelivery(Local, Local, 0);
            TestDelivery(INADDR_ANY, Peer, (USHORT)Port);
            TestDelivery(Local, Peer, (USHORT)Port);
        }
    }
    else
    {
        ok(0, "Expected bound_udp <local IPv4> <echo IPv4> <port>\n");
    }
    WSACleanup();
}
