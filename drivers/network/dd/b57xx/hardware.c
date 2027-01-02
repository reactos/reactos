/*
 * PROJECT:     ReactOS Broadcom NetXtreme Driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Hardware specific functions
 * COPYRIGHT:   Copyright 2021-2022 Scott Maday <coldasdryice1@gmail.com>
 */

#include "nic.h"

#define NDEBUG
#include <debug.h>

static const struct _B57XX_DEVICE
{
    USHORT DeviceID;
    USHORT DeviceType;
} Devices[] =
{
    { 0x1644, B5700 },
    { 0x1645, B5701 },

    { 0x16A6, B5702 },
    { 0x1646, B5702 },
    { 0x16C6, B5702 },

    { 0x16C7, B5703C },
    { 0x1647, B5703C },
    { 0x16A7, B5703C },

    { 0x1648, B5704C },

    { 0x16A8, B5704S },
    { 0x1649, B5704S },

    { 0x1653, B5705 },
    { 0x1654, B5705 },

    { 0x165D, B5705M },
    { 0x165E, B5705M },

    { 0x169C, B5788  },
    { 0x1659, B5721  },
    { 0x1677, B5751  },
    { 0x167D, B5751M },
    { 0x1600, B5752  },
    { 0x1601, B5752M },
    { 0x1668, B5714C },
    { 0x1669, B5714S },
    { 0x1678, B5715C },
    { 0x1679, B5715S },
    { 0x165A, B5722  },
    { 0x167B, B5755  },
    { 0x1673, B5755M },
    { 0x167A, B5754  },
    { 0x1672, B5754M },
    { 0x1674, B5756M },
    { 0x1670, B5757  },
    { 0x169A, B5786  },
    { 0x169B, B5787  },
    { 0x1693, B5787M },
    { 0x1698, B5784M },
    { 0x1684, B5764M },
};

/* NIC FUNCTIONS **********************************************************************************/

static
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

static
ULONG
B57XXReadRegInd(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address)
{
    B57XXWritePciConfig32(Adapter, B57XX_REG_REG_BASE, Address);
    return B57XXReadPciConfig32(Adapter, B57XX_REG_REG_DATA);
}

static
VOID
B57XXWriteRegInd(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address,
    _In_ ULONG Value)
{
    B57XXWritePciConfig32(Adapter, B57XX_REG_REG_BASE, Address);
    B57XXWritePciConfig32(Adapter, B57XX_REG_REG_DATA, Value);
}

static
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

static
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

static
ULONG
B57XXReadMemInd(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address)
{
    B57XXWritePciConfig32(Adapter, B57XX_REG_MEM_BASE, Address);
    return B57XXReadPciConfig32(Adapter, B57XX_REG_MEM_DATA);
}

static
VOID
B57XXWriteMemInd(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address,
    _In_ ULONG Value)
{
    B57XXWritePciConfig32(Adapter, B57XX_REG_MEM_BASE, Address);
    B57XXWritePciConfig32(Adapter, B57XX_REG_MEM_DATA, Value);
}

static
VOID
B57XXWriteMemoryRCB(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address,
    _In_ PB57XX_RING_CONTROL_BLOCK pRCB)
{
    ULONG AddressBase = Address & 0xFFFF0000;
    ULONG Offset = B57XX_REG_MEM_WINDOW + (Address & 0x0000FFFF);

    B57XXWritePciConfig32(Adapter, B57XX_REG_MEM_BASE, AddressBase);

    B57XXWriteReg(Adapter, Offset + 0,  pRCB->HostRingAddress.HighPart);
    B57XXWriteReg(Adapter, Offset + 4,  pRCB->HostRingAddress.LowPart);
    B57XXWriteReg(Adapter, Offset + 8,  pRCB->MaxLength << 16 | pRCB->Flags);
    B57XXWriteReg(Adapter, Offset + 12, pRCB->NICRingAddress);

    B57XXWritePciConfig32(Adapter, B57XX_REG_MEM_BASE, 0);
}

static
ULONG
B57XXReadPHY(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG PHYRegOffset)
{
    const ULONG PHYAddress = 0x01;
    ULONG Value32;

    B57XXWriteReg(Adapter,
                  B57XX_REG_ETH_MI_COMMUNICATION,
                  B57XX_ETH_MI_COMMUNICATION_START |
                  (0b10 << 26) |
                  (PHYAddress << 21) |
                  (PHYRegOffset << 16));

    for (UINT n = 0; n < MAX_ATTEMPTS_PHY; n++)
    {
        Value32 = B57XXReadReg(Adapter, B57XX_REG_ETH_MI_COMMUNICATION);
        if (!(Value32 & B57XX_ETH_MI_COMMUNICATION_START))
        {
            break;
        }
        NdisStallExecution(1);
    }
    if (Value32 & B57XX_ETH_MI_COMMUNICATION_START)
    {
        NDIS_MinDbgPrint("Unable to read to PHY, timed out (0x%lx)\n", Value32);
        return MII_FLAG_FAILED;
    }

    return Value32 & 0xFFFF;
}

static
ULONG
B57XXWritePHY(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG PHYRegOffset,
    _In_ ULONG Value)
{
    const ULONG PHYAddress = 0x01;
    ULONG Value32;

    B57XXWriteReg(Adapter,
                  B57XX_REG_ETH_MI_COMMUNICATION,
                  B57XX_ETH_MI_COMMUNICATION_START |
                  (0b01 << 26) |
                  (PHYAddress << 21) |
                  (PHYRegOffset << 16) |
                  (Value & 0xFFFF));

    for (UINT n = 0; n < MAX_ATTEMPTS_PHY; n++)
    {
        Value32 = B57XXReadReg(Adapter, B57XX_REG_ETH_MI_COMMUNICATION);
        if (!(Value32 & B57XX_ETH_MI_COMMUNICATION_START))
        {
            break;
        }
        NdisStallExecution(1);
    }
    if (Value32 & B57XX_ETH_MI_COMMUNICATION_START)
    {
        NDIS_MinDbgPrint("Unable to write to PHY, timed out (0x%lx)\n", Value32);
        return MII_FLAG_FAILED;
    }

    return 0;
}

static
VOID
B57XXClearMACAttentions(
    _In_ PB57XX_ADAPTER Adapter)
{
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_ETH_MAC_STATUS,
                      B57XX_ETH_MAC_STATUS_CONFIGCHANGED |
                      B57XX_ETH_MAC_STATUS_SYNCCHANGED |
                      B57XX_ETH_MAC_STATUS_MICOMPLETE);
}

static
VOID
B57XXReadAndClearPHYInterrupts(
    _In_ PB57XX_ADAPTER Adapter)
{
    B57XXReadPHY(Adapter, B57XX_MII_REG_INT_STATUS);
    // Read again to clear
    B57XXReadPHY(Adapter, B57XX_MII_REG_INT_STATUS);
}

_Check_return_
CODE_SEG("PAGE")
NDIS_STATUS
NICRecognizeHardware(
    _In_ PB57XX_ADAPTER Adapter)
{
    UINT i;
    ULONG AdditionalFrameSize = sizeof(ETH_HEADER);
    ULONG Value;

    PAGED_CODE();

    ASSERT(Adapter->PciState.DeviceID != 0);

    if (Adapter->PciState.VendorID != B57XX_VENDORID_BROADCOM)
    {
        NDIS_MinDbgPrint("Could not identify device\n");
        return NDIS_STATUS_NOT_RECOGNIZED;
    }

    for (i = 0; i < RTL_NUMBER_OF(Devices); i++)
    {
        if (Devices[i].DeviceID == Adapter->PciState.DeviceID)
        {
            Adapter->DeviceID = Devices[i].DeviceType;
            break;
        }
    }
    if (i == RTL_NUMBER_OF(Devices))
    {
        NDIS_MinDbgPrint("Could not identify device 0x%4X\n", Adapter->PciState.DeviceID);
        return NDIS_STATUS_NOT_RECOGNIZED;
    }

    if ((Adapter->DeviceID == B5703C) && (Adapter->PciState.SubSystemID == 0x000A))
    {
        Adapter->DeviceID = B5703S;
    }

    if (Adapter->DeviceID != B5700)
        Adapter->Flags |= B57XX_FLAG_USE_TAGGED_STATUS;

    if (Adapter->DeviceID != B5700 &&
        Adapter->DeviceID != B5701 &&
        Adapter->DeviceID != B5702 &&
        Adapter->DeviceID != B5703C &&
        Adapter->DeviceID != B5703S &&
        Adapter->DeviceID != B5704C &&
        Adapter->DeviceID != B5704S)
    {
        Adapter->Flags |= B57XX_FLAG_5705_PLUS;
    }

    if ((Adapter->Flags & B57XX_FLAG_5705_PLUS) &&
        Adapter->DeviceID != B5705 &&
        Adapter->DeviceID != B5705M &&
        Adapter->DeviceID != B5788)
    {
        Adapter->Flags |= B57XX_FLAG_5721_PLUS;
    }

    if (Adapter->DeviceID == B5703S ||
        Adapter->DeviceID == B5704S ||
        Adapter->DeviceID == B5714S ||
        Adapter->DeviceID == B5715S)
    {
        Adapter->Flags |= B57XX_FLAG_SERDES;
    }

    /* Standard receive producer ring */
    Adapter->MaxFrameSize = PAYLOAD_SIZE_STANDARD + AdditionalFrameSize;
    Adapter->StandardProducer.Count = Adapter->DeviceID == B5705 ? 512 : NUM_RX_BUFFER_DESCRIPTORS;

    /* Receive consumer rings */
    if (Adapter->Flags & B57XX_FLAG_5705_PLUS)
        Adapter->ReturnConsumer[0].Count = 512;
    else
        Adapter->ReturnConsumer[0].Count = NUM_RX_RETURN_DESCRIPTORS;

    /* Send producer rings */
    Adapter->SendProducer[0].Count = NUM_TX_BUFFER_DESCRIPTORS;

    if (!Adapter->PciState.ExpressCapabilityPtr)
    {
        Value = B57XXReadPciConfig32(Adapter, B57XX_REG_PCI_STATE);

        if (!(Value & B57XX_PCI_STATE_BUSMODE))
        {
            Adapter->Flags |= B57XX_FLAG_PCIX_MODE;
        }
    }

    NDIS_MinDbgPrint("Starting controller %04X:%04X.%02X-%04X.%04X \n",
                     Adapter->PciState.VendorID,
                     Adapter->PciState.DeviceID,
                     Adapter->PciState.RevisionID,
                     Adapter->PciState.SubVendorID,
                     Adapter->PciState.SubSystemID);
    NDIS_MinDbgPrint("ID %u, ASIC PID REV %08lX %08lX %08lX %08lX\n",
                     Adapter->DeviceID,
                     B57XXReadPciConfig32(Adapter, B57XX_REG_MISC_HOST_CTRL),
                     B57XXReadPciConfig32(Adapter, B57XX_REG_ASIC_PID_REV_GEN2),
                     B57XXReadPciConfig32(Adapter, B57XX_REG_ASIC_PID_REV_GEN15),
                     B57XXReadPciConfig32(Adapter, B57XX_REG_ASIC_PID_REV));

    return NDIS_STATUS_SUCCESS;
}

