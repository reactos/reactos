/*
 * PROJECT:     ReactOS Win32k subsystem
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Foreground window and input queue management
 * COPYRIGHT:   Copyright 2026 Gleb Surikov <glebs.surikovs@gmail.com>
 */

#include <win32k.h>
DBG_DEFAULT_CHANNEL(UserFocus);

PUSER_MESSAGE_QUEUE UserForegroundQueue;
PUSER_MESSAGE_QUEUE UserPreviousForegroundQueue;
PTHREADINFO UserForegroundThread;
ULONG UserForegroundActivationSequence;

typedef struct FOREGROUND_CONSOLE_CLIENT
{
    LIST_ENTRY Entry;
    PEPROCESS Process;
} FOREGROUND_CONSOLE_CLIENT, *PFOREGROUND_CONSOLE_CLIENT;

/* CONSRV can report focus before the client's first Win32k call */
static LIST_ENTRY PendingConsoleClients =
{
    &PendingConsoleClients, &PendingConsoleClients
};

/**
 * @return The console foreground entry for Process, or NULL.
 *
 * @pre The USER lock is held.
 */
_Requires_lock_held_(UserLock)
static
PFOREGROUND_CONSOLE_CLIENT
UserFgpFindPendingClient(_In_ PEPROCESS Process)
{
    PLIST_ENTRY Entry;

    for (Entry = PendingConsoleClients.Flink;
         Entry != &PendingConsoleClients;
         Entry = Entry->Flink)
    {
        PFOREGROUND_CONSOLE_CLIENT Client = CONTAINING_RECORD(Entry,
                                                              FOREGROUND_CONSOLE_CLIENT,
                                                              Entry);

        if (Client->Process == Process)
        {
            return Client;
        }
    }
    return NULL;
}

/**
 * @brief Remove a pending console request and release its process reference.
 */
_Requires_exclusive_lock_held_(UserLock)
static
VOID
UserFgpRemovePendingClient(_In_ PFOREGROUND_CONSOLE_CLIENT Client)
{
    RemoveEntryList(&Client->Entry);
    ObDereferenceObject(Client->Process);
    ExFreePoolWithTag(Client, USERTAG_CONSOLE_FOREGROUND);
}

/**
 * @brief Record an earlier console focus notification in the new PROCESSINFO.
 */
_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgInitConsoleProcess(_Inout_ PPROCESSINFO ProcessInfo)
{
    PFOREGROUND_CONSOLE_CLIENT Client;

    Client = UserFgpFindPendingClient(ProcessInfo->peProcess);
    if (Client)
    {
        ProcessInfo->W32PF_flags |= W32PF_CONSOLEFOREGROUND;
        UserFgpRemovePendingClient(Client);
    }
}

/**
 * @return The thread's process, or NULL if Thread is NULL or gptiDesktopThread.
 *
 * @pre The USER lock is held.
 */
_Requires_lock_held_(UserLock)
static
PPROCESSINFO
UserFgpGetInputProcess(_In_opt_ PTHREADINFO Thread)
{
    if (!Thread || Thread == gptiDesktopThread)
    {
        return NULL;
    }

    return Thread->ppi;
}

/**
 * @brief Set the process quantum and memory priority for foreground or background.
 *
 * @pre The USER lock is held exclusively.
 */
_Requires_exclusive_lock_held_(UserLock)
static
VOID
UserFgpApplyProcessPriority(
    _In_ PEPROCESS Process,
    _In_ BOOLEAN Foreground)
{
    PPROCESSINFO ProcessInfo;
    PSPROCESSPRIORITYMODE Mode = PsProcessPriorityBackground;

    if (Process->ProcessDelete)
    {
        return;
    }

    if (Foreground)
    {
        ProcessInfo = PsGetProcessWin32Process(Process);
        Mode = (ProcessInfo && ProcessInfo->SpinningThreadCount) ?
               PsProcessPriorityForegroundSpinning : PsProcessPriorityForeground;
    }

    PsSetProcessPriorityByClass(Process, Mode);
}

/**
 * @return Active queue of the input desktop or NULL.
 *
 * @pre The USER lock is held.
 *
 * @remark Take a reference before releasing USER or entering a callback if
 *         the queue must stay allocated. Query the selection again after a callback.
 */
