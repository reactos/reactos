/*
 * PROJECT:     ReactOS Broadcom NetXtreme Driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Hardware driver definitions
 * COPYRIGHT:   Copyright 2021-2022 Scott Maday <coldasdryice1@gmail.com>
 */
#pragma once

#include <ndis.h>

#include "b57xxhw.h"

#define B57XX_TAG       '075b'
#define DRIVER_VERSION  1

#define MAXIMUM_MULTICAST_ADDRESSES 32
#define B57XX_TRANSMIT_BUFFERS      4
#define B57XX_MAXIMUM_VLAN_ID       0xFFF

#define PAYLOAD_SIZE_MINI       500
#define PAYLOAD_SIZE_STANDARD   1500
#define PAYLOAD_SIZE_JUMBO      9000

#define B57XX_INTERRUPT_PROCESSING_LIMIT   40

#define B57XX_BUFFER_ALIGNMENT  SYSTEM_CACHE_ALIGNMENT_SIZE

/* Make RX buffers unaligned to align the user data after the 14-byte ethernet header */
#define B57XX_RECEIVE_BUFFER_SHIFT   10

#define B57XX_LIST_ENTRY_FROM_PACKET(Packet) \
    ((PLIST_ENTRY)(&(Packet)->MiniportReservedEx[0]))

#define B57XX_PACKET_FROM_LIST_ENTRY(ListEntry) \
    (CONTAINING_RECORD(ListEntry, NDIS_PACKET, MiniportReservedEx))

#define B57XX_RX_CONTEXT_FROM_PACKET(Packet) \
    ((PB57XX_RX_CONTEXT*)&(Packet)->MiniportReservedEx[0])

#define MII_FLAG_FAILED     0x80000000
#define MII_SUCCESS(Status) (((Status) & MII_FLAG_FAILED) == 0)

#define ETH_IS_LOCALLY_ADMINISTERED(Address) \
    ((((PUCHAR)(Address))[0] & 0x02) != 0)

#define ETH_IS_EMPTY(Address) \
    ((BOOLEAN)((((PUCHAR)(Address))[0] | ((PUCHAR)(Address))[1] | ((PUCHAR)(Address))[2] | \
                ((PUCHAR)(Address))[3] | ((PUCHAR)(Address))[4] | ((PUCHAR)(Address))[5]) == 0))

typedef UCHAR MAC_ADDRESS[ETH_LENGTH_OF_ADDRESS], *PMAC_ADDRESS;

#include <pshpack1.h>

/* Ethernet frame header */
typedef struct _ETH_HEADER
{
    MAC_ADDRESS Destination;
    MAC_ADDRESS Source;
    USHORT PayloadType;
} ETH_HEADER, *PETH_HEADER;

#include <poppack.h>

typedef struct _B57XX_COALESCE_BUFFER
{
    SINGLE_LIST_ENTRY ListEntry;
    PVOID VirtualAddress;
    NDIS_PHYSICAL_ADDRESS PhysicalAddress;
    ULONG Flags;
#define B57XX_BUFFER_FLAG_HAS_MEMORY    0x00000001
} B57XX_COALESCE_BUFFER, *PB57XX_COALESCE_BUFFER;

typedef struct _B57XX_TX_CONTEXT
{
    PNDIS_PACKET Packet;
    PB57XX_COALESCE_BUFFER Buffer;
    ULONG UsedDescriptors;
} B57XX_TX_CONTEXT, *PB57XX_TX_CONTEXT;

typedef struct _B57XX_RX_CONTEXT
{
    NDIS_PHYSICAL_ADDRESS PhysicalAddress;
#if DBG
    ULONG Signature;
#define B57XX_RX_CONTEXT_SIGNATURE  'xR5b'

#endif
    ULONG Flags;
#define B57XX_RX_FLAG_HAS_MEMORY 0x00000001
#define B57XX_RX_FLAG_RECLAIM    0x80000000

    PNDIS_PACKET Packet;
    PNDIS_BUFFER Mdl;
    PUCHAR VirtualAddress;
} B57XX_RX_CONTEXT, *PB57XX_RX_CONTEXT;

/* Custom Blocks for general information and important hardware states */

typedef struct _B57XX_RECEIVE_PRODUCER_BLOCK
{
    B57XX_RING_CONTROL_BLOCK RingControlBlock;
    PB57XX_RECEIVE_BUFFER_DESCRIPTOR pRing; // Virtual host address
    ULONG Count; // Number of elements in the ring
    ULONG Index; // Host producer index
    PUCHAR HostBuffer; // Virtual host address
} B57XX_RECEIVE_PRODUCER_BLOCK, *PB57XX_RECEIVE_PRODUCER_BLOCK;