static
VOID
NICInitTxRing(
    _In_ PB57XX_ADAPTER Adapter)
{
    PB57XX_SEND_BLOCK SendProducer = &Adapter->SendProducer[0];

    InitializeListHead(&Adapter->SendQueueList);

    Adapter->TxTimeOut = 0;

    SendProducer->ProducerIndex = 0;
    SendProducer->ConsumerIndex = 0;
    SendProducer->PendingDescriptors = 0;
}

static
VOID
NICInitRxRing(
    _In_ PB57XX_ADAPTER Adapter)
{
    PB57XX_RECEIVE_CONSUMER_BLOCK ReturnConsumer = &Adapter->ReturnConsumer[0];
    PB57XX_RECEIVE_PRODUCER_BLOCK StandardProducer = &Adapter->StandardProducer;
    PB57XX_RECEIVE_BUFFER_DESCRIPTOR BufferDescriptor = &StandardProducer->pRing[0];
    PB57XX_RX_CONTEXT RxContext = Adapter->RxContext;
    ULONG i;

    ReturnConsumer->Index = 0;
    StandardProducer->Index = StandardProducer->Count - 1;

    for (i = 0; i < StandardProducer->Count; i++)
    {
        BufferDescriptor->Index = 0x8000 + i;
        BufferDescriptor->Reserved = 0;
        BufferDescriptor->Type = 0;
        BufferDescriptor->Flags = B57XX_RBD_PACKET_END;
        BufferDescriptor->Length = Adapter->MaxFrameSize;
        BufferDescriptor->Opaque = (ULONG)((ULONG_PTR)RxContext - (ULONG_PTR)Adapter->RxContext);
        BufferDescriptor->HostAddress.LowPart = RxContext->PhysicalAddress.LowPart;
        BufferDescriptor->HostAddress.HighPart = RxContext->PhysicalAddress.HighPart;

        BufferDescriptor++;
        RxContext++;
    }

    Adapter->RxBuffersFree = StandardProducer->Count;
}

static
VOID
NICSetupMacAddres(
    _In_ PB57XX_ADAPTER Adapter,
    _In_reads_bytes_(ETH_LENGTH_OF_ADDRESS) PUCHAR MacAddress)
{
    ULONG Value;

    Value = (MacAddress[0] << 8) |
            (MacAddress[1] << 0);
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_MAC_ADDR1_HI, Value);

    Value = (MacAddress[2] << 24) |
            (MacAddress[3] << 16) |
            (MacAddress[4] << 8) |
            (MacAddress[5] << 0);
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_MAC_ADDR1_LO, Value);
}

static
NDIS_STATUS
NICGetPermanentMacAddress(
    _In_ PB57XX_ADAPTER Adapter,
    _Out_writes_bytes_all_(ETH_LENGTH_OF_ADDRESS) PUCHAR MacAddress)
{
    ULONG Value;

    Value = B57XXReadRegInd(Adapter, B57XX_REG_ETH_MAC_ADDR1_HI);
    MacAddress[0] = (Value >> 8) & 0xFF;
    MacAddress[1] = (Value >> 0) & 0xFF;

    Value = B57XXReadRegInd(Adapter, B57XX_REG_ETH_MAC_ADDR1_LO);
    MacAddress[2] = (Value >> 24) & 0xFF;
    MacAddress[3] = (Value >> 16) & 0xFF;
    MacAddress[4] = (Value >> 8) & 0xFF;
    MacAddress[5] = (Value >> 0) & 0xFF;

    NDIS_DbgPrint(MID_TRACE, ("MAC address: %02x:%02x:%02x:%02x:%02x:%02x\n",
                              MacAddress[0],
                              MacAddress[1],
                              MacAddress[2],
                              MacAddress[3],
                              MacAddress[4],
                              MacAddress[5]));

    if (ETH_IS_BROADCAST(MacAddress) || ETH_IS_EMPTY(MacAddress) || ETH_IS_MULTICAST(MacAddress))
    {
        NDIS_MinDbgPrint("Invalid permanent MAC address %02x:%02x:%02x:%02x:%02x:%02x\n",
                         MacAddress[0],
                         MacAddress[1],
                         MacAddress[2],
                         MacAddress[3],
                         MacAddress[4],
                         MacAddress[5]);
        return NDIS_STATUS_DEVICE_FAILED;
    }

    return NDIS_STATUS_SUCCESS;
}

_Check_return_
NDIS_STATUS
NICPowerOn(
    _In_ PB57XX_ADAPTER Adapter)
{
    NDIS_STATUS Status;
    ULONG Value;
    UINT n;

    /*
     * Initialization Procedure step 1: Enable MAC memory space decode and bus mastering
     * (done earlier by pci.sys)
     */

    /* Initialization Procedure step 2: Disable interrupts */
    B57XXEnableReg(Adapter, B57XX_REG_MISC_HOST_CTRL, B57XX_MISC_HOST_CTRL_CINTA);
    NICDisableInterrupts(Adapter);

    /* Initialization Procedure step 3 should be done already (Save select PCI registers) */

    /* Initialization Procedure step 4: Acquire the NVRAM lock */
    if (Adapter->DeviceID != B5700 && Adapter->DeviceID != B5701)
    {
        B57XXEnableReg(Adapter, B57XX_REG_SOFT_ARB, B57XX_SOFT_ARB_REQSET1);
        for (n = 0; n < MAX_ATTEMPTS; n++)
        {
            NdisStallExecution(1);
            Value = B57XXReadReg(Adapter, B57XX_REG_SOFT_ARB);
            if (Value & B57XX_SOFT_ARB_ARBWON1)
            {
                break;
            }
        }
        if (n == MAX_ATTEMPTS)
        {
            NDIS_MinDbgPrint("Could not aquire device arbitration register\n");
            return NDIS_STATUS_DEVICE_FAILED;
        }
    }

    /* Initialization Procedure step 5: Prepare the chip for writing T3_MAGIC_NUMBER */
    B57XXEnableReg(Adapter, B57XX_REG_MEM_ARB_MODE, B57XX_MEM_ARB_MODE_ENABLE);

    B57XXEnableReg(Adapter,
                   B57XX_REG_MISC_HOST_CTRL,
                   B57XX_MISC_HOST_CTRL_INDIRECTACCESS |
                   B57XX_MISC_HOST_CTRL_CLOCKCTRL |
                   B57XX_ENDIAN_SWAP(B57XX_ENDIAN_BYTESWAP,
                                     B57XX_MISC_HOST_CTRL_ENDIANBYTESWAP,
                                     B57XX_ENDIAN_WORDSWAP,
                                     B57XX_MISC_HOST_CTRL_ENDIANWORDSWAP));
    B57XXEnableReg(Adapter,
                   B57XX_REG_MODE_CTRL,
                   B57XX_ENDIAN_SWAP(B57XX_ENDIAN_BYTESWAP_NFDATA,
                                     B57XX_MODE_CTRL_BYTESWAPNF,
                                     B57XX_ENDIAN_WORDSWAP_NFDATA,
                                     B57XX_MODE_CTRL_WORDSWAPNF));

    /* Initialization Procedure steps 6+ */
    B57XXWriteMemInd(Adapter, B57XX_ADDR_FW_DRV_STATE_MAILBOX, B57XX_CONST_DRV_STATE_START);

    Status = NICSoftReset(Adapter);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        return Status;
    }

    return NDIS_STATUS_SUCCESS;
}

