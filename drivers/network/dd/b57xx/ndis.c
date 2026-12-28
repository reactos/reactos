/*
 * PROJECT:     ReactOS Broadcom NetXtreme Driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Driver entrypoint and miscellaneous miniport functions
 * COPYRIGHT:   Copyright 2021-2022 Scott Maday <coldasdryice1@gmail.com>
 */

#include "nic.h"

#define NDEBUG
#include <debug.h>

ULONG DebugTraceLevel = MIN_TRACE;

static
CODE_SEG("PAGE")
VOID
ConfigQueryInteger(
    _In_ NDIS_HANDLE ConfigurationHandle,
    _In_ PCWSTR EntryName,
    _Out_ PULONG EntryContext,
    _In_ ULONG DefaultValue,
    _In_ ULONG Minimum,
    _In_ ULONG Maximum)
{
    NDIS_STATUS Status;
    UNICODE_STRING Keyword;
    PNDIS_CONFIGURATION_PARAMETER ConfigurationParameter;

    PAGED_CODE();

    NdisInitUnicodeString(&Keyword, EntryName);
    NdisReadConfiguration(&Status,
                          &ConfigurationParameter,
                          ConfigurationHandle,
                          &Keyword,
                          NdisParameterInteger);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NDIS_DbgPrint(MID_TRACE, ("'%S' request failed, default to %lu\n",
                                  EntryName, DefaultValue));

        *EntryContext = DefaultValue;
        return;
    }

    if (ConfigurationParameter->ParameterData.IntegerData >= Minimum &&
        ConfigurationParameter->ParameterData.IntegerData <= Maximum)
    {
        *EntryContext = ConfigurationParameter->ParameterData.IntegerData;
    }
    else
    {
        NDIS_MinDbgPrint("'%S' value out of range %lu\n",
                         EntryName, ConfigurationParameter->ParameterData.IntegerData);

        *EntryContext = DefaultValue;
    }

    NDIS_DbgPrint(MID_TRACE, ("Set '%S' to %lu\n", EntryName, *EntryContext));
}

static
CODE_SEG("PAGE")
NDIS_STATUS
ReadConfiguration(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ NDIS_HANDLE WrapperConfigurationContext)
{
    NDIS_STATUS Status;
    NDIS_HANDLE ConfigurationHandle;
    PUCHAR NetworkAddress;
    UINT Length;
    ULONG GenericUlong;

    PAGED_CODE();

    NdisOpenConfiguration(&Status,
                          &ConfigurationHandle,
                          WrapperConfigurationContext);
    if (Status != NDIS_STATUS_SUCCESS)
        return Status;

    ConfigQueryInteger(ConfigurationHandle,
                       L"*PriorityVLANTag",
                       &GenericUlong,
                       3,
                       0,
                       3);
    switch (GenericUlong)
    {
        case 0:
            break;
        case 1:
            Adapter->Offload.PacketPriority = 1;
            break;
        case 2:
            Adapter->Offload.VlanTagging = 1;
            break;
        case 3:
            Adapter->Offload.VlanTagging = 1;
            Adapter->Offload.PacketPriority = 1;
            break;

        default:
            ASSERT(FALSE);
            UNREACHABLE;
    }

    ConfigQueryInteger(ConfigurationHandle,
                       L"VlanID",
                       &GenericUlong,
                       0,
                       0,
                       B57XX_MAXIMUM_VLAN_ID);
    Adapter->VlanId = GenericUlong;

    NdisReadNetworkAddress(&Status,
                           (PVOID*)&NetworkAddress,
                           &Length,
                           ConfigurationHandle);
    if ((Status == NDIS_STATUS_SUCCESS) && (Length == ETH_LENGTH_OF_ADDRESS))
    {
        if (ETH_IS_MULTICAST(NetworkAddress) ||
            ETH_IS_EMPTY(NetworkAddress) ||
            ETH_IS_BROADCAST(NetworkAddress) ||
            !ETH_IS_LOCALLY_ADMINISTERED(NetworkAddress))
        {
            NDIS_MinDbgPrint("Invalid software MAC address: %02x:%02x:%02x:%02x:%02x:%02x\n",
                             NetworkAddress[0],
                             NetworkAddress[1],
                             NetworkAddress[2],
                             NetworkAddress[3],
                             NetworkAddress[4],
                             NetworkAddress[5]);
            Status = NDIS_STATUS_INVALID_ADDRESS;
        }
    }
    else
    {
        Status = NDIS_STATUS_INVALID_ADDRESS;
    }
    if (Status == NDIS_STATUS_SUCCESS)
    {
        NDIS_DbgPrint(MID_TRACE, ("Using software MAC address\n"));

        Adapter->Flags |= B57XX_FLAG_SOFTWARE_MAC_VALID;
        RtlCopyMemory(Adapter->SoftwareMacAddress,
                      NetworkAddress,
                      ETH_LENGTH_OF_ADDRESS);
    }

    NdisCloseConfiguration(ConfigurationHandle);

    return NDIS_STATUS_SUCCESS;
}

