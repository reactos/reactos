/*
 * PROJECT:     ReactOS API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test zero-length UDP datagrams
 * COPYRIGHT:   Copyright 2026 Samuel Serapion <samcharly@hotmail.com>
 */

#include "ws2_32.h"

static BOOL
WaitReadable(SOCKET Socket)
{
    struct timeval Timeout = {2, 0};
    fd_set Set;
    int Ret;

    FD_ZERO(&Set);
    FD_SET(Socket, &Set);
    Ret = select(0, &Set, NULL, NULL, &Timeout);
    ok(Ret == 1, "Expected a readable socket, select returned %d\n", Ret);
    return Ret == 1;
}

static void
CheckAvailable(SOCKET Socket, ULONG Expected)
{
    ULONG Available = ~0UL;
    int Ret = ioctlsocket(Socket, FIONREAD, &Available);
    ok(!Ret && Available == Expected, "FIONREAD returned %d, got %lu, expected %lu\n",
       Ret, Available, Expected);
}

static void
TestEmptyDatagram(BOOL Pending)
{
    SOCKADDR_IN Address = {0}, Local;
    static SOCKADDR_IN Source;
    static WSAOVERLAPPED Overlapped;
    static int FromLength;
    static char Data;
    WSABUF Buffer = {1, &Data};
    DWORD Flags = 0, Bytes = ~0UL;
    ULONG NonBlocking = 1;
    int Length = sizeof(Address), Ret, Error, i;
    SOCKET Sender, Receiver;
    BOOL InFlight = FALSE;

    trace("%s receive\n", Pending ? "Pending" : "Queued");
    Sender = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    Receiver = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    Address.sin_family = AF_INET;
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (Sender == INVALID_SOCKET || Receiver == INVALID_SOCKET ||
        bind(Sender, (SOCKADDR *)&Address, Length) ||
        getsockname(Sender, (SOCKADDR *)&Local, &Length) ||
        bind(Receiver, (SOCKADDR *)&Address, Length) ||
        getsockname(Receiver, (SOCKADDR *)&Address, &Length) ||
        ioctlsocket(Receiver, FIONBIO, &NonBlocking))
    {
        ok(0, "Socket setup failed: %d\n", WSAGetLastError());
        goto done;
    }

    Data = '?';
    FromLength = sizeof(Source);
    ZeroMemory(&Source, sizeof(Source));
    if (Pending)
    {
        Ret = connect(Sender, (SOCKADDR *)&Address, Length);
        ok(!Ret, "connect failed: %d\n", WSAGetLastError());
        if (Ret)
            goto done;
        Overlapped.hEvent = WSACreateEvent();
        ok(Overlapped.hEvent != NULL, "WSACreateEvent failed: %d\n", WSAGetLastError());
        if (!Overlapped.hEvent)
            goto done;
        Ret = WSARecvFrom(Receiver, &Buffer, 1, NULL, &Flags, (SOCKADDR *)&Source,
                          &FromLength, &Overlapped, NULL);
        Error = WSAGetLastError();
        InFlight = Ret == SOCKET_ERROR && Error == WSA_IO_PENDING;
        ok(InFlight, "Expected WSA_IO_PENDING, got %d, error %d\n", Ret, Error);
        if (!InFlight)
            goto done;

        Ret = send(Sender, "", 0, 0);
        ok(Ret == 0, "send returned %d\n", Ret);
        if (Ret)
            goto done;
        Ret = WaitForSingleObject(Overlapped.hEvent, 2000);
        ok(Ret == WAIT_OBJECT_0, "Receive wait returned %d\n", Ret);
        if (Ret != WAIT_OBJECT_0)
            goto done;
        InFlight = FALSE;
        Ret = WSAGetOverlappedResult(Receiver, &Overlapped, &Bytes, FALSE, &Flags);
        ok(Ret && !Bytes, "WSAGetOverlappedResult returned %d, %lu bytes\n", Ret, Bytes);
    }
    else
    {
        Ret = sendto(Sender, "", 0, 0, (SOCKADDR *)&Address, Length);
        ok(Ret == 0, "sendto returned %d\n", Ret);
        if (Ret || !WaitReadable(Receiver))
            goto done;

        /* An empty datagram contributes one byte until it is consumed. */
        for (i = 0; i < 2; ++i)
        {
            CheckAvailable(Receiver, 1);
            Ret = recv(Receiver, &Data, 1, MSG_PEEK);
            ok(!Ret && Data == '?', "MSG_PEEK returned %d, data %d\n", Ret, Data);
        }
        Ret = recvfrom(Receiver, &Data, 1, 0, (SOCKADDR *)&Source, &FromLength);
        ok(Ret == 0, "recvfrom returned %d\n", Ret);
    }
    ok(Data == '?', "Empty datagram overwrote the receive buffer\n");
    ok(FromLength == sizeof(Source) && Source.sin_family == AF_INET &&
       Source.sin_addr.s_addr == Local.sin_addr.s_addr && Source.sin_port == Local.sin_port,
       "Unexpected source %08lx:%u, length %d\n", ntohl(Source.sin_addr.s_addr),
       ntohs(Source.sin_port), FromLength);
    CheckAvailable(Receiver, 0);

    Ret = Pending ? send(Sender, "!", 1, 0) :
                    sendto(Sender, "!", 1, 0, (SOCKADDR *)&Address, Length);
    ok(Ret == 1, "Marker send returned %d\n", Ret);
    if (Ret == 1 && WaitReadable(Receiver))
    {
        Ret = recv(Receiver, &Data, 1, 0);
        ok(Ret == 1 && Data == '!', "Marker recv returned %d, data %d\n", Ret, Data);
    }

done:
    if (Receiver != INVALID_SOCKET)
        closesocket(Receiver);
    if (Sender != INVALID_SOCKET)
        closesocket(Sender);
    if (InFlight)
        WaitForSingleObject(Overlapped.hEvent, 2000);
    if (Overlapped.hEvent)
        WSACloseEvent(Overlapped.hEvent);
}

START_TEST(emptyudp)
{
    WSADATA Data;
    int Ret = WSAStartup(MAKEWORD(2, 2), &Data);

    ok(!Ret, "WSAStartup failed: %d\n", Ret);
    if (Ret)
        return;
    TestEmptyDatagram(FALSE);
    TestEmptyDatagram(TRUE);
    WSACleanup();
}