_Check_return_
NDIS_STATUS
NICSoftReset(
    _In_ PB57XX_ADAPTER Adapter)
{
    NDIS_STATUS Status;
    ULONG Value;
    B57XX_RING_CONTROL_BLOCK RCBValue;
    UINT n, MaxRings;

    /* Initialization Procedure step 6: Prepare firmware for reset */
    B57XXWriteMemInd(Adapter, B57XX_ADDR_FW_MAILBOX, B57XX_CONST_T3_MAGIC_NUMBER);

    if (Adapter->DeviceID == B5752)
    {
        B57XXWriteReg(Adapter, B57XX_REG_FASTBOOT_COUNTER, 0);
    }

    /* Initialization Procedure step 7: Reset the core clocks */
    if (Adapter->DeviceID == B5751 ||
        Adapter->DeviceID == B5751M ||
        Adapter->DeviceID == B5721 ||
        Adapter->DeviceID == B5752 ||
        Adapter->DeviceID == B5752M)
    {
        B57XXEnableReg(Adapter,
                       B57XX_REG_PCI_CLOCK,
                       B57XX_PCI_CLOCK_ALTCLOCKFINAL | B57XX_PCI_CLOCK_ALTCLOCK);
    }

    Value = B57XXReadReg(Adapter, B57XX_REG_MISC_CONFIG);
    Value |= B57XX_MISC_CONFIG_CLCKRESET;
    if (Adapter->Flags & B57XX_FLAG_5705_PLUS)
    {
        Value |= B57XX_MISC_CONFIG_POVERRIDE;
    }
    if (Adapter->Flags & B57XX_FLAG_5721_PLUS)
    {
        Value |= B57XX_MISC_CONFIG_DGRPCIEB;
    }
    B57XXWriteReg(Adapter, B57XX_REG_MISC_CONFIG, Value);

    /*
     * Initialization Procedure step 8: Wait for core-clock reset to complete.
     * We can't poll the core-clock reset bit to de-assert,
     * since the local memory interface is disabled by the reset.
     */
    NdisStallExecution(90000);
    B57XXReadPciConfig32(Adapter, B57XX_REG_COMMAND);
    NdisStallExecution(10000);

    /* Initialization Procedure step 9: Disable interrupts */
    NICDisableInterrupts(Adapter);

    /*
     * Initialization Procedure step 10: Enable MAC memory space decode and bus mastering
     * (done earlier by pci.sys)
     */

    /* Initialization Procedure step 11: Disable PCI-X Relaxed Ordering */
    Value = B57XXReadPciConfig16(Adapter, B57XX_REG_PCIX_COMMAND);
    Value &= ~B57XX_PCIX_COMMAND_RELAXEDORDER;
    B57XXWritePciConfig16(Adapter, B57XX_REG_PCIX_COMMAND, Value);

    /* Initialization Procedure step 12: Enable the MAC memory arbiter */
    B57XXEnableReg(Adapter, B57XX_REG_MEM_ARB_MODE, B57XX_MEM_ARB_MODE_ENABLE);

    /* Initialization Procedure step 13: Enable External Memory */
    if (Adapter->DeviceID == B5700)
    {
        // TODO B5700 External memory config
        // If you have one of these, please let me know
    }

    /* Initialization Procedure step 14: Initialize the Miscellaneous Host Control register */
    B57XXEnableReg(Adapter,
                   B57XX_REG_MISC_HOST_CTRL,
                   B57XX_MISC_HOST_CTRL_INDIRECTACCESS |
                   B57XX_MISC_HOST_CTRL_PCISTATE |
                   B57XX_MISC_HOST_CTRL_CLOCKCTRL |
                   B57XX_ENDIAN_SWAP(B57XX_ENDIAN_BYTESWAP,
                                     B57XX_MISC_HOST_CTRL_ENDIANBYTESWAP,
                                     B57XX_ENDIAN_WORDSWAP,
                                     B57XX_MISC_HOST_CTRL_ENDIANWORDSWAP));

    /* Initialization Procedure step 15-16: Initialize the General Mode Control register */
    B57XXEnableReg(Adapter,
                   B57XX_REG_MODE_CTRL,
                   B57XX_ENDIAN_SWAP(B57XX_ENDIAN_BYTESWAP_DATA,
                                     B57XX_MODE_CTRL_BYTESWAPDATA,
                                     B57XX_ENDIAN_WORDSWAP_DATA,
                                     B57XX_MODE_CTRL_WORDSWAPDATA) |
                   B57XX_ENDIAN_SWAP(B57XX_ENDIAN_BYTESWAP_NFDATA,
                                     B57XX_MODE_CTRL_BYTESWAPNF,
                                     B57XX_ENDIAN_WORDSWAP_NFDATA,
                                     B57XX_MODE_CTRL_WORDSWAPNF));

    /* Initialization Procedure step 17: Poll for bootcode completion */
    for (n = 0; n < MAX_ATTEMPTS; n++)
    {
        Value = B57XXReadMemInd(Adapter, B57XX_ADDR_FW_MAILBOX);
        if (Value == ~B57XX_CONST_T3_MAGIC_NUMBER)
        {
            break;
        }
        NdisStallExecution(100);
    }
    if (n == MAX_ATTEMPTS)
    {
        NDIS_MinDbgPrint("Device did not recover reset (Firmware mailbox: 0x%lx)\n", Value);
        return NDIS_STATUS_FAILURE;
    }
    NDIS_DbgPrint(MID_TRACE, ("Device is back from reset (%u)\n", n));

    /* Initialization Procedure step 18: Initialize the Ethernet MAC Mode register */
    if (Adapter->Flags & B57XX_FLAG_SERDES)
    {
        B57XXWriteRegInd(Adapter, B57XX_REG_ETH_MAC_MODE, B57XX_ETH_MAC_MODE_PORT_TBI);
    }
    else
    {
        B57XXWriteRegInd(Adapter, B57XX_REG_ETH_MAC_MODE, B57XX_ETH_MAC_MODE_PORT_GMI);
    }

    /* Initialization Procedure step 19-20: Enable the PCIe bug fix & Enable data FIFO protection */
    if (Adapter->Flags & B57XX_FLAG_5721_PLUS)
    {
        B57XXEnableRegInd(Adapter,
                          B57XX_REG_TLP_CTRL,
                          B57XX_TLP_CTRL_FIFOPROTECT | B57XX_TLP_CTRL_INTMODEFIX);
    }

    /* Initialization Procedure step 21: Enable the hardware fixes */
    if (Adapter->Flags & B57XX_FLAG_5705_PLUS)
    {
        B57XXEnableRegInd(Adapter,
                          B57XX_REG_HW_FIX,
                          B57XX_HW_FIX_HWFIX1 | B57XX_HW_FIX_HWFIX3 | B57XX_HW_FIX_HWFIX4);
    }

    /* Initialization Procedure step 22: Enable Tagged Status Mode */
    if (Adapter->Flags & B57XX_FLAG_USE_TAGGED_STATUS)
    {
        B57XXEnableRegInd(Adapter, B57XX_REG_MISC_HOST_CTRL, B57XX_MISC_HOST_CTRL_TAGGEDSTATUS);
    }

    /* Initialization Procedure step 23: Restore select PCI registers */
    B57XXWritePciConfig8(Adapter, B57XX_REG_CACHE_LINE_SIZE, Adapter->PciState.CacheLineSize);
    /* Not writable by PCI configuration access */
    B57XXWriteRegInd(Adapter,
                     B57XX_REG_SUBSY_VENDORID,
                     (Adapter->PciState.SubSystemID << 16) | Adapter->PciState.SubVendorID);

    /* Initialization Procedure steps 24-25: Clear the MAC/driver statistics (not applicable) */

    /* Initialization Procedure steps 26: Clear the MAC/driver status (done earlier) */

    /* Initialization Procedure step 27: Set the default PCI Command Encoding R/W Transactions */
    Value = B57XXReadRegInd(Adapter, B57XX_REG_PCI_STATE);
    if (Adapter->DeviceID == B5700 || Adapter->DeviceID == B5701)
    {
        Value = (Value & B57XX_PCI_STATE_BUSMODE) ? 0x761B000F : 0x763F000F;
    }
    else if (Adapter->DeviceID == B5702)
    {
        Value = 0x763F000F;
    }
    else if (Adapter->DeviceID == B5703C ||
             Adapter->DeviceID == B5703S ||
             Adapter->DeviceID == B5704C ||
             Adapter->DeviceID == B5704S)
    {
        if (Value & B57XX_PCI_STATE_BUSMODE)
        {
            Value = (Value & B57XX_PCI_STATE_HIGHSPEED) ? 0x769F4000 : 0x769F0000;
        }
        Value = 0x763F0000;
    }
    else if (Adapter->DeviceID == B5705 ||
             Adapter->DeviceID == B5705M ||
             Adapter->DeviceID == B5788)
    {
        Value = 0x763F0000;
    }
    else if (Adapter->DeviceID == B5714C ||
             Adapter->DeviceID == B5714S ||
             Adapter->DeviceID == B5715C ||
             Adapter->DeviceID == B5715S)
    {
        Value = 0x76144000;
    }
    else
    {
        USHORT DevCtrl = B57XXReadPciConfig16(Adapter, B57XX_REG_DEVICE_CTRL);
        Value = (DevCtrl & (0b111 << 5)) ? 0x76380000 : 0x76180000;
    }
    B57XXWriteRegInd(Adapter, B57XX_REG_DMA_CTRL, Value);

    /* Initialization Procedure step 28 done in step 15-16 (Set DMA byte swapping) */

    /* Initialization Procedure step 29-31: Host-based send rings, Ready RX traffic, Checksums */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_MODE_CTRL,
                      B57XX_MODE_CTRL_INTMACATTN |
                      B57XX_MODE_CTRL_HOSTSENDBDS |
                      B57XX_MODE_CTRL_HOSTSTACKUP |
                      B57XX_MODE_CTRL_NOTXPSHCS);

    /* Initialization Procedure step 32: Configure timer */
    Value = B57XXReadRegInd(Adapter, B57XX_REG_MISC_CONFIG);
    Value &= ~(0x7F << 1);
    Value |= (65 << 1); // Increment every 1 uS
    B57XXWriteRegInd(Adapter, B57XX_REG_MISC_CONFIG, Value);

    /* Initialization Procedure step 33: MAC local memory pool */
    if (Adapter->DeviceID == B5700)
    {
        B57XXEnableRegInd(Adapter, B57XX_REG_MISC_LOCAL_CTRL, B57XX_MISC_LOCAL_CTRL_EXTMEM);
        B57XXWriteRegInd(Adapter, B57XX_REG_MBUF_POOL_BASE, 0x20000);
        B57XXWriteRegInd(Adapter, B57XX_REG_MBUF_POOL_LENGTH, 0); // FIXME for B5700
    }
    if (Adapter->DeviceID == B5701 ||
        Adapter->DeviceID == B5702 ||
        Adapter->DeviceID == B5703C ||
        Adapter->DeviceID == B5703S)
    {
        B57XXWriteRegInd(Adapter, B57XX_REG_MBUF_POOL_BASE, 0x8000);
        B57XXWriteRegInd(Adapter, B57XX_REG_MBUF_POOL_LENGTH, 0x18000);
    }
    else if (Adapter->DeviceID == B5704C || Adapter->DeviceID == B5704S)
    {
        B57XXWriteRegInd(Adapter, B57XX_REG_MBUF_POOL_BASE, 0x10000);
        B57XXWriteRegInd(Adapter, B57XX_REG_MBUF_POOL_LENGTH, 0x10000);
    }

    /* Initialization Procedure step 34: MAC DMA resource pool */
    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
    {
        B57XXWriteRegInd(Adapter, B57XX_REG_DMA_DESC_POOL_BASE, 0x2000);
        B57XXWriteRegInd(Adapter, B57XX_REG_DMA_DESC_POOL_LENGTH, 0x2000);
    }

    /* Initialization Procedure step 35: MAC memory pool watermarks (Standard frames) */
    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
    {
        B57XXWriteRegInd(Adapter, B57XX_REG_MBUF_POOL_DMA_LO_WM, 0x50);
        B57XXWriteRegInd(Adapter, B57XX_REG_MBUF_POOL_RX_LO_WM, 0x20);
        B57XXWriteRegInd(Adapter, B57XX_REG_MBUF_POOL_HI_WM, 0x60);
    }
    else
    {
        B57XXWriteRegInd(Adapter, B57XX_REG_MBUF_POOL_DMA_LO_WM, 0x00);
        B57XXWriteRegInd(Adapter, B57XX_REG_MBUF_POOL_RX_LO_WM, 0x10);
        B57XXWriteRegInd(Adapter, B57XX_REG_MBUF_POOL_HI_WM, 0x60);
    }

    /* Initialization Procedure step 36: MAC DMA pool watermarks */
    B57XXWriteRegInd(Adapter, B57XX_REG_DMA_DESC_POOL_LO_WM, 5);
    B57XXWriteRegInd(Adapter, B57XX_REG_DMA_DESC_POOL_HI_WM, 10);

    /* Initialization Procedure step 37: Configure flow control behavior */
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_RX_LOW_WM_MAX, 2);

    /* Initialization Procedure step 38-39: Enable the buffer manager */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_BUF_MAN_MODE,
                      B57XX_BUF_MAN_MODE_ENABLE | B57XX_BUF_MAN_MODE_ATTN);

    for (n = 0; n < MAX_ATTEMPTS; n++)
    {
        NdisStallExecution(10);
        Value = B57XXReadRegInd(Adapter, B57XX_REG_BUF_MAN_MODE);
        if (Value & B57XX_BUF_MAN_MODE_ENABLE)
        {
            break;
        }
    }
    if (n == MAX_ATTEMPTS)
    {
        NDIS_MinDbgPrint("Unable to start NIC buffer manager\n");
        return NDIS_STATUS_FAILURE;
    }

    /* Initialization Procedure step 40: Enable internal hardware queues */
    B57XXWriteRegInd(Adapter, B57XX_REG_FTQ_RESET, 0xFFFFFFFF);
    B57XXWriteRegInd(Adapter, B57XX_REG_FTQ_RESET, 0x00000000);

    /* Initialization Procedure step 41: Standard Receive Buffer Ring (Internal memory) */
    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
        Adapter->StandardProducer.RingControlBlock.MaxLength = Adapter->MaxFrameSize;
    else
        Adapter->StandardProducer.RingControlBlock.MaxLength = Adapter->StandardProducer.Count;

    Adapter->StandardProducer.RingControlBlock.NICRingAddress = B57XX_ADDR_RECEIVE_STD_RINGS;

    B57XXWriteRegInd(Adapter,
                     B57XX_REG_STD_RXP_RING_HOST_HI,
                     Adapter->StandardProducer.RingControlBlock.HostRingAddress.HighPart);
    B57XXWriteRegInd(Adapter,
                     B57XX_REG_STD_RXP_RING_HOST_LO,
                     Adapter->StandardProducer.RingControlBlock.HostRingAddress.LowPart);
    B57XXWriteRegInd(Adapter,
                     B57XX_REG_STD_RXP_RING_ATTR,
                     Adapter->StandardProducer.RingControlBlock.MaxLength << 16);
    B57XXWriteRegInd(Adapter,
                     B57XX_REG_STD_RXP_RING_NIC,
                     Adapter->StandardProducer.RingControlBlock.NICRingAddress);
    B57XXWriteMailbox(Adapter, B57XX_MBOX_STD_RXP_RING_INDEX, 0);

    /* Initialization Procedure step 42: Jumbo Receive Buffer Ring (disable) */
    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
    {
        RtlZeroMemory(&RCBValue, sizeof(RCBValue));
        RCBValue.Flags = B57XX_RCB_FLAG_RING_DISABLED;
        RCBValue.NICRingAddress = B57XX_ADDR_RECEIVE_JUMBO_RINGS;

        B57XXWriteRegInd(Adapter,
                         B57XX_REG_JUMB_RXP_RING_ATTR,
                         RCBValue.Flags);
        B57XXWriteRegInd(Adapter,
                         B57XX_REG_JUMB_RXP_RING_NIC,
                         RCBValue.NICRingAddress);
        B57XXWriteMailbox(Adapter, B57XX_MBOX_JUMBO_RXP_RING_INDEX, 0);
    }

    /* Initialization Procedure step 43: Mini Receive Buffer Ring (disable) */
    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
    {
        RtlZeroMemory(&RCBValue, sizeof(RCBValue));
        RCBValue.Flags = B57XX_RCB_FLAG_RING_DISABLED;
        RCBValue.NICRingAddress = B57XX_ADDR_RECEIVE_MINI_RINGS;

        B57XXWriteRegInd(Adapter,
                         B57XX_REG_MINI_RXP_RING_ATTR,
                         RCBValue.Flags);
        B57XXWriteRegInd(Adapter,
                         B57XX_REG_MINI_RXP_RING_NIC,
                         RCBValue.NICRingAddress);
        B57XXWriteMailbox(Adapter, B57XX_MBOX_MINI_RXP_RING_INDEX, 0);
    }

    /* Initialization Procedure step 44: Set the BD Ring replenish thresholds for RX Rings */
    B57XXWriteRegInd(Adapter, B57XX_REG_STD_RX_RING_REPL, 25);

    /* Initialization Procedure step 45-47: Initialize send rings & Disable unused send rings */
    NICInitTxRing(Adapter);
    Adapter->SendProducer[0].RingControlBlock.MaxLength = Adapter->SendProducer[0].Count;
    Adapter->SendProducer[0].RingControlBlock.NICRingAddress = B57XX_ADDR_SEND_RINGS;
    B57XXWriteMemoryRCB(Adapter, B57XX_ADDR_SEND_RCBS, &Adapter->SendProducer[0].RingControlBlock);
    B57XXWriteMailbox(Adapter, B57XX_MBOX_TXP_HOST_RING_INDEX1, 0);
    B57XXWriteMailbox(Adapter, B57XX_MBOX_TXP_NIC_RING_INDEX1, 0);

    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
        MaxRings = 16;
    else
        MaxRings = 1;
    RtlZeroMemory(&RCBValue, sizeof(RCBValue));
    RCBValue.Flags = B57XX_RCB_FLAG_RING_DISABLED;
    for (n = 1; n < MaxRings; n++)
    {
        B57XXWriteMemoryRCB(Adapter,
                            B57XX_ADDR_SEND_RCBS + n * sizeof(RCBValue),
                            &RCBValue);
        B57XXWriteMailbox(Adapter, B57XX_MBOX_TXP_HOST_RING_INDEX1 + n * 8, 0);
    }

    /* Initialization Procedure step 48-50: Initialize Receive Return Rings & Disable unused ones */
    NICInitRxRing(Adapter);
    Adapter->ReturnConsumer[0].RingControlBlock.MaxLength = Adapter->ReturnConsumer[0].Count;
    Adapter->ReturnConsumer[0].RingControlBlock.NICRingAddress = 0;
    B57XXWriteMemoryRCB(Adapter,
                        B57XX_ADDR_RECEIVE_RETURN_RCBS,
                        &Adapter->ReturnConsumer[0].RingControlBlock);
    B57XXWriteMailbox(Adapter, B57XX_MBOX_RXC_RET_RING_INDEX1, 0);

    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
        MaxRings = 16;
    else if (Adapter->DeviceID == B5755 ||
             Adapter->DeviceID == B5755M)
        MaxRings = 4;
    else
        MaxRings = 1;
    RtlZeroMemory(&RCBValue, sizeof(RCBValue));
    RCBValue.Flags = B57XX_RCB_FLAG_RING_DISABLED;
    for (n = 1; n < MaxRings; n++)
    {
        B57XXWriteMemoryRCB(Adapter,
                            B57XX_ADDR_RECEIVE_RETURN_RCBS + n * sizeof(RCBValue),
                            &RCBValue);
        B57XXWriteMailbox(Adapter, B57XX_MBOX_RXC_RET_RING_INDEX1 + n * 8, 0);
    }

    /* Initialization Procedure step 51: Receive Producer Ring mailbox */
    B57XXWriteMailbox(Adapter, B57XX_MBOX_STD_RXP_RING_INDEX, Adapter->StandardProducer.Index);

    /* Read the permanent MAC address during first init period */
    if (!Adapter->Interrupt.Interrupt.InterruptObject)
    {
        Status = NICGetPermanentMacAddress(Adapter, Adapter->PermanentMacAddress);
        if (Status != NDIS_STATUS_SUCCESS)
        {
            return Status;
        }

        /* Assign the current MAC address */
        if (Adapter->Flags & B57XX_FLAG_SOFTWARE_MAC_VALID)
        {
            RtlCopyMemory(Adapter->CurrentMacAddress,
                          Adapter->SoftwareMacAddress,
                          ETH_LENGTH_OF_ADDRESS);
        }
        else
        {
            RtlCopyMemory(Adapter->CurrentMacAddress,
                          Adapter->PermanentMacAddress,
                          ETH_LENGTH_OF_ADDRESS);
        }
    }

    /* Initialization Procedure step 52: Configure the MAC unicast address */
    NICSetupMacAddres(Adapter, Adapter->CurrentMacAddress);

    /* Initialization Procedure step 53: Configure random backoff seed for transmit */
    Value = (Adapter->CurrentMacAddress[0] +
             Adapter->CurrentMacAddress[1] +
             Adapter->CurrentMacAddress[2] +
             Adapter->CurrentMacAddress[3] +
             Adapter->CurrentMacAddress[4] +
             Adapter->CurrentMacAddress[5]) & 0x3FF;
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_TX_RND_BACKOFF, Value);

    /* Initialization Procedure step 54: Configure the Message Transfer Unit MTU size */
    // We need to include VLAN tag (4 bytes) & frame check sequence (4 bytes) for the MTU
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_RX_MTU_SIZE, Adapter->MaxFrameSize + 8);

    /* Initialization Procedure step 55: Configure IPG for transmit */
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_TX_LENGTH, 0x2620);

    /* Initialization Procedure step 56: Configure default RX return ring for non-matched packets */
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_RX_RULES_CONFIG, (1 << 3));

    /* Initialization Procedure step 57: Configure the number of Receive Lists */
    B57XXWriteRegInd(Adapter, B57XX_REG_RX_LIST_PLACE_CONFIG, 0x181);

    /* Initialization Procedure step 58: Receive List Placement Statistics mask */
    B57XXWriteRegInd(Adapter, B57XX_REG_RX_LIST_STAT_MASK, 0xFFFFFF);

    /* Initialization Procedure step 59: Enable RX statistics */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_RX_LIST_STAT_CTRL,
                      B57XX_STAT_CTRL_ENABLE);

    /* Initialization Procedure step 60: Enable the Send Data Initiator mask */
    B57XXWriteRegInd(Adapter, B57XX_REG_TX_DATA_STAT_MASK, 0xFFFFFF);

    /* Initialization Procedure step 61: Enable TX statistics */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_TX_DATA_STAT_CTRL,
                      B57XX_STAT_CTRL_ENABLE | B57XX_STAT_CTRL_FASTSTAT);

    /* Initialization Procedure step 62: Disable the host coalescing eng */
    B57XXWriteRegInd(Adapter, B57XX_REG_COAL_HOST_MODE, 0x0000);

    /* Initialization Procedure step 63: Poll 20 ms for the host coalescing engine to stop */
    for (n = 0; n < MAX_ATTEMPTS; n++)
    {
        NdisStallExecution(20);
        Value = B57XXReadRegInd(Adapter, B57XX_REG_COAL_HOST_MODE);
        if (Value == 0x0000)
        {
            break;
        }
    }
    if (n == MAX_ATTEMPTS)
    {
        NDIS_MinDbgPrint("Unable to start NIC buffer manager\n");
        return NDIS_STATUS_FAILURE;
    }

    /* Initialization Procedure step 64: Configure the host coalescing tick count */
    B57XXWriteRegInd(Adapter, B57XX_REG_COAL_RX_TICKS, 300);
    B57XXWriteRegInd(Adapter, B57XX_REG_COAL_TX_TICKS, 150);

    /* Initialization Procedure step 65: Configure the host coalescing BD count */
    B57XXWriteRegInd(Adapter, B57XX_REG_COAL_RX_MAX_BD, 20);
    B57XXWriteRegInd(Adapter, B57XX_REG_COAL_TX_MAX_BD, 10);

    /* Initialization Procedure step 66: Configure during interrupt tick counter */
    B57XXWriteRegInd(Adapter, B57XX_REG_COAL_RX_INT_TICKS, 0);
    B57XXWriteRegInd(Adapter, B57XX_REG_COAL_TX_INT_TICKS, 0);

    /* Initialization Procedure step 67: Configure the max-coalesced frames during int. counter */
    B57XXWriteRegInd(Adapter, B57XX_REG_COAL_RX_MAX_INT_BD, 0);
    B57XXWriteRegInd(Adapter, B57XX_REG_COAL_TX_MAX_INT_BD, 0);

    /* Initialization Procedure step 68: Initialize host status block address */
    B57XXWriteRegInd(Adapter,
                     B57XX_REG_STATUS_BLCK_HOST_ADDR,
                     Adapter->Status.HostAddress.HighPart);
    B57XXWriteRegInd(Adapter,
                     B57XX_REG_STATUS_BLCK_HOST_ADDR + 4,
                     Adapter->Status.HostAddress.LowPart);

    /* Initialization Procedure step 69-71: Initialize statistics block */
    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
    {
        B57XXWriteRegInd(Adapter,
                         B57XX_REG_STAT_HOST_ADDR,
                         Adapter->Statistics.HostAddress.HighPart);
        B57XXWriteRegInd(Adapter,
                         B57XX_REG_STAT_HOST_ADDR + 4,
                         Adapter->Statistics.HostAddress.LowPart);
        B57XXWriteRegInd(Adapter, B57XX_REG_STAT_TICKS, 1000000);
        B57XXWriteRegInd(Adapter, B57XX_REG_STAT_BASE_ADDR, B57XX_ADDR_STAT_BLCK);
    }

    /* Initialization Procedure step 72: Configure the status block address in NIC local memory */
    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
    {
        B57XXWriteRegInd(Adapter, B57XX_REG_STATUS_BLCK_BASE_ADDR, B57XX_ADDR_STATUS_BLCK);
    }

    /* Initialization Procedure step 73: Enable the host coalescing engine */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_COAL_HOST_MODE,
                      B57XX_COAL_HOST_MODE_ENABLE |
                      B57XX_COAL_HOST_MODE_ATTN);

    /* Initialization Procedure step 74: Enable the receive BD completion functional block */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_RX_BD_COMPL_MODE,
                      B57XX_BD_MODE_ENABLE | B57XX_BD_MODE_ATTN);

    /* Initialization Procedure step 75: Enable the receive list placement functional block */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_RX_LIST_PLACE_MODE,
                      B57XX_RX_LIST_PLACE_MODE_ENABLE);

    /* Initialization Procedure step 76: Enable the receive list selector functional block */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_RX_LIST_SELECT_MODE,
                      B57XX_RX_LIST_SELECT_MODE_ENABLE | B57XX_RX_LIST_SELECT_MODE_ATTN);

    /* Initialization Procedure step 77-78: Enable DMA engines & Enable and clear statistics */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_ETH_MAC_MODE,
                      B57XX_ETH_MAC_MODE_TXDMA |
                      B57XX_ETH_MAC_MODE_RXDMA |
                      B57XX_ETH_MAC_MODE_RXFHDDMA |
                      B57XX_ETH_MAC_MODE_RXSTATCLEAR |
                      B57XX_ETH_MAC_MODE_RXSTATENABLE |
                      B57XX_ETH_MAC_MODE_TXSTATCLEAR |
                      B57XX_ETH_MAC_MODE_TXSTATENABLE);
    NdisStallExecution(40);

    /* Initialization Procedure step 79: Configure General Miscellaneous Local Control */
    Value = B57XX_MISC_LOCAL_CTRL_INTATTN | B57XX_MISC_LOCAL_CTRL_SEEPROM;
    if (Adapter->DeviceID == B5752)
    {
        Value |= B57XX_MISC_LOCAL_CTRL_GPIOO3;
    }
    B57XXWriteRegInd(Adapter, B57XX_REG_MISC_LOCAL_CTRL, Value);
    NdisStallExecution(100);

    /* Initialization Procedure step 80: Write a value of zero to the Interrupt Mailbox 0 */
    B57XXWriteMailbox(Adapter, B57XX_MBOX_INT_MAILBOX0, 0);

    /* Initialization Procedure step 81: Enable DMA completion functional block */
    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
    {
        B57XXEnableRegInd(Adapter, B57XX_REG_DMA_COMPLETION, B57XX_DMA_COMPLETION_ENABLE);
    }

    /* Initialization Procedure step 82: Configure the Write DMA Mode register */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_DMA_WRITE_MODE,
                      B57XX_DMA_MODE_ENABLE |
                      B57XX_DMA_MODE_TARGETABORT |
                      B57XX_DMA_MODE_MASTERABORT |
                      B57XX_DMA_MODE_PARITYERROR |
                      B57XX_DMA_MODE_HOSTADDROF |
                      B57XX_DMA_MODE_FIFOOR |
                      B57XX_DMA_MODE_FIFOUR |
                      B57XX_DMA_MODE_FIFOOVER |
                      B57XX_DMA_MODE_OVERLENGTH |
                      B57XX_DMA_MODE_STATUSTAGFIX);
    NdisStallExecution(40);

    /* Initialization Procedure step 83: Configure the Read DMA Mode register */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_DMA_READ_MODE,
                      B57XX_DMA_MODE_ENABLE |
                      B57XX_DMA_MODE_TARGETABORT |
                      B57XX_DMA_MODE_MASTERABORT |
                      B57XX_DMA_MODE_PARITYERROR |
                      B57XX_DMA_MODE_HOSTADDROF |
                      B57XX_DMA_MODE_FIFOOR |
                      B57XX_DMA_MODE_FIFOUR |
                      B57XX_DMA_MODE_FIFOOVER |
                      B57XX_DMA_MODE_OVERLENGTH);
    NdisStallExecution(40);

    /* Initialization Procedure step 84: Enable the receive data completion functional block */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_RX_DATA_COMPL_MODE,
                      B57XX_RX_DATA_COMPL_MODE_ENABLE | B57XX_RX_DATA_COMPL_MODE_ATTN);

    /* Initialization Procedure step 85: Enable the Mbuf cluster free functional block */
    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
    {
        B57XXEnableRegInd(Adapter, B57XX_REG_MBUF_CLUSTER_FREE, B57XX_MBUF_CLUSTER_FREE_ENABLE);
    }

    /* Initialization Procedure step 86: Enable the send data completion functional block */
    B57XXEnableRegInd(Adapter, B57XX_REG_TX_COMPL_MODE, B57XX_TX_COMPL_MODE_ENABLE);

    /* Initialization Procedure step 87: Enable the send BD completion functional block */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_TX_BD_COMPL_MODE,
                      B57XX_BD_MODE_ENABLE | B57XX_BD_MODE_ATTN);

    /* Initialization Procedure step 88: Enable the Receive BD Initiator Functional Block */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_RX_BD_MODE,
                      B57XX_BD_MODE_ENABLE | B57XX_BD_MODE_ATTN);

    /* Initialization Procedure step 89: Enable the receive data & BD initiator functional block */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_RX_DATA_BD_MODE,
                      B57XX_RX_DATA_BD_MODE_ENABLE | B57XX_RX_DATA_BD_MODE_ILLEGALSZ);

    /* Initialization Procedure step 90: Enable the send data initiator functional block */
    B57XXEnableRegInd(Adapter, B57XX_REG_TX_DATA_MODE, B57XX_TX_DATA_MODE_ENABLE);

    /* Initialization Procedure step 91: Enable the send BD initiator functional block */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_TX_INITIATOR_MODE,
                      B57XX_BD_MODE_ENABLE | B57XX_BD_MODE_ATTN);

    /* Initialization Procedure step 92: Enable the send BD selector functional block */
    B57XXEnableRegInd(Adapter,
                      B57XX_REG_TX_RING_SELECTOR_MODE,
                      B57XX_BD_MODE_ENABLE | B57XX_BD_MODE_ATTN);

    /* Initialization Procedure step 93 not applicable: Download firmware */

    /* Initialization Procedure step 94: Enable the transmit MAC */
    B57XXWriteRegInd(Adapter,
                     B57XX_REG_ETH_TX_MODE,
                     B57XX_ETH_TX_MODE_ENABLE | B57XX_ETH_TX_MODE_LOCKUPFIX);
    NdisStallExecution(100);

    /* Initialization Procedure step 95: Enable the receive MAC */
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_RX_MODE, B57XX_ETH_RX_MODE_ENABLE);
    NdisStallExecution(10);

    /* Initialization Procedure step 96: Disable auto-polling on management */
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_MI_MODE, 0xC0000);

    /*
     * Initialization Procedure step 97: Configure D0 power state in PMSCR
     * (done earlier by pci.sys)
     */

    /* Initialization Procedure step 98: Program Hardware to control LEDs */
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_LED, 0);

    /* Initialization Procedure step 99-100: Setup the physical layer & MAC functional blocks */
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_MI_STATUS, B57XX_ETH_MI_STATUS_LINK);
    Status = NICSetupPHY(Adapter);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        return Status;
    }

    /* Initialization Procedure step 101: Setup multicast filters */
    NICApplyPacketFilter(Adapter);

    /* Initialization Procedure step 102: Enable interrupts (done later) */
    B57XXDisableRegInd(Adapter, B57XX_REG_MSI_MODE, B57XX_MSI_MODE_ENABLE);

    return NDIS_STATUS_SUCCESS;
}

