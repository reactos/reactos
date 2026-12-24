/*
 * PROJECT:         ReactOS WMI driver
 * COPYRIGHT:       GPL - See COPYING in the top level directory
 * FILE:            drivers/wmi/wmilib.c
 * PURPOSE:         Windows Management Instrumentation
 * PROGRAMMERS:     Aleksey Bragin (aleksey@reactos.org)
 *
 */

/* INCLUDES *****************************************************************/

#include <stdio.h>
#include <ntddk.h>
#include <wmilib.h>
#include <wmistr.h>
#include <section_attribs.h>

#define TAG_WMILIB 'LimW'

/* Smallest buffer that holds the header of a query for all instances */
#define WMILIB_MIN_ALL_DATA_SIZE \
    ((ULONG)ALIGN_UP(FIELD_OFFSET(WNODE_ALL_DATA, OffsetInstanceDataAndLength) + \
                     sizeof(OFFSETINSTANCEDATAANDLENGTH), ULONGLONG))

/* FUNCTIONS ****************************************************************/

/**
 * @brief Finds a data block GUID in the list of the driver.
 */
static
CODE_SEG("PAGE")
BOOLEAN
WmiLibFindGuidIndex(
    _In_ PWMILIB_CONTEXT WmiLibInfo,
    _In_ LPCGUID Guid,
    _Out_ PULONG GuidIndex)
{
    ULONG i;

    PAGED_CODE();

    *GuidIndex = 0;

    for (i = 0; i < WmiLibInfo->GuidCount; i++)
    {
        if (IsEqualGUID(WmiLibInfo->GuidList[i].Guid, Guid))
        {
            *GuidIndex = i;
            return TRUE;
        }
    }

    return FALSE;
}

/**
 * @brief Stores a string with its length in front, the way WMI expects names.
 */
static
CODE_SEG("PAGE")
VOID
WmiLibStoreString(
    _Out_writes_bytes_(sizeof(USHORT) + String->Length) PUCHAR Buffer,
    _In_ PCUNICODE_STRING String)
{
    PAGED_CODE();

    *(PUSHORT)Buffer = String->Length;
    RtlCopyMemory(Buffer + sizeof(USHORT), String->Buffer, String->Length);
}

/**
 * @brief Describes the data blocks of the driver for IRP_MN_REGINFO and IRP_MN_REGINFO_EX.
 */