static
CODE_SEG("PAGE")
NDIS_STATUS
InitAllocateSharedMemory(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Size,
    _In_ ULONG Shift,
    _In_ BOOLEAN Cached,
    _Out_opt_ PULONG BuffersPerPage,
    _Out_ PVOID* ResultVirtualAddress,
    _Out_ PNDIS_PHYSICAL_ADDRESS ResultPhysicalAddress)
{
    PB57XX_SHARED_MEMORY_METADATA Metadata;
    PVOID VirtOriginal;
    ULONG_PTR VirtualAddress;
    NDIS_PHYSICAL_ADDRESS PhysOriginal;
    ULONG BlockSize;
    ULONG64 PhysicalAddress;

    PAGED_CODE();

    BlockSize = (B57XX_BUFFER_ALIGNMENT - 1) + Shift + Size;

    if (BuffersPerPage)
    {
        ULONG NumPerPage;

        /* Allocate one-page chunks to reduce memory usage */
        NumPerPage = (PAGE_SIZE - sizeof(*Metadata)) / BlockSize;
        NumPerPage = max(NumPerPage, 1);
        *BuffersPerPage = NumPerPage;

        BlockSize *= NumPerPage;
    }
    BlockSize += sizeof(*Metadata);

    NdisMAllocateSharedMemory(Adapter->MiniportAdapterHandle,
                              BlockSize,
                              Cached,
                              &VirtOriginal,
                              &PhysOriginal);
    if (!VirtOriginal)
        return NDIS_STATUS_RESOURCES;
    RtlZeroMemory(VirtOriginal, BlockSize);

    VirtualAddress = (ULONG_PTR)VirtOriginal + sizeof(*Metadata);
    VirtualAddress = ALIGN_UP_BY(VirtualAddress, B57XX_BUFFER_ALIGNMENT) + Shift;

    PhysicalAddress = PhysOriginal.QuadPart + sizeof(*Metadata);
    PhysicalAddress = ALIGN_UP_BY(PhysicalAddress, B57XX_BUFFER_ALIGNMENT) + Shift;

    Metadata = (PB57XX_SHARED_MEMORY_METADATA)VirtualAddress - 1;
    Metadata->BlockSize = BlockSize;
    Metadata->VirtOffset = VirtualAddress - (ULONG_PTR)VirtOriginal;
    Metadata->PhysOffset = PhysicalAddress - PhysOriginal.QuadPart;
#if DBG
    Metadata->Signature = B57XX_SHARED_MEMORY_SIGNATURE;
#endif

    ResultPhysicalAddress->QuadPart = PhysicalAddress;
    *ResultVirtualAddress = (PVOID)VirtualAddress;

    return NDIS_STATUS_SUCCESS;
}

static
CODE_SEG("PAGE")
VOID
FreeSharedMemory(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ BOOLEAN Cached,
    _In_ PVOID VirtualAddress,
    _In_ NDIS_PHYSICAL_ADDRESS PhysicalAddress)
{
    PB57XX_SHARED_MEMORY_METADATA Metadata;
    PVOID VirtualAddressOriginal;
    NDIS_PHYSICAL_ADDRESS PhysicalAddressOriginal;

    PAGED_CODE();

    Metadata = (PB57XX_SHARED_MEMORY_METADATA)VirtualAddress - 1;

    ASSERT(Metadata->Signature == B57XX_SHARED_MEMORY_SIGNATURE);

    VirtualAddressOriginal = (PVOID)((ULONG_PTR)VirtualAddress - Metadata->VirtOffset);
    PhysicalAddressOriginal.QuadPart = PhysicalAddress.QuadPart - Metadata->PhysOffset;

    NdisMFreeSharedMemory(Adapter->MiniportAdapterHandle,
                          Metadata->BlockSize,
                          Cached,
                          VirtualAddressOriginal,
                          PhysicalAddressOriginal);
}

static
CODE_SEG("PAGE")
BOOLEAN
AllocateHostBuffer(
    _In_ PB57XX_ADAPTER Adapter,
    _Out_ PB57XX_RX_CONTEXT RxContext)
{
    NDIS_STATUS Status;

    PAGED_CODE()

    NdisAllocatePacket(&Status, &RxContext->Packet, Adapter->PacketPool);
    if (Status != NDIS_STATUS_SUCCESS)
        goto Failure;

    *B57XX_RX_CONTEXT_FROM_PACKET(RxContext->Packet) = RxContext;

    NdisAllocateBuffer(&Status,
                       &RxContext->Mdl,
                       Adapter->BufferPool,
                       RxContext->VirtualAddress,
                       Adapter->MaxFrameSize);
    if (Status != NDIS_STATUS_SUCCESS)
        goto Failure;

    NDIS_SET_PACKET_HEADER_SIZE(RxContext->Packet, sizeof(ETH_HEADER));
    NdisChainBufferAtFront(RxContext->Packet, RxContext->Mdl);

#if DBG
    RxContext->Signature = B57XX_RX_CONTEXT_SIGNATURE;
#endif

    return TRUE;

Failure:
    if (RxContext->Mdl)
    {
        NdisFreeBuffer(RxContext->Mdl);
        RxContext->Mdl = NULL;
    }
    if (RxContext->Packet)
    {
        NdisFreePacket(RxContext->Packet);
        RxContext->Packet = NULL;
    }

    return FALSE;
}