NDIS_STATUS
NICSetupPHY(
    _In_ PB57XX_ADAPTER Adapter)
{
    /* PHY Initialization Procedure step 1: Disable link events */
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_MAC_EVENT, 0x00);

    /* PHY Initialization Procedure step 2: Clear link attentions */
    B57XXClearMACAttentions(Adapter);

    /* PHY Initialization Procedure step 3: Disable Autopolling mode */
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_MI_MODE, 0xC0000);

    /* PHY Initialization Procedure step 4: Wait for the Auto Poll disable step to complete */
    NdisStallExecution(40);

    /* PHY Initialization Procedure step 5: Disable WOL mode */
    B57XXWritePHY(Adapter, B57XX_MII_REG_AUX_CTRL, 0x02);

    /* PHY Initialization Procedure step 6: Errata for the physical layer component */

    /* PHY Initialization Procedure step 8: Configure the PHY interrupt mask */
    B57XXWritePHY(Adapter, B57XX_MII_REG_INT_MASK, ~B57XX_PHY_INT_LINKSTATUS);

    /* PHY Initialization Procedure step 7-16 (not 8): Link status update */
    if (NICUpdateLinkStatus(Adapter) == NDIS_STATUS_MEDIA_CONNECT)
    {
        NDIS_MinDbgPrint("Link connected\n");
    }

    /* PHY Initialization Procedure step 17: Enable port polling */
    //B57XXEnableRegInd(Adapter, B57XX_REG_ETH_MI_MODE, B57XX_ETH_MI_MODE_PORTPOLLING);

    /* PHY Initialization Procedure step 18: Enable link attentions */
    B57XXWriteRegInd(Adapter,
                     B57XX_REG_ETH_MAC_EVENT,
                     B57XX_ETH_MAC_EVENT_LINKSTATE | B57XX_ETH_MAC_EVENT_MIINT);

    return NDIS_STATUS_SUCCESS;
}