_Requires_lock_held_(UserLock)
PUSER_MESSAGE_QUEUE
FASTCALL
UserFgGetInputQueue(VOID)
{
    PDESKTOP Desktop;

    ASSERT(UserIsEntered());
    Desktop = IntGetActiveDesktop();
    return Desktop ? Desktop->ActiveMessageQueue : NULL;
}

/**
 * @param Queue Previous foreground queue or NULL to clear it.
 *
 * @pre The USER lock is held exclusively.
 *
 * @remark The reference is released on replacement or queue destruction.
 */
_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgSetPreviousQueue(_In_opt_ PUSER_MESSAGE_QUEUE Queue)
{
    PUSER_MESSAGE_QUEUE PreviousQueue;

    ASSERT(UserIsEnteredExclusive());
    if (Queue == UserPreviousForegroundQueue)
    {
        return;
    }

    if (Queue)
    {
        IntReferenceMessageQueue(Queue);
    }

    PreviousQueue = UserPreviousForegroundQueue;
    UserPreviousForegroundQueue = Queue;

    if (PreviousQueue)
    {
        IntDereferenceMessageQueue(PreviousQueue);
    }
}

/**
 * @brief Link a desktop and its foreground queue in both directions.
 *
 * @param Desktop Desktop whose active queue is being changed.
 * @param Queue New active queue or NULL to clear it.
 *
 * @return TRUE on success. FALSE leaves the foreground state unchanged.
 *
 * @pre The USER lock is held exclusively.
 */
_Requires_exclusive_lock_held_(UserLock)
static
BOOLEAN
FASTCALL
UserFgpSetQueue(
    _In_opt_ PDESKTOP Desktop,
    _In_opt_ PUSER_MESSAGE_QUEUE Queue)
{
    PUSER_MESSAGE_QUEUE PreviousQueue;
    BOOLEAN InputDesktop;

    ASSERT(UserIsEnteredExclusive());
    if (!Desktop)
    {
        return FALSE;
    }
    InputDesktop = Desktop == IntGetActiveDesktop();

    if (Queue && (Queue->QF_flags & QF_INDESTROY))
    {
        return FALSE;
    }

    PreviousQueue = Desktop->ActiveMessageQueue;
    if (PreviousQueue == Queue)
    {
        if (InputDesktop)
        {
            UserForegroundQueue = Queue;
        }
        return TRUE;
    }

    if (Queue)
    {
        if (Queue->Desktop)
        {
            return FALSE;
        }

        IntReferenceMessageQueue(Queue);
    }

    /* Update the desktop and queue before dereferencing the old queue */
    if (Queue)
    {
        Queue->Desktop = Desktop;
    }
    Desktop->ActiveMessageQueue = Queue;
    if (InputDesktop)
    {
        UserForegroundQueue = Queue;
    }

    if (PreviousQueue)
    {
        ASSERT(PreviousQueue->Desktop == Desktop);
        PreviousQueue->Desktop = NULL;
        if (InputDesktop)
        {
            UserFgSetPreviousQueue(PreviousQueue);
        }
        IntDereferenceMessageQueue(PreviousQueue);
    }

    return TRUE;
}

/**
 * @brief Apply foreground scheduling for the selected input thread.
 *
 * @param Thread Thread selected for foreground input or NULL.
 *
 * @pre The USER lock is held exclusively.
 * @pre A non-NULL Thread belongs to the foreground queue.
 *
 * @remarks
 *     A console foreground request remains in effect across input thread changes.
 *     The shared desktop thread represents an empty foreground selection.
 */
_Requires_exclusive_lock_held_(UserLock)
static
VOID
FASTCALL
UserFgpSetInputThread(_In_opt_ PTHREADINFO Thread)
{
    PDESKTOP Desktop;
    PPROCESSINFO PreviousProcess;
    PPROCESSINFO Process;

    ASSERT(UserIsEnteredExclusive());
    if (Thread)
    {
        ASSERT(Thread->MessageQueue == UserForegroundQueue);
    }

    PreviousProcess = UserFgpGetInputProcess(UserForegroundThread);
    Process = UserFgpGetInputProcess(Thread);

    Desktop = IntGetActiveDesktop();
    if (Desktop)
    {
        if (Thread == gptiDesktopThread)
        {
            Desktop->ForegroundThread = NULL;
        }
        else
        {
            if (Thread)
            {
                ASSERT(Thread->rpdesk == Desktop);
            }
            Desktop->ForegroundThread = Thread;
        }
    }
    UserForegroundThread = Thread;

    /* The foreground process has not changed */
    if (Process == PreviousProcess)
    {
        return;
    }

    if (PreviousProcess && !(PreviousProcess->W32PF_flags & W32PF_CONSOLEFOREGROUND))
    {
        UserFgpApplyProcessPriority(PreviousProcess->peProcess, FALSE);
    }

    if (Process && !(Process->W32PF_flags & W32PF_CONSOLEFOREGROUND))
    {
        UserFgpApplyProcessPriority(Process->peProcess, TRUE);
    }
}