static
CODE_SEG("PAGE")
NTSTATUS
WmiLibDescribeDataBlocks(
    _In_ PWMILIB_CONTEXT WmiLibInfo,
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ BOOLEAN ReferencePdo,
    _Out_writes_bytes_to_(BufferSize, *BytesReturned) PWMIREGINFOW RegInfo,
    _In_ ULONG BufferSize,
    _Out_ PULONG BytesReturned)
{
    UNICODE_STRING InstanceName = { 0 };
    UNICODE_STRING MofResourceName = { 0 };
    UNICODE_STRING EmptyPath = { 0 };
    PUNICODE_STRING RegistryPath = NULL;
    PDEVICE_OBJECT Pdo = NULL;
    ULONG RegFlags = 0;
    ULONG NameOffset, MofOffset, PathOffset, SizeNeeded, i;
    PWMIREGGUIDW Entry;
    BOOLEAN HasPdo;
    NTSTATUS Status;

    PAGED_CODE();

    *BytesReturned = 0;

    Status = WmiLibInfo->QueryWmiRegInfo(DeviceObject,
                                         &RegFlags,
                                         &InstanceName,
                                         &RegistryPath,
                                         &MofResourceName,
                                         &Pdo);
    if (!NT_SUCCESS(Status))
        goto Cleanup;

    /* Instances are named after the PDO or after a name from the driver */
    HasPdo = !!(RegFlags & WMIREG_FLAG_INSTANCE_PDO);
    if (!HasPdo && !InstanceName.Buffer)
    {
        Status = STATUS_INVALID_DEVICE_REQUEST;
        goto Cleanup;
    }

    if (!HasPdo && !(RegFlags & WMIREG_FLAG_INSTANCE_BASENAME))
        RegFlags |= WMIREG_FLAG_INSTANCE_LIST;

    if (!RegistryPath)
        RegistryPath = &EmptyPath;

    /* The strings follow the GUID entries */
    NameOffset = FIELD_OFFSET(WMIREGINFOW, WmiRegGuid) + WmiLibInfo->GuidCount * sizeof(*Entry);
    MofOffset = NameOffset;
    if (!HasPdo)
        MofOffset += sizeof(USHORT) + InstanceName.Length;
    PathOffset = MofOffset + sizeof(USHORT) + MofResourceName.Length;
    SizeNeeded = PathOffset + sizeof(USHORT) + RegistryPath->Length;

    /* WMI reads the needed size and asks again if the buffer is too small */
    RegInfo->BufferSize = SizeNeeded;
    if (SizeNeeded > BufferSize)
    {
        *BytesReturned = sizeof(RegInfo->BufferSize);
        goto Cleanup;
    }

    RegInfo->NextWmiRegInfo = 0;
    RegInfo->RegistryPath = PathOffset;
    RegInfo->MofResourceName = MofOffset;
    RegInfo->GuidCount = WmiLibInfo->GuidCount;

    for (i = 0; i < WmiLibInfo->GuidCount; i++)
    {
        Entry = &RegInfo->WmiRegGuid[i];
        Entry->Guid = *WmiLibInfo->GuidList[i].Guid;
        Entry->Flags = WmiLibInfo->GuidList[i].Flags | RegFlags;
        Entry->InstanceCount = WmiLibInfo->GuidList[i].InstanceCount;
        Entry->InstanceInfo = HasPdo ? (ULONG_PTR)Pdo : NameOffset;

        /* WMI drops one reference for each entry */
        if (HasPdo && ReferencePdo)
            ObReferenceObject(Pdo);
    }

    if (!HasPdo)
        WmiLibStoreString((PUCHAR)RegInfo + NameOffset, &InstanceName);
    WmiLibStoreString((PUCHAR)RegInfo + MofOffset, &MofResourceName);
    WmiLibStoreString((PUCHAR)RegInfo + PathOffset, RegistryPath);

    *BytesReturned = SizeNeeded;

Cleanup:
    /* The driver allocates the instance name and leaves it to us */
    if (InstanceName.Buffer)
        ExFreePool(InstanceName.Buffer);

    return Status;
}

/**
 * @brief Turns the instance lengths from the driver into offset and length pairs.
 */
static
VOID
WmiLibLayOutInstances(
    _Inout_ PWNODE_ALL_DATA AllData)
{
    POFFSETINSTANCEDATAANDLENGTH Pairs = AllData->OffsetInstanceDataAndLength;
    PULONG Lengths = (PULONG)Pairs;
    ULONG Offset = AllData->DataBlockOffset;
    ULONG i;

    /* Both arrays share memory, so spread the lengths out from the last one */
    for (i = AllData->InstanceCount; i > 0; i--)
        Pairs[i - 1].LengthInstanceData = Lengths[i - 1];

    for (i = 0; i < AllData->InstanceCount; i++)
    {
        Pairs[i].OffsetInstanceData = Offset;
        Offset = (ULONG)ALIGN_UP(Offset + Pairs[i].LengthInstanceData, ULONGLONG);
    }
}

/*
 * @implemented
 */
