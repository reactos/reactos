/*
 * PROJECT:     ReactOS Broadcom NetXtreme Driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Miniport information callbacks
 * COPYRIGHT:   Copyright 2021-2022 Scott Maday <coldasdryice1@gmail.com>
 */

#include "nic.h"

#define NDEBUG
#include <debug.h>

static const NDIS_OID SupportedOidList[] =
{
    /* Required OIDs */
    OID_GEN_SUPPORTED_LIST,
    OID_GEN_CURRENT_PACKET_FILTER,
    OID_GEN_HARDWARE_STATUS,
    OID_GEN_MEDIA_SUPPORTED,
    OID_GEN_MEDIA_IN_USE,
    OID_GEN_MAXIMUM_LOOKAHEAD,
    OID_GEN_MAXIMUM_FRAME_SIZE,
    OID_GEN_MAXIMUM_SEND_PACKETS,
    OID_GEN_LINK_SPEED,
    OID_GEN_TRANSMIT_BUFFER_SPACE,
    OID_GEN_RECEIVE_BUFFER_SPACE,
    OID_GEN_RECEIVE_BLOCK_SIZE,
    OID_GEN_TRANSMIT_BLOCK_SIZE,
    OID_GEN_VENDOR_ID,
    OID_GEN_VENDOR_DESCRIPTION,
    OID_GEN_VENDOR_DRIVER_VERSION,
    OID_GEN_CURRENT_LOOKAHEAD,
    OID_802_3_MULTICAST_LIST,
    OID_GEN_DRIVER_VERSION,
    OID_GEN_MAXIMUM_TOTAL_SIZE,
    OID_GEN_MAC_OPTIONS,
    OID_GEN_MEDIA_CONNECT_STATUS,
    OID_GEN_VLAN_ID,
    OID_802_3_PERMANENT_ADDRESS,
    OID_802_3_CURRENT_ADDRESS,
    OID_802_3_MAXIMUM_LIST_SIZE,

    /* Optional OIDs */
    OID_GEN_PHYSICAL_MEDIUM,

    /* PnP and Power Management */
    OID_PNP_CAPABILITIES,
    OID_PNP_SET_POWER,
    OID_PNP_QUERY_POWER,
    OID_PNP_ADD_WAKE_UP_PATTERN,
    OID_PNP_REMOVE_WAKE_UP_PATTERN,
    OID_PNP_ENABLE_WAKE_UP,

    /* Statistics */
    OID_GEN_XMIT_OK,
    OID_GEN_RCV_OK,
    OID_GEN_XMIT_ERROR,
    OID_GEN_RCV_ERROR,
    OID_GEN_RCV_NO_BUFFER,
    OID_GEN_DIRECTED_FRAMES_XMIT,
    OID_GEN_MULTICAST_FRAMES_XMIT,
    OID_GEN_BROADCAST_FRAMES_XMIT,
    OID_GEN_DIRECTED_FRAMES_RCV,
    OID_GEN_MULTICAST_FRAMES_RCV,
    OID_GEN_BROADCAST_FRAMES_RCV,
    OID_GEN_RCV_CRC_ERROR,
    OID_802_3_RCV_ERROR_ALIGNMENT,
    OID_802_3_XMIT_ONE_COLLISION,
    OID_802_3_XMIT_MORE_COLLISIONS,
    OID_802_3_XMIT_DEFERRED,
    OID_802_3_XMIT_MAX_COLLISIONS,
    OID_802_3_RCV_OVERRUN,
    OID_802_3_XMIT_UNDERRUN,
    OID_802_3_XMIT_TIMES_CRS_LOST,
    OID_802_3_XMIT_LATE_COLLISIONS,
};