NDIS_STATUS
NICUpdateLinkStatus(
    _In_ PB57XX_ADAPTER Adapter)
{
    ULONG Value;

    B57XXClearMACAttentions(Adapter);

    /* PHY Initialization Procedure step 7: Acknowledge outstanding interrupts */
    B57XXReadAndClearPHYInterrupts(Adapter);

    /* PHY Initialization Procedure step 9: Configure the Three LINK LED Mode bit (optional) */

    /* PHY Initialization Procedure step 10: Determine link status */
    B57XXReadPHY(Adapter, B57XX_MII_REG_STATUS);
    B57XXReadPHY(Adapter, B57XX_MII_REG_STATUS);

    /* PHY Initialization Procedure step 11-12: Determine speed and duplex operation & store */
    NdisStallExecution(20000);
    Value = B57XXReadPHY(Adapter, B57XX_MII_REG_AUX_STATUS);
    Adapter->LinkStatus = Value;
    if (!(Value & B57XX_PHY_AUX_STATUS_LINKSTATUS))
    {
        NDIS_MinDbgPrint("Link disconnected (0x%lx)\n", Value);

        Value = B57XXReadPHY(Adapter, B57XX_MII_REG_AUTONEG_ADVERT);
        Value &= ~B57XX_PHY_AUTONEG_PAUSE;
        B57XXWritePHY(Adapter, B57XX_MII_REG_AUTONEG_ADVERT, Value);

        B57XXDisableRegInd(Adapter, B57XX_REG_ETH_TX_MODE, B57XX_ETH_TX_MODE_FLOWCTRL);
        B57XXDisableRegInd(Adapter, B57XX_REG_ETH_RX_MODE, B57XX_ETH_RX_MODE_FLOWCTRL);

        B57XXClearMACAttentions(Adapter);

        return NDIS_STATUS_MEDIA_DISCONNECT;
    }

    /* PHY Initialization Procedure step 13: Enable Flow Control */
    Value = B57XXReadPHY(Adapter, B57XX_MII_REG_AUTONEG_ADVERT);
    Value |= B57XX_PHY_AUTONEG_PAUSE;
    B57XXWritePHY(Adapter, B57XX_MII_REG_AUTONEG_ADVERT, Value);
    NICSetupFlowControl(Adapter);

    /* PHY Initialization Procedure step 14-16: Configure MAC port mode, duplex, & polarity */
    Value = B57XXReadRegInd(Adapter, B57XX_REG_ETH_MAC_MODE);
    Value &= ~(B57XX_ETH_MAC_MODE_HALFDUPLEX | B57XX_MASK_ETH_MAC_MODE_PORT);
    switch (Adapter->LinkStatus & B57XX_MASK_PHY_AUX_STATUS_MODE)
    {
        case B57XX_PHY_AUX_STATUS_MODE_10TH:
            Value |= B57XX_ETH_MAC_MODE_HALFDUPLEX;
            NDIS_MinDbgPrint("Half duplex\n");
            __fallthrough;
        case B57XX_PHY_AUX_STATUS_MODE_10TF:
            Value |= B57XX_ETH_MAC_MODE_PORT_MII;
            NDIS_MinDbgPrint("10BASE-T (MII)\n");
            break;

        case B57XX_PHY_AUX_STATUS_MODE_100TXH:
        case B57XX_PHY_AUX_STATUS_MODE_100T4:
            Value |= B57XX_ETH_MAC_MODE_HALFDUPLEX;
            NDIS_MinDbgPrint("Half duplex\n");
            __fallthrough;
        case B57XX_PHY_AUX_STATUS_MODE_100TXF:
            Value |= B57XX_ETH_MAC_MODE_PORT_MII;
            NDIS_MinDbgPrint("100BASE-T (MII)\n");
            break;

        case B57XX_PHY_AUX_STATUS_MODE_1000TH:
            Value |= B57XX_ETH_MAC_MODE_HALFDUPLEX;
            NDIS_MinDbgPrint("Half duplex\n");
            __fallthrough;
        case B57XX_PHY_AUX_STATUS_MODE_1000TF:
            Value |= B57XX_ETH_MAC_MODE_PORT_GMI;
            NDIS_MinDbgPrint("1000BASE-T (GMI)\n");
            break;

        default:
            Value |= B57XX_ETH_MAC_MODE_PORT_NONE;
            break;
    }
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_MAC_MODE, Value);

    B57XXClearMACAttentions(Adapter);
    return NDIS_STATUS_MEDIA_CONNECT;
}

