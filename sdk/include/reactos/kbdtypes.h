/*
 * PROJECT:     ReactOS header files
 * LICENSE:     LGPL-2.0-or-later (https://spdx.org/licenses/LGPL-2.0-or-later)
 * PURPOSE:     Keyboard types and sub-types
 * COPYRIGHT:   Copyright 2026 Katayama Hirofumi MZ (katayama.hirofumi.mz@gmail.com)
 */

#pragma once

/* KBDTABLE_DESC.dwType and KEYBOARD_ID.Type */
#define KBD_TYPE_IBM_ENHANCED 4
#define KBD_TYPE_JAPANESE     7
#define KBD_TYPE_KOREAN       8

/* KBDTABLE_DESC.dwSubType */
#define KBD_SUBTYPE_ENGLISH_101  0
#define KBD_SUBTYPE_JAPANESE_106 2
#define KBD_SUBTYPE_KOREAN_103   6
#define KBD_SUBTYPE_JAPANESE_NEC 0x0d02

/* KEYBOARD_ID.Subtype */
#define KBD_SUBTYPE_OEM_NEC   0x0d