/**
 * @brief Record the focused thread of the desktop's active queue.
 *
 * @param Thread Thread that received keyboard focus.
 *
 * @pre USER is held exclusively.
 * @pre The queue's focus window is set.
 *
 * @remark Update process scheduling only for the input desktop.
 */
_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgSetFocusThread(_In_ PTHREADINFO Thread)
{
    PDESKTOP Desktop;
    PUSER_MESSAGE_QUEUE Queue;

    ASSERT(UserIsEnteredExclusive());

    Desktop = Thread->rpdesk;
    Queue = Thread->MessageQueue;
    if (!Desktop || !Queue ||
        Queue != Desktop->ActiveMessageQueue ||
        (Thread->TIF_flags & TIF_INCLEANUP))
    {
        return;
    }

    if (Desktop == IntGetActiveDesktop())
    {
        if (Thread != UserForegroundThread)
        {
            UserFgpSetInputThread(Thread);
        }
    }
    else if (Thread != gptiDesktopThread)
    {
        Desktop->ForegroundThread = Thread;
    }
}

/**
 * @brief Apply scheduling treatment for a console client.
 *
 * @param Process Console client process.
 * @param Foreground TRUE while the client's console has focus.
 *
 * @pre USER is held exclusively.
 */
_Requires_exclusive_lock_held_(UserLock)
NTSTATUS
FASTCALL
UserFgSetConsoleProcess(
    _In_ PEPROCESS Process,
    _In_ BOOLEAN Foreground)
{
    PFOREGROUND_CONSOLE_CLIENT Client;
    PPROCESSINFO ProcessInfo;

    ASSERT(UserIsEnteredExclusive());

    ProcessInfo = PsGetProcessWin32Process(Process);
    if (ProcessInfo)
    {
        if (BooleanFlagOn(ProcessInfo->W32PF_flags, W32PF_CONSOLEFOREGROUND) == Foreground)
        {
            return STATUS_SUCCESS;
        }

        if (Foreground)
        {
            ProcessInfo->W32PF_flags |= W32PF_CONSOLEFOREGROUND;
        }
        else
        {
            ProcessInfo->W32PF_flags &= ~W32PF_CONSOLEFOREGROUND;
        }

        /* The client may have activated a window of its own */
        if (UserFgpGetInputProcess(UserForegroundThread) != ProcessInfo)
        {
            UserFgpApplyProcessPriority(Process, Foreground);
        }

        return STATUS_SUCCESS;
    }

    Client = UserFgpFindPendingClient(Process);

    if (Foreground)
    {
        if (Client || Process->ProcessDelete)
        {
            return STATUS_SUCCESS;
        }

        Client = ExAllocatePoolWithTag(PagedPool, sizeof(*Client), USERTAG_CONSOLE_FOREGROUND);
        if (!Client)
        {
            return STATUS_NO_MEMORY;
        }

        /* CONSRV clears the request on focus loss or console detach */
        ObReferenceObject(Process);
        Client->Process = Process;
        InsertHeadList(&PendingConsoleClients, &Client->Entry);
    }
    else
    {
        if (!Client)
        {
            return STATUS_SUCCESS;
        }

        UserFgpRemovePendingClient(Client);
    }

    UserFgpApplyProcessPriority(Process, Foreground);

    return STATUS_SUCCESS;
}

/**
 * @brief Adjust the foreground process quantum when the first GUI thread
 *        starts spinning or the last one stops.
 *
 * @param Thread Thread entering or leaving a polling loop.
 * @param Spinning TRUE when the thread is spinning on an empty queue.
 *
 * @remarks
 * PsChangeQuantumTable recomputes the quantum from memory priority.
 * If the process keeps spinning, USER requests the shorter quantum
 * again when the process gets back the foreground.
 *
 * @pre USER is held exclusively.
 */