VOID
NICSetupFlowControl(
    _In_ PB57XX_ADAPTER Adapter)
{
    ULONG Value;
    ULONG AutonegLocal;
    ULONG AutonegRemote;
    BOOLEAN FlowControlTX = FALSE;
    BOOLEAN FlowControlRX = FALSE;

    if (!((Adapter->LinkStatus & B57XX_PHY_AUX_STATUS_MODE_10TF) ||
        (Adapter->LinkStatus & B57XX_PHY_AUX_STATUS_MODE_100TXF) ||
        (Adapter->LinkStatus & B57XX_PHY_AUX_STATUS_MODE_1000TF)))
    {
        NDIS_MinDbgPrint("Flow control only available in full-duplex mode.\n");
        goto Finish;
    }

    if (!(Adapter->LinkStatus & B57XX_PHY_AUX_STATUS_AUTONEGCOMP))
    {
        NDIS_MinDbgPrint("Autonegotiation not complete, cannot configure Flow control\n");
        goto Finish;
    }

    AutonegLocal = B57XXReadPHY(Adapter, B57XX_MII_REG_AUTONEG_ADVERT);
    AutonegRemote = B57XXReadPHY(Adapter, B57XX_MII_REG_AUTONEG_PARTNER);

    if ((AutonegLocal & B57XX_PHY_AUTONEG_PAUSE) && (AutonegLocal & B57XX_PHY_AUTONEG_ASYMPAUSE))
    {
        FlowControlTX = (AutonegRemote & B57XX_PHY_AUTONEG_PAUSE) ? TRUE : FALSE;
        FlowControlRX = (AutonegRemote & B57XX_PHY_AUTONEG_ASYMPAUSE) ? TRUE : FALSE;
    }
    else if (AutonegLocal & B57XX_PHY_AUTONEG_PAUSE)
    {
        FlowControlTX = FlowControlRX = (AutonegRemote & B57XX_PHY_AUTONEG_PAUSE) ? TRUE : FALSE;
    }
    else if (AutonegLocal & B57XX_PHY_AUTONEG_ASYMPAUSE)
    {
        FlowControlTX = (AutonegRemote & B57XX_PHY_AUTONEG_PAUSE) ? TRUE : FALSE;
    }

Finish:
    Value = B57XXReadRegInd(Adapter, B57XX_REG_ETH_TX_MODE);
    if (FlowControlTX)
    {
        Value |= B57XX_ETH_TX_MODE_FLOWCTRL;
    }
    else
    {
        Value &= ~B57XX_ETH_TX_MODE_FLOWCTRL;
    }
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_TX_MODE, Value);

    Value = B57XXReadRegInd(Adapter, B57XX_REG_ETH_RX_MODE);
    if (FlowControlRX)
    {
        Value |= B57XX_ETH_RX_MODE_FLOWCTRL;
    }
    else
    {
        Value &= ~B57XX_ETH_RX_MODE_FLOWCTRL;
    }
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_RX_MODE, Value);
}