static
CODE_SEG("PAGE")
NDIS_STATUS
AllocateReceiveBuffers(
    _In_ PB57XX_ADAPTER Adapter)
{
    PB57XX_RECEIVE_PRODUCER_BLOCK StandardProducer = &Adapter->StandardProducer;
    PB57XX_RECEIVE_CONSUMER_BLOCK ReturnConsumer = &Adapter->ReturnConsumer[0];
    NDIS_STATUS Status;
    PVOID VirtualAddress;
    NDIS_PHYSICAL_ADDRESS PhysicalAddress;
    ULONG i, BufferShift, BuffersPerPage = 0;

    PAGED_CODE();

    NdisAllocatePacketPool(&Status,
                           &Adapter->PacketPool,
                           StandardProducer->Count,
                           PROTOCOL_RESERVED_SIZE_IN_PACKET);
    if (Status != NDIS_STATUS_SUCCESS)
        return Status;

    NdisAllocateBufferPool(&Status,
                           &Adapter->BufferPool,
                           Adapter->StandardProducer.Count);
    if (Status != NDIS_STATUS_SUCCESS)
        return Status;

    Status = NdisAllocateMemoryWithTag((PVOID*)&Adapter->RxContext,
                                       sizeof(*Adapter->RxContext) * StandardProducer->Count,
                                       B57XX_TAG);
    if (Status != NDIS_STATUS_SUCCESS)
        return Status;
    RtlZeroMemory(Adapter->RxContext, sizeof(*Adapter->RxContext) * StandardProducer->Count);

    /* Allocate receive return consumer ring */
    Status = InitAllocateSharedMemory(Adapter,
                                      sizeof(*ReturnConsumer->pRing) * StandardProducer->Count,
                                      0,
                                      FALSE, /* Non-cached */
                                      NULL,
                                      (PVOID*)&ReturnConsumer->pRing,
                                      &PhysicalAddress);
    if (Status != NDIS_STATUS_SUCCESS)
        return Status;

    B57XXConvertAddress(&ReturnConsumer->RingControlBlock.HostRingAddress, &PhysicalAddress);

    /* Allocate standard receive producer ring */
    Status = InitAllocateSharedMemory(Adapter,
                                      sizeof(*StandardProducer->pRing) * StandardProducer->Count,
                                      0,
                                      FALSE, /* Non-cached */
                                      NULL,
                                      (PVOID*)&Adapter->StandardProducer.pRing,
                                      &PhysicalAddress);
    if (Status != NDIS_STATUS_SUCCESS)
        return Status;

    B57XXConvertAddress(&StandardProducer->RingControlBlock.HostRingAddress, &PhysicalAddress);

    /*
     * Errata: The B5701 in PCI-X bus mode can corrupt the packet header
     * when doing DMA to unaligned addresses.
     */
    if ((Adapter->DeviceID == B5701) && (Adapter->Flags & B57XX_FLAG_PCIX_MODE))
        BufferShift = 0;
    else
        BufferShift = B57XX_RECEIVE_BUFFER_SHIFT;

    /* Allocate host receive buffers */
    for (i = 0; i < StandardProducer->Count; i++)
    {
        PB57XX_RX_CONTEXT RxContext = &Adapter->RxContext[i];

        if ((BuffersPerPage == 0) || (i % BuffersPerPage) == 0)
        {
            /* Allocate a chunk of memory */
            Status = InitAllocateSharedMemory(Adapter,
                                              Adapter->MaxFrameSize,
                                              BufferShift,
                                              TRUE, /* Cached */
                                              &BuffersPerPage,
                                              (PVOID*)&VirtualAddress,
                                              &PhysicalAddress);
            if (Status != NDIS_STATUS_SUCCESS)
                return NDIS_STATUS_RESOURCES;

            RxContext->Flags |= B57XX_RX_FLAG_HAS_MEMORY;
        }
        else
        {
            VirtualAddress = ALIGN_UP_POINTER_BY(VirtualAddress, B57XX_BUFFER_ALIGNMENT);
            PhysicalAddress.QuadPart =
                ALIGN_UP_BY(PhysicalAddress.QuadPart, B57XX_BUFFER_ALIGNMENT);

            VirtualAddress = (PVOID)((ULONG_PTR)VirtualAddress + BufferShift);
            PhysicalAddress.QuadPart += BufferShift;
        }

        ASSERT(((PhysicalAddress.QuadPart - BufferShift) % B57XX_BUFFER_ALIGNMENT) == 0);

        RxContext->VirtualAddress = VirtualAddress;
        RxContext->PhysicalAddress.QuadPart = PhysicalAddress.QuadPart;

        if (!AllocateHostBuffer(Adapter, RxContext))
            return NDIS_STATUS_RESOURCES;

        /* Split the allocation */
        VirtualAddress = (PVOID)((ULONG_PTR)VirtualAddress + Adapter->MaxFrameSize);
        PhysicalAddress.QuadPart += Adapter->MaxFrameSize;
    }

    return NDIS_STATUS_SUCCESS;
}

static
CODE_SEG("PAGE")
NDIS_STATUS
AllocateSendProducerRing(
    _In_ PB57XX_ADAPTER Adapter)
{
    PB57XX_SEND_BLOCK SendProducer = &Adapter->SendProducer[0];
    NDIS_STATUS Status;
    NDIS_PHYSICAL_ADDRESS PhysicalAddress;

    PAGED_CODE();

    Status = NdisAllocateMemoryWithTag((PVOID*)&SendProducer->TxContext,
                                       sizeof(*SendProducer->TxContext) * SendProducer->Count,
                                       B57XX_TAG);
    if (Status != NDIS_STATUS_SUCCESS)
        return Status;
    RtlZeroMemory(SendProducer->TxContext, sizeof(*SendProducer->TxContext) * SendProducer->Count);

    Status = InitAllocateSharedMemory(Adapter,
                                      sizeof(*SendProducer->pRing) * SendProducer->Count,
                                      0,
                                      FALSE, /* Non-cached */
                                      NULL,
                                      (PVOID*)&SendProducer->pRing,
                                      &PhysicalAddress);
    if (Status != NDIS_STATUS_SUCCESS)
        return Status;

    B57XXConvertAddress(&SendProducer->RingControlBlock.HostRingAddress, &PhysicalAddress);

    return NDIS_STATUS_SUCCESS;
}

