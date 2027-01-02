/*
 * PROJECT:     ReactOS Broadcom NetXtreme Driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Interrupt handlers
 * COPYRIGHT:   Copyright 2021-2022 Scott Maday <coldasdryice1@gmail.com>
 */

#include "nic.h"

#define NDEBUG
#include <debug.h>

static
VOID
B57XXReturnHostBuffer(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ PB57XX_RX_CONTEXT RxContext)
{
    PB57XX_RECEIVE_PRODUCER_BLOCK StandardProducer = &Adapter->StandardProducer;
    PB57XX_RECEIVE_BUFFER_DESCRIPTOR BufferDescriptor;
    ULONG ProducerIndex;

    ProducerIndex = StandardProducer->Index;

    BufferDescriptor = &StandardProducer->pRing[ProducerIndex];
    BufferDescriptor->Opaque = (ULONG)((ULONG_PTR)RxContext - (ULONG_PTR)Adapter->RxContext);
    BufferDescriptor->HostAddress.LowPart = RxContext->PhysicalAddress.LowPart;
    BufferDescriptor->HostAddress.HighPart = RxContext->PhysicalAddress.HighPart;

    ProducerIndex = (ProducerIndex + 1) & (StandardProducer->Count - 1);

    /* Tell the hardware that the BD can be reused for new RX frames */
    B57XXWriteMailbox(Adapter, B57XX_MBOX_STD_RXP_RING_INDEX, ProducerIndex);
    StandardProducer->Index = ProducerIndex;
}

VOID
NTAPI
MiniportReturnPacket(
    _In_ NDIS_HANDLE MiniportAdapterContext,
    _In_ PNDIS_PACKET Packet)
{
    PB57XX_ADAPTER Adapter = MiniportAdapterContext;
    PB57XX_RX_CONTEXT RxContext;

    RxContext = *B57XX_RX_CONTEXT_FROM_PACKET(Packet);
    ASSERT(RxContext->Signature == B57XX_RX_CONTEXT_SIGNATURE);

    NdisAcquireSpinLock(&Adapter->ReceiveLock);

    B57XXReturnHostBuffer(Adapter, RxContext);

    Adapter->RxBuffersFree++;

    NdisReleaseSpinLock(&Adapter->ReceiveLock);
}

static
VOID
B57XXIndicateReceivePackets(
    _In_ PB57XX_ADAPTER Adapter,
    _In_reads_(PacketsToIndicate) PNDIS_PACKET* ReceiveArray,
    _In_ ULONG PacketsToIndicate)
{
    PNDIS_PACKET Packet;
    PB57XX_RX_CONTEXT RxContext;
    ULONG i;

    NdisDprReleaseSpinLock(&Adapter->ReceiveLock);

    NdisMIndicateReceivePacket(Adapter->MiniportAdapterHandle,
                               ReceiveArray,
                               PacketsToIndicate);

    NdisDprAcquireSpinLock(&Adapter->ReceiveLock);

    for (i = 0; i < PacketsToIndicate; ++i)
    {
        Packet = ReceiveArray[i];
        RxContext = *B57XX_RX_CONTEXT_FROM_PACKET(Packet);

        /* Reuse the buffer immediately */
        if (RxContext->Flags & B57XX_RX_FLAG_RECLAIM)
        {
            RxContext->Flags &= ~B57XX_RX_FLAG_RECLAIM;

            B57XXReturnHostBuffer(Adapter, RxContext);
        }
    }
}

static
VOID
B57XXHandleRxVlan(
    _In_ PB57XX_RECEIVE_BUFFER_DESCRIPTOR ReceiveDescriptor,
    _Out_ PNDIS_PACKET Packet)
{
    NDIS_PACKET_8021Q_INFO VlanTag;

    VlanTag.Value = NDIS_PER_PACKET_INFO_FROM_PACKET(Packet, Ieee8021QInfo);

    if (ReceiveDescriptor->Flags & B57XX_RBD_VLAN_TAG)
    {
        USHORT Control = ReceiveDescriptor->VLANTag;

        VlanTag.TagHeader.VlanId = Control & 0xFFF;
        VlanTag.TagHeader.CanonicalFormatId = (Control >> 12) & 1;
        VlanTag.TagHeader.UserPriority = (Control >> 13) & 7;
    }
    else
    {
        VlanTag.Value = NULL;
    }

    NDIS_PER_PACKET_INFO_FROM_PACKET(Packet, Ieee8021QInfo) = VlanTag.Value;
}

