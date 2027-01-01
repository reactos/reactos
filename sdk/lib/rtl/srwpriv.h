/*
 * PROJECT:     ReactOS System Libraries
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Private SRW lock layout shared with RtlSrwLock tests
 * COPYRIGHT:   Copyright 2026 Gleb Surikov <glebs.surikovs@gmail.com>
 */

#pragma once

/*
 * Once the other RTL synchronization primitives are reworked (condition variables and
 * address-based waits), we could move the common definitions to a shared syncp.h header.
 */

#define RTL_SRWLOCK_LOCKED          ((ULONG_PTR)1 << 0)
#define RTL_SRWLOCK_WAITING         ((ULONG_PTR)1 << 1)
#define RTL_SRWLOCK_WAKING          ((ULONG_PTR)1 << 2)
#define RTL_SRWLOCK_MULTIPLE_SHARED ((ULONG_PTR)1 << 3)
#define RTL_SRWLOCK_MASK            ((ULONG_PTR)0xf)
#define RTL_SRWLOCK_SHARE_INC       ((ULONG_PTR)1 << 4)

#define RTL_SRWLOCK_FLAGS_EXCLUSIVE (1L << 0)
#define RTL_SRWLOCK_FLAGS_WAIT_V    1
#define RTL_SRWLOCK_FLAGS_WAIT      (1L << RTL_SRWLOCK_FLAGS_WAIT_V)

typedef struct _RTL_SRWLOCK_INTERNAL
{
    union
    {
        struct
        {
            ULONG_PTR Locked : 1;
            ULONG_PTR Waiting : 1;
            ULONG_PTR Waking : 1;
            ULONG_PTR MultipleShared : 1;
            ULONG_PTR Shared : sizeof(ULONG_PTR) * 8 - 4;
        };
        ULONG_PTR Value;
        PVOID Ptr;
    };
} RTL_SRWLOCK_INTERNAL, *PRTL_SRWLOCK_INTERNAL;

typedef struct DECLSPEC_ALIGN(16) _RTL_SRWLOCK_WAIT_BLOCK
{
    struct _RTL_SRWLOCK_WAIT_BLOCK *Next;
    struct _RTL_SRWLOCK_WAIT_BLOCK *Last;
    struct _RTL_SRWLOCK_WAIT_BLOCK *Previous;
    volatile LONG_PTR ShareCount;
    volatile LONG Flags;
} RTL_SRWLOCK_WAIT_BLOCK, *PRTL_SRWLOCK_WAIT_BLOCK;

C_ASSERT(sizeof(RTL_SRWLOCK) == sizeof(ULONG_PTR));
C_ASSERT(sizeof(RTL_SRWLOCK_INTERNAL) == sizeof(RTL_SRWLOCK));
C_ASSERT(TYPE_ALIGNMENT(RTL_SRWLOCK_WAIT_BLOCK) >= 16);
