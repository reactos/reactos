/*
 * PROJECT:     ReactOS API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Schannel security interface and client shutdown
 * COPYRIGHT:   Copyright 2026 Samuel Serapion <samcharly@hotmail.com>
 */

#define SECURITY_WIN32
#include <apitest.h>
#include <security.h>
#include <schannel.h>

static void
TestShutdown(PSecurityFunctionTableA Table)
{
    SCHANNEL_CRED Settings = {0};
    CredHandle Credential;
    CtxtHandle Context;
    TimeStamp Expiry;
    ULONG Attributes, Shutdown = SCHANNEL_SHUTDOWN;
    ULONG Flags = ISC_REQ_CONFIDENTIALITY | ISC_REQ_STREAM | ISC_REQ_ALLOCATE_MEMORY;
    SecBuffer Token = {0, SECBUFFER_TOKEN, NULL};
    SecBufferDesc Output = {SECBUFFER_VERSION, 1, &Token};
    SecBuffer Control = {sizeof(Shutdown), SECBUFFER_TOKEN, &Shutdown};
    SecBufferDesc Input = {SECBUFFER_VERSION, 1, &Control};
    SECURITY_STATUS Status;

    Settings.dwVersion = SCHANNEL_CRED_VERSION;
    Settings.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION;
    Status = Table->AcquireCredentialsHandleA(NULL, UNISP_NAME_A, SECPKG_CRED_OUTBOUND,
                                              NULL, &Settings, NULL, NULL, &Credential, &Expiry);
    ok_hex(Status, SEC_E_OK);
    if (Status != SEC_E_OK)
        return;

    Status = Table->InitializeSecurityContextA(&Credential, NULL, NULL, Flags, 0,
                                                SECURITY_NATIVE_DREP, NULL, 0, &Context,
                                                &Output, &Attributes, &Expiry);
    ok_hex(Status, SEC_I_CONTINUE_NEEDED);
    if (Token.pvBuffer)
        Table->FreeContextBuffer(Token.pvBuffer);
    if (Status == SEC_I_CONTINUE_NEEDED || Status == SEC_E_OK)
    {
        Status = Table->ApplyControlToken(&Context, &Input);
        ok_hex(Status, SEC_E_OK);
        if (Status == SEC_E_OK && GetNTVersion() == 0x502)
        {
            /* Server 2003 has no closure token before the peer has responded. */
            Token.cbBuffer = 0;
            Token.pvBuffer = NULL;
            Token.BufferType = SECBUFFER_TOKEN;
            Status = Table->InitializeSecurityContextA(&Credential, &Context, NULL, Flags, 0,
                                                        SECURITY_NATIVE_DREP, NULL, 0, &Context,
                                                        &Output, &Attributes, &Expiry);
            ok_hex(Status, SEC_E_INCOMPLETE_MESSAGE);
            ok_long(Token.cbBuffer, 0);
            if (Token.pvBuffer)
                Table->FreeContextBuffer(Token.pvBuffer);
        }
        Table->DeleteSecurityContext(&Context);
    }
    Table->FreeCredentialsHandle(&Credential);
}

START_TEST(InitSecurityInterface)
{
    HMODULE Module = LoadLibraryW(L"schannel.dll");
    INIT_SECURITY_INTERFACE_A InitA;
    INIT_SECURITY_INTERFACE_W InitW;
    PSecurityFunctionTableA A;
    PSecurityFunctionTableW W;

    ok(Module != NULL, "Cannot load schannel.dll, error %lu\n", GetLastError());
    if (!Module)
        return;

    InitA = (INIT_SECURITY_INTERFACE_A)GetProcAddress(Module, SECURITY_ENTRYPOINT_ANSIA);
    InitW = (INIT_SECURITY_INTERFACE_W)GetProcAddress(Module, SECURITY_ENTRYPOINT_ANSIW);
    A = InitA ? InitA() : NULL;
    W = InitW ? InitW() : NULL;
    ok(A != NULL, "Missing ANSI function table\n");
    ok(W != NULL, "Missing Unicode function table\n");
    if (A)
    {
        ok(A->AcceptSecurityContext != NULL, "Missing ANSI AcceptSecurityContext\n");
        ok(A->ApplyControlToken != NULL, "Missing ANSI ApplyControlToken\n");
        ok(A->AcquireCredentialsHandleA != NULL, "Missing ANSI AcquireCredentialsHandleA\n");
        ok(A->InitializeSecurityContextA != NULL, "Missing ANSI InitializeSecurityContextA\n");
        ok(A->DeleteSecurityContext != NULL, "Missing ANSI DeleteSecurityContext\n");
        ok(A->FreeCredentialsHandle != NULL, "Missing ANSI FreeCredentialsHandle\n");
        ok(A->FreeContextBuffer != NULL, "Missing ANSI FreeContextBuffer\n");
        if (A->ApplyControlToken && A->AcquireCredentialsHandleA &&
            A->InitializeSecurityContextA && A->DeleteSecurityContext &&
            A->FreeCredentialsHandle && A->FreeContextBuffer)
            TestShutdown(A);
    }
    if (W)
    {
        ok(W->AcceptSecurityContext != NULL, "Missing Unicode AcceptSecurityContext\n");
        ok(W->ApplyControlToken != NULL, "Missing Unicode ApplyControlToken\n");
    }
    FreeLibrary(Module);
}