static
VOID
B57XXHandleRxReceivedFrames(
    _In_ PB57XX_ADAPTER Adapter)
{
    PB57XX_RECEIVE_CONSUMER_BLOCK ReturnConsumer = &Adapter->ReturnConsumer[0];
    ULONG ProducerIndex, ConsumerIndex;
    ULONG PacketsToIndicate = 0;
    PNDIS_PACKET ReceiveArray[32];

    ConsumerIndex = ReturnConsumer->Index;
    ProducerIndex = Adapter->Status.pBlock->RingIndexPairs[0].ReceiveProducerIndex;
    KeMemoryBarrierWithoutFence();

    /* No RX traffic */
    if (ConsumerIndex == ProducerIndex)
        return;

    while (ConsumerIndex != ProducerIndex)
    {
        PB57XX_RECEIVE_BUFFER_DESCRIPTOR ReceiveDescriptor;
        PB57XX_RX_CONTEXT RxContext;
        PNDIS_PACKET Packet;

        ReceiveDescriptor = &ReturnConsumer->pRing[ConsumerIndex];
        ConsumerIndex = (ConsumerIndex + 1) & (ReturnConsumer->Count - 1);

        RxContext = (PB57XX_RX_CONTEXT)((ULONG_PTR)Adapter->RxContext + ReceiveDescriptor->Opaque);
        ASSERT(RxContext->Signature == B57XX_RX_CONTEXT_SIGNATURE);

        NDIS_DbgPrint(MAX_TRACE, ("RX packet %lu\n", ReceiveDescriptor->Length));

        if (ReceiveDescriptor->Flags & B57XX_RBD_FRAME_HAS_ERROR)
        {
            NDIS_MinDbgPrint("RX error (0x%x)\n", ReceiveDescriptor->Flags);

            B57XXReturnHostBuffer(Adapter, RxContext);
            continue;
        }

        NdisAdjustBufferLength(RxContext->Mdl, ReceiveDescriptor->Length);

        /* Receive buffers are in cached memory */
        NdisFlushBuffer(RxContext->Mdl, FALSE);

        Packet = RxContext->Packet;

        /* Check VLAN tag stripping */
        if (Adapter->Offload.VlanTagging || Adapter->Offload.PacketPriority)
        {
            B57XXHandleRxVlan(ReceiveDescriptor, Packet);
        }

        if (Adapter->RxBuffersFree > 8)
        {
            Adapter->RxBuffersFree--;
            NDIS_SET_PACKET_STATUS(Packet, NDIS_STATUS_SUCCESS);
        }
        else
        {
            RxContext->Flags |= B57XX_RX_FLAG_RECLAIM;
            NDIS_SET_PACKET_STATUS(Packet, NDIS_STATUS_RESOURCES);
        }

        ReceiveArray[PacketsToIndicate++] = Packet;

        /* Pass the packets up */
        if (PacketsToIndicate >= RTL_NUMBER_OF(ReceiveArray))
        {
            B57XXIndicateReceivePackets(Adapter, ReceiveArray, PacketsToIndicate);
            PacketsToIndicate = 0;
        }
    }

    /* Update the RX Return Ring consumer pointer */
    B57XXWriteMailbox(Adapter, B57XX_MBOX_RXC_RET_RING_INDEX1, ConsumerIndex);
    ReturnConsumer->Index = ConsumerIndex;

    /* Pass the packets up */
    if (PacketsToIndicate)
    {
        B57XXIndicateReceivePackets(Adapter, ReceiveArray, PacketsToIndicate);
    }
}

