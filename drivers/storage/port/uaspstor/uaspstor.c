/*
 * PROJECT:     ReactOS USB Attached SCSI Miniport Driver
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Storport miniport entry points
 * COPYRIGHT:   Copyright 2026 Justin Miller <justin.miller@reactos.org>
 */

/* INCLUDES *******************************************************************/

#include "uaspstor.h"

#define NDEBUG
#include <debug.h>

/* FUNCTIONS ******************************************************************/

static
ULONG
NTAPI
UaspHwFindAdapter(
    _In_ PVOID DeviceExtension,
    _In_ PVOID HwContext,
    _In_ PVOID BusInformation,
    _In_ PVOID LowerDevice,
    _In_ PCHAR ArgumentString,
    _Inout_ PPORT_CONFIGURATION_INFORMATION ConfigInfo,
    _Out_ PBOOLEAN Again)
{
    PUASP_ADAPTER Adapter = DeviceExtension;

    UNREFERENCED_PARAMETER(HwContext);
    UNREFERENCED_PARAMETER(ArgumentString);

    *Again = FALSE;

    /* A virtual miniport gets its device objects in these two parameters */
    if (BusInformation == NULL || LowerDevice == NULL)
    {
        DPRINT1("The port driver passed no device stack\n");
        return SP_RETURN_ERROR;
    }

    RtlZeroMemory(Adapter, sizeof(*Adapter));
    Adapter->DeviceObject = BusInformation;
    Adapter->LowerDeviceObject = LowerDevice;
    KeInitializeSpinLock(&Adapter->QueueLock);

    ConfigInfo->VirtualDevice = TRUE;
    ConfigInfo->SynchronizationModel = StorSynchronizeFullDuplex;

    ConfigInfo->NumberOfBuses = 1;
    ConfigInfo->MaximumNumberOfTargets = 1;
    ConfigInfo->MaximumNumberOfLogicalUnits = UASP_MAX_LUN;
    ConfigInfo->MaxNumberOfIO = UASP_MAX_REQUESTS;

    ConfigInfo->MaximumTransferLength = UASP_MAX_TRANSFER_LENGTH;
    ConfigInfo->NumberOfPhysicalBreaks = SP_UNINITIALIZED_VALUE;
    ConfigInfo->AlignmentMask = 3;
    ConfigInfo->Master = TRUE;
    ConfigInfo->ScatterGather = TRUE;
    ConfigInfo->NeedPhysicalAddresses = TRUE;

    ConfigInfo->CachesData = FALSE;
    ConfigInfo->TaggedQueuing = TRUE;
    ConfigInfo->AutoRequestSense = TRUE;
    ConfigInfo->MultipleRequestPerLu = TRUE;
    ConfigInfo->ResetTargetSupported = TRUE;

    return SP_RETURN_FOUND;
}

static
BOOLEAN
NTAPI
UaspHwPassiveStart(
    _In_ PVOID DeviceExtension)
{
    PUASP_ADAPTER Adapter = DeviceExtension;
    NTSTATUS Status;

    /* A restart does not always free the previous state first */
    if (Adapter->UsbdHandle != NULL)
        UaspStopDevice(Adapter);

    Status = UaspStartDevice(Adapter);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("Starting the UAS device failed (Status 0x%08lx)\n", Status);
        UaspStopDevice(Adapter);
        return FALSE;
    }

    return TRUE;
}

static
BOOLEAN
NTAPI
UaspHwInitialize(
    _In_ PVOID DeviceExtension)
{
    /* USB requests have to be waited for, so the device is started at PASSIVE_LEVEL */
    return StorPortEnablePassiveInitialization(DeviceExtension, UaspHwPassiveStart);
}

