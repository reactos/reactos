/*
 * PROJECT:     ReactOS Text-Mode Boot Video Driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 *              or MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     ReactOS Text-art Logo (UTF-8)
 * COPYRIGHT:   Copyright 2026 Hermès Bélusca-Maïto <hermes.belusca-maito@reactos.org>
 */

#pragma once

/* For reference, see https://int10h.org/oldschool-pc-fonts/fontlist/font?ibm_vga_8x16 */
#define REACTOS_LOGO_TXT \
    "\n" \
    "                                                          ▓░░▓        ░░░▓\n" \
    "   ▒░░░░▒▓                                       ▒     ▓▒▒▓  ▓▒▒▓    ▓░ ▓░▓\n" \
    "   ▒     ░▒   ▓▒▒▒▒▒▓    ▓▒▒▒▒▒▓ ▓   ▓▒▒▒▒▒▒▓  ▓▒░▒▒▓▒▓         ▓▒  ▓▒\n" \
    "   ▒     ░▒ ▓▒▒     ▒▒  ▒▒▓    ▓░▒  ▒▒▓    ▓▒▓  ▓░▓  ▓           ▓▓  ▓░░░▒\n" \
    "   ▒ ▓░░▒▓ ▓▒▒▓▒░░▒▓▒░▒▓▒       ▒▒  ▒            ░   ▓           ▓▓      ░▒\n" \
    "   ▒  ░▓   ▓▒▓         ▓▒       ▒▒  ▒            ░   ▒▓          ▓        ░▓\n" \
    "   ▒   ░▒▓  ▓▒▒    ▓▒▓  ▓▒▒▓  ▓▒░▒  ▓▒▒▓   ▓▒▓   ░    ▓▒▒     ▒▒▓   ▓▒▓  ░▓\n" \
    "   ▒    ▓░▓    ▒▒▒▒▒      ▓▒▒▒▒▓ ▓    ▓▒▒▒▒▓     ▒       ▓▒▒▒▒▓       ▒▒▒▓\n" \
    "\n"
//   0         1         2         3         4         5         6         7
//   01234567890123456789012345678901234567890123456789012345678901234567890123456789

static const USHORT ColorRunsPerLine[][2] =
{
    {BV_COLOR_WHITE , 53}, // "React"
    {BV_COLOR_YELLOW, 23}  // "OS"
};

/* EOF */
