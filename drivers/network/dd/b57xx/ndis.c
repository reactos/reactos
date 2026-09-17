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
NDIS_STATUS
InitAllocateSharedMemory(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Length,
    _Out_ PVOID* pVirtualAddress,
    _Out_ PB57XX_PHYSICAL_ADDRESS pPhysicalAddress)
{
    NDIS_PHYSICAL_ADDRESS Tmp;

    NdisMAllocateSharedMemory(Adapter->MiniportAdapterHandle, Length, FALSE, pVirtualAddress, &Tmp);
    if (*pVirtualAddress == NULL)
    {
        return NDIS_STATUS_RESOURCES;
    }

    RtlZeroMemory(*pVirtualAddress, Length);

    B57XXConvertAddress(pPhysicalAddress, &Tmp);

    return NDIS_STATUS_SUCCESS;
}

static
VOID
FreeSharedMemory(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Length,
    _In_ PVOID VirtualAddress,
    _In_ PB57XX_PHYSICAL_ADDRESS pPhysicalAddress)
{
    NDIS_PHYSICAL_ADDRESS Tmp;

    if (VirtualAddress == NULL)
    {
        return;
    }

    Tmp.HighPart = pPhysicalAddress->HighPart;
    Tmp.LowPart = pPhysicalAddress->LowPart;

    NdisMFreeSharedMemory(Adapter->MiniportAdapterHandle, Length, FALSE, VirtualAddress, Tmp);
}

static
NDIS_STATUS
AllocateStatusBlock(
    _In_ PB57XX_ADAPTER Adapter)
{
    NdisMAllocateSharedMemory(Adapter->MiniportAdapterHandle,
                              sizeof(*Adapter->Status.pBlock),
                              FALSE,
                              (PVOID*)&Adapter->Status.pBlock,
                              &Adapter->Status.HostAddress);
    if (Adapter->Status.pBlock == NULL)
        return NDIS_STATUS_RESOURCES;
    RtlZeroMemory(Adapter->Status.pBlock, sizeof(*Adapter->Status.pBlock));

    return NDIS_STATUS_SUCCESS;
}

static
NDIS_STATUS
AllocateStatisticsBlock(
    _In_ PB57XX_ADAPTER Adapter)
{
    NdisMAllocateSharedMemory(Adapter->MiniportAdapterHandle,
                              sizeof(B57XX_STATISTICS_BLOCK),
                              FALSE,
                              (PVOID*)&Adapter->Statistics.pBlock,
                              &Adapter->Statistics.HostAddress);
    if (Adapter->Statistics.pBlock == NULL)
        return NDIS_STATUS_RESOURCES;
    RtlZeroMemory(Adapter->Statistics.pBlock, sizeof(*Adapter->Statistics.pBlock));

    return NDIS_STATUS_SUCCESS;
}