static
CODE_SEG("PAGE")
NDIS_STATUS
AllocateTransmitBuffers(
    _In_ PB57XX_ADAPTER Adapter)
{
    NDIS_STATUS Status;
    PVOID VirtualAddress;
    NDIS_PHYSICAL_ADDRESS PhysicalAddress;
    ULONG i, BuffersPerPage = 0;

    PAGED_CODE();

    for (i = 0; i < B57XX_TRANSMIT_BUFFERS; i++)
    {
        PB57XX_COALESCE_BUFFER CoalesceBuffer = &Adapter->CoalesceBuffer[i];

        if ((BuffersPerPage == 0) || (i % BuffersPerPage) == 0)
        {
            /* Allocate a chunk of memory */
            Status = InitAllocateSharedMemory(Adapter,
                                              Adapter->MaxFrameSize,
                                              0,
                                              FALSE, /* Non-cached */
                                              &BuffersPerPage,
                                              (PVOID*)&VirtualAddress,
                                              &PhysicalAddress);
            if (Status != NDIS_STATUS_SUCCESS)
                return Status;

            CoalesceBuffer->Flags |= B57XX_BUFFER_FLAG_HAS_MEMORY;
        }
        else
        {
            VirtualAddress = ALIGN_UP_POINTER_BY(VirtualAddress, B57XX_BUFFER_ALIGNMENT);
            PhysicalAddress.QuadPart =
                ALIGN_UP_BY(PhysicalAddress.QuadPart, B57XX_BUFFER_ALIGNMENT);
        }

        ASSERT(((ULONG_PTR)VirtualAddress % B57XX_BUFFER_ALIGNMENT) == 0);
        ASSERT((PhysicalAddress.QuadPart % B57XX_BUFFER_ALIGNMENT) == 0);

        CoalesceBuffer->VirtualAddress = VirtualAddress;
        CoalesceBuffer->PhysicalAddress.QuadPart = PhysicalAddress.QuadPart;

        PushEntryList(&Adapter->SendBufferList, &CoalesceBuffer->ListEntry);

        /* Split the allocation */
        VirtualAddress = (PVOID)((ULONG_PTR)VirtualAddress + Adapter->MaxFrameSize);
        PhysicalAddress.QuadPart += Adapter->MaxFrameSize;
    }

    return NDIS_STATUS_SUCCESS;
}

static
CODE_SEG("PAGE")
NDIS_STATUS
AllocateStatusBlock(
    _In_ PB57XX_ADAPTER Adapter)
{
    PAGED_CODE();

    InitAllocateSharedMemory(Adapter,
                             sizeof(*Adapter->Status.pBlock),
                             0,
                             FALSE, /* Non-cached */
                             NULL,
                             (PVOID*)&Adapter->Status.pBlock,
                             &Adapter->Status.HostAddress);
    if (Adapter->Status.pBlock == NULL)
        return NDIS_STATUS_RESOURCES;

    return NDIS_STATUS_SUCCESS;
}

static
CODE_SEG("PAGE")
NDIS_STATUS
AllocateStatisticsBlock(
    _In_ PB57XX_ADAPTER Adapter)
{
    PAGED_CODE();

    InitAllocateSharedMemory(Adapter,
                             sizeof(*Adapter->Statistics.pBlock),
                             0,
                             FALSE, /* Non-cached */
                             NULL,
                             (PVOID*)&Adapter->Statistics.pBlock,
                             &Adapter->Statistics.HostAddress);
    if (Adapter->Statistics.pBlock == NULL)
        return NDIS_STATUS_RESOURCES;

    return NDIS_STATUS_SUCCESS;
}

static
CODE_SEG("PAGE")
NDIS_STATUS
AllocateMemory(
    _In_ PB57XX_ADAPTER Adapter)
{
    NDIS_STATUS Status;

    PAGED_CODE();

    /* Allocate the DMA resources */
    Status = NdisMInitializeScatterGatherDma(Adapter->MiniportAdapterHandle,
                                             FALSE, /* 32-bit DMA */
                                             Adapter->MaxFrameSize);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NDIS_MinDbgPrint("Unable to configure DMA\n");
        return Status;
    }

    /* Allocate status block */
    Status = AllocateStatusBlock(Adapter);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NDIS_MinDbgPrint("Unable to allocate status block\n");
        return Status;
    }

    /* Allocate statistics block */
    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
    {
        Status = AllocateStatisticsBlock(Adapter);
        if (Status != NDIS_STATUS_SUCCESS)
        {
            NDIS_MinDbgPrint("Unable to allocate statistics block\n");
            return Status;
        }
    }

    /* Allocate send producer ring */
    Status = AllocateSendProducerRing(Adapter);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NDIS_MinDbgPrint("Unable to allocate send ring\n");
        return Status;
    }

    /* Allocate transmit buffers */
    Status = AllocateTransmitBuffers(Adapter);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NDIS_MinDbgPrint("Unable to allocate transmit buffers\n");
        return Status;
    }

    /* Allocate standard receive producer ring & buffer */
    Status = AllocateReceiveBuffers(Adapter);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NDIS_MinDbgPrint("Unable to allocate host receive buffers\n");
        return Status;
    }

    return NDIS_STATUS_SUCCESS;
}

