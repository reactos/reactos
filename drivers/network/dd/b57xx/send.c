/*
 * PROJECT:     ReactOS Broadcom NetXtreme Driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Packet sending
 * COPYRIGHT:   Copyright 2021-2022 Scott Maday <coldasdryice1@gmail.com>
 */

#include "nic.h"

#define NDEBUG
#include <debug.h>

static
VOID
B57XXStartTransmit(
    _In_ PB57XX_ADAPTER Adapter)
{
    PB57XX_SEND_BLOCK SendProducer = &Adapter->SendProducer[0];

    B57XXWriteMailbox(Adapter, B57XX_MBOX_TXP_HOST_RING_INDEX1, SendProducer->ProducerIndex);

    /* Set a watchdog timer (6 seconds) */
    Adapter->TxTimeOut = 3;
}

static
VOID
B57XXInsertVlanTag(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ PNDIS_PACKET Packet,
    _Out_ PUSHORT Flags,
    _Out_ PUSHORT Vlan)
{
    NDIS_PACKET_8021Q_INFO VlanTag;

    VlanTag.Value = NDIS_PER_PACKET_INFO_FROM_PACKET(Packet, Ieee8021QInfo);

    if (Adapter->Offload.VlanTagging)
    {
        if (!VlanTag.TagHeader.VlanId)
            VlanTag.TagHeader.VlanId = Adapter->VlanId;
    }
    else
    {
        VlanTag.TagHeader.VlanId = 0;
    }

    if (!Adapter->Offload.PacketPriority)
    {
        VlanTag.TagHeader.UserPriority = 0;
    }

    if (VlanTag.TagHeader.VlanId || VlanTag.TagHeader.UserPriority)
    {
        USHORT Control;

        Control = VlanTag.TagHeader.VlanId;
        Control |= VlanTag.TagHeader.CanonicalFormatId << 12;
        Control |= VlanTag.TagHeader.UserPriority << 13;

        *Vlan = Control;
        *Flags |= B57XX_RBD_VLAN_TAG;
    }
}

static
VOID
B57XXTransmitPacket(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ PNDIS_PACKET Packet,
    _In_ PSCATTER_GATHER_LIST SGList)
{
    PB57XX_SEND_BLOCK SendProducer = &Adapter->SendProducer[0];
    PB57XX_SEND_BUFFER_DESCRIPTOR BufferDescriptor;
    ULONG Index;
    USHORT Flags = 0, VlanTag = 0;

    if (Adapter->Offload.VlanTagging || Adapter->Offload.PacketPriority)
    {
        B57XXInsertVlanTag(Adapter, Packet, &Flags, &VlanTag);
    }

    Index = SendProducer->ProducerIndex;

    ASSERT(SGList->NumberOfElements > 0);
    __assume(SGList->NumberOfElements > 0);

    for (UINT i = 0; i < SGList->NumberOfElements; i++)
    {
        BufferDescriptor = &SendProducer->pRing[Index];

        ASSERT(SGList->Elements[i].Length <= Adapter->MaxFrameSize);

        B57XXConvertAddress(&BufferDescriptor->HostAddress, &SGList->Elements[i].Address);
        BufferDescriptor->Length = SGList->Elements[i].Length;
        BufferDescriptor->Flags = Flags;
        BufferDescriptor->VLANTag = VlanTag;

        Index = (Index + 1) & (SendProducer->Count - 1);
    }

    /* Last send buffer descriptor */
    BufferDescriptor->Flags |= B57XX_SBD_PACKET_END;

    SendProducer->ProducerIndex = Index;
}

static
BOOLEAN
B57XXCopyPacket(
    _In_ PNDIS_PACKET Packet,
    _In_ PB57XX_COALESCE_BUFFER Buffer)
{
    PNDIS_BUFFER CurrentBuffer;
    PVOID Address;
    UINT CurrentLength, PacketLength;
    PUCHAR Destination;

    NdisGetFirstBufferFromPacketSafe(Packet,
                                     &CurrentBuffer,
                                     &Address,
                                     &CurrentLength,
                                     &PacketLength,
                                     HighPagePriority);
    if (!Address)
        return FALSE;

    Destination = Buffer->VirtualAddress;

    while (TRUE)
    {
        RtlCopyMemory(Destination, Address, CurrentLength);
        Destination += CurrentLength;

        NdisGetNextBuffer(CurrentBuffer, &CurrentBuffer);
        if (!CurrentBuffer)
            break;

        NdisQueryBufferSafe(CurrentBuffer, &Address, &CurrentLength, HighPagePriority);
        if (!Address)
            return FALSE;
    }

    return TRUE;
}