typedef struct _B57XX_RECEIVE_CONSUMER_BLOCK
{
    B57XX_RING_CONTROL_BLOCK RingControlBlock;
    PB57XX_RECEIVE_BUFFER_DESCRIPTOR pRing; // Virtual host address
    ULONG Count; // Number of elements in the ring
    ULONG Index; // Host consumer index (tail)
} B57XX_RECEIVE_CONSUMER_BLOCK, *PB57XX_RECEIVE_CONSUMER_BLOCK;

typedef struct _B57XX_SEND_BLOCK
{
    PB57XX_TX_CONTEXT TxContext;
    B57XX_RING_CONTROL_BLOCK RingControlBlock;
    PB57XX_SEND_BUFFER_DESCRIPTOR pRing; // Virtual host address
    ULONG Count; // Number of elements in the ring
    ULONG ProducerIndex; // Host transmit send producer index (head)
    ULONG ConsumerIndex; // Host completed transmission consumer index (tail)
    ULONG PendingDescriptors; // Busy buffer descriptors
} B57XX_SEND_BLOCK, *PB57XX_SEND_BLOCK;

typedef struct _B57XX_STATISTICS
{
    PB57XX_STATISTICS_BLOCK pBlock;
    NDIS_PHYSICAL_ADDRESS HostAddress;
    ULONG64 TransmitUnicast;
    ULONG64 TransmitMulticast;
    ULONG64 TransmitBroadcast;
    ULONG64 TransmitDeferred;
    ULONG64 TransmitOneRetry;
    ULONG64 TransmitMoreCollisions;
    ULONG64 TransmitErrors;
    ULONG64 TransmitExcessiveCollisions;
    ULONG64 TransmitUnderrunErrors;
    ULONG64 TransmitLostCarrierSense;
    ULONG64 TransmitLateCollisions;
    ULONG64 ReceiveUnicast;
    ULONG64 ReceiveMulticast;
    ULONG64 ReceiveBroadcast;
    ULONG64 ReceiveErrors;
    ULONG64 ReceiveOverrunErrors;
    ULONG64 ReceiveNoBuffers;
    ULONG64 ReceiveCrcErrors;
    ULONG64 ReceiveAlignmentErrors;
} B57XX_STATISTICS, *PB57XX_STATISTICS;

typedef union _B57XX_OFFLOAD_FLAGS
{
    struct
    {
        ULONG VlanTagging:1;
        ULONG PacketPriority:1;
    };
    ULONG Value;
} B57XX_OFFLOAD_FLAGS, *PB57XX_OFFLOAD_FLAGS;