static
VOID
B57XXHandleRx(
    _In_ PB57XX_ADAPTER Adapter)
{
    NdisDprAcquireSpinLock(&Adapter->ReceiveLock);

    B57XXHandleRxReceivedFrames(Adapter);

    NdisDprReleaseSpinLock(&Adapter->ReceiveLock);
}

static
VOID
B57XXHandleTxCompletedFrames(
    _In_ PB57XX_ADAPTER Adapter,
    _Inout_ PLIST_ENTRY SendReadyList)
{
    PB57XX_SEND_BLOCK SendProducer = &Adapter->SendProducer[0];
    ULONG HwConsumerIndex, ConsumerIndex;

    HwConsumerIndex = Adapter->Status.pBlock->RingIndexPairs[0].SendConsumerIndex;
    ConsumerIndex = SendProducer->ConsumerIndex;
    KeMemoryBarrierWithoutFence();

    while (ConsumerIndex != HwConsumerIndex)
    {
        PB57XX_TX_CONTEXT TxContext = &SendProducer->TxContext[ConsumerIndex];

        InsertTailList(SendReadyList, B57XX_LIST_ENTRY_FROM_PACKET(TxContext->Packet));

        B57XX_RELEASE_TX_CONTEXT(Adapter, SendProducer, TxContext);

        ConsumerIndex = (ConsumerIndex + TxContext->UsedDescriptors) & (SendProducer->Count - 1);
    }

    SendProducer->ConsumerIndex = ConsumerIndex;
}

static
VOID
B57XXHandleTx(
    _In_ PB57XX_ADAPTER Adapter)
{
    LIST_ENTRY SendReadyList;

    InitializeListHead(&SendReadyList);

    NdisDprAcquireSpinLock(&Adapter->SendLock);

    B57XXHandleTxCompletedFrames(Adapter, &SendReadyList);

    if (!IsListEmpty(&Adapter->SendQueueList))
    {
        NICSendPackets(Adapter, NULL, 0);
    }

    NdisDprReleaseSpinLock(&Adapter->SendLock);

    while (!IsListEmpty(&SendReadyList))
    {
        PLIST_ENTRY Entry = RemoveHeadList(&SendReadyList);

        NDIS_DbgPrint(MAX_TRACE, ("Complete TX packet %p\n", B57XX_PACKET_FROM_LIST_ENTRY(Entry)));

        NdisMSendComplete(Adapter->MiniportAdapterHandle,
                          B57XX_PACKET_FROM_LIST_ENTRY(Entry),
                          NDIS_STATUS_SUCCESS);
    }
}

static
BOOLEAN
NTAPI
B57XXReenableInterruptsUntagged(
    _In_ PVOID SynchronizeContext)
{
    PB57XX_ADAPTER Adapter = SynchronizeContext;
    ULONG Value;

    /* Re-enable interrups */
    B57XXWriteMailbox(Adapter, B57XX_MBOX_INT_MAILBOX0, 0);

    /* Force update of status block */
    Value = B57XXReadReg(Adapter, B57XX_REG_MISC_LOCAL_CTRL);

    /*
     * It is possible for an event to occur after handling all interrupts
     * in MiniportHandleInterrupt() but before we re-enable interrupts on the NIC.
     * Since the interrupts are cleared whenever the B57XX_MBOX_INT_MAILBOX0 is written,
     * such an event would be lost. To prevent this, force a software generated interrupt.
     */
    if (Adapter->Status.pBlock->Status & B57XX_SB_UPDATED)
    {
        Value |= B57XX_MISC_LOCAL_CTRL_SETINT;
        B57XXWriteReg(Adapter, B57XX_REG_MISC_LOCAL_CTRL, Value);
    }

    return TRUE;
}

static
BOOLEAN
B57XXInterruptCheckAvailability(
    _In_ PB57XX_ADAPTER Adapter)
{
    /* Force update of status block */
    B57XXReadReg(Adapter, B57XX_MBOX_INT_MAILBOX0 + 4);

    return !!(Adapter->Status.pBlock->Status & B57XX_SB_UPDATED);
}

