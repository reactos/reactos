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
VOID
FASTCALL
UserFgSetQueue(
    _In_opt_ PUSER_MESSAGE_QUEUE NewQueue
);