typedef struct _B57XX_ADAPTER
{
    /* NIC Memory */
    NDIS_HANDLE MiniportAdapterHandle;
    PUCHAR IoBase;
    ULONG IoLength;

    B57XX_DEVICE_ID DeviceID;

    BOOLEAN AdapterActive;
    BOOLEAN UseTaggedStatus;
    BOOLEAN B5705Plus;
    BOOLEAN B5721Plus;
    BOOLEAN IsSerDes;
    BOOLEAN PciXMode;
    BOOLEAN SoftwareAddressValid;

    B57XX_OFFLOAD_FLAGS Offload;

    struct _B57XX_PCI_STATE
    {
        USHORT VendorID;
        USHORT DeviceID;
        USHORT Command;
        USHORT SubVendorID;
        USHORT SubSystemID;
        UCHAR RevisionID;
        UCHAR CacheLineSize;
        UCHAR CapabilitiesPtr;
        UCHAR ExpressCapabilityPtr;
    } PciState;

    struct _B57XX_INTERRUPT
    {
        ULONG Vector;
        ULONG Level;
        BOOLEAN Shared;
        ULONG Flags;
        NDIS_MINIPORT_INTERRUPT Interrupt;
    } Interrupt;

    /* RX */
    NDIS_SPIN_LOCK ReceiveLock;
    ULONG RxBuffersFree;
    PB57XX_RX_CONTEXT RxContext;
    B57XX_RECEIVE_PRODUCER_BLOCK MiniProducer;
    B57XX_RECEIVE_PRODUCER_BLOCK StandardProducer;
    B57XX_RECEIVE_PRODUCER_BLOCK JumboProducer;
    B57XX_RECEIVE_CONSUMER_BLOCK ReturnConsumer[1];

    /* TX */
    NDIS_SPIN_LOCK SendLock;
    B57XX_SEND_BLOCK SendProducer[1];
    ULONG TxTimeOut;
    ULONG VlanId;
    LIST_ENTRY SendQueueList;

    /* Status */
    struct _B57XX_STATUS
    {
        PB57XX_STATUS_BLOCK pBlock;
        NDIS_PHYSICAL_ADDRESS HostAddress;
        ULONG LastTag;
    } Status;

    /* Statistics */
    B57XX_STATISTICS Statistics;

    /* NIC Info */
    ULONG MaxFrameSize;
    MAC_ADDRESS PermanentMacAddress;
    MAC_ADDRESS SoftwareMacAddress;
    MAC_ADDRESS CurrentMacAddress;
    MAC_ADDRESS MulticastList[MAXIMUM_MULTICAST_ADDRESSES];
    ULONG MulticastListSize;

    SINGLE_LIST_ENTRY SendBufferList;
    SCATTER_GATHER_LIST LocalSgList;
    B57XX_COALESCE_BUFFER CoalesceBuffer[B57XX_TRANSMIT_BUFFERS];

    ULONG PacketFilter;
    ULONG WakeUpFlags;
    NDIS_DEVICE_POWER_STATE PowerState;
    NDIS_DEVICE_POWER_STATE PrevPowerState;
    USHORT LinkStatus;
    NDIS_WORK_ITEM PowerWorkItem;
    NDIS_WORK_ITEM ResetWorkItem;
    _Interlocked_ volatile LONG ResetLock;
    NDIS_HANDLE BufferPool;
    NDIS_HANDLE PacketPool;
} B57XX_ADAPTER, *PB57XX_ADAPTER;

typedef struct _B57XX_SHARED_MEMORY_METADATA
{
    ULONG BlockSize;
    USHORT VirtOffset;
    USHORT PhysOffset;
#if DBG
    ULONG Signature;
#define B57XX_SHARED_MEMORY_SIGNATURE     0xBA5EBA5E
#endif
}B57XX_SHARED_MEMORY_METADATA, *PB57XX_SHARED_MEMORY_METADATA;

/* MINIPORT FUNCTIONS *****************************************************************************/

CODE_SEG("INIT")
DRIVER_INITIALIZE DriverEntry;

NDIS_STATUS
NTAPI
MiniportInitialize(
    _Out_ PNDIS_STATUS OpenErrorStatus,
    _Out_ PUINT SelectedMediumIndex,
    _In_ PNDIS_MEDIUM MediumArray,
    _In_ UINT MediumArraySize,
    _In_ NDIS_HANDLE MiniportAdapterHandle,
    _In_ NDIS_HANDLE WrapperConfigurationContext);

BOOLEAN
NTAPI
MiniportCheckForHang(
    _In_ NDIS_HANDLE MiniportAdapterContext);

NDIS_STATUS
NTAPI
MiniportReset(
    _Out_ PBOOLEAN AddressingReset,
    _In_ NDIS_HANDLE MiniportAdapterContext);

VOID
NTAPI
MiniportHalt(
    _In_ NDIS_HANDLE MiniportAdapterContext);

VOID
NTAPI
MiniportSendPackets(
    _In_ NDIS_HANDLE MiniportAdapterContext,
    _In_ PPNDIS_PACKET PacketArray,
    _In_ UINT NumberOfPackets);

VOID
NTAPI
MiniportCancelSendPackets(
    _In_ NDIS_HANDLE MiniportAdapterContext,
    _In_ PVOID CancelId);

NDIS_STATUS
NTAPI
MiniportSetInformation(
    _In_ NDIS_HANDLE MiniportAdapterContext,
    _In_ NDIS_OID Oid,
    _In_ PVOID InformationBuffer,
    _In_ ULONG InformationBufferLength,
    _Out_ PULONG BytesRead,
    _Out_ PULONG BytesNeeded);

NDIS_STATUS
NTAPI
MiniportQueryInformation(
    _In_ NDIS_HANDLE MiniportAdapterContext,
    _In_ NDIS_OID Oid,
    _In_ PVOID InformationBuffer,
    _In_ ULONG InformationBufferLength,
    _Out_ PULONG BytesWritten,
    _Out_ PULONG BytesNeeded);

VOID
NTAPI
MiniportReturnPacket(
    _In_ NDIS_HANDLE MiniportAdapterContext,
    _In_ PNDIS_PACKET Packet);