static
NDIS_STATUS
AllocateMemory(
    _In_ PB57XX_ADAPTER Adapter)
{
    NDIS_STATUS Status;
    ULONG i;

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
    if (!Adapter->B5705Plus)
    {
        Status = AllocateStatisticsBlock(Adapter);
        if (Status != NDIS_STATUS_SUCCESS)
        {
            NDIS_MinDbgPrint("Unable to allocate statistics block\n");
            return Status;
        }
    }

    /* Allocate standard receive producer ring & buffer */
    Status = InitAllocateSharedMemory(Adapter,
                                      sizeof(B57XX_RECEIVE_BUFFER_DESCRIPTOR) *
                                      Adapter->StandardProducer.Count,
                                      (PVOID*)&Adapter->StandardProducer.pRing,
                                      &Adapter->StandardProducer.RingControlBlock.HostRingAddress);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NDIS_MinDbgPrint("Unable to allocate standard receive consumer ring\n");
        return Status;
    }

    Status = InitAllocateSharedMemory(Adapter,
                                      Adapter->StandardProducer.FrameBufferLength *
                                      Adapter->StandardProducer.Count,
                                      (PVOID*)&Adapter->StandardProducer.HostBuffer,
                                      &Adapter->StandardProducer.pRing[0].HostAddress);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NDIS_MinDbgPrint("Unable to allocate host receive buffers\n");
        return Status;
    }

    for (i = 0; i < Adapter->StandardProducer.Count; i++)
    {
        if (i != 0)
        {
            RtlCopyMemory(&Adapter->StandardProducer.pRing[i].HostAddress,
                          &Adapter->StandardProducer.pRing[0].HostAddress,
                          sizeof(B57XX_PHYSICAL_ADDRESS));
            B57XXAccumulateAddress(&Adapter->StandardProducer.pRing[i].HostAddress,
                                   i * Adapter->StandardProducer.FrameBufferLength);
        }
        Adapter->StandardProducer.pRing[i].Index = i;
        Adapter->StandardProducer.pRing[i].Length = Adapter->StandardProducer.FrameBufferLength;
        Adapter->StandardProducer.pRing[i].Flags = B57XX_RBD_PACKET_END;
    }

    /* Allocate receive return consumer ring */
    Status = InitAllocateSharedMemory(Adapter,
                                      sizeof(B57XX_RECEIVE_BUFFER_DESCRIPTOR) *
                                      Adapter->ReturnConsumer[0].Count,
                                      (PVOID*)&Adapter->ReturnConsumer[0].pRing,
                                      &Adapter->ReturnConsumer[0].RingControlBlock.HostRingAddress);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NDIS_MinDbgPrint("Unable to allocate receive return ring\n");
        return Status;
    }

    /* Allocate send producer ring & packet list */
    Status = InitAllocateSharedMemory(Adapter,
                                      sizeof(B57XX_SEND_BUFFER_DESCRIPTOR) *
                                      Adapter->SendProducer[0].Count,
                                      (PVOID*)&Adapter->SendProducer[0].pRing,
                                      &Adapter->SendProducer[0].RingControlBlock.HostRingAddress);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NDIS_MinDbgPrint("Unable to allocate send ring\n");
        return Status;
    }

    Status = NdisAllocateMemoryWithTag((PVOID*)&Adapter->SendProducer[0].pPacketList,
                                       sizeof(PNDIS_PACKET) * Adapter->SendProducer[0].Count,
                                       B57XX_TAG);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NDIS_MinDbgPrint("Unable to allocate transmit packet pointer list\n");
        return Status;
    }
    RtlZeroMemory(Adapter->SendProducer[0].pPacketList,
                  sizeof(PNDIS_PACKET) * Adapter->SendProducer[0].Count);

    return NDIS_STATUS_SUCCESS;
}

static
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
NDIS_STATUS
GetPCIConfiguration(
    _In_ PB57XX_ADAPTER Adapter)
{
    UCHAR Buffer[RTL_SIZEOF_THROUGH_FIELD(PCI_COMMON_CONFIG, u.type0.SubSystemID)];
    PPCI_COMMON_CONFIG PCIConfig = (PPCI_COMMON_CONFIG)Buffer; // Partial PCI header
    ULONG BytesRead;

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

    return NDIS_STATUS_SUCCESS;
}

