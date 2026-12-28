/*
 * PROJECT:     uACPI-NT
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Mirrors the firmware tables into HKLM\HARDWARE\ACPI
 * COPYRIGHT:   Copyright 2026 Justin Miller <justin.miller@reactos.org>
 */

#include <uacpint.h>
#include <uacpi/tables.h>
#include <uacpi/acpi.h>
#include <uacpi/kernel_api.h>
#include <debug.h>

/* SSDT, SSD1 to SSD9, then SSDA to SSDZ */
static const CHAR UacpiNtSsdtSuffixes[] = "T123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";

typedef struct _UACPINT_SSDT_MIRROR
{
    HANDLE RootKey;
    ULONG  Count;
} UACPINT_SSDT_MIRROR, *PUACPINT_SSDT_MIRROR;

static
NTSTATUS
NTAPI
UacpiNtCreateVolatileKey(
    _In_opt_ HANDLE ParentKey,
    _In_ PCWSTR KeyName,
    _Out_ PHANDLE Key)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    UNICODE_STRING Name;

    RtlInitUnicodeString(&Name, KeyName);
    InitializeObjectAttributes(&ObjectAttributes,
                               &Name,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               ParentKey,
                               NULL);
    return ZwCreateKey(Key,
                       KEY_WRITE,
                       &ObjectAttributes,
                       0,
                       NULL,
                       REG_OPTION_VOLATILE,
                       NULL);
}

/* OEM fields are padded with spaces or NULs, spaces become '_' in the key name */
static
VOID
NTAPI
UacpiNtOemFieldToKeyName(
    _In_reads_(FieldLength) const uacpi_char *Field,
    _In_ ULONG FieldLength,
    _Out_writes_z_(FieldLength + 1) PWCHAR KeyName)
{
    ULONG Index;

    for (Index = 0; Index < FieldLength && Field[Index] != ANSI_NULL; Index++)
        KeyName[Index] = (Field[Index] == ' ') ? L'_' : (UCHAR)Field[Index];

    KeyName[Index] = UNICODE_NULL;
}

/**
 * @brief Stores a table under <KeyName>\<OEM ID>\<OEM table ID>\<OEM revision>.
 *
 * The FACS has no OEM fields, so it goes right under its own key.
 */
static
VOID
NTAPI
UacpiNtMirrorTable(
    _In_ HANDLE RootKey,
    _In_ PCWSTR KeyName,
    _In_ const struct acpi_sdt_hdr *Table)
{
    UNICODE_STRING ValueName = RTL_CONSTANT_STRING(L"00000000");
    WCHAR OemId[sizeof(Table->oemid) + 1];
    WCHAR OemTableId[sizeof(Table->oem_table_id) + 1];
    WCHAR OemRevision[9];
    PCWSTR Path[4];
    HANDLE ParentKey, Key;
    ULONG Count = 0, Index;
    NTSTATUS Status;

    Path[Count++] = KeyName;

    if (!RtlEqualMemory(Table->signature, ACPI_FACS_SIGNATURE, sizeof(Table->signature)))
    {
        UacpiNtOemFieldToKeyName(Table->oemid, sizeof(Table->oemid), OemId);
        UacpiNtOemFieldToKeyName(Table->oem_table_id, sizeof(Table->oem_table_id), OemTableId);
        RtlStringCbPrintfW(OemRevision, sizeof(OemRevision), L"%08x", Table->oem_revision);

        /* A blank field cannot name a key */
        if (OemId[0] != UNICODE_NULL)
            Path[Count++] = OemId;
        if (OemTableId[0] != UNICODE_NULL)
            Path[Count++] = OemTableId;
        Path[Count++] = OemRevision;
    }

    ParentKey = RootKey;
    for (Index = 0; Index < Count; Index++)
    {
        Status = UacpiNtCreateVolatileKey(ParentKey, Path[Index], &Key);
        if (ParentKey != RootKey)
            ZwClose(ParentKey);

        if (!NT_SUCCESS(Status))
        {
            DPRINT1("uACPI-NT: no registry key for table %S 0x%lx\n", KeyName, Status);
            return;
        }
        ParentKey = Key;
    }

    Status = ZwSetValueKey(Key, &ValueName, 0, REG_BINARY, (PVOID)Table, Table->length);
    if (!NT_SUCCESS(Status))
        DPRINT1("uACPI-NT: table %S not written to the registry 0x%lx\n", KeyName, Status);

    ZwClose(Key);
}

