/*
 * PROJECT:     ReactOS API tests
 * LICENSE:     GPL-2.0-or-later
 * PURPOSE:     ConnectEx completion and initial data on loopback (CORE-17174)
 * COPYRIGHT:   Copyright 2026 Samuel Serapion <samcharly@hotmail.com>
 */

#include "ws2_32.h"
#include <mswsock.h>

static BOOL
Readable(SOCKET Socket)
{
    fd_set Read;
    struct timeval Timeout = { 3, 0 };
    INT Result;

    FD_ZERO(&Read);
    FD_SET(Socket, &Read);
    Result = select(0, &Read, NULL, NULL, &Timeout);
    ok(Result == 1, "Expected readable socket, select returned %d\n", Result);
    return Result == 1;
}

static VOID
TestConnectRefusal(const SOCKADDR_IN *Target)
{
    SOCKET Plain = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    WSAEVENT Event = WSACreateEvent();
    WSANETWORKEVENTS Events;
    INT Result, Error;
    DWORD Wait;

    if (Plain == INVALID_SOCKET || !Event || WSAEventSelect(Plain, Event, FD_CONNECT))
    {
        ok(0, "Connection event setup failed: %d\n", WSAGetLastError());
        goto Cleanup;
    }
    Result = connect(Plain, (const SOCKADDR *)Target, sizeof(*Target));
    Error = Result == SOCKET_ERROR ? WSAGetLastError() : 0;
    if (Error == WSAEWOULDBLOCK)
    {
        Wait = WaitForSingleObject(Event, 5000);
        ok(Wait == WAIT_OBJECT_0, "Connect event wait returned %lu\n", Wait);
        if (Wait != WAIT_OBJECT_0)
            goto Cleanup;
        Result = WSAEnumNetworkEvents(Plain, Event, &Events);
        ok(!Result && (Events.lNetworkEvents & FD_CONNECT), "Missing FD_CONNECT event\n");
        if (Result || !(Events.lNetworkEvents & FD_CONNECT))
            goto Cleanup;
        Error = Events.iErrorCode[FD_CONNECT_BIT];
    }
    ok(Error == WSAECONNREFUSED, "Expected WSAECONNREFUSED, got %d\n", Error);
Cleanup:
    if (Plain != INVALID_SOCKET)
        closesocket(Plain);
    if (Event)
        WSACloseEvent(Event);
}