static
VOID
FreeAdapter(
    _In_ __drv_freesMem(Mem) PB57XX_ADAPTER Adapter)
{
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
    FreeSharedMemory(Adapter,
                     Adapter->StandardProducer.FrameBufferLength * Adapter->StandardProducer.Count,
                     Adapter->StandardProducer.HostBuffer,
                     &Adapter->StandardProducer.pRing[0].HostAddress);

    FreeSharedMemory(Adapter,
                     sizeof(B57XX_RECEIVE_BUFFER_DESCRIPTOR) *  Adapter->StandardProducer.Count,
                     Adapter->StandardProducer.pRing,
                     &Adapter->StandardProducer.RingControlBlock.HostRingAddress);

    FreeSharedMemory(Adapter,
                     sizeof(B57XX_RECEIVE_BUFFER_DESCRIPTOR) * Adapter->ReturnConsumer[0].Count,
                     Adapter->ReturnConsumer[0].pRing,
                     &Adapter->ReturnConsumer[0].RingControlBlock.HostRingAddress);

    FreeSharedMemory(Adapter,
                     sizeof(B57XX_SEND_BUFFER_DESCRIPTOR) * Adapter->SendProducer[0].Count,
                     Adapter->SendProducer[0].pRing,
                     &Adapter->SendProducer[0].RingControlBlock.HostRingAddress);

    if (Adapter->SendProducer[0].pPacketList != NULL)
    {
        NdisFreeMemory(Adapter->SendProducer[0].pPacketList,
                       sizeof(PNDIS_PACKET) * Adapter->SendProducer[0].Count,
                       0);
    }

    if (Adapter->Status.pBlock != NULL)
    {
        NdisMFreeSharedMemory(Adapter->MiniportAdapterHandle,
                              sizeof(*Adapter->Status.pBlock),
                              FALSE,
                              Adapter->Status.pBlock,
                              Adapter->Status.HostAddress);
    }

    if (Adapter->Statistics.pBlock != NULL)
    {
        NdisMFreeSharedMemory(Adapter->MiniportAdapterHandle,
                              sizeof(*Adapter->Statistics.pBlock),
                              FALSE,
                              Adapter->Statistics.pBlock,
                              Adapter->Statistics.HostAddress);
    }

    /* Destroy the adapter context */
    NdisFreeMemory(Adapter, sizeof(*Adapter), 0);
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
    Status = NdisAllocateMemoryWithTag((PVOID*)&Adapter, sizeof(*Adapter), B57XX_TAG);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NDIS_MinDbgPrint("Failed to allocate adapter context (0x%lx)\n", (ULONG)Status);
        return NDIS_STATUS_RESOURCES;
    }

    RtlZeroMemory(Adapter, sizeof(*Adapter));
    Adapter->MiniportAdapterHandle = MiniportAdapterHandle;
    NdisAllocateSpinLock(&Adapter->Interrupt.Lock);
    NdisAllocateSpinLock(&Adapter->SendLock);
    NdisInitializeWorkItem(&Adapter->ResetWorkItem, NICResetWorker, Adapter);

    /* Notify NDIS of some characteristics of our NIC */
    NdisMSetAttributesEx(Adapter->MiniportAdapterHandle,
                         Adapter,
                         0,
                         NDIS_ATTRIBUTE_BUS_MASTER,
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

    NDIS_MinDbgPrint("B57XX Halt\n");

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

NDIS_STATUS
NTAPI
MiniportSend(
    _In_ NDIS_HANDLE MiniportAdapterContext,
    _In_ PNDIS_PACKET Packet,
    _In_ UINT Flags)
{
    PB57XX_ADAPTER Adapter = MiniportAdapterContext;
    NDIS_STATUS Status = NDIS_STATUS_PENDING;
    PSCATTER_GATHER_LIST SGList = NDIS_PER_PACKET_INFO_FROM_PACKET(Packet,
                                                                   ScatterGatherListPacketInfo);
    LONG BusyDescriptors = Adapter->SendProducer[0].ProducerIndex -
                           Adapter->SendProducer[0].ConsumerIndex;

    ASSERT(SGList != NULL);
    ASSERT(SGList->NumberOfElements >= 1);

    NdisDprAcquireSpinLock(&Adapter->SendLock);

    if (BusyDescriptors < 0)
    {
        BusyDescriptors += Adapter->SendProducer[0].Count;
    }

    if (Adapter->SendProducer[0].RingFull == TRUE ||
        BusyDescriptors + SGList->NumberOfElements > Adapter->SendProducer[0].Count)
    {
        /* Force NDIS to resubmit the send */
        Status = NDIS_STATUS_RESOURCES;
        goto Exit;
    }

    for (UINT i = 0; i < SGList->NumberOfElements; i++)
    {
        ASSERT(SGList->Elements[i].Length <= Adapter->MaxFrameSize);

        Adapter->SendProducer[0].pPacketList[Adapter->SendProducer[0].ProducerIndex] = Packet;

        NICTransmitPacket(Adapter,
                          SGList->Elements[i].Address,
                          SGList->Elements[i].Length,
                          i == SGList->NumberOfElements - 1 ? B57XX_SBD_PACKET_END : 0);
    }

    if (Adapter->SendProducer[0].ProducerIndex == Adapter->SendProducer[0].ConsumerIndex)
    {
        NDIS_MinDbgPrint("Send ring is full\n");
        Adapter->SendProducer[0].RingFull = TRUE;
    }

Exit:
    NdisDprReleaseSpinLock(&Adapter->SendLock);

    return Status;
}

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
    Characteristics.CheckForHangHandler = NULL;
    Characteristics.DisableInterruptHandler = MiniportDisableInterrupt;
    Characteristics.EnableInterruptHandler = MiniportEnableInterrupt;
    Characteristics.HaltHandler = MiniportHalt;
    Characteristics.HandleInterruptHandler = MiniportHandleInterrupt;
    Characteristics.InitializeHandler = MiniportInitialize;
    Characteristics.ISRHandler = MiniportISR;
    Characteristics.QueryInformationHandler = MiniportQueryInformation;
    Characteristics.ReconfigureHandler = NULL;
    Characteristics.ResetHandler = MiniportReset;
    Characteristics.SendHandler = MiniportSend;
    Characteristics.SetInformationHandler = MiniportSetInformation;
    Characteristics.TransferDataHandler = NULL;
    Characteristics.ReturnPacketHandler = NULL;
    Characteristics.SendPacketsHandler = NULL;
    Characteristics.AllocateCompleteHandler = NULL;
    Characteristics.AdapterShutdownHandler = MiniportShutdown;

    Status = NdisMRegisterMiniport(WrapperHandle, &Characteristics, sizeof(Characteristics));
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NdisTerminateWrapper(WrapperHandle, NULL);
        return Status;
    }

    return NDIS_STATUS_SUCCESS;
}
