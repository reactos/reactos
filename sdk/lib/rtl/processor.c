/*
 * PROJECT:     ReactOS runtime library (RTL)
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Implementation of processor related routines
 * COPYRIGHT:   Copyright 2026 Timo Kreuzer <timo.kreuzer@reactos.org>
 */

/* INCLUDES *****************************************************************/

#include <rtl.h>

#define NDEBUG
#include <debug.h>

/* FUNCTIONS *****************************************************************/


BOOLEAN
NTAPI
RtlIsProcessorFeaturePresent(
    _In_ ULONG ProcessorFeature)
{
    if (ProcessorFeature >= RTL_NUMBER_OF(SharedUserData->ProcessorFeatures))
    {
        return FALSE;
    }

    return SharedUserData->ProcessorFeatures[ProcessorFeature] != 0;
}

ULONG
NTAPI
RtlGetCurrentProcessorNumber(
    VOID)
{
    return NtGetCurrentProcessorNumber();
}

VOID
NTAPI
RtlGetCurrentProcessorNumberEx(
    _Out_ PPROCESSOR_NUMBER ProcessorNumber)
{
    NtGetCurrentProcessorNumberEx(ProcessorNumber);
}

BOOL
WINAPI
RtlQueryUnbiasedInterruptTime(ULONGLONG *Time)
{
    if (Time == NULL)
    {
        RtlSetLastWin32ErrorAndNtStatusFromNtStatus(STATUS_INVALID_PARAMETER);
        return FALSE;
    }

    const volatile KSYSTEM_TIME *InterruptTime = &SharedUserData->InterruptTime;
    ULONG High, Low;

    // Read High1Time and LowPart until High2Time matches High1Time for atomicity
    do
    {
        High = InterruptTime->High1Time;
        Low  = InterruptTime->LowPart;
    }
    while (High != InterruptTime->High2Time);

    *Time = ((ULONGLONG)High << 32) | Low;
    return TRUE;
}
