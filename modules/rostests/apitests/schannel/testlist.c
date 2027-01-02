/*
 * PROJECT:     ReactOS API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Schannel API test registration
 * COPYRIGHT:   Copyright 2026 Samuel Serapion <samcharly@hotmail.com>
 */

#define STANDALONE
#include <apitest.h>

extern void func_InitSecurityInterface(void);

const struct test winetest_testlist[] =
{
    { "InitSecurityInterface", func_InitSecurityInterface },
    { 0, 0 }
};