static
VOID
NTAPI
UacpiNtMirrorTableBySignature(
    _In_ HANDLE RootKey,
    _In_ PCWSTR KeyName,
    _In_z_ const uacpi_char *Signature)
{
    uacpi_table Table;

    if (uacpi_unlikely_error(uacpi_table_find_by_signature(Signature, &Table)))
        return;

    UacpiNtMirrorTable(RootKey, KeyName, Table.hdr);
    uacpi_table_unref(&Table);
}

static
uacpi_iteration_decision
UacpiNtMirrorSsdt(
    _In_ uacpi_handle User,
    _In_ uacpi_table_info *TableInfo)
{
    PUACPINT_SSDT_MIRROR Mirror = User;
    WCHAR KeyName[] = L"SSD?";
    uacpi_table Table;

    if (!RtlEqualMemory(TableInfo->signature, ACPI_SSDT_SIGNATURE, sizeof(TableInfo->signature)))
        return UACPI_ITERATION_DECISION_CONTINUE;

    if (Mirror->Count >= RTL_NUMBER_OF(UacpiNtSsdtSuffixes) - 1)
        return UACPI_ITERATION_DECISION_BREAK;

    if (uacpi_unlikely_error(uacpi_table_get_by_index(TableInfo->idx, &Table)))
        return UACPI_ITERATION_DECISION_CONTINUE;

    KeyName[3] = UacpiNtSsdtSuffixes[Mirror->Count++];
    UacpiNtMirrorTable(Mirror->RootKey, KeyName, Table.hdr);
    uacpi_table_unref(&Table);
    return UACPI_ITERATION_DECISION_CONTINUE;
}

/* uACPI does not keep the root table. An XSDT is stored under the RSDT key as well. */
static
VOID
NTAPI
UacpiNtMirrorRootTable(
    _In_ HANDLE RootKey)
{
    struct acpi_sdt_hdr *Table;
    struct acpi_rsdp *Rsdp;
    uacpi_phys_addr Address;
    ULONG Length;

    if (uacpi_unlikely_error(uacpi_kernel_get_rsdp(&Address)))
        return;

    Rsdp = uacpi_kernel_map(Address, sizeof(*Rsdp));
    if (Rsdp == UACPI_MAP_FAILED)
        return;

    if (Rsdp->revision > 1 && Rsdp->xsdt_addr)
        Address = (uacpi_phys_addr)Rsdp->xsdt_addr;
    else
        Address = Rsdp->rsdt_addr;
    uacpi_kernel_unmap(Rsdp, sizeof(*Rsdp));

    if (!Address)
        return;

    Table = uacpi_kernel_map(Address, sizeof(*Table));
    if (Table == UACPI_MAP_FAILED)
        return;
    Length = Table->length;
    uacpi_kernel_unmap(Table, sizeof(*Table));

    if (Length < sizeof(*Table))
        return;

    Table = uacpi_kernel_map(Address, Length);
    if (Table == UACPI_MAP_FAILED)
        return;

    UacpiNtMirrorTable(RootKey, L"RSDT", Table);
    uacpi_kernel_unmap(Table, Length);
}

/**
 * @brief Writes the DSDT, FACS, FADT, RSDT and every SSDT to HKLM\HARDWARE\ACPI.
 */
VOID
NTAPI
UacpiNtMirrorTablesToRegistry(VOID)
{
    UACPINT_SSDT_MIRROR Mirror;
    NTSTATUS Status;

    PAGED_CODE();

    Mirror.Count = 0;
    Status = UacpiNtCreateVolatileKey(NULL,
                                      L"\\Registry\\Machine\\HARDWARE\\ACPI",
                                      &Mirror.RootKey);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("uACPI-NT: HARDWARE\\ACPI not created 0x%lx\n", Status);
        return;
    }

    UacpiNtMirrorTableBySignature(Mirror.RootKey, L"DSDT", ACPI_DSDT_SIGNATURE);
    UacpiNtMirrorTableBySignature(Mirror.RootKey, L"FACS", ACPI_FACS_SIGNATURE);
    UacpiNtMirrorTableBySignature(Mirror.RootKey, L"FADT", ACPI_FADT_SIGNATURE);
    UacpiNtMirrorRootTable(Mirror.RootKey);
    uacpi_for_each_table(UacpiNtMirrorSsdt, &Mirror);

    ZwClose(Mirror.RootKey);
}
