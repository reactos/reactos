/*
 * PROJECT:     FreeLoader
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     x86 HAL and kernel selection from the firmware ACPI tables
 * COPYRIGHT:   Copyright 2026 Justin Miller <justinmiller100@gmail.com>
 */

/* INCLUDES ******************************************************************/

#include <freeldr.h>
#include <ndk/kefuncs.h>
#include <drivers/acpi/acpi.h>
#include "../../winldr.h"

#include <debug.h>
DBG_DEFAULT_CHANNEL(WINDOWS);

/* GLOBALS *******************************************************************/

/* First FADT revision defined by ACPI 2.0 */
#define WLDR_FADT_REVISION_ACPI2        3

/* MADT: header, local APIC address and flags, then variable length entries */
#define WLDR_MADT_ENTRIES_OFFSET        (sizeof(DESCRIPTION_HEADER) + (2 * sizeof(ULONG)))
#define WLDR_MADT_ENTRY_MIN_LENGTH      2

#define WLDR_MADT_TYPE_LOCAL_APIC       0
#define WLDR_MADT_TYPE_IO_APIC          1
#define WLDR_MADT_TYPE_LOCAL_X2APIC     9

#define WLDR_MADT_LOCAL_APIC_FLAGS      4
#define WLDR_MADT_LOCAL_X2APIC_FLAGS    8
#define WLDR_MADT_PROCESSOR_ENABLED     0x1

/* FUNCTIONS *****************************************************************/

static
PVOID
WinLdrpAcpiPhysicalToPointer(
    _In_ ULONGLONG Address)
{
    /* The loader still runs identity mapped and cannot reach above 4GB */
    if ((Address == 0) || (Address > MAXULONG))
        return NULL;

    return (PVOID)(ULONG_PTR)Address;
}

static
BOOLEAN
WinLdrpAcpiTableValid(
    _In_opt_ PDESCRIPTION_HEADER Header,
    _In_ ULONG Signature)
{
    PUCHAR Bytes;
    ULONG Index;
    UCHAR Sum;

    if (!Header || (Header->Signature != Signature))
        return FALSE;

    if ((Header->Length < sizeof(*Header)) ||
        (((ULONGLONG)(ULONG_PTR)Header + Header->Length) > ((ULONGLONG)MAXULONG + 1)))
    {
        WARN("ACPI table %.4s has a bad length 0x%lx\n", (PCSTR)&Header->Signature, Header->Length);
        return FALSE;
    }

    Sum = 0;
    Bytes = (PUCHAR)Header;
    for (Index = 0; Index < Header->Length; Index++)
        Sum += Bytes[Index];

    if (Sum != 0)
    {
        WARN("ACPI table %.4s has a bad checksum\n", (PCSTR)&Header->Signature);
        return FALSE;
    }

    return TRUE;
}

static
PDESCRIPTION_HEADER
WinLdrpAcpiGetRootTable(
    _In_ PCONFIGURATION_COMPONENT_DATA ConfigTree)
{
    PCONFIGURATION_COMPONENT_DATA Entry;
    PCONFIGURATION_COMPONENT_DATA Next;
    PCM_PARTIAL_RESOURCE_LIST ResourceList;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR Descriptor;
    PACPI_BIOS_MULTI_NODE BiosNode;
    PDESCRIPTION_HEADER Root;

    /* The firmware detection code stores the root table address under "ACPI BIOS" */
    Next = NULL;
    for (;;)
    {
        Entry = KeFindConfigurationNextEntry(ConfigTree,
                                             AdapterClass,
                                             MultiFunctionAdapter,
                                             NULL,
                                             &Next);
        if (!Entry)
            return NULL;

        if (Entry->ComponentEntry.Identifier &&
            !_stricmp(Entry->ComponentEntry.Identifier, "ACPI BIOS"))
        {
            break;
        }

        Next = Entry;
    }

    ResourceList = Entry->ConfigurationData;
    if (!ResourceList ||
        (Entry->ComponentEntry.ConfigurationDataLength <
         sizeof(*ResourceList) + sizeof(BiosNode->RsdtAddress)))
    {
        return NULL;
    }

    Descriptor = &ResourceList->PartialDescriptors[0];
    if ((ResourceList->Count < 1) ||
        (Descriptor->Type != CmResourceTypeDeviceSpecific) ||
        (Descriptor->u.DeviceSpecificData.DataSize < sizeof(BiosNode->RsdtAddress)))
    {
        return NULL;
    }

    BiosNode = (PACPI_BIOS_MULTI_NODE)(Descriptor + 1);
    Root = WinLdrpAcpiPhysicalToPointer(BiosNode->RsdtAddress.QuadPart);

    if (WinLdrpAcpiTableValid(Root, XSDT_SIGNATURE) ||
        WinLdrpAcpiTableValid(Root, RSDT_SIGNATURE))
    {
        return Root;
    }

    return NULL;
}

static
PDESCRIPTION_HEADER
WinLdrpAcpiFindTable(
    _In_ PDESCRIPTION_HEADER Root,
    _In_ ULONG Signature)
{
    PDESCRIPTION_HEADER Table;
    ULONGLONG Address;
    BOOLEAN Extended;
    ULONG EntryCount;
    ULONG Index;

    Extended = (Root->Signature == XSDT_SIGNATURE);
    EntryCount = (Root->Length - sizeof(*Root)) /
                 (Extended ? sizeof(ULONGLONG) : sizeof(ULONG));

    for (Index = 0; Index < EntryCount; Index++)
    {
        if (Extended)
            Address = ((PXSDT)Root)->Tables[Index].QuadPart;
        else
            Address = ((PRSDT)Root)->Tables[Index];

        Table = WinLdrpAcpiPhysicalToPointer(Address);
        if (WinLdrpAcpiTableValid(Table, Signature))
            return Table;
    }

    return NULL;
}