_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgSetThreadSpinning(
    _Inout_ PTHREADINFO Thread,
    _In_ BOOLEAN Spinning)
{
    PPROCESSINFO ProcessInfo;
    PEPROCESS Process;
    BOOLEAN ConsoleForeground;

    ASSERT(UserIsEnteredExclusive());

    if (Thread->SpinningOnEmptyQueue == Spinning)
    {
        return;
    }

    ProcessInfo = Thread->ppi;
    Thread->SpinningOnEmptyQueue = Spinning;
    if (Spinning)
    {
        ProcessInfo->SpinningThreadCount += 1;
        if (ProcessInfo->SpinningThreadCount != 1)
        {
            return;
        }
    }
    else
    {
        ASSERT(ProcessInfo->SpinningThreadCount != 0);
        ProcessInfo->SpinningThreadCount -= 1;
        if (ProcessInfo->SpinningThreadCount != 0)
        {
            return;
        }
    }

    Process = PsGetThreadProcess(Thread->pEThread);
    if (Process->ProcessDelete)
    {
        return;
    }

    ConsoleForeground = BooleanFlagOn(ProcessInfo->W32PF_flags, W32PF_CONSOLEFOREGROUND);
    if (!ConsoleForeground && UserFgpGetInputProcess(UserForegroundThread) != ProcessInfo)
    {
        return;
    }

    if (!Spinning && !ConsoleForeground && (Thread->TIF_flags & TIF_INCLEANUP) &&
        ProcessInfo->cThreads == 1)
    {
        return;
    }

    PsSetProcessPriorityByClass(Process,
                                Spinning ? PsProcessPrioritySpinning : PsProcessPriorityForeground);
}

/**
 * @brief Select the foreground queue and its input thread together.
 *
 * @param Thread New foreground thread or NULL to clear the foreground selection.
 *
 * @return TRUE if the queue and thread were selected. FALSE leaves both unchanged.
 *
 * @pre The USER lock is held exclusively.
 */
_Requires_exclusive_lock_held_(UserLock)
BOOLEAN
FASTCALL
UserFgSetForegroundThread(_In_opt_ PTHREADINFO Thread)
{
    ASSERT(UserIsEnteredExclusive());
    if (Thread)
    {
        if (Thread->TIF_flags & TIF_INCLEANUP)
        {
            return FALSE;
        }

        if (!Thread->MessageQueue)
        {
            return FALSE;
        }

        if (Thread != gptiDesktopThread && Thread->rpdesk != IntGetActiveDesktop())
        {
            return FALSE;
        }
    }

    if (!UserFgpSetQueue(IntGetActiveDesktop(), Thread ? Thread->MessageQueue : NULL))
    {
        return FALSE;
    }

    /* A new foreground selection supersedes queued activation requests */
    UserForegroundActivationSequence += 1;
    UserFgpSetInputThread(Thread);
    return TRUE;
}

/**
 * @brief Select the foreground queue and thread after a merge or split.
 *
 * @param Desktop Desktop whose foreground queue was merged or split.
 *
 * @param Queue Queue that received the foreground windows.
 *
 * @pre The USER lock is held exclusively. Queue membership is complete.
 */
_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgSelectInputQueue(
    _Inout_ PDESKTOP Desktop,
    _Inout_ PUSER_MESSAGE_QUEUE Queue)
{
    PLIST_ENTRY Entry;
    PTHREADINFO Thread = Queue->spwndFocus ? Queue->spwndFocus->head.pti : NULL;

    ASSERT(UserIsEnteredExclusive());

    if (!Thread || (Thread->TIF_flags & TIF_INCLEANUP))
    {
        Thread = Queue->spwndActive ?
            Queue->spwndActive->head.pti :
            Desktop->ForegroundThread;
    }

    if (!Thread ||
        Thread->MessageQueue != Queue ||
        Thread->rpdesk != Desktop ||
        (Thread->TIF_flags & TIF_INCLEANUP))
    {
        Thread = NULL;

        for (Entry = Queue->Threads.Flink;
             Entry != &Queue->Threads;
             Entry = Entry->Flink)
        {
            PTHREADINFO Member = CONTAINING_RECORD(Entry,
                                                   THREADINFO,
                                                   MessageQueueLink);

            if (Member->rpdesk == Desktop && !(Member->TIF_flags & TIF_INCLEANUP))
            {
                Thread = Member;
                break;
            }
        }
    }

    if (!UserFgpSetQueue(Desktop, Thread ? Queue : NULL))
    {
        ASSERT(FALSE);
        return;
    }

    if (Desktop == IntGetActiveDesktop())
    {
        UserFgpSetInputThread(Thread);
    }
    else
    {
        Desktop->ForegroundThread = Thread;
    }
}

