/*
 * PROJECT:     ReactOS SDK
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Definitions for C11 thread management
 * COPYRIGHT:   Copyright 2026 Timo Kreuzer <timo.kreuzer@reactos.org>
 */

#pragma once

#define _THREADS_H

#include <vcruntime.h>

#if defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 201112L)
    /* C11 or later */
    #define thread_local _Thread_local
#else
    /* C11 not available, use compiler-specific thread-local storage */
    #if defined(_MSC_VER)
        #define thread_local __declspec(thread)
    #elif defined(__GNUC__) || defined(__clang__)
        #define thread_local __thread
    #else
        #error "Thread-local storage not supported on this compiler"
    #endif
#endif

_CRT_BEGIN_C_HEADER

// TODO: function declarations

_CRT_END_C_HEADER