static
VOID
NICStopBlock(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ ULONG Address,
    _In_ ULONG EnableBits)
{
    ULONG i, Value;

    B57XXDisableRegInd(Adapter, Address, EnableBits);

    /* Poll up to 4 ms */
    for (i = 0; i < 4000 / 10; i++)
    {
        Value = B57XXReadRegInd(Adapter, Address);

        if (!(Value & EnableBits))
            return;

        NdisStallExecution(10);
    }

    NDIS_MinDbgPrint("Failed to disable state machine %lX bits %08lX %08lX\n",
                     Address, EnableBits, Value);
}

NDIS_STATUS
NICShutdown(
    _In_ PB57XX_ADAPTER Adapter)
{
    NICDisableInterrupts(Adapter);

    /* Receive path shutdown sequence. */
    NICStopBlock(Adapter, B57XX_REG_ETH_RX_MODE, B57XX_ETH_RX_MODE_ENABLE);
    NICStopBlock(Adapter, B57XX_REG_RX_BD_MODE, B57XX_BD_MODE_ENABLE);
    NICStopBlock(Adapter, B57XX_REG_RX_LIST_PLACE_MODE, B57XX_RX_LIST_PLACE_MODE_ENABLE);
    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
    {
        NICStopBlock(Adapter, B57XX_REG_RX_LIST_SELECT_MODE, B57XX_RX_LIST_SELECT_MODE_ENABLE);
    }
    NICStopBlock(Adapter, B57XX_REG_RX_DATA_BD_MODE, B57XX_RX_DATA_BD_MODE_ENABLE);
    NICStopBlock(Adapter, B57XX_REG_RX_DATA_COMPL_MODE, B57XX_RX_DATA_COMPL_MODE_ENABLE);
    NICStopBlock(Adapter, B57XX_REG_RX_BD_COMPL_MODE, B57XX_BD_MODE_ENABLE);

    /* Transmit path shutdown sequence. */
    NICStopBlock(Adapter, B57XX_REG_TX_RING_SELECTOR_MODE, B57XX_BD_MODE_ENABLE);
    NICStopBlock(Adapter, B57XX_REG_TX_INITIATOR_MODE, B57XX_BD_MODE_ENABLE);
    NICStopBlock(Adapter, B57XX_REG_TX_DATA_MODE, B57XX_TX_DATA_MODE_ENABLE);
    NICStopBlock(Adapter, B57XX_REG_DMA_READ_MODE, B57XX_DMA_MODE_ENABLE);
    NICStopBlock(Adapter, B57XX_REG_TX_COMPL_MODE, B57XX_TX_COMPL_MODE_ENABLE);
    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
    {
        NICStopBlock(Adapter, B57XX_REG_DMA_COMPLETION, B57XX_DMA_COMPLETION_ENABLE);
    }
    NICStopBlock(Adapter, B57XX_REG_TX_BD_COMPL_MODE, B57XX_BD_MODE_ENABLE);
    NICStopBlock(Adapter, B57XX_REG_ETH_MAC_MODE, B57XX_ETH_MAC_MODE_TXDMA);
    NICStopBlock(Adapter, B57XX_REG_ETH_TX_MODE, B57XX_ETH_TX_MODE_ENABLE);

    /* Memory related state machines shutdown. */
    NICStopBlock(Adapter, B57XX_REG_COAL_HOST_MODE, B57XX_COAL_HOST_MODE_ENABLE);
    NICStopBlock(Adapter, B57XX_REG_DMA_WRITE_MODE, B57XX_DMA_MODE_ENABLE);
    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
    {
        NICStopBlock(Adapter, B57XX_REG_MBUF_CLUSTER_FREE, B57XX_MBUF_CLUSTER_FREE_ENABLE);
    }
    B57XXWriteRegInd(Adapter, B57XX_REG_FTQ_RESET, 0xFFFFFFFF);
    B57XXWriteRegInd(Adapter, B57XX_REG_FTQ_RESET, 0x00000000);
    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
    {
        NICStopBlock(Adapter, B57XX_REG_BUF_MAN_MODE, B57XX_BUF_MAN_MODE_ENABLE);
        NICStopBlock(Adapter, B57XX_REG_MEM_ARB_MODE, B57XX_MEM_ARB_MODE_ENABLE);
    }

    return NDIS_STATUS_SUCCESS;
}

static
ULONG
B57XXComputeInverseCrc32(
    _In_reads_bytes_(BufferSize) const UCHAR* pBuffer,
    _In_ ULONG BufferSize)
{
    ULONG Crc = 0xFFFFFFFF;

    for (ULONG i = 0; i < BufferSize; i++)
    {
        Crc ^= pBuffer[i];

        for (ULONG j = 0; j < 8; j++)
        {
            Crc = (Crc >> 1) ^ (-(LONG)(Crc & 0x01) & 0xEDB88320);
        }
    }
    return Crc;
}

NDIS_STATUS
NICUpdateMulticastList(
    _In_ PB57XX_ADAPTER Adapter)
{
    ULONG Hash[4];

    if (Adapter->PacketFilter & NDIS_PACKET_TYPE_ALL_MULTICAST)
    {
        Hash[0] = 0xFFFFFFFF;
        Hash[1] = 0xFFFFFFFF;
        Hash[2] = 0xFFFFFFFF;
        Hash[3] = 0xFFFFFFFF;
    }
    else
    {
        Hash[0] = 0;
        Hash[1] = 0;
        Hash[2] = 0;
        Hash[3] = 0;

        if (Adapter->PacketFilter & NDIS_PACKET_TYPE_MULTICAST)
        {
            for (UINT i = 0; i < Adapter->MulticastListSize; i++)
            {
                ULONG RegIndex;
                ULONG BitPos;

                BitPos = B57XXComputeInverseCrc32(Adapter->MulticastList[i], ETH_LENGTH_OF_ADDRESS);
                BitPos &= 0x7F;
                RegIndex = (BitPos & 0x60) >> 5;
                BitPos &= 0x1F;

                ASSERT(RegIndex < RTL_NUMBER_OF(Hash));

                Hash[RegIndex] |= 1 << BitPos;
            }
        }
    }

    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_MAC_HASH + 0,  Hash[0]);
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_MAC_HASH + 4,  Hash[1]);
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_MAC_HASH + 8,  Hash[2]);
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_MAC_HASH + 12, Hash[3]);

    return NDIS_STATUS_SUCCESS;
}

