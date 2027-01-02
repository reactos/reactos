/*
 * PROJECT:     ReactOS API tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     ReplyMessage tests
 * COPYRIGHT:   Copyright 2026 Gleb Surikov <glebs.surikovs@gmail.com>
 */

#include "precomp.h"

#define WM_TEST_REPLY (WM_APP + 1)

static HANDLE Sender;

static
LRESULT
CALLBACK
ReplyWndProc(
    _In_ HWND Window,
    _In_ UINT Message,
    _In_ WPARAM wParam,
    _In_ LPARAM lParam)
{
    DWORD Flags, Status;
    BOOL Replied;

    if (Message != WM_TEST_REPLY)
    {
        return DefWindowProcW(Window, Message, wParam, lParam);
    }

    Flags = InSendMessageEx(NULL);
    ok_eq_hex(Flags, ISMEX_SEND);
    Replied = ReplyMessage(123);
    ok(Replied, "ReplyMessage failed\n");

    /* The sender must be able to finish before we return from the window procedure... */
    Status = WaitForSingleObject(Sender, 5000);
    ok_eq_ulong(Status, WAIT_OBJECT_0);

    /* Windows also reports ISMEX_NOTIFY after the sender exits */
    Flags = InSendMessageEx(NULL);
    ok(Flags == (ISMEX_SEND | ISMEX_REPLIED) ||
       Flags == (ISMEX_NOTIFY | ISMEX_REPLIED),
       "InSendMessageEx returned 0x%lx after the reply\n", Flags);
    Replied = ReplyMessage(456);
    ok(!Replied, "The second ReplyMessage succeeded\n");

    return 789;
}

static
DWORD
WINAPI
SendTestMessage(_In_ PVOID Parameter)
{
    DWORD_PTR Result = 0;
    LRESULT Sent;

    Sent = SendMessageTimeoutW(Parameter, WM_TEST_REPLY, 0, 0, SMTO_BLOCK, 10000, &Result);
    ok(Sent != 0, "SendMessageTimeoutW failed with %lu\n", GetLastError());
    ok(Result == 123, "Sender received %Iu\n", Result);

    return 0;
}

START_TEST(ReplyMessage)
{
    HWND Window;
    DWORD Status;
    MSG Msg;

    if (!RegisterSimpleClass(ReplyWndProc, L"ReplyTest"))
    {
        skip("RegisterClassExW failed with %lu\n", GetLastError());
        return;
    }

    Window = CreateWindowW(L"ReplyTest", NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
    if (!Window)
    {
        skip("CreateWindowW failed with %lu\n", GetLastError());
        UnregisterClassW(L"ReplyTest", NULL);
        return;
    }

    Sender = CreateThread(NULL, 0, SendTestMessage, Window, 0, NULL);
    if (!Sender)
    {
        skip("CreateThread failed with %lu\n", GetLastError());
        goto Cleanup;
    }

    for (;;)
    {
        Status = MsgWaitForMultipleObjects(1, &Sender, FALSE, 15000, QS_SENDMESSAGE);
        if (Status != WAIT_OBJECT_0 + 1)
        {
            break;
        }
        PeekMessageW(&Msg, NULL, 0, 0, PM_NOREMOVE);
    }

    ok_eq_ulong(Status, WAIT_OBJECT_0);
    CloseHandle(Sender);

Cleanup:
    DestroyWindow(Window);
    UnregisterClassW(L"ReplyTest", NULL);
}
