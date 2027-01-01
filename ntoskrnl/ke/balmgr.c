/*
* PROJECT:         ReactOS Kernel
* LICENSE:         GPL - See COPYING in the top level directory
* FILE:            ntoskrnl/ke/balmgr.c
* PURPOSE:         Balance Set Manager
* PROGRAMMERS:     Alex Ionescu (alex.ionescu@reactos.org)
*/

/* INCLUDES ******************************************************************/

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

/* GLOBALS *******************************************************************/

#define THREAD_BOOST_PRIORITY (LOW_REALTIME_PRIORITY - 1)
#define READY_WAIT_TICKS 300

ULONG KiReadyScanLast;

/* PRIVATE FUNCTIONS *********************************************************/

VOID
NTAPI
KiScanReadyQueues(IN PKDPC Dpc,
                  IN PVOID DeferredContext,
                  IN PVOID SystemArgument1,
                  IN PVOID SystemArgument2)
{
    PULONG ScanLast = DeferredContext;
    ULONG ScanIndex = *ScanLast;
    ULONG Count = 10, Number = 16;
    PKPRCB Prcb = KiProcessorBlock[ScanIndex];
    ULONG Index = Prcb->QueueIndex;
    ULONG CurrentTick;
    ULONG Summary, Priorities;
    KIRQL OldIrql;
    PLIST_ENTRY ListHead, NextEntry, Entry;
    PKTHREAD Thread;

    /* Lock the dispatcher and PRCB */
    OldIrql = KiAcquireDispatcherLock();
    KiAcquirePrcbLock(Prcb);

    /* Read the tick count under the PRCB lock to avoid underflow for newly queued threads */
    CurrentTick = KeTickCount.LowPart;

    /* Exclude the zero page priority and priorities >= THREAD_BOOST_PRIORITY */
    Summary = Prcb->ReadySummary & (PRIORITY_MASK(THREAD_BOOST_PRIORITY) - 2);

    /* Check up to Number threads and boost up to Count of them */
    while (Summary && Number && Count)
    {
        /* Find the next nonempty queue at or above Index (or wrap around) */
        Priorities = Summary & (~0UL << Index);
        BitScanForward(&Index, Priorities ? Priorities : Summary);

        /* Don't scan this queue again when we wrap around */
        Summary &= ~PRIORITY_MASK(Index);

        ListHead = &Prcb->DispatcherReadyListHead[Index];

        /* Sanity check */
        ASSERT(!IsListEmpty(ListHead));
        NextEntry = ListHead->Flink;
        do
        {
            /* Select a thread */
            Thread = CONTAINING_RECORD(NextEntry,
                                       KTHREAD,
                                       WaitListEntry);
            ASSERT(Thread->Priority == Index);

            /* Go to the next entry */
            Entry = NextEntry;
            NextEntry = Entry->Flink;
            Number--;

            /* Check if the thread has been waiting too long */
            if (CurrentTick - Thread->WaitTime < READY_WAIT_TICKS)
            {
                continue;
            }

            /* Remove the thread from the queue */
            if (RemoveEntryList(Entry))
            {
                /* The list is empty now */
                Prcb->ReadySummary &= ~PRIORITY_MASK(Index);
            }

            /* Verify priority decrement and set the new one */
            ASSERT((Thread->PriorityDecrement >= 0) &&
                   (Thread->PriorityDecrement <= Thread->Priority));
            Thread->PriorityDecrement += THREAD_BOOST_PRIORITY - Thread->Priority;

            /* Update priority and insert into ready list */
            Thread->Priority = THREAD_BOOST_PRIORITY;
            Thread->Quantum = WAIT_QUANTUM_DECREMENT * 4;
            KiInsertDeferredReadyList(Thread);
            Count--;
        } while ((NextEntry != ListHead) && Number && Count);

        Index++;
    }

    /* Update the queue index for next time */
    if ((Count) && (Number))
    {
        /* Reset the queue at index 1 */
        Prcb->QueueIndex = 1;
    }
    else
    {
        /* Set the index we're in now */
        Prcb->QueueIndex = Index;
    }

    /* Release the locks and dispatcher */
    KiReleasePrcbLock(Prcb);
    KiReleaseDispatcherLock(OldIrql);

    /* Increment the CPU number for next time and normalize to CPU count */
    ScanIndex++;
    if (ScanIndex == KeNumberProcessors) ScanIndex = 0;

    /* Return the index */
    *ScanLast = ScanIndex;
}

VOID
NTAPI
KeBalanceSetManager(IN PVOID Context)
{
    KDPC ScanDpc;
    KTIMER PeriodTimer;
    LARGE_INTEGER DueTime;
    KWAIT_BLOCK WaitBlockArray[1];
    PVOID WaitObjects[1];
    NTSTATUS Status;

    /* Set us at a low real-time priority level */
    KeSetPriorityThread(KeGetCurrentThread(), LOW_REALTIME_PRIORITY);

    /* Setup the timer and scanner DPC */
    KeInitializeTimerEx(&PeriodTimer, SynchronizationTimer);
    KeInitializeDpc(&ScanDpc, KiScanReadyQueues, &KiReadyScanLast);

    /* Setup the periodic timer */
    DueTime.QuadPart = -1 * 10 * 1000 * 1000;
    KeSetTimerEx(&PeriodTimer, DueTime, 1000, &ScanDpc);

    /* Setup the wait objects */
    WaitObjects[0] = &PeriodTimer;
    //WaitObjects[1] = MmWorkingSetManagerEvent; // NO WS Management Yet!

    /* Start wait loop */
    do
    {
        /* Wait on our objects */
        Status = KeWaitForMultipleObjects(1,
                                          WaitObjects,
                                          WaitAny,
                                          Executive,
                                          KernelMode,
                                          FALSE,
                                          NULL,
                                          WaitBlockArray);
        switch (Status)
        {
            /* Check if our timer expired */
            case STATUS_WAIT_0:

                /* Adjust lookaside lists */
                //ExAdjustLookasideDepth();

                /* Call the working set manager */
                //MmWorkingSetManager();

                /* FIXME: Outswap stacks */

                /* Done */
                break;

            /* Check if the working set manager notified us */
            case STATUS_WAIT_1:

                /* Call the working set manager */
                //MmWorkingSetManager();
                break;

            /* Anything else */
            default:
                DPRINT1("BALMGR: Illegal wait status, %lx =\n", Status);
                break;
        }
    } while (TRUE);
}
