/*
 * PROJECT:     ReactOS API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Receive UDP datagrams into multiple Winsock buffers
 * COPYRIGHT:   Copyright 2026 Samuel Serapion <samcharly@hotmail.com>
 */

#include "ws2_32.h"

typedef struct
{
    SOCKET Sender;
    SOCKET Receiver;
    SOCKADDR_IN Address;
} UDP_PAIR;

static CHAR Payload[] = "ABCDEFGH";

static VOID
ClosePair(UDP_PAIR *Pair)
{
    if (Pair->Sender != INVALID_SOCKET)
        closesocket(Pair->Sender);
    if (Pair->Receiver != INVALID_SOCKET)
        closesocket(Pair->Receiver);
    WSACleanup();
}

static BOOL
OpenPair(UDP_PAIR *Pair)
{
    WSADATA Data;
    INT Result, Length = sizeof(Pair->Address);
    ULONG NonBlocking = 1;

    Result = WSAStartup(MAKEWORD(2, 2), &Data);
    ok(Result == 0, "WSAStartup returned %d\n", Result);
    if (Result)
        return FALSE;

    Pair->Receiver = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    Pair->Sender = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (Pair->Receiver == INVALID_SOCKET || Pair->Sender == INVALID_SOCKET)
        goto Failed;

    ZeroMemory(&Pair->Address, sizeof(Pair->Address));
    Pair->Address.sin_family = AF_INET;
    Pair->Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(Pair->Receiver, (SOCKADDR *)&Pair->Address, Length) ||
        getsockname(Pair->Receiver, (SOCKADDR *)&Pair->Address, &Length) ||
        ioctlsocket(Pair->Receiver, FIONBIO, &NonBlocking) ||
        ioctlsocket(Pair->Sender, FIONBIO, &NonBlocking))
        goto Failed;

    if (Length == sizeof(Pair->Address) && Pair->Address.sin_family == AF_INET &&
        Pair->Address.sin_addr.s_addr == htonl(INADDR_LOOPBACK) && Pair->Address.sin_port)
        return TRUE;

    ok(0, "Unexpected UDP loopback address\n");
    ClosePair(Pair);
    return FALSE;

Failed:
    ok(0, "UDP socket setup failed, error %d\n", WSAGetLastError());
    ClosePair(Pair);
    return FALSE;
}

static BOOL
WaitForPacket(SOCKET Receiver)
{
    struct timeval Timeout = {2, 0};
    fd_set Readers;
    INT Result;

    FD_ZERO(&Readers);
    FD_SET(Receiver, &Readers);
    Result = select(0, &Readers, NULL, NULL, &Timeout);
    ok(Result == 1, "select returned %d, error %d\n", Result, WSAGetLastError());
    return Result == 1;
}

static VOID
CheckSource(SOCKET Sender, const SOCKADDR_IN *Source, INT Length)
{
    SOCKADDR_IN Local;
    INT Result, Size = sizeof(Local);

    Result = getsockname(Sender, (SOCKADDR *)&Local, &Size);
    ok(!Result, "getsockname failed, error %d\n", WSAGetLastError());
    if (!Result)
    {
        ok(Length == sizeof(*Source), "Source length %d\n", Length);
        ok(Source->sin_family == AF_INET && Source->sin_addr.s_addr == htonl(INADDR_LOOPBACK),
           "Unexpected datagram source address\n");
        ok(Source->sin_port && Source->sin_port == Local.sin_port,
           "Source port %u, expected %u\n", ntohs(Source->sin_port), ntohs(Local.sin_port));
    }
}

static VOID
CheckPacket(UDP_PAIR *Pair, const CHAR *Expected, INT Size)
{
    SOCKADDR_IN Source = {0};
    INT Result, Length = sizeof(Source);
    CHAR Buffer[16];

    if (!WaitForPacket(Pair->Receiver))
        return;
    Result = recvfrom(Pair->Receiver, Buffer, sizeof(Buffer), 0, (SOCKADDR *)&Source, &Length);
    ok(Result == Size, "recvfrom returned %d, expected %d\n", Result, Size);
    if (Result == Size)
    {
        ok(!memcmp(Buffer, Expected, Size), "Wrong datagram payload\n");
        CheckSource(Pair->Sender, &Source, Length);
    }
}

static VOID
TestScatter(UDP_PAIR *Pair, DWORD Count, BOOL Truncate, BOOL Peek)
{
    CHAR First[] = "!........!";
    CHAR Last[] = "!.....!";
    WSABUF Split[] = {{0, NULL}, {3, First + 1}, {0, NULL}, {5, Last + 1}};
    WSABUF Single = {8, First + 1};
    WSABUF Two[] = {Split[1], Split[3]};
    WSABUF *Buffers = Count == 1 ? &Single : Count == 2 ? Two : Split;
    SOCKADDR_IN Source = {0};
    DWORD Bytes = 0, Flags = Peek ? MSG_PEEK : 0;
    INT Result, Error, Length = sizeof(Source);

    if (Truncate)
        Buffers[Count - 1].len--;

    Result = sendto(Pair->Sender, Payload, 8, 0, (SOCKADDR *)&Pair->Address,
                    sizeof(Pair->Address));
    ok(Result == 8, "sendto returned %d, error %d\n", Result, WSAGetLastError());
    if (Result != 8 || !WaitForPacket(Pair->Receiver))
        return;
    Result = WSARecvFrom(Pair->Receiver, Buffers, Count, &Bytes, &Flags,
                         (SOCKADDR *)&Source, &Length, NULL, NULL);
    Error = WSAGetLastError();
    if (Truncate)
    {
        ok(Result == SOCKET_ERROR && Error == WSAEMSGSIZE,
           "Short receive returned %d, error %d\n", Result, Error);
    }
    else
    {
        ok(!Result && Bytes == 8, "%lu buffers returned %d, %lu bytes, error %d\n",
           Count, Result, Bytes, Error);
    }
    CheckSource(Pair->Sender, &Source, Length);
    if (Peek)
        CheckPacket(Pair, Payload, 8);
    ok(!memcmp(First, Count == 1 ? "!ABCDEFGH!" : "!ABC.....!", sizeof(First)),
       "Wrong first buffer or guard bytes with %lu buffers\n", Count);
    ok(!memcmp(Last, Count == 1 ? "!.....!" : Truncate ? "!DEFG.!" : "!DEFGH!", sizeof(Last)),
       "Wrong last buffer or guard bytes with %lu buffers, truncated %d\n", Count, Truncate);
}

START_TEST(WSARecvFrom)
{
    UDP_PAIR Pair;
    INT Result;

    if (!OpenPair(&Pair))
        return;
    TestScatter(&Pair, 1, FALSE, FALSE);
    TestScatter(&Pair, 2, FALSE, TRUE);
    TestScatter(&Pair, 4, FALSE, FALSE);
    TestScatter(&Pair, 2, TRUE, FALSE);

    /* A short receive discards the remainder of that datagram. */
    Result = sendto(Pair.Sender, "Z", 1, 0, (SOCKADDR *)&Pair.Address, sizeof(Pair.Address));
    ok(Result == 1, "Marker send returned %d, error %d\n", Result, WSAGetLastError());
    if (Result == 1)
        CheckPacket(&Pair, "Z", 1);
    ClosePair(&Pair);
}
