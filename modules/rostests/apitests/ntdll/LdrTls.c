/*
 * PROJECT:     ReactOS API tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Test for Ldr thread-local storage support
 * COPYRIGHT:   Copyright 2024 Timo Kreuzer <timo.kreuzer@reactos.org>
 */

#include <apitest.h>
#include <threads.h>
#include <windows.h>

static thread_local INT tls_value = 42;
static thread_local INT tls_zero_init[10];

typedef INT* (WINAPI *PFN_GetTlsValue)(VOID);
static PFN_GetTlsValue GetTlsValue = NULL;
typedef VOID (WINAPI *PFN_GetTlsCallbackState)(PLONG, PBOOL, PINT);

static DWORD WINAPI ThreadFunc(LPVOID lpThreadParameter)
{
    ok_eq_int(tls_value, 42);
    tls_value = 49;
    ok_eq_int(tls_value, 49);

    for (int i = 0; i < 10; i++)
    {
        ok_eq_int(tls_zero_init[i], 0);
    }

    INT* pDllTlsValue = GetTlsValue();
    ok_eq_int(*pDllTlsValue, 1);
    *pDllTlsValue = 99;
    ok_eq_int(*pDllTlsValue, 99);

    return 0;
}

START_TEST(LdrTls)
{
    ok_eq_int(tls_value, 42);
    tls_value++;
    ok_eq_int(tls_value, 43);

    for (int i = 0; i < 10; i++)
    {
        ok_eq_int(tls_zero_init[i], 0);
        tls_zero_init[i] = i + 1;
    }

    HINSTANCE hDll = LoadLibraryA("ntdll_apitest_dll.dll");
    ok(hDll != NULL, "Failed to load ntdll_apitest_dll.dll");
    GetTlsValue = (PFN_GetTlsValue)GetProcAddress(hDll, "GetTlsValue");
    ok(GetTlsValue != NULL, "Failed to get address of GetTlsValue");
    INT* pDllTlsValue = GetTlsValue();

    ok_eq_int(*pDllTlsValue, 100);

    /* The dependency's TLS callback must be called before its DllMain */
    HMODULE hDll2 = GetModuleHandleA("ntdll_apitest_dll2.dll");
    PFN_GetTlsCallbackState GetTlsCallbackState =
        (PFN_GetTlsCallbackState)GetProcAddress(hDll2, "GetTlsCallbackState");
    ok(GetTlsCallbackState != NULL, "Failed to get address of GetTlsCallbackState\n");
    if (GetTlsCallbackState != NULL)
    {
        LONG AttachCount;
        BOOL BeforeDllMain;
        INT ValueInCallback;

        GetTlsCallbackState(&AttachCount, &BeforeDllMain, &ValueInCallback);
        ok_eq_long(AttachCount, 1L);
        ok_eq_int(BeforeDllMain, TRUE);
        ok_eq_int(ValueInCallback, 0);
    }

    *pDllTlsValue = 200;
    ok_eq_int(*pDllTlsValue, 200);

    HANDLE hThread = CreateThread(NULL, 0, ThreadFunc, NULL, 0, NULL);
    WaitForSingleObject(hThread, INFINITE);
    CloseHandle(hThread);
    ok_eq_int(tls_value, 43);
    ok_eq_int(*pDllTlsValue, 200);
}
