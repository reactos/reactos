/*
 * PROJECT:     ReactOS API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test UDP receive shutdown
 * COPYRIGHT:   Copyright 2026 Samuel Serapion <samcharly@hotmail.com>
 */

#include "ws2_32.h"

static void
CheckQueued(SOCKET Socket, ULONG Expected)
{
    DWORD Start = GetTickCount();
    ULONG Bytes = 0;
    int Ret;

    do
    {
        Ret = ioctlsocket(Socket, FIONREAD, &Bytes);
        if (Ret || Bytes == Expected)
            break;
        Sleep(10);
    } while (GetTickCount() - Start < 2000);
    ok(!Ret && Bytes == Expected, "FIONREAD returned %d, got %lu, expected %lu\n",
       Ret, Bytes, Expected);
}

static void
CheckShutdown(SOCKET Socket)
{
    SOCKADDR_IN From;
    int Length = sizeof(From), Ret, Error;
    char Buffer[4];

    Ret = recv(Socket, Buffer, sizeof(Buffer), MSG_PEEK);
    Error = WSAGetLastError();
    ok(Ret == SOCKET_ERROR && Error == WSAESHUTDOWN,
       "MSG_PEEK returned %d, error %d\n", Ret, Error);
    Ret = recv(Socket, Buffer, sizeof(Buffer), 0);
    Error = WSAGetLastError();
    ok(Ret == SOCKET_ERROR && Error == WSAESHUTDOWN,
       "recv returned %d, error %d\n", Ret, Error);
    Ret = recvfrom(Socket, Buffer, sizeof(Buffer), 0, (SOCKADDR *)&From, &Length);
    Error = WSAGetLastError();
    ok(Ret == SOCKET_ERROR && Error == WSAESHUTDOWN,
       "recvfrom returned %d, error %d\n", Ret, Error);
}

static void
TestReceiveShutdown(BOOL Pending)
{
    SOCKADDR_IN Address = {0}, Local;
    SOCKET Sender, Receiver;
    ULONG NonBlocking = 1;
    int Length = sizeof(Address), Ret, Error;
    static WSAOVERLAPPED Overlapped;
    static char Data;
    WSABUF Buffer = {1, &Data};
    DWORD Flags = 0, Bytes = 0;
    BOOL InFlight = FALSE;
    char Reply;

    trace("Shutdown with %s\n", Pending ? "a pending receive" : "queued data");
    Sender = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    Receiver = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    Address.sin_family = AF_INET;
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (Sender == INVALID_SOCKET || Receiver == INVALID_SOCKET ||
        bind(Sender, (SOCKADDR *)&Address, Length) ||
        getsockname(Sender, (SOCKADDR *)&Local, &Length) ||
        bind(Receiver, (SOCKADDR *)&Address, Length) ||
        getsockname(Receiver, (SOCKADDR *)&Address, &Length) ||
        ioctlsocket(Sender, FIONBIO, &NonBlocking) ||
        ioctlsocket(Receiver, FIONBIO, &NonBlocking))
    {
        ok(0, "Socket setup failed: %d\n", WSAGetLastError());
        goto done;
    }

    if (Pending)
    {
        Overlapped.hEvent = WSACreateEvent();
        ok(Overlapped.hEvent != NULL, "WSACreateEvent failed: %d\n", WSAGetLastError());
        if (!Overlapped.hEvent)
            goto done;
        Ret = WSARecvFrom(Receiver, &Buffer, 1, NULL, &Flags, NULL, NULL, &Overlapped, NULL);
        Error = WSAGetLastError();
        InFlight = Ret == SOCKET_ERROR && Error == WSA_IO_PENDING;
        ok(InFlight, "Expected WSA_IO_PENDING, got %d, error %d\n", Ret, Error);
        if (!InFlight)
            goto done;
    }
    else
    {
        Ret = sendto(Sender, "abc", 3, 0, (SOCKADDR *)&Address, Length);
        ok(Ret == 3, "Initial send returned %d\n", Ret);
        CheckQueued(Receiver, 3);
    }

    Ret = shutdown(Receiver, SD_RECEIVE);
    ok(!Ret, "shutdown failed: %d\n", WSAGetLastError());
    if (Ret)
        goto done;

    if (Pending)
    {
        Ret = WaitForSingleObject(Overlapped.hEvent, 0);
        ok(Ret == WAIT_TIMEOUT, "Receive completed at shutdown: %d\n", Ret);
    }
    else
        CheckQueued(Receiver, 3);
    CheckShutdown(Receiver);

    Ret = sendto(Sender, "X", 1, 0, (SOCKADDR *)&Address, Length);
    ok(Ret == 1, "Send after shutdown returned %d\n", Ret);
    if (Pending)
    {
        /* Only receives issued after shutdown should fail. */
        Ret = WaitForSingleObject(Overlapped.hEvent, 2000);
        ok(Ret == WAIT_OBJECT_0, "Receive wait returned %d\n", Ret);
        if (Ret == WAIT_OBJECT_0)
        {
            InFlight = FALSE;
            Ret = WSAGetOverlappedResult(Receiver, &Overlapped, &Bytes, FALSE, &Flags);
            ok(Ret && Bytes == 1 && Data == 'X',
               "Overlapped receive returned %d, bytes %lu, data %d\n", Ret, Bytes, Data);
        }
    }
    else
        CheckQueued(Receiver, 4);
    CheckShutdown(Receiver);
    CheckQueued(Receiver, Pending ? 0 : 4);

    /* SD_RECEIVE leaves the send direction usable. */
    Ret = sendto(Receiver, "!", 1, 0, (SOCKADDR *)&Local, Length);
    ok(Ret == 1, "Reply send returned %d\n", Ret);
    CheckQueued(Sender, 1);
    Ret = recv(Sender, &Reply, 1, 0);
    ok(Ret == 1 && Reply == '!', "Reply receive returned %d\n", Ret);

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

START_TEST(recvudp)
{
    WSADATA Data;
    int Ret = WSAStartup(MAKEWORD(2, 2), &Data);

    ok(!Ret, "WSAStartup failed: %d\n", Ret);
    if (Ret)
        return;
    TestReceiveShutdown(FALSE);
    TestReceiveShutdown(TRUE);
    WSACleanup();
}
