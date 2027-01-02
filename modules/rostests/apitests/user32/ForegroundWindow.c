/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Foreground activation and input queue tests
 * COPYRIGHT:   Copyright 2026 Gleb Surikov <glebs.surikovs@gmail.com>
 */

#include "precomp.h"

#define WM_SELECT_FOREGROUND                (WM_APP + 1)
#define WM_QUERY_ACTIVE                     (WM_APP + 2)
#define WM_PAUSE_TEST_PUMP                  (WM_APP + 3)
#define WM_FLUSH_TEST_EVENTS                (WM_APP + 4)
#define WM_UNUSED_TEST_MESSAGE              (WM_APP + 5)
#define WM_CREATE_FOCUS_CHILD               (WM_APP + 6)
#define WM_CREATE_SECOND_WINDOW             (WM_APP + 7)
#define WM_RESTORE_TEST_FOREGROUND          (WM_APP + 8)

typedef struct FOREGROUND_THREAD
{
    HANDLE Ready;
    HANDLE Thread;
    DWORD ThreadId;
    HDESK Desktop;
    HWND Window;
    BOOL RestoredForeground;
} FOREGROUND_THREAD;

static const WCHAR ClassName[] = L"ForegroundWindowTest";
static HWND VetoWindow;
static HWND DestroyOnActivate;
static HWND SelectDesktopOnNcActivate;
static HWND RestoreOnNcDeactivate;
static HWND WatchWindowPosition;
static LONG PositionChanges;
static HWND ReenterInActivationHook;
static HWND ReenterOnNcActivate;
static HWND ReenterOnNcDeactivate;
static HWND ReenterOnActivate;
static HWND ReenterOnWindowPosChange;
static HWND WatchAfterWindowPosChange;
static HWND RestoreInNcActivate;
static HWND VetoNcDeactivate;
static BOOL LeftForegroundInCallback;
static BOOL RestoredForegroundInCallback;
static HWND ReenterTarget;
static HWND WatchDeactivation;
static ULONG Deactivations;
static HWND QueuedTarget;
static LONG QueuedTargetActivations;
static HWND CreateTestWindow(VOID);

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

    if (Message == WM_CREATE_FOCUS_CHILD)
    {
        return (LRESULT)CreateWindowW(ClassName,
                                      L"Focus child", WS_CHILD | WS_VISIBLE,
                                      0,
                                      0,
                                      50,
                                      20,
                                      (HWND)WParam,
                                      NULL,
                                      GetModuleHandleW(NULL),
                                      NULL);
    }

    if (Message == WM_CREATE_SECOND_WINDOW)
    {
        return (LRESULT)CreateTestWindow();
    }

    if (Message == WM_NCACTIVATE && WParam && Window == DestroyOnActivate)
    {
        DestroyOnActivate = NULL;
        DestroyWindow(Window);
        return TRUE;
    }

    if (Message == WM_NCACTIVATE && WParam && Window == SelectDesktopOnNcActivate)
    {
        SelectDesktopOnNcActivate = NULL;
        SetForegroundWindow(GetDesktopWindow());
        WatchWindowPosition = Window;
    }

    if (Message == WM_NCACTIVATE && !WParam && Window == RestoreOnNcDeactivate)
    {
        RestoreOnNcDeactivate = NULL;
        SetForegroundWindow(Window);
    }

    if (Message == WM_NCACTIVATE && !WParam && Window == ReenterOnNcDeactivate)
    {
        ReenterOnNcDeactivate = NULL;
        SetForegroundWindow(ReenterTarget);
        WatchDeactivation = Window;
    }

    if (Message == WM_NCACTIVATE && !WParam && Window == VetoNcDeactivate)
    {
        return FALSE;
    }

    if (Message == WM_NCACTIVATE && WParam && Window == RestoreInNcActivate)
    {
        RestoreInNcActivate = NULL;
        VetoNcDeactivate = Window;
        SetForegroundWindow(GetDesktopWindow());
        LeftForegroundInCallback = GetForegroundWindow() == NULL;
        SetForegroundWindow(Window);
        RestoredForegroundInCallback = GetForegroundWindow() == Window;
        VetoNcDeactivate = NULL;
        QueuedTarget = Window;
    }

    if (Message == WM_NCACTIVATE && WParam && Window == ReenterOnNcActivate)
    {
        ReenterOnNcActivate = NULL;
        SetForegroundWindow(ReenterTarget);
    }

    if (Message == WM_WINDOWPOSCHANGING && Window == WatchWindowPosition)
    {
        InterlockedIncrement(&PositionChanges);
    }

    if (Message == WM_WINDOWPOSCHANGING && Window == ReenterOnWindowPosChange)
    {
        ReenterOnWindowPosChange = NULL;
        SetForegroundWindow(ReenterTarget);
        WatchWindowPosition = WatchAfterWindowPosChange;
    }

    if (Message == WM_ACTIVATE && LOWORD(WParam) != WA_INACTIVE &&
        Window == ReenterOnActivate)
    {
        ReenterOnActivate = NULL;
        SetForegroundWindow(ReenterTarget);
    }

    if (Message == WM_ACTIVATE && LOWORD(WParam) != WA_INACTIVE && Window == QueuedTarget)
    {
        InterlockedIncrement(&QueuedTargetActivations);
    }

    if (Message == WM_ACTIVATE &&
        LOWORD(WParam) == WA_INACTIVE &&
        Window == WatchDeactivation)
    {
        Deactivations += 1;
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

    if (Code == HCBT_ACTIVATE && (HWND)WParam == ReenterInActivationHook)
    {
        ReenterInActivationHook = NULL;
        SetForegroundWindow(ReenterTarget);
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
        if (Message.message == WM_PAUSE_TEST_PUMP)
        {
            SetEvent((HANDLE)Message.wParam);
            WaitForSingleObject((HANDLE)Message.lParam, 5000);
            continue;
        }

        if (Message.message == WM_RESTORE_TEST_FOREGROUND)
        {
            HWND Target = (HWND)Message.wParam;

            SetEvent(Thread->Ready);
            if (WaitForSingleObject((HANDLE)Message.lParam, 5000) == WAIT_OBJECT_0)
            {
                Thread->RestoredForeground = SetForegroundWindow(Target) &&
                                             GetForegroundWindow() == Target;
            }
            continue;
        }

        if (Message.message == WM_FLUSH_TEST_EVENTS)
        {
            MSG EventMessage;

            /* Skip posted messages to reach the QS_EVENT check in PeekMessage */
            PeekMessageW(&EventMessage,
                         NULL,
                         WM_UNUSED_TEST_MESSAGE,
                         WM_UNUSED_TEST_MESSAGE,
                         PM_NOREMOVE);
            SetEvent((HANDLE)Message.wParam);
            continue;
        }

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

        /* A stale WA_INACTIVE for Third would go undetected by GetForegroundWindow */
        ReenterInActivationHook = Second;
        ReenterTarget = Third;
        WatchDeactivation = Third;
        Deactivations = 0;
        SetForegroundWindow(Second);
        ok(WaitForForeground(Third), "The CBT hook did not select the third window\n");
        ok(Deactivations == 0, "The third window was deactivated %lu times\n", Deactivations);
        ReenterInActivationHook = ReenterTarget = WatchDeactivation = NULL;

        UnhookWindowsHookEx(Hook);
    }

    ReenterOnActivate = Second;
    ReenterTarget = Third;
    SetForegroundWindow(Second);
    ok(WaitForForeground(Third), "Recursive activation was overwritten\n");
    ReenterOnActivate = ReenterTarget = NULL;

    SetForegroundWindow(First);
    ok(WaitForForeground(First), "Could not restore the first window\n");
    ReenterOnNcActivate = QueuedTarget = Second;
    ReenterTarget = Third;
    InterlockedExchange(&QueuedTargetActivations, 0);
    SetForegroundWindow(Second);
    ok(ReenterOnNcActivate == NULL, "The second window did not receive WM_NCACTIVATE\n");
    ok(WaitForForeground(Third), "WM_NCACTIVATE did not select the third window\n");
    ok(QueuedTargetActivations == 0, "The second window received %ld WM_ACTIVATE messages\n",
       QueuedTargetActivations);
    ReenterOnNcActivate = ReenterTarget = QueuedTarget = NULL;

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
TestForegroundCallbacks(
    _In_ HWND First,
    _In_ HWND Second,
    _In_ HWND Third
)
{
    HWND Owned;

    Owned = CreateWindowW(ClassName,
                          L"Owned foreground test window",
                          WS_POPUP,
                          50,
                          50,
                          120,
                          80,
                          Second,
                          NULL,
                          GetModuleHandleW(NULL),
                          NULL);
    ok(Owned != NULL, "Could not create an owned popup\n");
    if (Owned)
    {
        ShowWindow(Owned, SW_SHOWNOACTIVATE);
        SetForegroundWindow(First);
        if (WaitForForeground(First))
        {
            ReenterOnWindowPosChange = Second;
            ReenterTarget = Third;
            WatchAfterWindowPosChange = Owned;
            InterlockedExchange(&PositionChanges, 0);
            SetForegroundWindow(Second);
            ok(ReenterOnWindowPosChange == NULL, "The second window did not receive WM_WINDOWPOSCHANGING\n");
            ok(GetForegroundWindow() == Third, "The position callback did not select the third window\n");
            ok(GetFocus() == Third, "The position callback's window lost focus\n");
            ok(PositionChanges == 0, "The old activation moved its owned window %ld times\n", PositionChanges);
            ReenterOnWindowPosChange = ReenterTarget = WatchAfterWindowPosChange = WatchWindowPosition = NULL;
        }
        else
        {
            ok(FALSE, "Could not select the first window before testing the position callback\n");
        }
        DestroyWindow(Owned);
    }

    SetForegroundWindow(First);
    if (WaitForForeground(First))
    {
        ReenterOnNcDeactivate = First;
        ReenterTarget = Third;
        Deactivations = 0;
        SetForegroundWindow(Second);
        ok(ReenterOnNcDeactivate == NULL, "The first window did not receive WM_NCACTIVATE\n");
        ok(GetForegroundWindow() == Third, "The deactivation callback did not select the third window\n");
        ok(GetFocus() == Third, "The deactivation callback's window lost focus\n");
        ok(Deactivations == 0, "The old request sent %lu WA_INACTIVE notifications after the callback\n",
           Deactivations);
        ReenterOnNcDeactivate = ReenterTarget = WatchDeactivation = NULL;
    }
    else
    {
        ok(FALSE, "Could not select the first window before testing the deactivation callback\n");
    }

    SetForegroundWindow(First);
    if (!WaitForForeground(First))
    {
        ok(FALSE, "Could not select the first window before testing a foreground roundtrip\n");
        return;
    }

    LeftForegroundInCallback = RestoredForegroundInCallback = FALSE;
    RestoreInNcActivate = Second;
    InterlockedExchange(&QueuedTargetActivations, 0);
    SetForegroundWindow(Second);
    ok(LeftForegroundInCallback, "The callback did not select the desktop\n");
    ok(RestoredForegroundInCallback, "The callback did not restore the second window\n");
    ok(GetForegroundWindow() == Second, "The restored window did not stay foreground\n");
    ok(QueuedTargetActivations == 0, "The old request sent %ld WM_ACTIVATE messages after restoration\n",
       QueuedTargetActivations);
    RestoreInNcActivate = QueuedTarget = NULL;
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

static BOOL
FlushForegroundEvents(_In_ const FOREGROUND_THREAD *Thread)
{
    return PostThreadMessageW(Thread->ThreadId,
                              WM_FLUSH_TEST_EVENTS,
                              (WPARAM)Thread->Ready,
                              0) &&
           WaitWithMessages(Thread->Ready) == WAIT_OBJECT_0;
}

static VOID
CheckQueuedBackgroundActivation(
    _In_ HWND Window,
    _In_ FOREGROUND_THREAD *Thread
)
{
    GUITHREADINFO Info = {0};
    BOOL Ret;
    BOOL BackgroundActive = FALSE;

    SetForegroundWindow(Window);
    if (!WaitForForeground(Window))
    {
        ok(FALSE, "Could not make the main window foreground\n");
        return;
    }

    if (!FlushForegroundEvents(Thread))
    {
        ok(FALSE, "The target thread did not process deactivation\n");
        return;
    }

    Ret = LockSetForegroundWindow(LSFW_LOCK);
    ok(Ret, "Could not lock foreground changes: %lu\n", GetLastError());
    if (!Ret)
    {
        return;
    }

    ok(!SetForegroundWindow(Thread->Window), "The background request reported success\n");
    if (FlushForegroundEvents(Thread))
    {
        Info.cbSize = sizeof(Info);
        BackgroundActive = GetGUIThreadInfo(Thread->ThreadId, &Info) &&
                           Info.hwndActive == Thread->Window;
        ok(BackgroundActive,
           "Expected the target to activate in the background, got %p\n", Info.hwndActive);
        ok(GetForegroundWindow() == Window, "The background request changed the foreground window\n");
    }
    else
    {
        ok(FALSE, "The target thread did not process background activation\n");
    }
    Ret = LockSetForegroundWindow(LSFW_UNLOCK);
    ok(Ret, "Could not unlock foreground changes\n");
    if (!Ret || !BackgroundActive)
    {
        return;
    }

    SelectDesktopOnNcActivate = Thread->Window;
    InterlockedExchange(&PositionChanges, 0);
    ok(SetForegroundWindow(Thread->Window), "Could not bring the active window to the foreground\n");
    ok(FlushForegroundEvents(Thread), "Could not flush the target queue\n");
    ok(SelectDesktopOnNcActivate == NULL, "The target did not receive WM_NCACTIVATE\n");
    ok(GetForegroundWindow() == NULL, "The target replaced the desktop foreground selection\n");
    ok(PositionChanges == 0, "The target received %ld position changes after selecting the desktop\n",
       PositionChanges);
    SelectDesktopOnNcActivate = WatchWindowPosition = NULL;
}

static VOID
CheckForegroundRestoredOnDeactivation(
    _In_ HWND Window,
    _In_ FOREGROUND_THREAD *Thread
)
{
    GUITHREADINFO Info = {0};
    BOOL Ret;

    if (!FlushForegroundEvents(Thread))
    {
        ok(FALSE, "Could not flush the target queue before deactivation\n");
        return;
    }

    Deactivations = 0;
    WatchDeactivation = RestoreOnNcDeactivate = Thread->Window;
    ok(SetForegroundWindow(Window), "Could not request foreground for the main window\n");
    Ret = FlushForegroundEvents(Thread);
    ok(Ret, "Could not flush the target queue after deactivation\n");
    if (Ret)
    {
        ok(RestoreOnNcDeactivate == NULL, "The target did not receive WM_NCACTIVATE\n");
        ok(GetForegroundWindow() == Thread->Window, "Deactivation cleared the restored foreground\n");
        Info.cbSize = sizeof(Info);
        Ret = GetGUIThreadInfo(Thread->ThreadId, &Info);
        ok(Ret && Info.hwndFocus == Thread->Window, "Deactivation cleared the restored focus\n");
        ok(Deactivations == 0, "The restored window received %lu deactivation messages\n", Deactivations);
    }
    WatchDeactivation = RestoreOnNcDeactivate = NULL;
}

static VOID
TestQueuedForeground(
    _In_ HWND Window
)
{
    FOREGROUND_THREAD Thread;
    HANDLE Resume;
    BOOL Posted;
    LONG Activations;
    HWND Foreground;
    HWND SecondWindow;

    Resume = CreateEventW(NULL, TRUE, FALSE, NULL);
    ZeroMemory(&Thread, sizeof(Thread));
    if (!Resume || !StartForegroundThread(&Thread, NULL))
    {
        ok(FALSE, "Could not start the queued foreground test\n");
        goto Cleanup;
    }

    SetForegroundWindow(Window);
    if (!WaitForForeground(Window))
    {
        ok(FALSE, "The main window did not become foreground\n");
        goto Cleanup;
    }

    Posted = PostThreadMessageW(Thread.ThreadId,
                                WM_PAUSE_TEST_PUMP,
                                (WPARAM)Thread.Ready,
                                (LPARAM)Resume);
    ok(Posted, "Could not pause the target thread: %lu\n", GetLastError());
    if (!Posted || WaitWithMessages(Thread.Ready) != WAIT_OBJECT_0)
    {
        ok(FALSE, "The target thread did not pause\n");
        goto Cleanup;
    }

    QueuedTarget = Thread.Window;
    InterlockedExchange(&QueuedTargetActivations, 0);
    ok(SetForegroundWindow(Thread.Window), "Could not queue foreground activation\n");
    SetForegroundWindow(GetDesktopWindow());
    ok(GetForegroundWindow() == NULL, "The desktop should have no foreground window\n");

    SetEvent(Resume);
    if (!FlushForegroundEvents(&Thread))
    {
        ok(FALSE, "Could not flush the target queue\n");
        goto Cleanup;
    }

    Foreground = GetForegroundWindow();
    ok(Foreground == NULL, "The queued request selected foreground window %p\n", Foreground);
    Activations = InterlockedCompareExchange(&QueuedTargetActivations, 0, 0);
    ok(Activations == 0, "The queued request activated the target %ld times\n", Activations);

    SecondWindow = (HWND)SendMessageW(Thread.Window, WM_CREATE_SECOND_WINDOW, 0, 0);
    if (!SecondWindow)
    {
        ok(FALSE, "Could not create a second window on the target thread\n");
        goto Cleanup;
    }

    SetForegroundWindow(Window);
    ResetEvent(Resume);
    Posted = PostThreadMessageW(Thread.ThreadId,
                                WM_PAUSE_TEST_PUMP,
                                (WPARAM)Thread.Ready,
                                (LPARAM)Resume);
    if (!Posted || WaitWithMessages(Thread.Ready) != WAIT_OBJECT_0)
    {
        ok(FALSE, "Could not pause the target thread for repeated selection\n");
        goto Cleanup;
    }

    /* Check for an unexpected WM_ACTIVATE on the first window */
    InterlockedExchange(&QueuedTargetActivations, 0);
    ok(SetForegroundWindow(Thread.Window), "Could not queue activation of the first window\n");
    ok(SetForegroundWindow(Window), "Could not select the main window again\n");
    ok(SetForegroundWindow(SecondWindow), "Could not queue activation of the second window\n");
    SetEvent(Resume);
    if (!FlushForegroundEvents(&Thread))
    {
        ok(FALSE, "Could not flush the target queue after repeated selection\n");
        goto Cleanup;
    }

    ok(QueuedTargetActivations == 0, "The first window received %ld stale activation messages\n",
       QueuedTargetActivations);
    ok(GetForegroundWindow() == SecondWindow, "The second foreground request did not select its window\n");

    ResetEvent(Resume);
    Posted = PostThreadMessageW(Thread.ThreadId,
                                WM_RESTORE_TEST_FOREGROUND,
                                (WPARAM)SecondWindow,
                                (LPARAM)Resume);
    if (!Posted || WaitWithMessages(Thread.Ready) != WAIT_OBJECT_0)
    {
        ok(FALSE, "Could not pause the target thread before restoring foreground\n");
        goto Cleanup;
    }

    /* This time the target thread activates the second window directly */
    InterlockedExchange(&QueuedTargetActivations, 0);
    ok(SetForegroundWindow(Thread.Window), "Could not queue activation of the first window\n");
    ok(SetForegroundWindow(Window) && GetForegroundWindow() == Window,
       "Could not select the main window before restoring foreground\n");
    SetEvent(Resume);
    if (!FlushForegroundEvents(&Thread))
    {
        ok(FALSE, "Could not flush the queue after restoring foreground\n");
        goto Cleanup;
    }

    ok(Thread.RestoredForeground, "Could not synchronously restore the second window\n");
    ok(QueuedTargetActivations == 0, "The first window received %ld stale activation messages after restore\n",
       QueuedTargetActivations);
    ok(GetForegroundWindow() == SecondWindow, "A queued request replaced the restored second window\n");

    ok(SetForegroundWindow(Thread.Window), "Could not request foreground again\n");
    ok(WaitForForeground(Thread.Window), "The new foreground request did not activate its window\n");
    CheckForegroundRestoredOnDeactivation(Window, &Thread);
    CheckQueuedBackgroundActivation(Window, &Thread);

Cleanup:
    if (Resume)
    {
        SetEvent(Resume);
    }
    StopForegroundThread(&Thread);
    QueuedTarget = NULL;
    if (Resume)
    {
        CloseHandle(Resume);
    }
    SetForegroundWindow(Window);
    ok(WaitForForeground(Window), "Could not restore the main foreground window\n");
}

static VOID
TestQueuedDeactivation(
    _In_ HWND Window
)
{
    FOREGROUND_THREAD FocusThread = {0};
    FOREGROUND_THREAD OtherThread = {0};
    HANDLE Resume;
    HDESK InputDesktop = NULL;
    HDESK OtherDesktop = NULL;
    HWND Child;
    BOOL Attached = FALSE;
    BOOL Switched = FALSE;
    BOOL Posted;

    Resume = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!Resume ||
        !StartForegroundThread(&FocusThread, NULL) ||
        !StartForegroundThread(&OtherThread, NULL))
    {
        ok(FALSE, "Could not start the queued deactivation test\n");
        goto Cleanup;
    }

    SetForegroundWindow(Window);
    if (!WaitForForeground(Window))
    {
        ok(FALSE, "Could not make the main window foreground\n");
        goto Cleanup;
    }

    Attached = AttachThreadInput(GetCurrentThreadId(), FocusThread.ThreadId, TRUE);
    ok(Attached, "AttachThreadInput failed: %lu\n", GetLastError());
    if (!Attached)
    {
        goto Cleanup;
    }

    Child = (HWND)SendMessageW(FocusThread.Window, WM_CREATE_FOCUS_CHILD, (WPARAM)Window, 0);
    ok(Child != NULL, "Could not create the focus window\n");
    if (!Child)
    {
        goto Cleanup;
    }

    SetFocus(Child);
    if (GetFocus() != Child || GetForegroundWindow() != Window)
    {
        ok(FALSE, "Could not focus the child of the foreground window\n");
        goto Cleanup;
    }

    InputDesktop = OpenInputDesktop(0, FALSE, DESKTOP_SWITCHDESKTOP);
    OtherDesktop = CreateDesktopW(L"QueuedDeactivationDesktop",
                                  NULL,
                                  NULL,
                                  0,
                                  DESKTOP_ALL_ACCESS,
                                  NULL);
    Posted = PostThreadMessageW(FocusThread.ThreadId,
                                WM_PAUSE_TEST_PUMP,
                                (WPARAM)FocusThread.Ready,
                                (LPARAM)Resume);
    if (!Posted || WaitWithMessages(FocusThread.Ready) != WAIT_OBJECT_0)
    {
        ok(FALSE, "Could not pause the thread with focus\n");
        goto Cleanup;
    }

    PostMessageW(OtherThread.Window, WM_SELECT_FOREGROUND, 0, 0);
    if (!WaitForForeground(OtherThread.Window))
    {
        ok(FALSE, "The other queue did not become foreground\n");
        goto Cleanup;
    }

    /* The deactivation was posted to the child thread */
    SetForegroundWindow(Window);
    if (!WaitForForeground(Window))
    {
        ok(FALSE, "Could not restore the main foreground window\n");
        goto Cleanup;
    }

    /* Switch desktops with POSTEVENT_DAW pending on the original desktop */
    if (InputDesktop && OtherDesktop)
    {
        Switched = SwitchDesktop(OtherDesktop);
        ok(Switched, "Could not switch away from the restored foreground\n");
    }
    else
    {
        skip("Desktop switching unavailable during queued deactivation\n");
    }

    SetEvent(Resume);
    if (FlushForegroundEvents(&FocusThread))
    {
        if (Switched)
        {
            Switched = !SwitchDesktop(InputDesktop);
            ok(!Switched, "Could not return to the original input desktop\n");
            if (Switched)
            {
                goto Cleanup;
            }
        }
        ok(GetForegroundWindow() == Window, "The queued deactivation cleared the foreground window\n");
        ok(GetFocus() == Child, "The queued deactivation cleared keyboard focus\n");
    }
    else
    {
        ok(FALSE, "Could not flush the queue after restoring foreground\n");
    }

Cleanup:
    if (Switched)
    {
        SwitchDesktop(InputDesktop);
    }
    if (OtherDesktop)
    {
        CloseDesktop(OtherDesktop);
    }
    if (InputDesktop)
    {
        CloseDesktop(InputDesktop);
    }
    if (Resume)
    {
        SetEvent(Resume);
    }
    if (Attached)
    {
        AttachThreadInput(GetCurrentThreadId(), FocusThread.ThreadId, FALSE);
    }
    StopForegroundThread(&OtherThread);
    StopForegroundThread(&FocusThread);
    if (Resume)
    {
        CloseHandle(Resume);
    }
    SetForegroundWindow(Window);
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
    TestForegroundCallbacks(Window[0], Window[1], Window[2]);
    TestInputAttachment(Window[0]);
    TestQueuedForeground(Window[0]);
    TestQueuedDeactivation(Window[0]);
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