static
CODE_SEG("PAGE")
NDIS_STATUS
InitializeAdapterResources(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ NDIS_HANDLE WrapperConfigurationContext)
{
    NDIS_STATUS Status;
    PNDIS_RESOURCE_LIST AssignedResources = NULL;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR IoDescriptor = NULL;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR InterruptDescriptor = NULL;
    UINT i, ResourceListSize = 0;

    PAGED_CODE();

    NdisMQueryAdapterResources(&Status,
                               WrapperConfigurationContext,
                               AssignedResources,
                               &ResourceListSize);
    if (Status != NDIS_STATUS_RESOURCES)
        return NDIS_STATUS_FAILURE;

    Status = NdisAllocateMemoryWithTag((PVOID*)&AssignedResources, ResourceListSize, B57XX_TAG);
    if (Status != NDIS_STATUS_SUCCESS)
        return Status;

    NdisMQueryAdapterResources(&Status,
                               WrapperConfigurationContext,
                               AssignedResources,
                               &ResourceListSize);
    if (Status != NDIS_STATUS_SUCCESS)
        goto Cleanup;

    for (i = 0; i < AssignedResources->Count; ++i)
    {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR Descriptor;

        Descriptor = &AssignedResources->PartialDescriptors[i];
        switch (Descriptor->Type)
        {
            case CmResourceTypeMemory:
            {
                if (!IoDescriptor)
                    IoDescriptor = Descriptor;
                break;
            }

            case CmResourceTypeInterrupt:
            {
                if (!InterruptDescriptor)
                    InterruptDescriptor = Descriptor;
                break;
            }

            default:
                break;
        }
    }

    if (!IoDescriptor || !InterruptDescriptor)
    {
        NDIS_MinDbgPrint("Adapter didn't receive enough resources\n");
        Status = NDIS_STATUS_RESOURCES;
        goto Cleanup;
    }

    Adapter->IoLength = IoDescriptor->u.Memory.Length;

    Adapter->Interrupt.Vector = InterruptDescriptor->u.Interrupt.Vector;
    Adapter->Interrupt.Level = InterruptDescriptor->u.Interrupt.Level;
    Adapter->Interrupt.Flags = InterruptDescriptor->Flags;
    Adapter->Interrupt.Shared = (InterruptDescriptor->ShareDisposition == CmResourceShareShared);

    Status = NdisMMapIoSpace((PVOID*)&Adapter->IoBase,
                             Adapter->MiniportAdapterHandle,
                             IoDescriptor->u.Memory.Start,
                             Adapter->IoLength);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NDIS_MinDbgPrint("Unable to map IO memory (0x%lx)\n", (ULONG)Status);
        goto Cleanup;
    }

    NDIS_DbgPrint(MID_TRACE, ("IO Base %p\n", Adapter->IoBase));
    NDIS_DbgPrint(MID_TRACE, ("IRQ Level %lu, Vector %lu\n",
                              Adapter->Interrupt.Level,
                              Adapter->Interrupt.Vector));
    NDIS_DbgPrint(MID_TRACE, ("IRQ ShareDisposition %u, InterruptFlags %lx\n",
                              InterruptDescriptor->ShareDisposition,
                              InterruptDescriptor->Flags));

Cleanup:
    NdisFreeMemory(AssignedResources, ResourceListSize, 0);

    return Status;
}

static
CODE_SEG("PAGE")
UCHAR
GetPCICapability(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Offset,
    _In_ ULONG CapabilityID)
{
    ULONG Limit;

    PAGED_CODE();

    Offset &= 0xFC;

    for (Limit = 0; Limit < 48; Limit++)
    {
        ULONG CapabilityHeader;

        if ((Offset == 0) || (Offset >= (256 - sizeof(CapabilityHeader))))
            return 0;

        CapabilityHeader = B57XXReadPciConfig32(Adapter, Offset);
        if ((CapabilityHeader & 0xFF) == CapabilityID)
            return Offset;

        Offset = (CapabilityHeader >> 8) & 0xFC;
    }

    return Offset;
}

static
CODE_SEG("PAGE")
NDIS_STATUS
GetPCIConfiguration(
    _In_ PB57XX_ADAPTER Adapter)
{
    UCHAR Buffer[RTL_SIZEOF_THROUGH_FIELD(PCI_COMMON_CONFIG, u.type0.CapabilitiesPtr)];
    PPCI_COMMON_CONFIG PCIConfig = (PPCI_COMMON_CONFIG)Buffer; // Partial PCI header
    ULONG BytesRead;

    PAGED_CODE();

    BytesRead = NdisReadPciSlotInformation(Adapter->MiniportAdapterHandle,
                                           0,
                                           FIELD_OFFSET(PCI_COMMON_CONFIG, VendorID),
                                           Buffer,
                                           sizeof(Buffer));
    if (BytesRead != sizeof(Buffer))
        return NDIS_STATUS_FAILURE;

    Adapter->PciState.VendorID = PCIConfig->VendorID;
    Adapter->PciState.DeviceID = PCIConfig->DeviceID;
    Adapter->PciState.Command = PCIConfig->Command;
    Adapter->PciState.CacheLineSize = PCIConfig->CacheLineSize;
    Adapter->PciState.RevisionID = PCIConfig->RevisionID;
    Adapter->PciState.SubVendorID = PCIConfig->u.type0.SubVendorID;
    Adapter->PciState.SubSystemID = PCIConfig->u.type0.SubSystemID;

    if (PCIConfig->Status & PCI_STATUS_CAPABILITIES_LIST)
    {
        Adapter->PciState.CapabilitiesPtr = PCIConfig->u.type0.CapabilitiesPtr;
        Adapter->PciState.ExpressCapabilityPtr =
            GetPCICapability(Adapter,
                             Adapter->PciState.CapabilitiesPtr,
                             PCI_CAPABILITY_ID_PCI_EXPRESS);
    }

    return NDIS_STATUS_SUCCESS;
}

