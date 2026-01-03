/*
 * PROJECT:     ReactOS Text-Mode Boot Video Driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 *              or MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     String padding macros
 * COPYRIGHT:   Copyright 2026 Hermès Bélusca-Maïto <hermes.belusca-maito@reactos.org>
 */

#pragma once

#define CONST_STR_LEN(x) (sizeof(x)/sizeof(x[0]) - 1) // '-1' for NUL-terminator

#define __SPACES_0  ""
#define __SPACES_1  " "
#define __SPACES_2  "  "
#define __SPACES_3  "   "
#define __SPACES_4  "    "
#define __SPACES_5  "     "
#define __SPACES_6  "      "
#define __SPACES_7  "       "
#define __SPACES_8  "        "
#define __SPACES_9  "         "
#define __SPACES_10 "          "
#define __SPACES_11 "           "
#define __SPACES_12 "            "
#define __SPACES_13 "             "
#define __SPACES_14 "              "
#define __SPACES_15 "               "
#define __SPACES_16 "                "
#define __SPACES_17 "                 "
#define __SPACES_18 "                  "
#define __SPACES_19 "                   "
#define __SPACES_20 "                    "
#define __SPACES_21 "                     "
#define __SPACES_22 "                      "
#define __SPACES_23 "                       "
#define __SPACES_24 "                        "
#define __SPACES_25 "                         "
#define __SPACES_26 "                          "
#define __SPACES_27 "                           "
#define __SPACES_28 "                            "
#define __SPACES_29 "                             "
#define __SPACES_30 "                              "
#define __SPACES_31 "                               "
#define __SPACES_32 "                                "
#define __SPACES_33 "                                 "
#define __SPACES_34 "                                  "
#define __SPACES_35 "                                   "
#define __SPACES_36 "                                    "
#define __SPACES_37 "                                     "
#define __SPACES_38 "                                      "
#define __SPACES_39 "                                       "
#define __SPACES_40 "                                        "

/**
 * @brief
 * Trick for padding a string constant literal at compile-time.
 * Adapted and generalized from: https://stackoverflow.com/a/55283814
 *
 * @remark
 * str must be a string constant and len <= 40 + strlen(str).
 **/
#define __COUNT_PAD(PAD_MACRO, len, count, str) \
    (PAD_MACRO( 0, len, count, str) PAD_MACRO( 1, len, count, str) \
     PAD_MACRO( 2, len, count, str) PAD_MACRO( 3, len, count, str) \
     PAD_MACRO( 4, len, count, str) PAD_MACRO( 5, len, count, str) \
     PAD_MACRO( 6, len, count, str) PAD_MACRO( 7, len, count, str) \
     PAD_MACRO( 8, len, count, str) PAD_MACRO( 9, len, count, str) \
     PAD_MACRO(10, len, count, str) PAD_MACRO(11, len, count, str) \
     PAD_MACRO(12, len, count, str) PAD_MACRO(13, len, count, str) \
     PAD_MACRO(14, len, count, str) PAD_MACRO(15, len, count, str) \
     PAD_MACRO(16, len, count, str) PAD_MACRO(17, len, count, str) \
     PAD_MACRO(18, len, count, str) PAD_MACRO(19, len, count, str) \
     PAD_MACRO(20, len, count, str) PAD_MACRO(21, len, count, str) \
     PAD_MACRO(22, len, count, str) PAD_MACRO(23, len, count, str) \
     PAD_MACRO(24, len, count, str) PAD_MACRO(25, len, count, str) \
     PAD_MACRO(26, len, count, str) PAD_MACRO(27, len, count, str) \
     PAD_MACRO(28, len, count, str) PAD_MACRO(29, len, count, str) \
     PAD_MACRO(30, len, count, str) PAD_MACRO(31, len, count, str) \
     PAD_MACRO(32, len, count, str) PAD_MACRO(33, len, count, str) \
     PAD_MACRO(34, len, count, str) PAD_MACRO(35, len, count, str) \
     PAD_MACRO(36, len, count, str) PAD_MACRO(37, len, count, str) \
     PAD_MACRO(38, len, count, str) PAD_MACRO(39, len, count, str) \
     PAD_MACRO##_END(40, len, count, str))

/**
 * @brief
 * Inserts N spaces to the left of str so as to
 * maintain a minimum of len == count + N characters.
 **/
#define __LEFT_PAD(N, len, count, str) \
    (len) <= count + N ? __SPACES_##N str :
#define __LEFT_PAD_END(N, len, count, str) \
    __SPACES_##N str

#define __CENTER_PAD(N, len, count, str) \
    (len) <= count + 2 * N ? __SPACES_##N str :
#define __CENTER_PAD_END(N, len, count, str) \
    __SPACES_##N str

/**
 * @brief
 * Pads the string with spaces on the left so as to
 * maintain a minimum of len characters.
 **/
#define COUNT_LEFT_PAD(len, count, str)     __COUNT_PAD(__LEFT_PAD, len, count, str)
#define STR_LEFT_PAD(len, str, ...)         COUNT_LEFT_PAD(len, CONST_STR_LEN(str), str __VA_ARGS__)

/**
 * @brief
 * Pads the string with spaces on the left so as to
 * ensure the string is centered within len characters.
 **/
#define COUNT_CENTER_PAD(len, count, str)   __COUNT_PAD(__CENTER_PAD, len, count, str)
#define STR_CENTER(len, str, ...)           COUNT_CENTER_PAD(len, CONST_STR_LEN(str) + 1, str __VA_ARGS__)

/* EOF */
