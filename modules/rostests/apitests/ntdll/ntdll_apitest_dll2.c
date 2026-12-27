/*
 * PROJECT:     ReactOS API tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Test for floating point conversion
 * COPYRIGHT:   Copyright 2024 Timo Kreuzer <timo.kreuzer@reactos.org>
 */

#include <apitest.h>
#include <threads.h>
#include <windows.h>

static thread_local INT TlsValue = 0;

__declspec(dllexport)
INT*
WINAPI
GetTlsValue2(VOID)
{
    return &TlsValue;
}

static LONG TlsCallbackAttachCount = 0;
static BOOL DllMainAttached = FALSE;
static BOOL TlsCallbackBeforeDllMain = FALSE;
static INT TlsValueInCallback = -1;

static
VOID
NTAPI
TlsCallback(PVOID DllHandle, DWORD Reason, PVOID Reserved)
{
    if (Reason == DLL_PROCESS_ATTACH)
    {
        TlsCallbackAttachCount++;
        TlsCallbackBeforeDllMain = !DllMainAttached;
        TlsValueInCallback = TlsValue;
    }
}

/* Add the callback to the array referenced by the TLS directory */
#ifdef _MSC_VER
#pragma section(".CRT$XLB", long, read)
__declspec(allocate(".CRT$XLB"))
#else
__attribute__((section(".CRT$XLB"), used))
#endif
const PIMAGE_TLS_CALLBACK TlsCallbackEntry = TlsCallback;

__declspec(dllexport)
VOID
WINAPI
GetTlsCallbackState(PLONG AttachCount, PBOOL BeforeDllMain, PINT ValueInCallback)
{
    *AttachCount = TlsCallbackAttachCount;
    *BeforeDllMain = TlsCallbackBeforeDllMain;
    *ValueInCallback = TlsValueInCallback;
}

BOOL
WINAPI
DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved)
{
    switch (fdwReason)
    {
        case DLL_PROCESS_ATTACH:
            DllMainAttached = TRUE;
            TlsValue += 100;
            break;
        case DLL_THREAD_ATTACH:
            TlsValue += 1;
            break;
        case DLL_THREAD_DETACH:
            TlsValue -= 1;
            break;
        case DLL_PROCESS_DETACH:
            TlsValue -= 100;
            break;
    }
    return TRUE;
}
