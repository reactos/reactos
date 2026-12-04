/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Foreground activation and input queue tests
 * COPYRIGHT:   Copyright 2026 Gleb Surikov <glebs.surikovs@gmail.com>
 */

#include "precomp.h"

#define WM_SELECT_FOREGROUND    (WM_APP + 1)
#define WM_QUERY_ACTIVE         (WM_APP + 2)

typedef struct FOREGROUND_THREAD
{
    HANDLE Ready;
    HANDLE Thread;
    DWORD ThreadId;
    HDESK Desktop;
    HWND Window;
} FOREGROUND_THREAD;

static const WCHAR ClassName[] = L"ForegroundWindowTest";
static HWND VetoWindow;
static HWND DestroyOnActivate;
static HWND ReenterOnActivate;
static HWND ReenterTarget;

static LRESULT CALLBACK
ForegroundProc(
    _In_ HWND Window,
    _In_ UINT Message,
    _In_ WPARAM WParam,
    _In_ LPARAM LParam
)
{
    if (Message == WM_SELECT_FOREGROUND)
    {
        return SetForegroundWindow(Window);
    }

    if (Message == WM_QUERY_ACTIVE)
    {
        return (LRESULT)GetActiveWindow();
    }

    if (Message == WM_NCACTIVATE && WParam && Window == DestroyOnActivate)
    {
        DestroyOnActivate = NULL;
        DestroyWindow(Window);
        return TRUE;
    }

    if (Message == WM_ACTIVATE && LOWORD(WParam) != WA_INACTIVE &&
        Window == ReenterOnActivate)
    {
        ReenterOnActivate = NULL;
        SetForegroundWindow(ReenterTarget);
    }

    return DefWindowProcW(Window, Message, WParam, LParam);
}

static LRESULT CALLBACK
ActivationHook(
    _In_ INT Code,
    _In_ WPARAM WParam,
    _In_ LPARAM LParam
)
{
    if (Code == HCBT_ACTIVATE && (HWND)WParam == VetoWindow)
    {
        return 1;
    }

    return CallNextHookEx(NULL, Code, WParam, LParam);
}

static VOID
PumpMessages(
    VOID
)
{
    MSG Message;

    while (PeekMessageW(&Message, NULL, 0, 0, PM_REMOVE))
    {
        TranslateMessage(&Message);
        DispatchMessageW(&Message);
    }
}

static BOOL
WaitForForeground(
    _In_ HWND Window
)
{
    DWORD Start = GetTickCount();

    do
    {
        PumpMessages();
        if (GetForegroundWindow() == Window)
        {
            return TRUE;
        }
        MsgWaitForMultipleObjects(0, NULL, FALSE, 20, QS_ALLINPUT);
    } while (GetTickCount() - Start < 5000);

    return FALSE;
}

static DWORD
WaitWithMessages(
    _In_ HANDLE Handle
)
{
    DWORD Start = GetTickCount();
    DWORD Elapsed, Status;

    for (;;)
    {
        Elapsed = GetTickCount() - Start;
        if (Elapsed >= 5000)
        {
            return WAIT_TIMEOUT;
        }

        Status = MsgWaitForMultipleObjects(1,
                                           &Handle,
                                           FALSE,
                                           5000 - Elapsed,
                                           QS_ALLINPUT);
        if (Status != WAIT_OBJECT_0 + 1)
        {
            return Status;
        }

        PumpMessages();
    }
}

static HWND
CreateTestWindow(VOID)
{
    HWND Window = CreateWindowExW(0,
                                  ClassName,
                                  L"Foreground test",
                                  WS_OVERLAPPEDWINDOW,
                                  50,
                                  50,
                                  240,
                                  160,
                                  NULL,
                                  NULL,
                                  GetModuleHandleW(NULL),
                                  NULL);
    if (Window)
    {
        ShowWindow(Window, SW_SHOWNOACTIVATE);
    }

    return Window;
}

static DWORD WINAPI
ForegroundThread(
    _Inout_ PVOID Parameter
)
{
    FOREGROUND_THREAD *Thread = Parameter;
    MSG Message;

    if (!Thread->Desktop || SetThreadDesktop(Thread->Desktop))
    {
        Thread->Window = CreateTestWindow();
    }

    SetEvent(Thread->Ready);

    if (!Thread->Window)
    {
        return 1;
    }

    while (GetMessageW(&Message, NULL, 0, 0) > 0)
    {
        if (Message.message == WM_CLOSE)
        {
            DestroyWindow(Thread->Window);
            return 0;
        }
        TranslateMessage(&Message);
        DispatchMessageW(&Message);
    }

    DestroyWindow(Thread->Window);

    return 0;
}