/**
 * @param Queue Queue whose foreground associations are being removed.
 *
 * @pre The USER lock is held exclusively.
 * @pre The caller holds a queue reference.
 */
_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgClearQueue(_In_ PUSER_MESSAGE_QUEUE Queue)
{
    PDESKTOP Desktop;

    ASSERT(UserIsEnteredExclusive());
    if (UserForegroundThread && UserForegroundThread->MessageQueue == Queue)
    {
        UserFgpSetInputThread(NULL);
    }

    if (UserForegroundQueue == Queue)
    {
        UserForegroundActivationSequence += 1;
        UserForegroundQueue = NULL;
    }

    if (UserPreviousForegroundQueue == Queue)
    {
        UserFgSetPreviousQueue(NULL);
    }

    Desktop = Queue->Desktop;
    if (Desktop)
    {
        ASSERT(Desktop->ActiveMessageQueue == Queue);
        Desktop->ForegroundThread = NULL;
        Desktop->ActiveMessageQueue = NULL;
        Queue->Desktop = NULL;
        IntDereferenceMessageQueue(Queue);
    }
}

/**
 * @param Thread Thread leaving the GUI subsystem.
 *
 * @pre The USER lock is held exclusively.
 */
_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgClearThread(_In_ PTHREADINFO Thread)
{
    ASSERT(UserIsEnteredExclusive());

    /* Clear the last-input thread before it leaves its desktop */
    if (ptiLastInput == Thread)
    {
        ptiLastInput = NULL;
    }

    if (Thread->rpdesk && Thread->rpdesk->ForegroundThread == Thread)
    {
        Thread->rpdesk->ForegroundThread = NULL;
    }

    if (UserForegroundThread == Thread)
    {
        UserFgpSetInputThread(NULL);
    }
}

/**
 * @brief Restore the foreground selection when the input desktop changes.
 *
 * @param Desktop New input desktop, already selected by NtUserSwitchDesktop.
 *
 * @pre The USER lock is held exclusively.
 */
_Requires_exclusive_lock_held_(UserLock)
VOID
FASTCALL
UserFgSwitchDesktop(_In_ PDESKTOP Desktop)
{
    PTHREADINFO Thread;
    PDESKTOP PreviousDesktop;

    ASSERT(UserIsEnteredExclusive());
    ASSERT(Desktop == IntGetActiveDesktop());

    if (ptiLastInput && ptiLastInput->rpdesk != Desktop)
    {
        ptiLastInput = NULL;
    }

    /* The desktop thread shares one input queue across all desktops */
    if (UserForegroundThread &&
        UserForegroundThread == gptiDesktopThread &&
        UserForegroundQueue)
    {
        PreviousDesktop = UserForegroundQueue->Desktop;
        if (PreviousDesktop && PreviousDesktop != Desktop)
        {
            UserFgpSetQueue(PreviousDesktop, NULL);
        }
    }

    Thread = Desktop->ForegroundThread;

    if (!Thread && !Desktop->ActiveMessageQueue)
    {
        Thread = gptiDesktopThread;
        if (Thread && !UserFgpSetQueue(Desktop, Thread->MessageQueue))
        {
            Thread = NULL;
        }
    }

    if (Thread)
    {
        ASSERT(!(Thread->TIF_flags & TIF_INCLEANUP));
        ASSERT(Thread->MessageQueue == Desktop->ActiveMessageQueue);
        if (Thread != gptiDesktopThread)
        {
            ASSERT(Thread->rpdesk == Desktop);
        }
    }

    UserFgSetPreviousQueue(NULL);
    UserForegroundActivationSequence += 1;
    UserForegroundQueue = Desktop->ActiveMessageQueue;
    UserFgpSetInputThread(Thread);
}