static
CODE_SEG("PAGE")
PB57XX_ADAPTER
AllocateAdapter(
    _In_ NDIS_HANDLE MiniportAdapterHandle,
    _In_ NDIS_HANDLE WrapperConfigurationContext)
{
    PB57XX_ADAPTER Adapter;
    PVOID UnalignedAdapter;
    ULONG Alignment, AdapterSize;
    NDIS_STATUS Status;

    PAGED_CODE();

    Alignment = NdisGetSharedDataAlignment();
    AdapterSize = sizeof(*Adapter) + Alignment - 1;

    Status = NdisAllocateMemoryWithTag((PVOID*)&UnalignedAdapter, AdapterSize, B57XX_TAG);
    if (Status != NDIS_STATUS_SUCCESS)
        return NULL;
    RtlZeroMemory(UnalignedAdapter, AdapterSize);

    Adapter = ALIGN_UP_POINTER_BY(UnalignedAdapter, Alignment);
    Adapter->AdapterOriginal = UnalignedAdapter;
    Adapter->AdapterSize = AdapterSize;
    Adapter->MiniportAdapterHandle = MiniportAdapterHandle;
    return Adapter;
}

static
CODE_SEG("PAGE")
VOID
FreeAdapter(
    _In_ __drv_freesMem(Mem) PB57XX_ADAPTER Adapter)
{
    PB57XX_RECEIVE_PRODUCER_BLOCK StandardProducer = &Adapter->StandardProducer;
    PB57XX_RECEIVE_CONSUMER_BLOCK ReturnConsumer = &Adapter->ReturnConsumer[0];
    PB57XX_SEND_BLOCK SendProducer = &Adapter->SendProducer[0];
    NDIS_PHYSICAL_ADDRESS PhysicalAddress;
    ULONG i;

    PAGED_CODE();

    /* The ISR handler has to be unregistered first */
    if (Adapter->Interrupt.Interrupt.InterruptObject)
    {
        NdisMDeregisterInterrupt(&Adapter->Interrupt.Interrupt);
    }

    /* Free MMIO */
    if (Adapter->IoBase)
    {
        NdisMUnmapIoSpace(Adapter->MiniportAdapterHandle, Adapter->IoBase, Adapter->IoLength);
    }

    /* Free shared resources */
    if (Adapter->Statistics.pBlock)
    {
        FreeSharedMemory(Adapter,
                         FALSE, /* Non-cached */
                         Adapter->Statistics.pBlock,
                         Adapter->Statistics.HostAddress);
    }
    if (Adapter->Status.pBlock)
    {
        FreeSharedMemory(Adapter,
                         FALSE, /* Non-cached */
                         Adapter->Status.pBlock,
                         Adapter->Status.HostAddress);
    }
    if (Adapter->CoalesceBuffer[0].VirtualAddress)
    {
        for (i = 0; i < B57XX_TRANSMIT_BUFFERS; i++)
        {
            PB57XX_COALESCE_BUFFER CoalesceBuffer = &Adapter->CoalesceBuffer[i];

            if (CoalesceBuffer->Flags & B57XX_BUFFER_FLAG_HAS_MEMORY)
            {
                FreeSharedMemory(Adapter,
                                 FALSE, /* Non-cached */
                                 CoalesceBuffer->VirtualAddress,
                                 CoalesceBuffer->PhysicalAddress);
            }
        }
    }
    if (SendProducer->pRing)
    {
        PhysicalAddress.LowPart = SendProducer->RingControlBlock.HostRingAddress.LowPart;
        PhysicalAddress.HighPart = SendProducer->RingControlBlock.HostRingAddress.HighPart;

        FreeSharedMemory(Adapter,
                         FALSE, /* Non-cached */
                         SendProducer->pRing,
                         PhysicalAddress);
    }
    if (StandardProducer->pRing)
    {
        PhysicalAddress.LowPart = StandardProducer->RingControlBlock.HostRingAddress.LowPart;
        PhysicalAddress.HighPart = StandardProducer->RingControlBlock.HostRingAddress.HighPart;

        FreeSharedMemory(Adapter,
                         FALSE, /* Non-cached */
                         StandardProducer->pRing,
                         PhysicalAddress);
    }
    if (ReturnConsumer->pRing)
    {
        PhysicalAddress.LowPart = ReturnConsumer->RingControlBlock.HostRingAddress.LowPart;
        PhysicalAddress.HighPart = ReturnConsumer->RingControlBlock.HostRingAddress.HighPart;

        FreeSharedMemory(Adapter,
                         FALSE, /* Non-cached */
                         ReturnConsumer->pRing,
                         PhysicalAddress);
    }
    if (Adapter->RxContext)
    {
        for (i = 0; i < StandardProducer->Count; i++)
        {
            PB57XX_RX_CONTEXT RxContext = &Adapter->RxContext[i];

            if (RxContext->Flags & B57XX_RX_FLAG_HAS_MEMORY)
            {
                FreeSharedMemory(Adapter,
                                 TRUE, /* Cached */
                                 RxContext->VirtualAddress,
                                 RxContext->PhysicalAddress);
            }

            if (RxContext->Mdl)
                NdisFreeBuffer(RxContext->Mdl);
            if (RxContext->Packet)
                NdisFreePacket(RxContext->Packet);
        }

        NdisFreeMemory(Adapter->RxContext,
                       sizeof(*Adapter->RxContext) * StandardProducer->Count,
                       0);
    }
    if (SendProducer->TxContext)
    {
        NdisFreeMemory(SendProducer->TxContext,
                       sizeof(*SendProducer->TxContext) * SendProducer->Count,
                       0);
    }

    /* Destroy the adapter context */
    NdisFreeMemory(Adapter->AdapterOriginal, Adapter->AdapterSize, 0);
}