static
VOID
WinLdrpAcpiCountApicUnits(
    _In_ PDESCRIPTION_HEADER Madt,
    _Out_ PULONG ProcessorCount,
    _Out_ PULONG IoApicCount)
{
    PUCHAR Entry;
    PUCHAR End;
    UCHAR Type;
    UCHAR Length;
    ULONG Flags;

    *ProcessorCount = 0;
    *IoApicCount = 0;

    Entry = (PUCHAR)Madt + WLDR_MADT_ENTRIES_OFFSET;
    End = (PUCHAR)Madt + Madt->Length;

    while ((Entry + WLDR_MADT_ENTRY_MIN_LENGTH) <= End)
    {
        Type = Entry[0];
        Length = Entry[1];

        /* Stop on a malformed entry instead of walking off the table */
        if ((Length < WLDR_MADT_ENTRY_MIN_LENGTH) || ((Entry + Length) > End))
            break;

        switch (Type)
        {
            case WLDR_MADT_TYPE_LOCAL_APIC:
                if (Length >= WLDR_MADT_LOCAL_APIC_FLAGS + sizeof(Flags))
                {
                    Flags = *(ULONG UNALIGNED *)(Entry + WLDR_MADT_LOCAL_APIC_FLAGS);
                    if (Flags & WLDR_MADT_PROCESSOR_ENABLED)
                        (*ProcessorCount)++;
                }
                break;

            case WLDR_MADT_TYPE_LOCAL_X2APIC:
                if (Length >= WLDR_MADT_LOCAL_X2APIC_FLAGS + sizeof(Flags))
                {
                    Flags = *(ULONG UNALIGNED *)(Entry + WLDR_MADT_LOCAL_X2APIC_FLAGS);
                    if (Flags & WLDR_MADT_PROCESSOR_ENABLED)
                        (*ProcessorCount)++;
                }
                break;

            case WLDR_MADT_TYPE_IO_APIC:
                (*IoApicCount)++;
                break;

            default:
                break;
        }

        Entry += Length;
    }
}

/**
 * @brief Picks the HAL (and kernel for MP) that matches the firmware ACPI tables.
 *
 * The ACPI PIC HAL is only chosen for firmware newer than ACPI 1.0. When
 * CheckApic is set the MADT is also used to choose the APIC or MP HAL.
 *
 * @return TRUE if HalFileName (and maybe KernelFileName) were updated.
 */
BOOLEAN
WinLdrDetectHal(
    _In_ PCONFIGURATION_COMPONENT_DATA ConfigTree,
    _In_ BOOLEAN CheckApic,
    _Inout_updates_bytes_(HalFileNameSize) _Always_(_Post_z_)
         PSTR HalFileName,
    _In_ SIZE_T HalFileNameSize,
    _Inout_updates_bytes_(KernelFileNameSize) _Always_(_Post_z_)
         PSTR KernelFileName,
    _In_ SIZE_T KernelFileNameSize)
{
    PDESCRIPTION_HEADER Root;
    PDESCRIPTION_HEADER Madt;
    PFADT Fadt;
    PCSTR HalName;
    PCSTR KernelName;
    ULONG ProcessorCount;
    ULONG IoApicCount;

    if (!ConfigTree)
        return FALSE;

    Root = WinLdrpAcpiGetRootTable(ConfigTree);
    if (!Root)
    {
        TRACE("No usable ACPI root table, keeping '%s'\n", HalFileName);
        return FALSE;
    }

    Fadt = (PFADT)WinLdrpAcpiFindTable(Root, FADT_SIGNATURE);
    if (!Fadt)
    {
        WARN("ACPI firmware has no valid FADT, keeping '%s'\n", HalFileName);
        return FALSE;
    }

    /* An XSDT means an ACPI 2.0+ RSDP, otherwise trust the FADT revision */
    if ((Root->Signature != XSDT_SIGNATURE) &&
        (Fadt->Header.Revision < WLDR_FADT_REVISION_ACPI2))
    {
        WARN("ACPI 1.0 firmware (FADT revision %u), keeping '%s'\n",
             Fadt->Header.Revision, HalFileName);
        return FALSE;
    }

    HalName = "halacpi.dll";
    KernelName = NULL;

    if (CheckApic)
    {
        Madt = WinLdrpAcpiFindTable(Root, APIC_SIGNATURE);
        if (Madt)
        {
            WinLdrpAcpiCountApicUnits(Madt, &ProcessorCount, &IoApicCount);
            TRACE("MADT: %lu processor(s), %lu I/O APIC(s)\n", ProcessorCount, IoApicCount);

            if (IoApicCount != 0)
            {
                if (ProcessorCount > 1)
                {
                    HalName = "halmacpi.dll";
                    KernelName = "ntkrnlmp.exe";
                }
                else
                {
                    HalName = "halaacpi.dll";
                }
            }
        }
    }

    RtlStringCbCopyA(HalFileName, HalFileNameSize, HalName);
    if (KernelName)
        RtlStringCbCopyA(KernelFileName, KernelFileNameSize, KernelName);

    TRACE("ACPI 2.0+ firmware (FADT revision %u), selected '%s'\n",
          Fadt->Header.Revision, HalFileName);
    return TRUE;
}

/* EOF */
