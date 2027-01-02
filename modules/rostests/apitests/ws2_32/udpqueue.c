/*
 * PROJECT:     ReactOS API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check UDP reception after draining a full receive queue
 * COPYRIGHT:   Copyright 2026 Samuel Serapion <samcharly@hotmail.com>
 */

#include "ws2_32.h"

static BOOL
WaitReadable(SOCKET Socket, const char *What)
{
    struct timeval Timeout = {2, 0};
    fd_set Readable;
    int Ret;

    FD_ZERO(&Readable);
    FD_SET(Socket, &Readable);
    Ret = select(0, &Readable, NULL, NULL, &Timeout);
    ok(Ret == 1, "%s: select returned %d\n", What, Ret);
    return Ret == 1;
}

static void
TestQueue(int Window, int Size, int Count, BOOL Peek, BOOL Pending)
{
    static char Data[8192], Buffer[8193];
    SOCKADDR_IN Address = {0}, Source;
    SOCKET Sender, Receiver;
    int Length = sizeof(Address), FromLength = sizeof(Source);
    int Ret, Error, i;
    ULONG NonBlocking = 1, Available = 0;
    DWORD Bytes, Flags = 0, Start;
    WSABUF Buf = {sizeof(Buffer), Buffer};
    static WSAOVERLAPPED Overlapped;
    BOOL InFlight = FALSE;

    trace("window %d, %d x %d bytes, peek %d, pending %d\n",
          Window, Count, Size, Peek, Pending);
    Sender = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    Receiver = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    Address.sin_family = AF_INET;
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (Sender == INVALID_SOCKET || Receiver == INVALID_SOCKET ||
        setsockopt(Receiver, SOL_SOCKET, SO_RCVBUF, (char *)&Window, sizeof(Window)) ||
        bind(Receiver, (SOCKADDR *)&Address, Length) ||
        getsockname(Receiver, (SOCKADDR *)&Address, &Length) ||
        ioctlsocket(Receiver, FIONBIO, &NonBlocking))
    {
        ok(0, "Socket setup failed: %d\n", WSAGetLastError());
        goto done;
    }

    if (Pending)
    {
        ZeroMemory(&Overlapped, sizeof(Overlapped));
        Overlapped.hEvent = WSACreateEvent();
        ok(Overlapped.hEvent != NULL, "WSACreateEvent failed: %d\n", WSAGetLastError());
        if (!Overlapped.hEvent)
            goto done;

        Ret = WSARecvFrom(Receiver, &Buf, 1, NULL, &Flags, NULL, NULL, &Overlapped, NULL);
        Error = WSAGetLastError();
        InFlight = Ret == SOCKET_ERROR && Error == WSA_IO_PENDING;
        ok(InFlight, "Expected a pending receive, got %d, error %d\n", Ret, Error);
        if (!InFlight)
            goto done;
    }

    for (i = 0; i < Count; i++)
    {
        memset(Data, 'A' + i, Size);
        Ret = sendto(Sender, Data, Size, 0, (SOCKADDR *)&Address, Length);
        ok(Ret == Size, "sendto returned %d, expected %d\n", Ret, Size);
        if (Ret != Size)
            goto done;
    }

    if (Count > 1)
    {
        /* Wait for both datagrams to be queued before consuming either. */
        Start = GetTickCount();
        do
        {
            Ret = ioctlsocket(Receiver, FIONREAD, &Available);
            if (Ret || Available == Count * Size)
                break;
            Sleep(10);
        } while (GetTickCount() - Start < 2000);
        ok(!Ret && Available == Count * Size, "FIONREAD returned %d, %lu bytes\n",
           Ret, Available);
    }

    for (i = 0; i < Count; i++)
    {
        if (Pending)
        {
            Ret = WaitForSingleObject(Overlapped.hEvent, 2000);
            ok(Ret == WAIT_OBJECT_0, "Receive wait returned %d\n", Ret);
            if (Ret != WAIT_OBJECT_0)
                goto done;
            InFlight = FALSE;
            Ret = WSAGetOverlappedResult(Receiver, &Overlapped, &Bytes, FALSE, &Flags);
            ok(Ret, "WSAGetOverlappedResult failed: %d\n", WSAGetLastError());
            if (!Ret)
                goto done;
            Ret = Bytes;
        }
        else
        {
            if (!WaitReadable(Receiver, "data"))
                goto done;
            if (Peek)
            {
                Ret = recv(Receiver, Buffer, sizeof(Buffer), MSG_PEEK);
                ok(Ret == Size, "MSG_PEEK returned %d, expected %d\n", Ret, Size);
            }
            if (Count > 1)
                Ret = recv(Receiver, Buffer, sizeof(Buffer), 0);
            else
                Ret = recvfrom(Receiver, Buffer, sizeof(Buffer), 0,
                               (SOCKADDR *)&Source, &FromLength);
        }
        memset(Data, 'A' + i, Size);
        ok(Ret == Size && !memcmp(Data, Buffer, Size),
           "Datagram %d: got %d bytes, expected %d with matching data\n", i, Ret, Size);
        if (Ret != Size)
            goto done;
    }

    /* Send only after the queue has been drained. */
    Ret = sendto(Sender, "!", 1, 0, (SOCKADDR *)&Address, Length);
    ok(Ret == 1, "Marker send returned %d\n", Ret);
    if (Ret == 1 && WaitReadable(Receiver, "marker"))
    {
        Ret = recv(Receiver, Buffer, sizeof(Buffer), 0);
        ok(Ret == 1 && Buffer[0] == '!', "Unexpected marker, got %d bytes\n", Ret);
    }

done:
    if (Receiver != INVALID_SOCKET)
        closesocket(Receiver);
    if (Sender != INVALID_SOCKET)
        closesocket(Sender);
    if (InFlight)
        WaitForSingleObject(Overlapped.hEvent, 2000);
    if (Pending && Overlapped.hEvent)
        WSACloseEvent(Overlapped.hEvent);
}

START_TEST(udpqueue)
{
    WSADATA Data;
    int Ret = WSAStartup(MAKEWORD(2, 2), &Data);

    ok(!Ret, "WSAStartup returned %d\n", Ret);
    if (Ret)
        return;

    TestQueue(8192, 8191, 1, FALSE, FALSE);
    TestQueue(8192, 8192, 1, FALSE, FALSE);
    TestQueue(8192, 4096, 2, FALSE, FALSE);
    TestQueue(4096, 4096, 1, TRUE, FALSE);
    TestQueue(8192, 8192, 1, FALSE, TRUE);
    WSACleanup();
}