static
VOID
NTAPI
UaspExecuteScsi(
    _Inout_ PUASP_ADAPTER Adapter,
    _Inout_ PVOID Srb)
{
    PCDB Cdb = SrbGetCdb(Srb);

    if (!Adapter->IsStarted || Adapter->IsGone)
    {
        UaspCompleteSrb(Adapter, Srb, SRB_STATUS_NO_DEVICE);
        return;
    }

    if (SrbGetLun(Srb) >= UASP_MAX_LUN)
    {
        UaspCompleteSrb(Adapter, Srb, SRB_STATUS_INVALID_LUN);
        return;
    }

    if (Cdb != NULL &&
        Cdb->CDB6INQUIRY3.OperationCode == SCSIOP_INQUIRY &&
        Cdb->CDB6INQUIRY3.PageCode == UASP_VPD_THIRD_PARTY_COPY)
    {
        UaspCompleteSrb(Adapter, Srb, SRB_STATUS_ERROR);
        return;
    }

    UaspIssueCommand(Adapter, Srb);
}

/**
 * @brief Handles the PnP requests the port driver passes on.
 *
 * @return The status to complete the request with.
 */
static
UCHAR
NTAPI
UaspHandlePnp(
    _Inout_ PUASP_ADAPTER Adapter,
    _In_ PSCSI_PNP_REQUEST_BLOCK Pnp)
{
    PSTOR_DEVICE_CAPABILITIES_EX Capabilities;

    if (Pnp->SrbPnPFlags & SRB_PNP_FLAGS_ADAPTER_REQUEST)
    {
        switch (Pnp->PnPAction)
        {
            case StorRemoveDevice:
            case StorSurpriseRemoval:
                Adapter->IsGone = TRUE;
                return SRB_STATUS_SUCCESS;

            case StorStopDevice:
                return SRB_STATUS_SUCCESS;

            default:
                return SRB_STATUS_INVALID_REQUEST;
        }
    }

    if (Pnp->PnPAction != StorQueryCapabilities ||
        Pnp->DataBuffer == NULL ||
        Pnp->DataTransferLength < sizeof(*Capabilities))
    {
        return SRB_STATUS_INVALID_REQUEST;
    }

    /* The disk behind the bridge is fixed, but may be unplugged at any time */
    Capabilities = Pnp->DataBuffer;
    Capabilities->Removable = FALSE;
    Capabilities->SurpriseRemovalOK = TRUE;
    Capabilities->DefaultWriteCacheEnabled = TRUE;

    return SRB_STATUS_SUCCESS;
}

static
VOID
NTAPI
UaspStartReset(
    _Inout_ PUASP_ADAPTER Adapter,
    _Inout_ PVOID Srb,
    _In_ UASP_RECOVERY_KIND Kind)
{
    /* On success the work item completes the request */
    if (UaspScheduleRecovery(Adapter, Kind, Srb))
        return;

    if (!Adapter->IsStarted || Adapter->IsGone)
        UaspCompleteSrb(Adapter, Srb, SRB_STATUS_NO_DEVICE);
    else
        UaspCompleteSrb(Adapter, Srb, SRB_STATUS_BUSY);
}

static
BOOLEAN
NTAPI
UaspHwStartIo(
    _In_ PVOID DeviceExtension,
    _In_ PSCSI_REQUEST_BLOCK Srb)
{
    PUASP_ADAPTER Adapter = DeviceExtension;

    switch (SrbGetSrbFunction(Srb))
    {
        case SRB_FUNCTION_EXECUTE_SCSI:
            UaspExecuteScsi(Adapter, Srb);
            break;

        case SRB_FUNCTION_RESET_LOGICAL_UNIT:
            UaspStartReset(Adapter, Srb, UaspRecoverLun);
            break;

        case SRB_FUNCTION_RESET_DEVICE:
            UaspStartReset(Adapter, Srb, UaspRecoverTarget);
            break;

        case SRB_FUNCTION_RESET_BUS:
            UaspStartReset(Adapter, Srb, UaspRecoverBus);
            break;

        case SRB_FUNCTION_PNP:
            UaspCompleteSrb(Adapter, Srb, UaspHandlePnp(Adapter, (PSCSI_PNP_REQUEST_BLOCK)Srb));
            break;

        /* The class drivers flush the disk cache with a SCSI command of its own */
        case SRB_FUNCTION_FLUSH:
        case SRB_FUNCTION_SHUTDOWN:
        case SRB_FUNCTION_POWER:
            UaspCompleteSrb(Adapter, Srb, SRB_STATUS_SUCCESS);
            break;

        default:
            DPRINT1("Unsupported request function 0x%02x\n", SrbGetSrbFunction(Srb));
            UaspCompleteSrb(Adapter, Srb, SRB_STATUS_INVALID_REQUEST);
            break;
    }

    return TRUE;
}