NDIS_STATUS
NTAPI
MiniportInitialize(
    _Out_ PNDIS_STATUS OpenErrorStatus,
    _Out_ PUINT SelectedMediumIndex,
    _In_  PNDIS_MEDIUM MediumArray,
    _In_ UINT MediumArraySize,
    _In_ NDIS_HANDLE MiniportAdapterHandle,
    _In_ NDIS_HANDLE WrapperConfigurationContext)
{
    PB57XX_ADAPTER Adapter;
    NDIS_STATUS Status;
    UINT i;

    UNREFERENCED_PARAMETER(OpenErrorStatus);

    /* Make sure the medium is supported */
    for (i = 0; i < MediumArraySize; i++)
    {
        if (MediumArray[i] == NdisMedium802_3)
        {
            *SelectedMediumIndex = i;
            break;
        }
    }
    if (i == MediumArraySize)
    {
        NDIS_MinDbgPrint("802.3 medium was not found in the medium array\n");
        return NDIS_STATUS_UNSUPPORTED_MEDIA;
    }

    /* Allocate our adapter context */
    Adapter = AllocateAdapter(MiniportAdapterHandle, WrapperConfigurationContext);
    if (!Adapter)
    {
        NDIS_MinDbgPrint("Failed to allocate adapter context\n");
        return NDIS_STATUS_RESOURCES;
    }
    NdisAllocateSpinLock(&Adapter->SendLock);
    NdisAllocateSpinLock(&Adapter->ReceiveLock);
    NdisInitializeWorkItem(&Adapter->ResetWorkItem, NICResetWorker, Adapter);
    NdisInitializeWorkItem(&Adapter->PowerWorkItem, NICPowerWorker, Adapter);
    Adapter->PowerState = NdisDeviceStateD0;
    Adapter->PrevPowerState = Adapter->PowerState;

    /* Notify NDIS of some characteristics of our NIC */
    NdisMSetAttributesEx(Adapter->MiniportAdapterHandle,
                         Adapter,
                         2, /* CheckForHangTimeInSeconds */
                         NDIS_ATTRIBUTE_BUS_MASTER |
                         NDIS_ATTRIBUTE_DESERIALIZE |
                         NDIS_ATTRIBUTE_USES_SAFE_BUFFER_APIS,
                         NdisInterfacePci);

    /* Get PCI configuration of our NIC */
    Status = GetPCIConfiguration(Adapter);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        goto Cleanup;
    }

    Status = InitializeAdapterResources(Adapter, WrapperConfigurationContext);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        goto Cleanup;
    }

    Status = NICRecognizeHardware(Adapter);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        goto Cleanup;
    }

    Status = ReadConfiguration(Adapter, WrapperConfigurationContext);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        goto Cleanup;
    }

    Status = AllocateMemory(Adapter);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        goto Cleanup;
    }

    /* Adapter setup */
    Status = NICPowerOn(Adapter);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NDIS_MinDbgPrint("Unable to power on NIC (0x%lx)\n", (ULONG)Status);
        goto StopHardware;
    }

    /* We're ready to handle interrupts now */
    Status = NdisMRegisterInterrupt(&Adapter->Interrupt.Interrupt,
                                    Adapter->MiniportAdapterHandle,
                                    Adapter->Interrupt.Vector,
                                    Adapter->Interrupt.Level,
                                    TRUE, // We always want ISR calls
                                    Adapter->Interrupt.Shared,
                                    (Adapter->Interrupt.Flags & CM_RESOURCE_INTERRUPT_LATCHED) ?
                                    NdisInterruptLatched : NdisInterruptLevelSensitive);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NDIS_MinDbgPrint("Unable to register interrupt (0x%lx)\n", (ULONG)Status);
        goto StopHardware;
    }

    NICStartAdapter(Adapter);

    return NDIS_STATUS_SUCCESS;

StopHardware:
    NICShutdown(Adapter);
Cleanup:
    FreeAdapter(Adapter);

    return Status;
}