static
VOID
NICQueryStatisticCounter(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ NDIS_OID Oid,
    _Out_ PULONG64 Counter)
{
    switch (Oid)
    {
        case OID_GEN_XMIT_OK:
            *Counter = Adapter->Statistics.TransmitUnicast +
                       Adapter->Statistics.TransmitMulticast +
                       Adapter->Statistics.TransmitBroadcast;
            break;
        case OID_GEN_RCV_OK:
            *Counter = Adapter->Statistics.ReceiveUnicast +
                       Adapter->Statistics.ReceiveMulticast +
                       Adapter->Statistics.ReceiveBroadcast;
            break;
        case OID_GEN_XMIT_ERROR:
            *Counter = Adapter->Statistics.TransmitErrors;
            break;
        case OID_GEN_RCV_ERROR:
            *Counter = Adapter->Statistics.ReceiveErrors;
            break;
        case OID_GEN_RCV_NO_BUFFER:
            *Counter = Adapter->Statistics.ReceiveNoBuffers;
            break;
        case OID_GEN_DIRECTED_FRAMES_XMIT:
            *Counter = Adapter->Statistics.TransmitUnicast;
            break;
        case OID_GEN_MULTICAST_FRAMES_XMIT:
            *Counter = Adapter->Statistics.TransmitMulticast;
            break;
        case OID_GEN_BROADCAST_FRAMES_XMIT:
            *Counter = Adapter->Statistics.TransmitBroadcast;
            break;
        case OID_GEN_DIRECTED_FRAMES_RCV:
            *Counter = Adapter->Statistics.ReceiveUnicast;
            break;
        case OID_GEN_MULTICAST_FRAMES_RCV:
            *Counter = Adapter->Statistics.ReceiveMulticast;
            break;
        case OID_GEN_BROADCAST_FRAMES_RCV:
            *Counter = Adapter->Statistics.ReceiveBroadcast;
            break;
        case OID_GEN_RCV_CRC_ERROR:
            *Counter = Adapter->Statistics.ReceiveCrcErrors;
            break;
        case OID_802_3_RCV_ERROR_ALIGNMENT:
            *Counter = Adapter->Statistics.ReceiveAlignmentErrors;
            break;
        case OID_802_3_XMIT_ONE_COLLISION:
            *Counter = Adapter->Statistics.TransmitOneRetry;
            break;
        case OID_802_3_XMIT_MORE_COLLISIONS:
            *Counter = Adapter->Statistics.TransmitMoreCollisions;
            break;
        case OID_802_3_XMIT_DEFERRED:
            *Counter = Adapter->Statistics.TransmitDeferred;
            break;
        case OID_802_3_XMIT_MAX_COLLISIONS:
            *Counter = Adapter->Statistics.TransmitExcessiveCollisions;
            break;
        case OID_802_3_RCV_OVERRUN:
            *Counter = Adapter->Statistics.ReceiveOverrunErrors;
            break;
        case OID_802_3_XMIT_UNDERRUN:
            *Counter = Adapter->Statistics.TransmitUnderrunErrors;
            break;
        case OID_802_3_XMIT_TIMES_CRS_LOST:
            *Counter = Adapter->Statistics.TransmitLostCarrierSense;
            break;
        case OID_802_3_XMIT_LATE_COLLISIONS:
            *Counter = Adapter->Statistics.TransmitLateCollisions;
            break;

        default:
            ASSERT(FALSE);
            UNREACHABLE;
            break;
    }
}