static
BOOLEAN
NTAPI
UaspHwResetBus(
    _In_ PVOID DeviceExtension,
    _In_ ULONG PathId)
{
    UNREFERENCED_PARAMETER(PathId);

    /* The work item cancels the commands, which completes them as aborted */
    UaspScheduleRecovery(DeviceExtension, UaspRecoverBus, NULL);

    return TRUE;
}

static
SCSI_ADAPTER_CONTROL_STATUS
NTAPI
UaspHwAdapterControl(
    _In_ PVOID DeviceExtension,
    _In_ SCSI_ADAPTER_CONTROL_TYPE ControlType,
    _In_ PVOID Parameters)
{
    static const SCSI_ADAPTER_CONTROL_TYPE Supported[] =
    {
        ScsiQuerySupportedControlTypes,
        ScsiStopAdapter,
        ScsiRestartAdapter
    };
    PSCSI_SUPPORTED_CONTROL_TYPE_LIST List;
    ULONG Index;

    switch (ControlType)
    {
        case ScsiQuerySupportedControlTypes:
            List = Parameters;
            for (Index = 0; Index < RTL_NUMBER_OF(Supported); Index++)
            {
                if ((ULONG)Supported[Index] < List->MaxControlType)
                    List->SupportedTypeList[Supported[Index]] = TRUE;
            }
            return ScsiAdapterControlSuccess;

        case ScsiStopAdapter:
            UaspFreezeQueue(DeviceExtension);
            return ScsiAdapterControlSuccess;

        case ScsiRestartAdapter:
            UaspThawQueue(DeviceExtension);
            return ScsiAdapterControlSuccess;

        default:
            return ScsiAdapterControlUnsuccessful;
    }
}

static
VOID
NTAPI
UaspHwFreeResources(
    _In_ PVOID DeviceExtension)
{
    UaspStopDevice(DeviceExtension);
}

NTSTATUS
NTAPI
DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath)
{
    HW_INITIALIZATION_DATA InitData;

    RtlZeroMemory(&InitData, sizeof(InitData));
    InitData.HwInitializationDataSize = sizeof(InitData);
    InitData.AdapterInterfaceType = Internal;

    InitData.HwFindAdapter = UaspHwFindAdapter;
    InitData.HwInitialize = UaspHwInitialize;
    InitData.HwStartIo = UaspHwStartIo;
    InitData.HwResetBus = UaspHwResetBus;
    InitData.HwAdapterControl = UaspHwAdapterControl;
    InitData.HwFreeAdapterResources = UaspHwFreeResources;

    InitData.DeviceExtensionSize = sizeof(UASP_ADAPTER);
    InitData.MapBuffers = STOR_MAP_NON_READ_WRITE_BUFFERS;
    InitData.NeedPhysicalAddresses = TRUE;
    InitData.TaggedQueuing = TRUE;
    InitData.AutoRequestSense = TRUE;
    InitData.MultipleRequestPerLu = TRUE;
    InitData.FeatureSupport = STOR_FEATURE_VIRTUAL_MINIPORT |
                              STOR_FEATURE_FULL_PNP_DEVICE_CAPABILITIES;

    return StorPortInitialize(DriverObject, RegistryPath, &InitData, NULL);
}