VOID
NTAPI
MiniportHandleInterrupt(
    _In_ NDIS_HANDLE MiniportAdapterContext)
{
    PB57XX_ADAPTER Adapter = MiniportAdapterContext;
    BOOLEAN LinkStateChange = FALSE;
    ULONG i;

    if (!Adapter->AdapterActive)
        return;

    for (i = 0; i < B57XX_INTERRUPT_PROCESSING_LIMIT; i++)
    {
        /* Use the tag value as a marker of the last TX/RX indication */
        Adapter->Status.LastTag = Adapter->Status.pBlock->StatusTag;
        Adapter->Status.pBlock->Status &= ~B57XX_SB_UPDATED;
        KeMemoryBarrierWithoutFence();

        /* Process any link changes */
        if (Adapter->Status.pBlock->Status & B57XX_SB_LINKSTATE)
        {
            Adapter->Status.pBlock->Status &= ~B57XX_SB_LINKSTATE;

            LinkStateChange = TRUE;
            NDIS_MinDbgPrint("Link state change\n");

            NdisMIndicateStatus(Adapter->MiniportAdapterHandle,
                                NICUpdateLinkStatus(Adapter),
                                NULL,
                                0);
            NdisMIndicateStatusComplete(Adapter->MiniportAdapterHandle);
        }

        /* Process any received frames (receive interrupts) */
        B57XXHandleRx(Adapter);

        /* Process any completed frames (transmit interrupts) */
        B57XXHandleTx(Adapter);

        /* Check if new events have occurred */
        if (!B57XXInterruptCheckAvailability(Adapter))
            break;
    }

    if (Adapter->Status.pBlock->Status & B57XX_SB_ERROR)
    {
        // It may "error" due to the link state change generating a MAC attention
        if (LinkStateChange == FALSE)
        {
            NDIS_MinDbgPrint("Error detected\n");
            NICOutputDebugInfo(Adapter);
        }

        Adapter->Status.pBlock->Status &= ~B57XX_SB_ERROR;
    }

    /* Re-enable interrupts */
    if (Adapter->Flags & B57XX_FLAG_USE_TAGGED_STATUS)
    {
        B57XXWriteMailbox(Adapter,
                          B57XX_MBOX_INT_MAILBOX0,
                          (Adapter->Status.LastTag & 0xFF) << 24);
    }
    else
    {
        /* Non-tagged interrupt mode requires some care to prevent races with the chip */
        NdisMSynchronizeWithInterrupt(&Adapter->Interrupt.Interrupt,
                                      B57XXReenableInterruptsUntagged,
                                      Adapter);
    }
}

VOID
NTAPI
MiniportISR(
    _Out_ PBOOLEAN InterruptRecognized,
    _Out_ PBOOLEAN QueueMiniportHandleInterrupt,
    _In_ NDIS_HANDLE MiniportAdapterContext)
{
    PB57XX_ADAPTER Adapter = MiniportAdapterContext;
    ULONG PciState;

    /* Check the state of the INTA# pin. This will also force update of the status block */
    PciState = B57XXReadReg(Adapter, B57XX_REG_PCI_STATE);
    if (PciState & B57XX_PCI_STATE_INTSTATE)
        goto NotOurs;

    /*
     * Disable further interrupts.
     * Writing a non-zero value to this register will also indicate the chip
     * that the driver is in its ISR routine (Host Coalescing Engine).
     */
    B57XXWriteMailbox(Adapter, B57XX_MBOX_INT_MAILBOX0, 1);

    Adapter->Status.pBlock->Status &= ~B57XX_SB_UPDATED;

    *InterruptRecognized = TRUE;
    *QueueMiniportHandleInterrupt = TRUE;
    return;

NotOurs:
    *InterruptRecognized = FALSE;
    *QueueMiniportHandleInterrupt = FALSE;
}
