/*
 * PROJECT:     ReactOS Win32k subsystem
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Header file for foreground window and input queue management
 * COPYRIGHT:   Copyright 2026 Gleb Surikov <glebs.surikovs@gmail.com>
 */

#pragma once

extern PUSER_MESSAGE_QUEUE UserForegroundQueue;
extern PUSER_MESSAGE_QUEUE UserPreviousForegroundQueue;
extern PTHREADINFO UserForegroundThread;
extern ULONG UserForegroundActivationSequence;

_Requires_lock_held_(UserLock)
PUSER_MESSAGE_QUEUE
FASTCALL
UserFgGetInputQueue(
    VOID
);

_Requires_exclusive_lock_held_(UserLock)
BOOLEAN
FASTCALL
UserFgSetForegroundThread(
    _In_opt_ PTHREADINFO Thread
);

_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgSetFocusThread(
    _In_ PTHREADINFO Thread
);

_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgInitConsoleProcess(
    _Inout_ PPROCESSINFO ProcessInfo
);

_Requires_exclusive_lock_held_(UserLock)
NTSTATUS
FASTCALL
UserFgSetConsoleProcess(
    _In_ PEPROCESS Process,
    _In_ BOOLEAN Foreground
);

_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgSetThreadSpinning(
    _Inout_ PTHREADINFO Thread,
    _In_ BOOLEAN Spinning
);

_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgSetPreviousQueue(
    _In_opt_ PUSER_MESSAGE_QUEUE Queue
);

_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgClearQueue(
    _In_ PUSER_MESSAGE_QUEUE Queue
);

_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgClearThread(
    _In_ PTHREADINFO Thread
);

_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgSwitchDesktop(
    _In_ PDESKTOP Desktop
);

_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgSelectInputQueue(
    _Inout_ PDESKTOP Desktop,
    _Inout_ PUSER_MESSAGE_QUEUE Queue
);