static VOID
TestConnectEx(BOOL Listen)
{
    static CHAR Payload[] = "ABCDEFGH";
    /* Keep the buffers alive if an asynchronous operation times out. */
    static OVERLAPPED Operations[2];
    LPOVERLAPPED Overlapped = &Operations[Listen];
    GUID Guid = WSAID_CONNECTEX;
    LPFN_CONNECTEX ConnectExFn = NULL;
    SOCKET Server = INVALID_SOCKET, Client = INVALID_SOCKET, Accepted = INVALID_SOCKET;
    SOCKADDR_IN Target = {0}, Peer;
    INT Length = sizeof(Target), Result, Received = 0;
    DWORD Bytes = 0, Error, Wait;
    CHAR Data[sizeof(Payload) - 1];
    BOOL Success;
    ULONG NonBlocking = 1;

    Target.sin_family = AF_INET;
    Target.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    Server = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Client = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, 0, WSA_FLAG_OVERLAPPED);
    if (Server == INVALID_SOCKET || Client == INVALID_SOCKET ||
        bind(Server, (SOCKADDR *)&Target, sizeof(Target)) ||
        bind(Client, (SOCKADDR *)&Target, sizeof(Target)) ||
        getsockname(Server, (SOCKADDR *)&Target, &Length))
    {
        ok(0, "Loopback setup failed: %d\n", WSAGetLastError());
        goto Cleanup;
    }

    /* Keep the destination bound without listening for the refusal case. */
    if (!Listen)
        TestConnectRefusal(&Target);
    else if (listen(Server, 1) || ioctlsocket(Server, FIONBIO, &NonBlocking))
    {
        ok(0, "Listener setup failed: %d\n", WSAGetLastError());
        goto Cleanup;
    }

    Result = WSAIoctl(Client, SIO_GET_EXTENSION_FUNCTION_POINTER, &Guid, sizeof(Guid),
                      &ConnectExFn, sizeof(ConnectExFn), &Bytes, NULL, NULL);
    ok(!Result && ConnectExFn && Bytes == sizeof(ConnectExFn),
       "ConnectEx lookup returned %d, %lu bytes, error %d\n", Result, Bytes, WSAGetLastError());
    if (Result || !ConnectExFn || Bytes != sizeof(ConnectExFn))
        goto Cleanup;

    Overlapped->hEvent = WSACreateEvent();
    ok(Overlapped->hEvent != WSA_INVALID_EVENT, "WSACreateEvent failed: %d\n", WSAGetLastError());
    if (!Overlapped->hEvent)
        goto Cleanup;

    Bytes = 0;
    Success = ConnectExFn(Client, (SOCKADDR *)&Target, sizeof(Target),
                          Listen ? Payload : NULL, Listen ? sizeof(Data) : 0, &Bytes, Overlapped);
    Error = Success ? ERROR_SUCCESS : WSAGetLastError();
    ok((Listen && Success) || Error == ERROR_IO_PENDING,
       "Unexpected ConnectEx result %d, error %lu\n", Success, Error);
    if (Error != ERROR_IO_PENDING && !(Listen && Success))
        goto Cleanup;
    if (!Success)
    {
        Wait = WaitForSingleObject(Overlapped->hEvent, 5000);
        ok(Wait == WAIT_OBJECT_0, "Completion wait returned %lu\n", Wait);
        if (Wait != WAIT_OBJECT_0)
            goto Cleanup;
    }

    Success = GetOverlappedResult((HANDLE)Client, Overlapped, &Bytes, FALSE);
    Error = Success ? ERROR_SUCCESS : GetLastError();
    if (!Listen)
    {
        ok(!Success && Error == ERROR_CONNECTION_REFUSED,
           "Expected ERROR_CONNECTION_REFUSED, got %lu (success %d)\n", Error, Success);
        goto Cleanup;
    }

    ok(Success && Bytes == sizeof(Data), "Completion error %lu, sent %lu bytes\n", Error, Bytes);
    if (!Success)
        goto Cleanup;

    Result = setsockopt(Client, SOL_SOCKET, SO_UPDATE_CONNECT_CONTEXT, NULL, 0);
    ok(!Result, "SO_UPDATE_CONNECT_CONTEXT failed: %d\n", WSAGetLastError());
    Length = sizeof(Peer);
    Result = getpeername(Client, (SOCKADDR *)&Peer, &Length);
    ok(!Result && Length == sizeof(Peer) && Peer.sin_family == AF_INET &&
       Peer.sin_addr.s_addr == Target.sin_addr.s_addr && Peer.sin_port == Target.sin_port,
       "Unexpected peer after updating connect context, result %d\n", Result);

    if (!Readable(Server))
        goto Cleanup;
    Accepted = accept(Server, NULL, NULL);
    if (Accepted == INVALID_SOCKET || ioctlsocket(Accepted, FIONBIO, &NonBlocking))
    {
        ok(0, "Accept setup failed: %d\n", WSAGetLastError());
        goto Cleanup;
    }
    while (Received < (INT)sizeof(Data) && Readable(Accepted))
    {
        Result = recv(Accepted, Data + Received, sizeof(Data) - Received, 0);
        if (Result <= 0)
            break;
        Received += Result;
    }
    ok(Received == sizeof(Data) && !memcmp(Data, Payload, sizeof(Data)),
       "Wrong initial payload, received %d bytes\n", Received);

Cleanup:
    if (Accepted != INVALID_SOCKET)
        closesocket(Accepted);
    if (Client != INVALID_SOCKET)
        closesocket(Client);
    if (Server != INVALID_SOCKET)
        closesocket(Server);
    if (Overlapped->hEvent)
        WSACloseEvent(Overlapped->hEvent);
}

START_TEST(ConnectEx)
{
    WSADATA Data;
    INT Result = WSAStartup(MAKEWORD(2, 2), &Data);
    ok(!Result, "WSAStartup failed: %d\n", Result);
    if (Result)
        return;
    TestConnectEx(TRUE);
    TestConnectEx(FALSE);
    WSACleanup();
}