NTSTATUS
NTAPI
WmiCompleteRequest(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp,
    _In_ NTSTATUS Status,
    _In_ ULONG BufferUsed,
    _In_ CCHAR PriorityBoost)
{
    PIO_STACK_LOCATION IoStack = IoGetCurrentIrpStackLocation(Irp);
    PWNODE_HEADER Header = IoStack->Parameters.WMI.Buffer;
    PWNODE_TOO_SMALL TooSmall;
    ULONG Size = 0;

    UNREFERENCED_PARAMETER(DeviceObject);

    /* Only these requests return data */
    switch (IoStack->MinorFunction)
    {
        case IRP_MN_QUERY_ALL_DATA:
            Size = ((PWNODE_ALL_DATA)Header)->DataBlockOffset + BufferUsed;
            if (NT_SUCCESS(Status) && (Size > IoStack->Parameters.WMI.BufferSize))
                Status = STATUS_BUFFER_TOO_SMALL;
            if (NT_SUCCESS(Status))
                WmiLibLayOutInstances((PWNODE_ALL_DATA)Header);
            break;

        case IRP_MN_QUERY_SINGLE_INSTANCE:
            Size = ((PWNODE_SINGLE_INSTANCE)Header)->DataBlockOffset + BufferUsed;
            break;

        case IRP_MN_EXECUTE_METHOD:
            Size = ((PWNODE_METHOD_ITEM)Header)->DataBlockOffset + BufferUsed;
            if (NT_SUCCESS(Status))
                ((PWNODE_METHOD_ITEM)Header)->SizeDataBlock = BufferUsed;
            break;

        default:
            break;
    }

    if (Size != 0)
    {
        if (NT_SUCCESS(Status))
        {
            Header->BufferSize = Size;
            KeQuerySystemTime(&Header->TimeStamp);
        }
        else if (Status == STATUS_BUFFER_TOO_SMALL)
        {
            /* Report the needed size in a successful reply */
            TooSmall = (PWNODE_TOO_SMALL)Header;
            TooSmall->WnodeHeader.BufferSize = sizeof(*TooSmall);
            TooSmall->WnodeHeader.Flags = WNODE_FLAG_TOO_SMALL;
            TooSmall->SizeNeeded = Size;
            Size = sizeof(*TooSmall);
            Status = STATUS_SUCCESS;
        }
        else
        {
            Size = 0;
        }
    }

    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = Size;
    IoCompleteRequest(Irp, PriorityBoost);

    return Status;
}

/*
 * @implemented
 */
NTSTATUS
NTAPI
WmiFireEvent(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ LPCGUID Guid,
    _In_ ULONG InstanceIndex,
    _In_ ULONG EventDataSize,
    _In_reads_bytes_opt_(EventDataSize) PVOID EventData)
{
    const ULONG DataOffset = FIELD_OFFSET(WNODE_SINGLE_INSTANCE, VariableData);
    PWNODE_SINGLE_INSTANCE Event = NULL;
    NTSTATUS Status = STATUS_INSUFFICIENT_RESOURCES;

    if (!EventData)
        EventDataSize = 0;

    if (EventDataSize <= MAXULONG - DataOffset)
        Event = ExAllocatePoolWithTag(NonPagedPool, DataOffset + EventDataSize, TAG_WMILIB);

    if (Event)
    {
        RtlZeroMemory(Event, DataOffset);
        Event->WnodeHeader.BufferSize = DataOffset + EventDataSize;
        Event->WnodeHeader.ProviderId = IoWMIDeviceObjectToProviderId(DeviceObject);
        Event->WnodeHeader.Guid = *Guid;
        Event->WnodeHeader.Flags = WNODE_FLAG_SINGLE_INSTANCE |
                                   WNODE_FLAG_EVENT_ITEM |
                                   WNODE_FLAG_STATIC_INSTANCE_NAMES;
        KeQuerySystemTime(&Event->WnodeHeader.TimeStamp);
        Event->InstanceIndex = InstanceIndex;
        Event->DataBlockOffset = DataOffset;
        Event->SizeDataBlock = EventDataSize;
        RtlCopyMemory(Event->VariableData, EventData, EventDataSize);

        /* WMI frees the event only if it accepts it */
        Status = IoWMIWriteEvent(Event);
        if (!NT_SUCCESS(Status))
            ExFreePoolWithTag(Event, TAG_WMILIB);
    }

    /* The event data belongs to us, even on failure */
    if (EventData)
        ExFreePool(EventData);

    return Status;
}

/*
 * @implemented
 */