static BOOL
StartForegroundThread(
    _Out_ FOREGROUND_THREAD *Thread,
    _In_opt_ HDESK Desktop
)
{
    ZeroMemory(Thread, sizeof(*Thread));
    Thread->Desktop = Desktop;
    Thread->Ready = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!Thread->Ready)
    {
        return FALSE;
    }
    Thread->Thread = CreateThread(NULL,
                                  0,
                                  ForegroundThread,
                                  Thread,
                                  0,
                                  &Thread->ThreadId);
    if (!Thread->Thread)
    {
        CloseHandle(Thread->Ready);
        Thread->Ready = NULL;
        return FALSE;
    }

    return WaitWithMessages(Thread->Ready) == WAIT_OBJECT_0 &&
           Thread->Window != NULL;
}

static VOID
StopForegroundThread(
    _Inout_ FOREGROUND_THREAD *Thread
)
{
    DWORD Status;

    if (Thread->Thread)
    {
        PostThreadMessageW(Thread->ThreadId, WM_CLOSE, 0, 0);
        Status = WaitWithMessages(Thread->Thread);
        ok(Status == WAIT_OBJECT_0, "GUI thread exit returned %lu\n", Status);
        if (Status != WAIT_OBJECT_0)
        {
            /* The GUI thread's context is on the caller's stack */
            TerminateProcess(GetCurrentProcess(), 1);
            ExitProcess(1);
        }
        CloseHandle(Thread->Thread);
        Thread->Thread = NULL;
    }

    if (Thread->Ready)
    {
        CloseHandle(Thread->Ready);
        Thread->Ready = NULL;
    }
}

static VOID
TestActivation(
    _In_ HWND First,
    _In_ HWND Second,
    _In_ HWND Third
)
{
    HHOOK Hook;
    HWND Destroyed;

    SetForegroundWindow(First);
    ok(WaitForForeground(First), "First window did not become foreground\n");
    SetForegroundWindow(First);
    ok(GetForegroundWindow() == First, "Repeated activation changed the foreground window\n");

    Hook = SetWindowsHookExW(WH_CBT, ActivationHook, NULL, GetCurrentThreadId());
    ok(Hook != NULL, "SetWindowsHookEx failed: %lu\n", GetLastError());
    if (Hook)
    {
        VetoWindow = Second;
        SetForegroundWindow(Second);
        ok(GetForegroundWindow() == First, "A vetoed window became foreground\n");
        VetoWindow = NULL;
        UnhookWindowsHookEx(Hook);
    }

    ReenterOnActivate = Second;
    ReenterTarget = Third;
    SetForegroundWindow(Second);
    ok(WaitForForeground(Third), "Recursive activation was overwritten\n");
    ReenterOnActivate = ReenterTarget = NULL;

    Destroyed = CreateTestWindow();
    ok(Destroyed != NULL, "CreateWindow failed: %lu\n", GetLastError());
    if (Destroyed)
    {
        DestroyOnActivate = Destroyed;
        SetForegroundWindow(Destroyed);
        PumpMessages();
        ok(!IsWindow(Destroyed), "The activation callback did not destroy its window\n");
        ok(GetForegroundWindow() != Destroyed, "The destroyed window is foreground\n");
        DestroyOnActivate = NULL;
        if (IsWindow(Destroyed))
        {
            DestroyWindow(Destroyed);
        }
    }

    SetForegroundWindow(GetDesktopWindow());
    PumpMessages();
    ok(GetForegroundWindow() == NULL, "Selecting the desktop left a foreground window\n");
    ok(GetActiveWindow() == NULL, "Selecting the desktop left an active window\n");
    ok(GetFocus() == NULL, "Selecting the desktop left keyboard focus\n");

    SetForegroundWindow(First);
    ok(WaitForForeground(First), "First window did not become foreground after selecting the desktop\n");
}

static VOID
TestInputAttachment(
    _In_ HWND Window
)
{
    FOREGROUND_THREAD Thread;
    BOOL Attached;

    if (!StartForegroundThread(&Thread, NULL))
    {
        ok(FALSE, "Could not create the GUI thread\n");
        StopForegroundThread(&Thread);
        return;
    }
    SetForegroundWindow(Window);
    ok(WaitForForeground(Window), "Main window did not become foreground\n");
    Attached = AttachThreadInput(GetCurrentThreadId(), Thread.ThreadId, TRUE);
    ok(Attached, "AttachThreadInput failed: %lu\n", GetLastError());
    if (Attached)
    {
        ok(GetForegroundWindow() == Window, "Attachment changed the foreground window\n");
        ok(GetActiveWindow() == Window, "Attachment lost the active window\n");
        ok((HWND)SendMessageW(Thread.Window, WM_QUERY_ACTIVE, 0, 0) == Window,
           "Attached thread has a different active window\n");
        SetForegroundWindow(Thread.Window);
        ok(WaitForForeground(Thread.Window), "Attached window did not become foreground\n");
        ok(AttachThreadInput(GetCurrentThreadId(), Thread.ThreadId, FALSE),
           "Detach failed: %lu\n", GetLastError());
    }
    SetForegroundWindow(Window);
    ok(WaitForForeground(Window), "Main window did not become foreground after detachment\n");
    StopForegroundThread(&Thread);
    ok(GetForegroundWindow() != Thread.Window, "An exited thread's window is foreground\n");
}