VOID
NTAPI
MiniportISR(
    _Out_ PBOOLEAN InterruptRecognized,
    _Out_ PBOOLEAN QueueMiniportHandleInterrupt,
    _In_ NDIS_HANDLE MiniportAdapterContext);

VOID
NTAPI
MiniportHandleInterrupt(
    _In_ NDIS_HANDLE MiniportAdapterContext);

/* NIC FUNCTIONS **********************************************************************************/

_Check_return_
CODE_SEG("PAGE")
NDIS_STATUS
NICRecognizeHardware(
    _In_ PB57XX_ADAPTER Adapter);

_Check_return_
NDIS_STATUS
NICPowerOn(
    _In_ PB57XX_ADAPTER Adapter);

_Check_return_
NDIS_STATUS
NICSoftReset(
    _In_ PB57XX_ADAPTER Adapter);

NDIS_STATUS
NICSetupPHY(
    _In_ PB57XX_ADAPTER Adapter);

NDIS_STATUS
NICUpdateLinkStatus(
    _In_ PB57XX_ADAPTER Adapter);

VOID
NICSetupFlowControl(
    _In_ PB57XX_ADAPTER Adapter);

NDIS_STATUS
NICShutdown(
    _In_ PB57XX_ADAPTER Adapter);

NDIS_STATUS
NICUpdateMulticastList(
    _In_ PB57XX_ADAPTER Adapter);

NDIS_STATUS
NICApplyPacketFilter(
    _In_ PB57XX_ADAPTER Adapter);

VOID
NICEnableInterrupts(
    _In_ PB57XX_ADAPTER Adapter);

VOID
NICDisableInterrupts(
    _In_ PB57XX_ADAPTER Adapter);

VOID
NTAPI
NICPowerWorker(
    _In_ PNDIS_WORK_ITEM WorkItem,
    _In_opt_ PVOID Context);

NDIS_STATUS
NICAddWakeUpPattern(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ PNDIS_PM_PACKET_PATTERN PmPattern);

NDIS_STATUS
NICRemoveWakeUpPattern(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ PNDIS_PM_PACKET_PATTERN PmPattern);

NDIS_STATUS
NICFillPowerManagementCapabilities(
    _In_ PB57XX_ADAPTER Adapter,
    _Out_ PNDIS_PNP_CAPABILITIES Capabilities);

VOID
NICOutputDebugInfo(
    _In_ PB57XX_ADAPTER Adapter);

VOID
NTAPI
NICResetWorker(
    _In_ PNDIS_WORK_ITEM WorkItem,
    _In_opt_ PVOID Context);

VOID
NICPauseAdapter(
    _In_ PB57XX_ADAPTER Adapter);

VOID
NICStartAdapter(
    _In_ PB57XX_ADAPTER Adapter);

VOID
NICSendPackets(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ PPNDIS_PACKET PacketArray,
    _In_ UINT NumberOfPackets);

/* B57XX FUNCTIONS ********************************************************************************/

FORCEINLINE
USHORT
B57XXReadPciConfig16(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Offset)
{
    USHORT Value;

    NdisReadPciSlotInformation(Adapter->MiniportAdapterHandle,
                               0,
                               Offset,
                               &Value,
                               sizeof(Value));
    return Value;
}

FORCEINLINE
ULONG
B57XXReadPciConfig32(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Offset)
{
    ULONG Value;

    NdisReadPciSlotInformation(Adapter->MiniportAdapterHandle,
                               0,
                               Offset,
                               &Value,
                               sizeof(Value));
    return Value;
}

FORCEINLINE
VOID
B57XXWritePciConfig8(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Offset,
    _In_ UCHAR Value)
{
    NdisWritePciSlotInformation(Adapter->MiniportAdapterHandle,
                                0,
                                Offset,
                                &Value,
                                sizeof(Value));
}

FORCEINLINE
VOID
B57XXWritePciConfig16(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Offset,
    _In_ USHORT Value)
{
    NdisWritePciSlotInformation(Adapter->MiniportAdapterHandle,
                                0,
                                Offset,
                                &Value,
                                sizeof(Value));
}

FORCEINLINE
VOID
B57XXWritePciConfig32(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Offset,
    _In_ ULONG Value)
{
    NdisWritePciSlotInformation(Adapter->MiniportAdapterHandle,
                                0,
                                Offset,
                                &Value,
                                sizeof(Value));
}