NDIS_STATUS
NTAPI
MiniportQueryInformation(
    _In_ NDIS_HANDLE MiniportAdapterContext,
    _In_ NDIS_OID Oid,
    _In_ PVOID InformationBuffer,
    _In_ ULONG InformationBufferLength,
    _Out_ PULONG BytesWritten,
    _Out_ PULONG BytesNeeded)
{
    PB57XX_ADAPTER Adapter = MiniportAdapterContext;
    NDIS_STATUS Status = NDIS_STATUS_SUCCESS;
    union _GENERIC_INFORMATION
    {
        USHORT UShort;
        ULONG ULong;
        ULONG64 ULong64;
        NDIS_MEDIUM Medium;
        NDIS_HARDWARE_STATUS Status;
        NDIS_PNP_CAPABILITIES PMCapabilities;
    } GenericInfo;
    const VOID* CopySource = &GenericInfo;
    ULONG CopyLength = sizeof(ULONG);

    switch (Oid)
    {
        case OID_GEN_SUPPORTED_LIST:
            CopySource = SupportedOidList;
            CopyLength = sizeof(SupportedOidList);
            break;

        case OID_GEN_CURRENT_PACKET_FILTER:
            GenericInfo.ULong = Adapter->PacketFilter;
            break;

        case OID_GEN_HARDWARE_STATUS:
            GenericInfo.Status = NdisHardwareStatusReady;
            break;

        case OID_GEN_MEDIA_SUPPORTED:
        case OID_GEN_MEDIA_IN_USE:
        {
            GenericInfo.Medium = NdisMedium802_3;
            CopyLength = sizeof(NDIS_MEDIUM);
            break;
        }

        case OID_GEN_RECEIVE_BLOCK_SIZE:
        case OID_GEN_TRANSMIT_BLOCK_SIZE:
        case OID_GEN_CURRENT_LOOKAHEAD:
        case OID_GEN_MAXIMUM_LOOKAHEAD:
        case OID_GEN_MAXIMUM_FRAME_SIZE:
            GenericInfo.ULong = Adapter->MaxFrameSize - sizeof(ETH_HEADER);
            break;

        case OID_802_3_MULTICAST_LIST:
            CopySource = Adapter->MulticastList;
            CopyLength = Adapter->MulticastListSize * ETH_LENGTH_OF_ADDRESS;
            break;

        case OID_802_3_MAXIMUM_LIST_SIZE:
            GenericInfo.ULong = MAXIMUM_MULTICAST_ADDRESSES;
            break;

        case OID_GEN_LINK_SPEED:
        {
            switch (Adapter->LinkStatus & B57XX_MASK_PHY_AUX_STATUS_MODE)
            {
                case B57XX_PHY_AUX_STATUS_MODE_10TH:
                case B57XX_PHY_AUX_STATUS_MODE_10TF:
                    GenericInfo.ULong = 10;
                    break;
                case B57XX_PHY_AUX_STATUS_MODE_100TXH:
                case B57XX_PHY_AUX_STATUS_MODE_100T4:
                case B57XX_PHY_AUX_STATUS_MODE_100TXF:
                    GenericInfo.ULong = 100;
                    break;
                case B57XX_PHY_AUX_STATUS_MODE_1000TH:
                case B57XX_PHY_AUX_STATUS_MODE_1000TF:
                    GenericInfo.ULong = 1000;
                    break;
                default:
                    GenericInfo.ULong = 0;
                    break;
            }
            GenericInfo.ULong *= 10000;
            break;
        }

        case OID_GEN_TRANSMIT_BUFFER_SPACE:
            GenericInfo.ULong = Adapter->MaxFrameSize * Adapter->SendProducer[0].Count;
            break;

        case OID_GEN_RECEIVE_BUFFER_SPACE:
            GenericInfo.ULong = Adapter->MaxFrameSize * Adapter->StandardProducer.Count;
            break;

        case OID_GEN_VENDOR_ID:
            /* The 3 bytes of the MAC address is the vendor ID */
            GenericInfo.ULong = ((ULONG)Adapter->PermanentMacAddress[0] << 16) |
                                ((ULONG)Adapter->PermanentMacAddress[1] << 8) |
                                ((ULONG)Adapter->PermanentMacAddress[2] & 0xFF);
            break;

        case OID_GEN_VENDOR_DESCRIPTION:
        {
            static const CHAR VendorDesc[] = "Broadcom NetXtreme Ethernet Adapter";
            CopySource = VendorDesc;
            CopyLength = sizeof(VendorDesc);
            break;
        }

        case OID_GEN_VENDOR_DRIVER_VERSION:
            GenericInfo.ULong = DRIVER_VERSION;
            break;

        case OID_GEN_DRIVER_VERSION:
        {
            CopyLength = sizeof(USHORT);
            GenericInfo.UShort = (NDIS_MINIPORT_MAJOR_VERSION << 8) | NDIS_MINIPORT_MINOR_VERSION;
            break;
        }

        case OID_GEN_MAXIMUM_TOTAL_SIZE:
            GenericInfo.ULong = Adapter->MaxFrameSize;
            break;

        case OID_GEN_MAXIMUM_SEND_PACKETS:
            GenericInfo.ULong = Adapter->SendProducer[0].Count;
            break;

        case OID_GEN_MAC_OPTIONS:
            GenericInfo.ULong = NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA |
                                NDIS_MAC_OPTION_TRANSFERS_NOT_PEND |
                                NDIS_MAC_OPTION_NO_LOOPBACK;
            break;

        case OID_GEN_MEDIA_CONNECT_STATUS:
            GenericInfo.ULong = Adapter->LinkStatus & B57XX_PHY_AUX_STATUS_LINKSTATUS ?
                                NdisMediaStateConnected : NdisMediaStateDisconnected;
            break;

        case OID_802_3_PERMANENT_ADDRESS:
            CopySource = Adapter->PermanentMacAddress;
            CopyLength = ETH_LENGTH_OF_ADDRESS;
            break;

        case OID_802_3_CURRENT_ADDRESS:
            CopySource = Adapter->CurrentMacAddress;
            CopyLength = ETH_LENGTH_OF_ADDRESS;
            break;

        case OID_GEN_PHYSICAL_MEDIUM:
            GenericInfo.ULong = NdisPhysicalMedium802_3;
            break;

        case OID_GEN_VLAN_ID:
        {
            if (!Adapter->Offload.VlanTagging)
            {
                Status = NDIS_STATUS_NOT_SUPPORTED;
                break;
            }

            GenericInfo.ULong = Adapter->VlanId;
            break;
        }

        case OID_PNP_CAPABILITIES:
            CopyLength = sizeof(NDIS_PNP_CAPABILITIES);

            Status = NICFillPowerManagementCapabilities(Adapter, &GenericInfo.PMCapabilities);
            break;

        case OID_GEN_XMIT_OK:
        case OID_GEN_RCV_OK:
        case OID_GEN_XMIT_ERROR:
        case OID_GEN_RCV_ERROR:
        case OID_GEN_RCV_NO_BUFFER:
        case OID_GEN_DIRECTED_FRAMES_XMIT:
        case OID_GEN_MULTICAST_FRAMES_XMIT:
        case OID_GEN_BROADCAST_FRAMES_XMIT:
        case OID_GEN_DIRECTED_FRAMES_RCV:
        case OID_GEN_MULTICAST_FRAMES_RCV:
        case OID_GEN_BROADCAST_FRAMES_RCV:
        case OID_GEN_RCV_CRC_ERROR:
        case OID_802_3_RCV_ERROR_ALIGNMENT:
        case OID_802_3_XMIT_ONE_COLLISION:
        case OID_802_3_XMIT_MORE_COLLISIONS:
        case OID_802_3_XMIT_DEFERRED:
        case OID_802_3_XMIT_MAX_COLLISIONS:
        case OID_802_3_RCV_OVERRUN:
        case OID_802_3_XMIT_UNDERRUN:
        case OID_802_3_XMIT_TIMES_CRS_LOST:
        case OID_802_3_XMIT_LATE_COLLISIONS:
        {
            NICQueryStatisticCounter(Adapter, Oid, &GenericInfo.ULong64);

            *BytesNeeded = sizeof(ULONG64);
            if (InformationBufferLength >= sizeof(ULONG64))
            {
                *BytesWritten = sizeof(ULONG64);
                RtlCopyMemory(InformationBuffer, CopySource, sizeof(ULONG64));
            }
            else if (InformationBufferLength >= sizeof(ULONG))
            {
                *BytesWritten = sizeof(ULONG);
                RtlCopyMemory(InformationBuffer, CopySource, sizeof(ULONG));
            }
            else
            {
                *BytesWritten = 0;
                return NDIS_STATUS_BUFFER_TOO_SHORT;
            }

            return NDIS_STATUS_SUCCESS;
        }

        case OID_PNP_QUERY_POWER:
            return NDIS_STATUS_SUCCESS;

        case OID_PNP_ENABLE_WAKE_UP:
            GenericInfo.ULong = Adapter->WakeUpFlags;
            break;

        default:
            NDIS_DbgPrint(MID_TRACE, ("Unknown OID 0x%lx\n", Oid));
            Status = NDIS_STATUS_NOT_SUPPORTED;
            break;
    }

    if (Status == NDIS_STATUS_SUCCESS)
    {
        if (CopyLength > InformationBufferLength)
        {
            *BytesNeeded = CopyLength;
            *BytesWritten = 0;
            Status = NDIS_STATUS_BUFFER_TOO_SHORT;
        }
        else
        {
            RtlCopyMemory(InformationBuffer, CopySource, CopyLength);
            *BytesWritten = CopyLength;
            *BytesNeeded = CopyLength;
        }
    }
    else
    {
        *BytesWritten = 0;
        *BytesNeeded = 0;
    }

    NDIS_DbgPrint(MID_TRACE, ("Query OID 0x%lx: %s(0x%lx) (%lu, %lu)\n",
                              Oid,
                              Status == NDIS_STATUS_SUCCESS ? "Completed" : "Failed",
                              (ULONG)Status,
                              *BytesWritten,
                              *BytesNeeded));

    return Status;
}