static VOID
TestDesktopSwitch(
    _In_ HWND Window
)
{
    FOREGROUND_THREAD Thread;
    FOREGROUND_THREAD AttachedThread;
    HDESK Original, Other;
    BOOL Switched, Attached;

    ZeroMemory(&AttachedThread, sizeof(AttachedThread));

    Original = OpenInputDesktop(0, FALSE, DESKTOP_SWITCHDESKTOP);
    Other = CreateDesktopW(L"ForegroundTestDesktop",
                           NULL,
                           NULL,
                           0,
                           DESKTOP_ALL_ACCESS,
                           NULL);
    if (!Original || !Other)
    {
        skip("Desktop switching is unavailable: %lu\n", GetLastError());
        if (Original) { CloseDesktop(Original); }
        if (Other) { CloseDesktop(Other); }
        return;
    }

    if (!StartForegroundThread(&Thread, Other))
    {
        ok(FALSE, "Could not create a window on the other desktop\n");
        StopForegroundThread(&Thread);
        CloseDesktop(Other);
        CloseDesktop(Original);
        return;
    }

    SetForegroundWindow(Window);
    ok(WaitForForeground(Window), "Main window did not become foreground before desktop switch\n");
    Switched = SwitchDesktop(Other);
    if (Switched)
    {
        PostMessageW(Thread.Window, WM_SELECT_FOREGROUND, 0, 0);
        ok(WaitForForeground(Thread.Window), "Other desktop's window did not become foreground\n");
        ok(SwitchDesktop(Original), "Could not restore the input desktop: %lu\n", GetLastError());
        ok(WaitForForeground(Window), "Original desktop lost its foreground window\n");

        SetForegroundWindow(GetDesktopWindow());
        ok(GetForegroundWindow() == NULL, "The desktop has a foreground application\n");
        ok(SwitchDesktop(Other), "Could not return to the other desktop\n");
        PostMessageW(Thread.Window, WM_SELECT_FOREGROUND, 0, 0);
        ok(WaitForForeground(Thread.Window), "Other desktop lost its foreground window\n");
        ok(SwitchDesktop(Original), "Could not return to the empty foreground desktop\n");
        ok(GetForegroundWindow() == NULL, "The empty foreground selection was lost\n");
        SetForegroundWindow(Window);
        ok(WaitForForeground(Window), "Main window did not become foreground again\n");

        if (StartForegroundThread(&AttachedThread, Other))
        {
            Attached = AttachThreadInput(Thread.ThreadId, AttachedThread.ThreadId, TRUE);
            ok(Attached, "Inactive desktop attachment failed: %lu\n", GetLastError());
            ok(SwitchDesktop(Other), "Could not switch to the attached input queue\n");
            ok(WaitForForeground(Thread.Window), "Inactive attachment lost the foreground window\n");
            ok(SwitchDesktop(Original), "Could not restore the input desktop after attachment\n");
            if (Attached)
            {
                ok(AttachThreadInput(Thread.ThreadId, AttachedThread.ThreadId, FALSE),
                   "Inactive desktop detachment failed: %lu\n", GetLastError());
            }
        }
        else
        {
            ok(FALSE, "Could not create the second desktop thread\n");
        }
        StopForegroundThread(&AttachedThread);
        StopForegroundThread(&Thread);
        ok(SwitchDesktop(Other), "Could not switch to the desktop after thread exit\n");
        ok(GetForegroundWindow() != Thread.Window, "Desktop selected an exited thread's window\n");
        ok(SwitchDesktop(Original), "Could not restore the original desktop\n");
    }
    else
    {
        skip("SwitchDesktop unavailable: %lu\n", GetLastError());
        StopForegroundThread(&Thread);
    }
    CloseDesktop(Other);
    CloseDesktop(Original);
}

START_TEST(ForegroundWindow)
{
    WNDCLASSW Class;
    HWND Window[3] = {NULL, NULL, NULL};
    UINT Index;

    ZeroMemory(&Class, sizeof(Class));
    Class.lpfnWndProc = ForegroundProc;
    Class.hInstance = GetModuleHandleW(NULL);
    Class.lpszClassName = ClassName;
    ok(RegisterClassW(&Class) != 0, "RegisterClass failed: %lu\n", GetLastError());

    for (Index = 0; Index < RTL_NUMBER_OF(Window); Index += 1)
    {
        Window[Index] = CreateTestWindow();
        ok(Window[Index] != NULL, "CreateWindow failed: %lu\n", GetLastError());
        if (!Window[Index])
        {
            goto Cleanup;
        }
    }

    TestActivation(Window[0], Window[1], Window[2]);
    TestInputAttachment(Window[0]);
    TestDesktopSwitch(Window[0]);

Cleanup:
    for (Index = 0; Index < RTL_NUMBER_OF(Window); Index += 1)
    {
        if (Window[Index])
        {
            DestroyWindow(Window[Index]);
        }
    }
    UnregisterClassW(ClassName, GetModuleHandleW(NULL));
}