NDIS_STATUS
NICApplyPacketFilter(
    _In_ PB57XX_ADAPTER Adapter)
{
    ULONG Value;

    Value = B57XXReadRegInd(Adapter, B57XX_REG_ETH_RX_MODE);
    Value &= ~(B57XX_ETH_RX_MODE_PROMISCUOUS | B57XX_ETH_RX_MODE_FILTBROAD);
    if (Adapter->PacketFilter & NDIS_PACKET_TYPE_PROMISCUOUS)
    {
        Value |= B57XX_ETH_RX_MODE_PROMISCUOUS;
    }
    if (!(Adapter->PacketFilter & NDIS_PACKET_TYPE_BROADCAST))
    {
        Value |= B57XX_ETH_RX_MODE_FILTBROAD;
    }
    B57XXWriteRegInd(Adapter, B57XX_REG_ETH_RX_MODE, Value);

    NICUpdateMulticastList(Adapter);

    return NDIS_STATUS_SUCCESS;
}

VOID
NICEnableInterrupts(
    _In_ PB57XX_ADAPTER Adapter)
{
    ULONG Value;

    Value = B57XXReadReg(Adapter, B57XX_REG_MISC_HOST_CTRL);
    Value &= ~B57XX_MISC_HOST_CTRL_MASKINTOUT;
    B57XXWriteReg(Adapter, B57XX_REG_MISC_HOST_CTRL, Value);
}

VOID
NICDisableInterrupts(
    _In_ PB57XX_ADAPTER Adapter)
{
    B57XXEnableReg(Adapter, B57XX_REG_MISC_HOST_CTRL, B57XX_MISC_HOST_CTRL_MASKINTOUT);
}

VOID
NICOutputDebugInfo(
    _In_ PB57XX_ADAPTER Adapter)
{
    NDIS_MinDbgPrint("Flow attention: 0x%lx\n",
                     B57XXReadReg(Adapter, B57XX_REG_FLOW_ATTENTION));

    NDIS_MinDbgPrint("Ethernet MAC Status: 0x%lx\n",
                     B57XXReadReg(Adapter, B57XX_REG_ETH_MAC_STATUS));

    NDIS_MinDbgPrint("MSI: (Mode: 0x%lx, Status: 0x%lx)\n",
                     B57XXReadReg(Adapter, B57XX_REG_MSI_MODE),
                     B57XXReadReg(Adapter, B57XX_REG_MSI_STATUS));

    NDIS_MinDbgPrint("DMA: (Read: 0x%lx, Write: 0x%lx)\n",
                     B57XXReadReg(Adapter, B57XX_REG_DMA_READ_STATUS),
                     B57XXReadReg(Adapter, B57XX_REG_DMA_WRITE_STATUS));

    NDIS_MinDbgPrint("RX RISC: (State: 0x%lx, Mode: 0x%lx)\n",
                     B57XXReadRegInd(Adapter, B57XX_REG_RX_RISC_STATE),
                     B57XXReadRegInd(Adapter, B57XX_REG_RX_RISC_MODE));

    NDIS_MinDbgPrint("TX RISC: (State: 0x%lx, Mode: 0x%lx)\n",
                     B57XXReadRegInd(Adapter, B57XX_REG_TX_RISC_STATE),
                     B57XXReadRegInd(Adapter, B57XX_REG_TX_RISC_MODE));
}

static
ULONG64
B57XXReadCounter(
    _In_ PB57XX_PHYSICAL_ADDRESS Register)
{
    return ((ULONG64)Register->HighPart << 32) | Register->LowPart;
}

static
VOID
NICReadStatisticsMemory(
    _In_ PB57XX_ADAPTER Adapter)
{
    PB57XX_STATISTICS Statistics = &Adapter->Statistics;
    PB57XX_STATISTICS_BLOCK Counters = Adapter->Statistics.pBlock;

    Statistics->TransmitUnicast = B57XXReadCounter(&Counters->Tx.ifHCOutUcastPkts);
    Statistics->TransmitMulticast = B57XXReadCounter(&Counters->Tx.ifHCOutMulticastPkts);
    Statistics->TransmitBroadcast = B57XXReadCounter(&Counters->Tx.ifHCOutBroadcastPkts);
    Statistics->TransmitErrors = B57XXReadCounter(&Counters->Tx.ifOutErrors);
    Statistics->TransmitOneRetry = B57XXReadCounter(&Counters->Tx.dot3StatsSingleCollisionFrames);
    Statistics->TransmitMoreCollisions =
        B57XXReadCounter(&Counters->Tx.dot3StatsMultipleCollisionFrames);
    Statistics->TransmitDeferred = B57XXReadCounter(&Counters->Tx.dot3StatsDeferredTransmissions);
    Statistics->TransmitExcessiveCollisions =
        B57XXReadCounter(&Counters->Tx.dot3StatsExcessiveCollisions);
    Statistics->TransmitUnderrunErrors = B57XXReadCounter(&Counters->Tx.ifOutDiscards);
    Statistics->TransmitLostCarrierSense =
        B57XXReadCounter(&Counters->Tx.dot3StatsCarrierSenseErrors);
    Statistics->TransmitLateCollisions = B57XXReadCounter(&Counters->Tx.dot3StatsLateCollisions);

    Statistics->ReceiveUnicast = B57XXReadCounter(&Counters->Rx.ifHCInUcastPkts);
    Statistics->ReceiveMulticast = B57XXReadCounter(&Counters->Rx.ifHCInMulticastPkts);
    Statistics->ReceiveBroadcast = B57XXReadCounter(&Counters->Rx.ifHCInBroadcastPkts);
    Statistics->ReceiveErrors = B57XXReadCounter(&Counters->RxListPlacement.ifInErrors);
    Statistics->ReceiveNoBuffers = B57XXReadCounter(&Counters->RxListPlacement.nicNoMoreRXBDs);
    Statistics->ReceiveCrcErrors = B57XXReadCounter(&Counters->Rx.dot3StatsFCSErrors);
    Statistics->ReceiveAlignmentErrors = B57XXReadCounter(&Counters->Rx.dot3StatsAlignmentErrors);
    Statistics->ReceiveOverrunErrors = B57XXReadCounter(&Counters->RxListPlacement.ifInDiscards);
}

static
VOID
NICReadStatisticRegisters(
    _In_ PB57XX_ADAPTER Adapter)
{
    PB57XX_STATISTICS Statistics = &Adapter->Statistics;

    Statistics->TransmitUnicast += B57XXReadReg(Adapter, B57XX_REG_TX_STATS_UNICAST);
    Statistics->TransmitMulticast += B57XXReadReg(Adapter, B57XX_REG_TX_STATS_MULTICAST);
    Statistics->TransmitBroadcast += B57XXReadReg(Adapter, B57XX_REG_TX_STATS_BROADCAST);
    Statistics->TransmitErrors += B57XXReadReg(Adapter, B57XX_REG_TX_STATS_ERRORS);
    Statistics->TransmitOneRetry += B57XXReadReg(Adapter, B57XX_REG_TX_STATS_SINGLE_COL);
    Statistics->TransmitMoreCollisions += B57XXReadReg(Adapter, B57XX_REG_TX_STATS_MULTIPLE_COL);
    Statistics->TransmitDeferred += B57XXReadReg(Adapter, B57XX_REG_TX_STATS_DEF);
    Statistics->TransmitExcessiveCollisions += B57XXReadReg(Adapter, B57XX_REG_TX_STATS_EXCESS_TX);
    // Statistics->TransmitUnderrunErrors Not supported
    Statistics->TransmitLostCarrierSense += B57XXReadReg(Adapter, B57XX_REG_TX_STATS_LOSS_CARRIER);
    Statistics->TransmitLateCollisions += B57XXReadReg(Adapter, B57XX_REG_TX_STATS_LATE_COL);

    Statistics->ReceiveUnicast += B57XXReadReg(Adapter, B57XX_REG_RX_STATS_UNICAST);
    Statistics->ReceiveMulticast += B57XXReadReg(Adapter, B57XX_REG_RX_STATS_MULTICAST);
    Statistics->ReceiveBroadcast += B57XXReadReg(Adapter, B57XX_REG_RX_STATS_BROADCAST);
    Statistics->ReceiveErrors += B57XXReadReg(Adapter, B57XX_REG_RX_STATS_ERRORS);
    Statistics->ReceiveNoBuffers += B57XXReadReg(Adapter, B57XX_REG_RX_STATS_NO_MORE_BD);
    Statistics->ReceiveCrcErrors += B57XXReadReg(Adapter, B57XX_REG_RX_STATS_FCS_ERR);
    Statistics->ReceiveAlignmentErrors += B57XXReadReg(Adapter, B57XX_REG_RX_STATS_ALIGN_ERR);
    Statistics->ReceiveOverrunErrors += B57XXReadReg(Adapter, B57XX_REG_RX_STATS_DISCARDS);
}

static
BOOLEAN
NICCheckForTxHang(
    _In_ PB57XX_ADAPTER Adapter)
{
    PB57XX_SEND_BLOCK SendProducer = &Adapter->SendProducer[0];
    BOOLEAN Result = FALSE;

    NdisAcquireSpinLock(&Adapter->SendLock);

    if (SendProducer->PendingDescriptors > 0)
    {
        if ((Adapter->TxTimeOut > 0) && (--Adapter->TxTimeOut == 0))
        {
            Result = TRUE;
        }
    }

    NdisReleaseSpinLock(&Adapter->SendLock);

    return Result;
}

BOOLEAN
NTAPI
MiniportCheckForHang(
    _In_ NDIS_HANDLE MiniportAdapterContext)
{
    PB57XX_ADAPTER Adapter = MiniportAdapterContext;

    if (!Adapter->AdapterActive)
        return FALSE;

    if (NICCheckForTxHang(Adapter))
    {
        NDIS_MinDbgPrint("Transmit timeout detected\n");
        NICOutputDebugInfo(Adapter);
        return TRUE;
    }

    if (!(Adapter->Flags & B57XX_FLAG_5705_PLUS))
        NICReadStatisticsMemory(Adapter);
    else
        NICReadStatisticRegisters(Adapter);

    return FALSE;
}