FORCEINLINE
ULONG
B57XXReadReg(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address)
{
    ULONG Value;

    NdisReadRegisterUlong((PULONG)(Adapter->IoBase + Address), &Value);
    return Value;
}

FORCEINLINE
VOID
B57XXWriteReg(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address,
    _In_ ULONG Value)
{
    NdisWriteRegisterUlong((PULONG)(Adapter->IoBase + Address), Value);
}

FORCEINLINE
VOID
B57XXEnableReg(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address,
    _In_ ULONG Mask)
{
    ULONG Value;

    Value = B57XXReadReg(Adapter, Address);
    Value |= Mask;
    B57XXWriteReg(Adapter, Address, Value);
}

FORCEINLINE
ULONG
B57XXReadRegInd(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address)
{
    B57XXWritePciConfig32(Adapter, B57XX_REG_REG_BASE, Address);
    return B57XXReadPciConfig32(Adapter, B57XX_REG_REG_DATA);
}

FORCEINLINE
VOID
B57XXWriteRegInd(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address,
    _In_ ULONG Value)
{
    B57XXWritePciConfig32(Adapter, B57XX_REG_REG_BASE, Address);
    B57XXWritePciConfig32(Adapter, B57XX_REG_REG_DATA, Value);

    B57XXWriteReg(Adapter, Address, Value);
}

FORCEINLINE
VOID
B57XXEnableRegInd(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address,
    _In_ ULONG Mask)
{
    ULONG Value;

    B57XXWritePciConfig32(Adapter, B57XX_REG_REG_BASE, Address);
    Value = B57XXReadPciConfig32(Adapter, B57XX_REG_REG_DATA);
    Value |= Mask;
    B57XXWritePciConfig32(Adapter, B57XX_REG_REG_DATA, Value);
}

FORCEINLINE
VOID
B57XXDisableRegInd(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address,
    _In_ ULONG Mask)
{
    ULONG Value;

    B57XXWritePciConfig32(Adapter, B57XX_REG_REG_BASE, Address);
    Value = B57XXReadPciConfig32(Adapter, B57XX_REG_REG_DATA);
    Value &= ~Mask;
    B57XXWritePciConfig32(Adapter, B57XX_REG_REG_DATA, Value);
}

FORCEINLINE
VOID
B57XXWriteMailbox(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address,
    _In_ ULONG Value)
{
    /* Write to the low 32-bit part of mailbox register */
    B57XXWriteReg(Adapter, Address + 4, Value);
}

FORCEINLINE
ULONG
B57XXReadMemInd(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address)
{
    B57XXWritePciConfig32(Adapter, B57XX_REG_MEM_BASE, Address);
    return B57XXReadPciConfig32(Adapter, B57XX_REG_MEM_DATA);
}

FORCEINLINE
VOID
B57XXWriteMemInd(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address,
    _In_ ULONG Value)
{
    B57XXWritePciConfig32(Adapter, B57XX_REG_MEM_BASE, Address);
    B57XXWritePciConfig32(Adapter, B57XX_REG_MEM_DATA, Value);
}

FORCEINLINE
VOID
B57XXConvertAddress(
    _Out_ PB57XX_PHYSICAL_ADDRESS pDestination,
    _In_ PNDIS_PHYSICAL_ADDRESS pAddress)
{
    pDestination->HighPart = pAddress->HighPart;
    pDestination->LowPart = pAddress->LowPart;
}

FORCEINLINE
VOID
B57XX_RELEASE_TX_CONTEXT(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ PB57XX_SEND_BLOCK SendProducer,
    _In_ PB57XX_TX_CONTEXT TxContext)
{
    if (TxContext->Buffer)
    {
        PushEntryList(&Adapter->SendBufferList, &TxContext->Buffer->ListEntry);
        TxContext->Buffer = NULL;
    }

    ASSERT(SendProducer->PendingDescriptors >= TxContext->UsedDescriptors);
    SendProducer->PendingDescriptors -= TxContext->UsedDescriptors;
}

VOID
B57XXWriteMemoryRCB(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address,
    _In_ PB57XX_RING_CONTROL_BLOCK pRCB);

ULONG
B57XXReadPHY(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG PHYRegOffset);

ULONG
B57XXWritePHY(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG PHYRegOffset,
    _In_ ULONG Value);

VOID
B57XXReadAndClearPHYInterrupts(
    _In_ PB57XX_ADAPTER Adapter);

VOID
B57XXClearMACAttentions(
    _In_ PB57XX_ADAPTER Adapter);

/* EOF */
