/*
 * PROJECT:     ReactOS API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     UDP sends from multiple Winsock buffers
 * COPYRIGHT:   Copyright 2026 Samuel Serapion <samcharly@hotmail.com>
 */

#include "ws2_32.h"

static VOID
CheckDatagram(SOCKET Receiver, const CHAR *Expected, INT Size)
{
    struct timeval Timeout = {2, 0};
    fd_set Readers;
    CHAR Data[2053];
    INT Result, Error;

    FD_ZERO(&Readers);
    FD_SET(Receiver, &Readers);
    Result = select(0, &Readers, NULL, NULL, &Timeout);
    ok(Result == 1, "select returned %d, error %d\n", Result, WSAGetLastError());
    if (Result != 1)
        return;

    Result = recv(Receiver, Data, sizeof(Data), 0);
    ok(Result == Size, "Expected one %d-byte datagram, got %d bytes\n", Size, Result);
    if (Result == Size)
        ok(!memcmp(Data, Expected, Size), "Wrong payload\n");
    Result = recv(Receiver, Data, sizeof(Data), 0);
    Error = WSAGetLastError();
    ok(Result == SOCKET_ERROR && Error == WSAEWOULDBLOCK,
       "Unexpected extra datagram, recv returned %d, error %d\n", Result, Error);
}

START_TEST(WSASendTo)
{
    CHAR First[] = "!ABC!", Last[] = "!DEFGH!";
    static CHAR Block[32754];
    static CHAR Expected[2053];
    WSABUF Single = {8, "ABCDEFGH"};
    WSABUF Split[] = {{3, First + 1}, {5, Last + 1}};
    WSABUF Sparse[] = {{3, First + 1}, {0, NULL}, {5, Last + 1}};
    WSABUF Long[] = {{2048, Block}, {5, Last + 1}};
    WSABUF Large[] = {{sizeof(Block), Block}, {sizeof(Block), Block}};
    WSABUF *Cases[] = {&Single, Split, Sparse};
    WSADATA Data;
    SOCKET Sender, Receiver;
    SOCKADDR_IN Address = {0};
    struct
    {
        SOCKADDR_IN Address;
        ULONG Padding;
    } Padded = {0};
    ULONG NonBlocking = 1;
    INT Result, Error, Length = sizeof(Address);
    DWORD Count, Bytes;

    Result = WSAStartup(MAKEWORD(2, 2), &Data);
    ok(!Result, "WSAStartup returned %d\n", Result);
    if (Result)
        return;

    Sender = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    Receiver = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    Address.sin_family = AF_INET;
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (Sender == INVALID_SOCKET || Receiver == INVALID_SOCKET ||
        bind(Receiver, (SOCKADDR *)&Address, Length) ||
        getsockname(Receiver, (SOCKADDR *)&Address, &Length) ||
        ioctlsocket(Receiver, FIONBIO, &NonBlocking))
    {
        ok(0, "UDP setup failed, error %d\n", WSAGetLastError());
        goto Cleanup;
    }

    for (Count = 1; Count <= ARRAYSIZE(Cases); ++Count)
    {
        Bytes = 0;
        Result = WSASendTo(Sender, Cases[Count - 1], Count, &Bytes, 0,
                           (SOCKADDR *)&Address, Length, NULL, NULL);
        ok(!Result && Bytes == 8, "%lu buffers returned %d, %lu bytes, error %d\n",
           Count, Result, Bytes, WSAGetLastError());
        if (!Result)
            CheckDatagram(Receiver, "ABCDEFGH", 8);
    }

    /* Place the second segment beyond the first 2 KiB. */
    memcpy(Expected + 2048, "DEFGH", 5);
    Bytes = 0;
    Result = WSASendTo(Sender, Long, ARRAYSIZE(Long), &Bytes, 0,
                       (SOCKADDR *)&Address, Length, NULL, NULL);
    ok(!Result && Bytes == 2053, "Long send returned %d, %lu bytes\n", Result, Bytes);
    if (!Result)
        CheckDatagram(Receiver, Expected, sizeof(Expected));

    /* A larger address buffer still describes an IPv4 destination. */
    Padded.Address = Address;
    Bytes = 0;
    Result = WSASendTo(Sender, &Single, 1, &Bytes, 0,
                       (SOCKADDR *)&Padded, sizeof(Padded), NULL, NULL);
    ok(!Result && Bytes == 8, "Padded address returned %d, %lu bytes, error %d\n",
       Result, Bytes, WSAGetLastError());
    if (!Result)
        CheckDatagram(Receiver, "ABCDEFGH", 8);

    Result = connect(Sender, (SOCKADDR *)&Address, Length);
    ok(!Result, "connect failed, error %d\n", WSAGetLastError());
    if (!Result)
    {
        Bytes = 0;
        Result = WSASend(Sender, Split, ARRAYSIZE(Split), &Bytes, 0, NULL, NULL);
        ok(!Result && Bytes == 8, "WSASend returned %d, %lu bytes, error %d\n",
           Result, Bytes, WSAGetLastError());
        if (!Result)
            CheckDatagram(Receiver, "ABCDEFGH", 8);
    }
    ok(!memcmp(First, "!ABC!", sizeof(First)) && !memcmp(Last, "!DEFGH!", sizeof(Last)),
       "Send buffers were modified\n");

    /* Each segment fits, but the total exceeds the IPv4 UDP limit by one. */
    Result = WSASendTo(Sender, Large, ARRAYSIZE(Large), &Bytes, 0,
                       (SOCKADDR *)&Address, Length, NULL, NULL);
    Error = WSAGetLastError();
    ok(Result == SOCKET_ERROR && Error == WSAEMSGSIZE,
       "Oversize datagram returned %d, error %d\n", Result, Error);

Cleanup:
    if (Receiver != INVALID_SOCKET)
        closesocket(Receiver);
    if (Sender != INVALID_SOCKET)
        closesocket(Sender);
    WSACleanup();
}
