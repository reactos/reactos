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
UserFgSetThread(
    _In_opt_ PTHREADINFO Thread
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
BOOLEAN
FASTCALL
UserFgAttachInputQueue(
    _In_ PTHREADINFO From,
    _In_ PTHREADINFO To
);

_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgDetachInputQueue(
    _In_ PTHREADINFO From,
    _In_ PTHREADINFO To
);