CODE_SEG("PAGE")
NTSTATUS
NTAPI
WmiSystemControl(
    _In_ PWMILIB_CONTEXT WmiLibInfo,
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp,
    _Out_ PSYSCTL_IRP_DISPOSITION IrpDisposition)
{
    PIO_STACK_LOCATION IoStack = IoGetCurrentIrpStackLocation(Irp);
    UCHAR MinorFunction = IoStack->MinorFunction;
    ULONG BufferSize = IoStack->Parameters.WMI.BufferSize;
    PUCHAR Buffer = IoStack->Parameters.WMI.Buffer;
    ULONG GuidIndex, InstanceCount;
    ULONG BytesReturned = 0;
    NTSTATUS Status;

    PAGED_CODE();

    if ((MinorFunction > IRP_MN_EXECUTE_METHOD) && (MinorFunction != IRP_MN_REGINFO_EX))
    {
        *IrpDisposition = IrpNotWmi;
        return STATUS_SUCCESS;
    }

    /* The request may be for another device in the stack */
    if (!WmiLibInfo || (IoStack->Parameters.WMI.ProviderId != (ULONG_PTR)DeviceObject))
    {
        *IrpDisposition = IrpForward;
        return Irp->IoStatus.Status;
    }

    if ((MinorFunction == IRP_MN_REGINFO) || (MinorFunction == IRP_MN_REGINFO_EX))
    {
        Status = WmiLibDescribeDataBlocks(WmiLibInfo,
                                          DeviceObject,
                                          MinorFunction == IRP_MN_REGINFO_EX,
                                          (PWMIREGINFOW)Buffer,
                                          BufferSize,
                                          &BytesReturned);
        goto NotCompleted;
    }

    if (!WmiLibFindGuidIndex(WmiLibInfo, IoStack->Parameters.WMI.DataPath, &GuidIndex))
    {
        *IrpDisposition = IrpNotCompleted;
        Irp->IoStatus.Status = STATUS_WMI_GUID_NOT_FOUND;
        return STATUS_WMI_GUID_NOT_FOUND;
    }

    InstanceCount = WmiLibInfo->GuidList[GuidIndex].InstanceCount;

    /* Requests for one instance all keep its index in the same place */
    if ((MinorFunction == IRP_MN_QUERY_SINGLE_INSTANCE) ||
        (MinorFunction == IRP_MN_CHANGE_SINGLE_INSTANCE) ||
        (MinorFunction == IRP_MN_CHANGE_SINGLE_ITEM) ||
        (MinorFunction == IRP_MN_EXECUTE_METHOD))
    {
        PWNODE_SINGLE_INSTANCE Instance = (PWNODE_SINGLE_INSTANCE)Buffer;

        if (!(Instance->WnodeHeader.Flags & WNODE_FLAG_STATIC_INSTANCE_NAMES) ||
            (Instance->InstanceIndex >= InstanceCount))
        {
            *IrpDisposition = IrpNotCompleted;
            Irp->IoStatus.Status = STATUS_WMI_INSTANCE_NOT_FOUND;
            return STATUS_WMI_INSTANCE_NOT_FOUND;
        }
    }

    /* The callbacks complete the IRP, so it must not be touched after them */
    *IrpDisposition = IrpProcessed;
    Status = STATUS_INVALID_DEVICE_REQUEST;

    switch (MinorFunction)
    {
        case IRP_MN_QUERY_ALL_DATA:
        {
            PWNODE_ALL_DATA AllData = (PWNODE_ALL_DATA)Buffer;
            ULONG DataOffset;
            PULONG Lengths;
            BOOLEAN Fits;

            if (BufferSize < WMILIB_MIN_ALL_DATA_SIZE)
            {
                /* Windows returns success here and only fails the IRP */
                *IrpDisposition = IrpNotCompleted;
                Irp->IoStatus.Status = STATUS_UNSUCCESSFUL;
                Irp->IoStatus.Information = 0;
                return STATUS_SUCCESS;
            }

            DataOffset = FIELD_OFFSET(WNODE_ALL_DATA, OffsetInstanceDataAndLength) +
                         InstanceCount * sizeof(OFFSETINSTANCEDATAANDLENGTH);
            DataOffset = (ULONG)ALIGN_UP(DataOffset, ULONGLONG);

            AllData->WnodeHeader.Flags &= ~WNODE_FLAG_FIXED_INSTANCE_SIZE;
            AllData->InstanceCount = InstanceCount;
            AllData->DataBlockOffset = DataOffset;

            /* Without room for the instances the driver only reports their size */
            Fits = (DataOffset <= BufferSize);
            Lengths = (PULONG)AllData->OffsetInstanceDataAndLength;
            return WmiLibInfo->QueryWmiDataBlock(DeviceObject,
                                                 Irp,
                                                 GuidIndex,
                                                 0,
                                                 InstanceCount,
                                                 Fits ? Lengths : NULL,
                                                 Fits ? BufferSize - DataOffset : 0,
                                                 Fits ? Buffer + DataOffset : NULL);
        }

        case IRP_MN_QUERY_SINGLE_INSTANCE:
        {
            PWNODE_SINGLE_INSTANCE Instance = (PWNODE_SINGLE_INSTANCE)Buffer;

            return WmiLibInfo->QueryWmiDataBlock(DeviceObject,
                                                 Irp,
                                                 GuidIndex,
                                                 Instance->InstanceIndex,
                                                 1,
                                                 &Instance->SizeDataBlock,
                                                 BufferSize - Instance->DataBlockOffset,
                                                 Buffer + Instance->DataBlockOffset);
        }

        case IRP_MN_CHANGE_SINGLE_INSTANCE:
        {
            PWNODE_SINGLE_INSTANCE Instance = (PWNODE_SINGLE_INSTANCE)Buffer;

            if (!WmiLibInfo->SetWmiDataBlock)
                break;

            return WmiLibInfo->SetWmiDataBlock(DeviceObject,
                                               Irp,
                                               GuidIndex,
                                               Instance->InstanceIndex,
                                               Instance->SizeDataBlock,
                                               Buffer + Instance->DataBlockOffset);
        }

        case IRP_MN_CHANGE_SINGLE_ITEM:
        {
            PWNODE_SINGLE_ITEM Item = (PWNODE_SINGLE_ITEM)Buffer;

            if (!WmiLibInfo->SetWmiDataItem)
                break;

            return WmiLibInfo->SetWmiDataItem(DeviceObject,
                                              Irp,
                                              GuidIndex,
                                              Item->InstanceIndex,
                                              Item->ItemId,
                                              Item->SizeDataItem,
                                              Buffer + Item->DataBlockOffset);
        }

        case IRP_MN_EXECUTE_METHOD:
        {
            PWNODE_METHOD_ITEM Method = (PWNODE_METHOD_ITEM)Buffer;

            if (!WmiLibInfo->ExecuteWmiMethod)
                break;

            return WmiLibInfo->ExecuteWmiMethod(DeviceObject,
                                                Irp,
                                                GuidIndex,
                                                Method->InstanceIndex,
                                                Method->MethodId,
                                                Method->SizeDataBlock,
                                                BufferSize - Method->DataBlockOffset,
                                                Buffer + Method->DataBlockOffset);
        }

        case IRP_MN_ENABLE_EVENTS:
        case IRP_MN_DISABLE_EVENTS:
        {
            /* Drivers without a control routine have nothing to turn on or off */
            Status = STATUS_SUCCESS;
            if (!WmiLibInfo->WmiFunctionControl)
                break;

            return WmiLibInfo->WmiFunctionControl(DeviceObject,
                                                  Irp,
                                                  GuidIndex,
                                                  WmiEventControl,
                                                  MinorFunction == IRP_MN_ENABLE_EVENTS);
        }

        case IRP_MN_ENABLE_COLLECTION:
        case IRP_MN_DISABLE_COLLECTION:
        {
            Status = STATUS_SUCCESS;
            if (!WmiLibInfo->WmiFunctionControl)
                break;

            return WmiLibInfo->WmiFunctionControl(DeviceObject,
                                                  Irp,
                                                  GuidIndex,
                                                  WmiDataBlockControl,
                                                  MinorFunction == IRP_MN_ENABLE_COLLECTION);
        }
    }

NotCompleted:
    /* The caller completes the IRP */
    *IrpDisposition = IrpNotCompleted;
    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = BytesReturned;
    return Status;
}