static
NDIS_STATUS
B57XXSendPacket(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ PNDIS_PACKET Packet)
{
    PB57XX_SEND_BLOCK SendProducer = &Adapter->SendProducer[0];
    PSCATTER_GATHER_LIST SGList;
    PB57XX_TX_CONTEXT TxContext;

    SGList = NDIS_PER_PACKET_INFO_FROM_PACKET(Packet, ScatterGatherListPacketInfo);

    ASSERT(SGList != NULL);
    ASSERT(SGList->NumberOfElements >= 1);

    /* Highly fragmented packet */
    if (SGList->NumberOfElements > SendProducer->Count)
    {
        PB57XX_COALESCE_BUFFER CoalesceBuffer;
        UINT PacketLength;
        PSINGLE_LIST_ENTRY Entry;

        if ((SendProducer->PendingDescriptors + 1) > SendProducer->Count)
            return NDIS_STATUS_RESOURCES;

        Entry = Adapter->SendBufferList.Next;
        if (!Entry)
            return NDIS_STATUS_RESOURCES;

        CoalesceBuffer = CONTAINING_RECORD(Entry, B57XX_COALESCE_BUFFER, ListEntry);

        NdisQueryPacketLength(Packet, &PacketLength);
        if (!B57XXCopyPacket(Packet, CoalesceBuffer))
            return NDIS_STATUS_RESOURCES;

        NT_VERIFY(PopEntryList(&Adapter->SendBufferList) != NULL);

        SGList = &Adapter->LocalSgList;
        SGList->Elements[0].Address.QuadPart = CoalesceBuffer->PhysicalAddress.QuadPart;
        SGList->Elements[0].Length = PacketLength;
        SGList->NumberOfElements = 1;

        TxContext = &SendProducer->TxContext[SendProducer->ProducerIndex];
        TxContext->Buffer = CoalesceBuffer;
    }
    else
    {
        if ((SendProducer->PendingDescriptors + SGList->NumberOfElements) > SendProducer->Count)
            return NDIS_STATUS_RESOURCES;

        TxContext = &SendProducer->TxContext[SendProducer->ProducerIndex];
    }

    TxContext->Packet = Packet;
    TxContext->UsedDescriptors = SGList->NumberOfElements;

    SendProducer->PendingDescriptors += SGList->NumberOfElements;

    B57XXTransmitPacket(Adapter, Packet, SGList);

    return NDIS_STATUS_PENDING;
}

VOID
NICSendPackets(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ PPNDIS_PACKET PacketArray,
    _In_ UINT NumberOfPackets)
{
    PB57XX_SEND_BLOCK SendProducer = &Adapter->SendProducer[0];
    ULONG i, ProducerIndex;
    NDIS_STATUS Status;
    PNDIS_PACKET Packet;

    ProducerIndex = SendProducer->ProducerIndex;

    if (NumberOfPackets == 0)
    {
        /* Try to start more packets transmitting */
        while (!IsListEmpty(&Adapter->SendQueueList))
        {
            PLIST_ENTRY Entry = RemoveHeadList(&Adapter->SendQueueList);

            Packet = B57XX_PACKET_FROM_LIST_ENTRY(Entry);

            Status = B57XXSendPacket(Adapter, Packet);
            if (Status == NDIS_STATUS_RESOURCES)
            {
                InsertHeadList(&Adapter->SendQueueList, B57XX_LIST_ENTRY_FROM_PACKET(Packet));
                break;
            }
        }
    }
    else
    {
        for (i = 0; i < NumberOfPackets; i++)
        {
            Packet = PacketArray[i];

            Status = B57XXSendPacket(Adapter, Packet);
            if (Status == NDIS_STATUS_RESOURCES)
            {
                InsertTailList(&Adapter->SendQueueList, B57XX_LIST_ENTRY_FROM_PACKET(Packet));
            }
        }
    }

    /* Trigger the NIC to process the send buffer descriptors */
    if (SendProducer->ProducerIndex != ProducerIndex)
    {
        B57XXStartTransmit(Adapter);
    }
}

VOID
NTAPI
MiniportSendPackets(
    _In_ NDIS_HANDLE MiniportAdapterContext,
    _In_ PPNDIS_PACKET PacketArray,
    _In_ UINT NumberOfPackets)
{
    PB57XX_ADAPTER Adapter = MiniportAdapterContext;
    ULONG i;

    if (!Adapter->AdapterActive)
    {
        for (i = 0; i < NumberOfPackets; i++)
        {
            NdisMSendComplete(Adapter->MiniportAdapterHandle,
                              PacketArray[i],
                              NDIS_STATUS_NOT_ACCEPTED);
        }
        return;
    }

    NdisAcquireSpinLock(&Adapter->SendLock);

    NICSendPackets(Adapter, PacketArray, NumberOfPackets);

    NdisReleaseSpinLock(&Adapter->SendLock);
}

VOID
NTAPI
MiniportCancelSendPackets(
    _In_ NDIS_HANDLE MiniportAdapterContext,
    _In_ PVOID CancelId)
{
    PB57XX_ADAPTER Adapter = MiniportAdapterContext;
    LIST_ENTRY DoneList;
    PLIST_ENTRY Entry, NextEntry;

    NDIS_DbgPrint(MID_TRACE, ("Called\n"));

    InitializeListHead(&DoneList);

    NdisAcquireSpinLock(&Adapter->SendLock);

    NextEntry = Adapter->SendQueueList.Flink;
    while (NextEntry != &Adapter->SendQueueList)
    {
        PNDIS_PACKET Packet;

        Entry = NextEntry;
        NextEntry = NextEntry->Flink;

        Packet = B57XX_PACKET_FROM_LIST_ENTRY(Entry);

        if (NDIS_GET_PACKET_CANCEL_ID(Packet) == CancelId)
        {
            RemoveEntryList(B57XX_LIST_ENTRY_FROM_PACKET(Packet));

            InsertTailList(&DoneList, B57XX_LIST_ENTRY_FROM_PACKET(Packet));
        }
    }

    NdisReleaseSpinLock(&Adapter->SendLock);

    while (!IsListEmpty(&DoneList))
    {
        Entry = RemoveHeadList(&DoneList);

        NdisMSendComplete(Adapter->MiniportAdapterHandle,
                          B57XX_PACKET_FROM_LIST_ENTRY(Entry),
                          NDIS_STATUS_REQUEST_ABORTED);
    }
}