NDIS_STATUS
NTAPI
MiniportSetInformation(
    _In_ NDIS_HANDLE MiniportAdapterContext,
    _In_ NDIS_OID Oid,
    _In_ PVOID InformationBuffer,
    _In_ ULONG InformationBufferLength,
    _Out_ PULONG BytesRead,
    _Out_ PULONG BytesNeeded)
{
    PB57XX_ADAPTER Adapter = MiniportAdapterContext;
    NDIS_STATUS Status = NDIS_STATUS_SUCCESS;
    ULONG GenericULong;

    *BytesRead = 0;
    *BytesNeeded = 0;

    switch (Oid)
    {
        case OID_GEN_CURRENT_PACKET_FILTER:
        {
            if (InformationBufferLength < sizeof(ULONG))
            {
                *BytesNeeded = sizeof(ULONG);
                Status = NDIS_STATUS_INVALID_LENGTH;
                break;
            }

            *BytesRead = sizeof(ULONG);
            RtlCopyMemory(&GenericULong, InformationBuffer, sizeof(ULONG));

            if (GenericULong &
                ~(NDIS_PACKET_TYPE_DIRECTED |
                NDIS_PACKET_TYPE_MULTICAST |
                NDIS_PACKET_TYPE_ALL_MULTICAST |
                NDIS_PACKET_TYPE_BROADCAST |
                NDIS_PACKET_TYPE_PROMISCUOUS))
            {
                Status = NDIS_STATUS_NOT_SUPPORTED;
                break;
            }

            if (Adapter->PacketFilter == GenericULong)
            {
                break;
            }

            Adapter->PacketFilter = GenericULong;

            Status = NICApplyPacketFilter(Adapter);
            if (Status != NDIS_STATUS_SUCCESS)
            {
                NDIS_MinDbgPrint("Failed to apply new packet filter (0x%lx)\n", (ULONG)Status);
                break;
            }

            break;
        }

        case OID_GEN_CURRENT_LOOKAHEAD:
        {
            if (InformationBufferLength < sizeof(ULONG))
            {
                *BytesNeeded = sizeof(ULONG);
                Status = NDIS_STATUS_INVALID_LENGTH;
                break;
            }

            /* Nothing to do */
            *BytesRead = sizeof(ULONG);
            break;
        }

        case OID_GEN_VLAN_ID:
        {
            if (InformationBufferLength < sizeof(ULONG))
            {
                *BytesNeeded = sizeof(ULONG);
                Status = NDIS_STATUS_INVALID_LENGTH;
                break;
            }

            if (!Adapter->Offload.VlanTagging)
            {
                Status = NDIS_STATUS_NOT_SUPPORTED;
                break;
            }

            *BytesRead = sizeof(ULONG);
            RtlCopyMemory(&GenericULong, InformationBuffer, sizeof(ULONG));

            if (GenericULong > B57XX_MAXIMUM_VLAN_ID)
            {
                Status = NDIS_STATUS_FAILURE;
                break;
            }

            Adapter->VlanId = GenericULong;
            break;
        }

        case OID_802_3_MULTICAST_LIST:
        {
            if (InformationBufferLength % ETH_LENGTH_OF_ADDRESS)
            {
                *BytesNeeded = InformationBufferLength +
                               (InformationBufferLength % ETH_LENGTH_OF_ADDRESS);
                Status = NDIS_STATUS_INVALID_LENGTH;
                break;
            }

            if (InformationBufferLength > sizeof(Adapter->MulticastList))
            {
                *BytesNeeded = sizeof(Adapter->MulticastList);
                Status = NDIS_STATUS_MULTICAST_FULL;
                break;
            }

            *BytesRead = InformationBufferLength;
            RtlCopyMemory(Adapter->MulticastList, InformationBuffer, InformationBufferLength);

            Adapter->MulticastListSize = InformationBufferLength / ETH_LENGTH_OF_ADDRESS;

            NICUpdateMulticastList(Adapter);
            break;
        }

        case OID_PNP_ENABLE_WAKE_UP:
        {
            if (InformationBufferLength < sizeof(ULONG))
            {
                *BytesNeeded = sizeof(ULONG);
                Status = NDIS_STATUS_INVALID_LENGTH;
                break;
            }

            *BytesRead = sizeof(ULONG);
            RtlCopyMemory(&GenericULong, InformationBuffer, sizeof(ULONG));

            GenericULong &= (NDIS_PNP_WAKE_UP_MAGIC_PACKET |
                             NDIS_PNP_WAKE_UP_PATTERN_MATCH |
                             NDIS_PNP_WAKE_UP_LINK_CHANGE);
            Adapter->WakeUpFlags = GenericULong;
            break;
        }

        case OID_PNP_ADD_WAKE_UP_PATTERN:
        case OID_PNP_REMOVE_WAKE_UP_PATTERN:
        {
            PNDIS_PM_PACKET_PATTERN PmPattern = InformationBuffer;

            if (InformationBufferLength < sizeof(*PmPattern))
            {
                *BytesNeeded = sizeof(*PmPattern);
                Status = NDIS_STATUS_INVALID_LENGTH;
                break;
            }

            *BytesRead = sizeof(*PmPattern);

            if (Oid == OID_PNP_ADD_WAKE_UP_PATTERN)
                Status = NICAddWakeUpPattern(Adapter, PmPattern);
            else
                Status = NICRemoveWakeUpPattern(Adapter, PmPattern);
            break;
        }

        case OID_PNP_SET_POWER:
        {
            if (InformationBufferLength < sizeof(NDIS_DEVICE_POWER_STATE))
            {
                *BytesNeeded = sizeof(NDIS_DEVICE_POWER_STATE);
                Status = NDIS_STATUS_INVALID_LENGTH;
                break;
            }

            *BytesRead = sizeof(ULONG);
            RtlCopyMemory(&GenericULong, InformationBuffer, sizeof(ULONG));

            if (GenericULong < NdisDeviceStateD0 || GenericULong > NdisDeviceStateD3)
            {
                ASSERT(FALSE);
                Status = NDIS_STATUS_INVALID_DATA;
                break;
            }

            Adapter->PowerState = GenericULong;

            NdisScheduleWorkItem(&Adapter->PowerWorkItem);

            Status = NDIS_STATUS_PENDING;
            break;
        }

        default:
            NDIS_DbgPrint(MID_TRACE, ("Unknown OID 0x%lx\n", Oid));
            Status = NDIS_STATUS_NOT_SUPPORTED;
            break;
    }

    NDIS_DbgPrint(MID_TRACE, ("Set Info on OID 0x%lx: %s(0x%lx) (%lu, %lu)\n",
                              Oid,
                              Status == NDIS_STATUS_SUCCESS ? "Completed" : "Failed",
                              (ULONG)Status,
                              *BytesRead,
                              *BytesNeeded));

    return Status;
}