static
VOID
NICFlushTransmitQueue(
    _In_ PB57XX_ADAPTER Adapter)
{
    PB57XX_SEND_BLOCK SendProducer = &Adapter->SendProducer[0];
    LIST_ENTRY DoneList;
    PLIST_ENTRY Entry;
    ULONG ProducerIndex, ConsumerIndex;

    InitializeListHead(&DoneList);

    NdisAcquireSpinLock(&Adapter->SendLock);

    ProducerIndex = SendProducer->ProducerIndex;
    ConsumerIndex = SendProducer->ConsumerIndex;

    /* Remove pending transmissions from the transmit ring */
    while (ConsumerIndex != ProducerIndex)
    {
        PB57XX_TX_CONTEXT TxContext = &SendProducer->TxContext[ConsumerIndex];
        PNDIS_PACKET Packet = TxContext->Packet;

        ASSERT(Packet);

        InsertTailList(&DoneList, B57XX_LIST_ENTRY_FROM_PACKET(Packet));

        B57XX_RELEASE_TX_CONTEXT(Adapter, SendProducer, TxContext);

        ConsumerIndex = (ConsumerIndex + TxContext->UsedDescriptors) & (SendProducer->Count - 1);
    }

    /* Remove pending transmissions from the internal queue */
    while (!IsListEmpty(&Adapter->SendQueueList))
    {
        Entry = RemoveHeadList(&Adapter->SendQueueList);

        InsertTailList(&DoneList, Entry);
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

static
VOID
NICWaitForReceiveIndications(
    _In_ PB57XX_ADAPTER Adapter)
{
    PB57XX_RECEIVE_PRODUCER_BLOCK StandardProducer = &Adapter->StandardProducer;
    BOOLEAN RxStopped;

    ASSERT(KeGetCurrentIrql() < DISPATCH_LEVEL);

    while (TRUE)
    {
        NdisAcquireSpinLock(&Adapter->ReceiveLock);

        RxStopped = (Adapter->RxBuffersFree == StandardProducer->Count);

        NdisReleaseSpinLock(&Adapter->ReceiveLock);

        if (RxStopped)
            break;

        NdisMSleep(10);
    }
}

VOID
NICStartAdapter(
    _In_ PB57XX_ADAPTER Adapter)
{
    Adapter->AdapterActive = TRUE;
    _ReadWriteBarrier();

    NICEnableInterrupts(Adapter);
}

VOID
NICPauseAdapter(
    _In_ PB57XX_ADAPTER Adapter)
{
    /* Attempt to disable interrupts to complete more quickly */
    NICDisableInterrupts(Adapter);

    /* Prevent DPCs from executing and stop accepting incoming packets */
    Adapter->AdapterActive = FALSE;

    /* Wait for any DPCs to complete */
    KeFlushQueuedDpcs();
}

VOID
NTAPI
NICResetWorker(
    _In_ PNDIS_WORK_ITEM WorkItem,
    _In_opt_ PVOID Context)
{
    PB57XX_ADAPTER Adapter = Context;
    NDIS_STATUS Status;

    UNREFERENCED_PARAMETER(WorkItem);

    NICPauseAdapter(Adapter);

    NICFlushTransmitQueue(Adapter);

    /*
     * Always wait for all buffers to be returned to the driver
     * before resetting the hardware. Mailbox writes done by
     * MiniportReturnPacket() can cause problems when the hardware in reset state,
     * also we unconditionally initialize the TX's and RX's descriptors in NICSoftReset().
     */
    NICWaitForReceiveIndications(Adapter);

    Status = NICSoftReset(Adapter);
    if (Status != NDIS_STATUS_SUCCESS)
        goto Done;

    NICStartAdapter(Adapter);

Done:
    _InterlockedExchange(&Adapter->ResetLock, 0);

    NdisMResetComplete(Adapter->MiniportAdapterHandle, Status, FALSE);
}

NDIS_STATUS
NTAPI
MiniportReset(
    _Out_ PBOOLEAN AddressingReset,
    _In_ NDIS_HANDLE MiniportAdapterContext)
{
    PB57XX_ADAPTER Adapter = MiniportAdapterContext;

    UNREFERENCED_PARAMETER(AddressingReset);

    NDIS_MinDbgPrint("B57XX Reset\n");

    if (_InterlockedCompareExchange(&Adapter->ResetLock, 1, 0))
    {
        return NDIS_STATUS_RESET_IN_PROGRESS;
    }

    NdisScheduleWorkItem(&Adapter->ResetWorkItem);

    return NDIS_STATUS_PENDING;
}

VOID
NTAPI
MiniportHalt(
    _In_ NDIS_HANDLE MiniportAdapterContext)
{
    PB57XX_ADAPTER Adapter = MiniportAdapterContext;

    NDIS_DbgPrint(MID_TRACE, ("B57XX Halt\n"));

    NICWaitForReceiveIndications(Adapter);
    NICShutdown(Adapter);

    FreeAdapter(Adapter);
}

static
VOID
NTAPI
MiniportShutdown(
    _In_ NDIS_HANDLE MiniportAdapterContext)
{
    PB57XX_ADAPTER Adapter = MiniportAdapterContext;

    NDIS_DbgPrint(MID_TRACE, ("B57XX Shutdown\n"));

    NICShutdown(Adapter);
}

CODE_SEG("INIT")
NTSTATUS
NTAPI
DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath)
{
    NDIS_HANDLE WrapperHandle;
    NDIS_STATUS Status;
    NDIS_MINIPORT_CHARACTERISTICS Characteristics = {0};

    NdisMInitializeWrapper(&WrapperHandle, DriverObject, RegistryPath, NULL);
    if (!WrapperHandle)
        return NDIS_STATUS_FAILURE;

    Characteristics.MajorNdisVersion = NDIS_MINIPORT_MAJOR_VERSION;
    Characteristics.MinorNdisVersion = NDIS_MINIPORT_MINOR_VERSION;
    Characteristics.CheckForHangHandler = MiniportCheckForHang;
    Characteristics.HaltHandler = MiniportHalt;
    Characteristics.HandleInterruptHandler = MiniportHandleInterrupt;
    Characteristics.InitializeHandler = MiniportInitialize;
    Characteristics.ISRHandler = MiniportISR;
    Characteristics.QueryInformationHandler = MiniportQueryInformation;
    Characteristics.ResetHandler = MiniportReset;
    Characteristics.SetInformationHandler = MiniportSetInformation;
    Characteristics.ReturnPacketHandler = MiniportReturnPacket;
    Characteristics.SendPacketsHandler = MiniportSendPackets;
    Characteristics.CancelSendPacketsHandler = MiniportCancelSendPackets;
    Characteristics.AdapterShutdownHandler = MiniportShutdown;

    Status = NdisMRegisterMiniport(WrapperHandle, &Characteristics, sizeof(Characteristics));
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NdisTerminateWrapper(WrapperHandle, NULL);
        return Status;
    }

    return NDIS_STATUS_SUCCESS;
}
