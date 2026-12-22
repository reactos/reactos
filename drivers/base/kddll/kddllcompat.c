/*
 * PROJECT:     ReactOS Kernel Debugger Transport DLL
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 *              or MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     NT 6.2+ forward-compatible entry-points
 * COPYRIGHT:   Copyright 2026 Hermès Bélusca-Maïto <hermes.belusca-maito@reactos.org>
 *
 * REFERENCES:  https://reactos.org/wiki/Techwiki:Kd
 */

#ifndef UNIMPLEMENTED
#define UNIMPLEMENTED
#endif

/* FUNCTIONS ******************************************************************/

#if (NTDDI_VERSION >= NTDDI_WIN8) || defined(__REACTOS__)

VOID
NTAPI
PoSetHiberRange(
    _In_opt_ PVOID HiberContext,
    _In_ ULONG Flags,
    _In_ PVOID StartPage,
    _In_ ULONG_PTR Length,
    _In_ ULONG PageTag);

/**
 * @brief
 * Marks the KD DLL code memory area so that it can be properly
 * handled during hibernation and resume from hibernation.
 *
 * @param[in]   Context
 * Optional KD context (only on Windows 10 and later). Currently unused.
 *
 * @return  None
 *
 * @see
 * https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/how-to-develop-kdnet-extensibility-modules#kdsethibernaterange
 **/
VOID
NTAPI
KdSetHiberRange(
#if (NTDDI_VERSION >= NTDDI_WIN10) || defined(__REACTOS__)
    _Inout_opt_ PKD_CONTEXT Context
#endif
)
{
#if (NTDDI_VERSION >= NTDDI_WIN10) || defined(__REACTOS__)
    UNREFERENCED_PARAMETER(Context);
#endif
    PoSetHiberRange(NULL, 0x10000, KdSetHiberRange, 0, 'lDdK');
}

#endif // (NTDDI_VERSION >= NTDDI_WIN8) || __REACTOS__

#if (NTDDI_VERSION >= NTDDI_WIN10) || defined(__REACTOS__)

NTSTATUS
NTAPI
KdD0Transition(VOID);

NTSTATUS
NTAPI
KdD3Transition(VOID);

/**
 * @brief
 * Changes the debug port device power state during power state transitions.
 *
 * Called whenever a module (kernel, HAL, ...) invokes the kernel-exported
 * KdPowerTransition(DEVICE_POWER_STATE) routine.
 *
 * @param[in]   State
 * Contains in the lower byte the new debug port device power state
 * (a value from the @p DEVICE_POWER_STATE enumeration):
 * - PowerDeviceD0: when the debug port device should be powered on;
 * - PowerDeviceD3: when the debug port device should be powered off.
 *
 * @param[in]   Context
 * Optional KD context. Currently unused.
 *
 * @return
 * - STATUS_SUCCESS if the power transition has been handled,
 *   or a failure code if an error happened.
 * - STATUS_INVALID_PARAMETER if @p State isn't one of the supported values.
 **/
NTSTATUS
NTAPI
KdPower(
    _In_ ULONG State,
    _Inout_opt_ PKD_CONTEXT Context)
{
    UNREFERENCED_PARAMETER(Context);

    switch (State & 0x0F)
    {
    case PowerDeviceD0:
        return KdD0Transition();
    case PowerDeviceD3:
        return KdD3Transition();
    default:
        /* Windows doesn't invoke this routine with any other power transitions */
        return STATUS_INVALID_PARAMETER;
    }
}


NTSTATUS
NTAPI
KdDebuggerInitialize0(
    _In_opt_ PLOADER_PARAMETER_BLOCK LoaderBlock);

NTSTATUS
NTAPI
KdDebuggerInitialize1(
    _In_opt_ PLOADER_PARAMETER_BLOCK LoaderBlock);

/**
 * @brief
 * Performs initialization of the KD transport DLL.
 *
 * @param[in]   Phase
 * The initialization phase.
 *
 * - Phase 0: Invoked with @p Buffer pointing to the kernel LoaderBlock.
 *   Corresponds to KdDebuggerInitialize0(LoaderBlock), invoked whenever
 *   the kernel debugger is initialized by nt!KdInitSystem().
 *
 * - Phase 1: Invoked with @p Buffer pointing to the kernel LoaderBlock.
 *   Corresponds to KdDebuggerInitialize1(LoaderBlock), invoked early during
 *   kernel executive phase 1 initialization by nt!Phase1InitializationDiscard().
 *
 * - Phase 2: Invoked with @p Buffer == NULL before any kernel-mode driver
 *   is loaded, by nt!IoInitSystemPreDrivers() (from nt!IoInitSystem()).
 *
 * - Phase 3: Invoked by nt!NtSetSystemInformation(InfoClass, ...) with
 *   InfoClass == SystemVmGenerationCountInformation (0xA1), and @p Buffer
 *   pointing to a ULONGLONG buffer retrieving data.
 *
 * - Phase 4: Invoked with both @p Buffer and @p Context == NULL when
 *   resuming from ACPI S3 sleep, by nt!HalpAcpiPostSleep().
 *
 * @param[in]   Buffer
 * Points to a phase-specific data buffer.
 * - On phases 0 and 1, points to the kernel LoaderBlock.
 * - On phases 2 and 4, is NULL.
 * - On phase 3, points to a ULONGLONG buffer retrieving data.
 *
 * @param[in]   Context
 * Optional KD context. Currently unused.
 *
 * @return
 * - STATUS_SUCCESS if the initialization has succeeded,
 *   or a failure code if an error happened.
 * - STATUS_INVALID_PARAMETER if @p Phase isn't one of the supported values.
 **/
NTSTATUS
NTAPI
KdInitialize(
    _In_ ULONG Phase,
    _Inout_opt_ PVOID Buffer,
    _Inout_opt_ PKD_CONTEXT Context)
{
    UNREFERENCED_PARAMETER(Context);

    switch (Phase)
    {
    case 0:
        return KdDebuggerInitialize0((PLOADER_PARAMETER_BLOCK)Buffer);
    case 1:
        return KdDebuggerInitialize1((PLOADER_PARAMETER_BLOCK)Buffer);
    case 2: case 3: case 4:
        /* Not currently implemented in ReactOS */
        UNIMPLEMENTED;
        return STATUS_NOT_IMPLEMENTED;
    default:
        /* Windows doesn't invoke this routine at any other phases */
        return STATUS_INVALID_PARAMETER;
    }
}

#endif // (NTDDI_VERSION >= NTDDI_WIN10) || __REACTOS__

/* EOF */
