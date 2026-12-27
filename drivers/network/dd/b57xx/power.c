/*
 * PROJECT:     ReactOS Broadcom NetXtreme Driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Power management
 * COPYRIGHT:   Copyright 2026 Dmitry Borisov <di.sean@protonmail.com>
 */

#include "nic.h"

#define NDEBUG
#include <debug.h>

static
VOID
NICPowerDown(
    _In_ PB57XX_ADAPTER Adapter)
{
    NICPauseAdapter(Adapter);

    NICShutdown(Adapter);
}

static
VOID
NICPowerUp(
    _In_ PB57XX_ADAPTER Adapter)
{
    NICPowerOn(Adapter);

    NICStartAdapter(Adapter);
}

VOID
NTAPI
NICPowerWorker(
    _In_ PNDIS_WORK_ITEM WorkItem,
    _In_opt_ PVOID Context)
{
    PB57XX_ADAPTER Adapter = Context;

    UNREFERENCED_PARAMETER(WorkItem);

    NDIS_DbgPrint(MID_TRACE, ("Power state %u\n", Adapter->PowerState));

    if (Adapter->PowerState == NdisDeviceStateD0)
    {
        NICPowerUp(Adapter);
    }
    else
    {
        NICPowerDown(Adapter);
    }
    Adapter->PrevPowerState = Adapter->PowerState;

    NdisMSetInformationComplete(Adapter->MiniportAdapterHandle, NDIS_STATUS_SUCCESS);
}

NDIS_STATUS
NICAddWakeUpPattern(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ PNDIS_PM_PACKET_PATTERN PmPattern)
{
    NDIS_DbgPrint(MIN_TRACE, ("FIXME: Not implemented\n"));
    return NDIS_STATUS_NOT_SUPPORTED;
}

NDIS_STATUS
NICRemoveWakeUpPattern(
    _In_ PB57XX_ADAPTER Adapter,
    _In_ PNDIS_PM_PACKET_PATTERN PmPattern)
{
    NDIS_DbgPrint(MIN_TRACE, ("FIXME: Not implemented\n"));
    return NDIS_STATUS_NOT_SUPPORTED;
}

NDIS_STATUS
NICFillPowerManagementCapabilities(
    _In_ PB57XX_ADAPTER Adapter,
    _Out_ PNDIS_PNP_CAPABILITIES Capabilities)
{
    /* All hardware is PM-aware */
    Capabilities->WakeUpCapabilities.MinMagicPacketWakeUp = NdisDeviceStateD3;
    Capabilities->WakeUpCapabilities.MinPatternWakeUp = NdisDeviceStateD3;
    Capabilities->WakeUpCapabilities.MinLinkChangeWakeUp = NdisDeviceStateD3;

    return NDIS_STATUS_SUCCESS;
}
