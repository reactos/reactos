/*
 * PROJECT:     ReactOS Text-Mode Boot Video Driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 *              or MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Text-Mode ReactOS Logo
 * COPYRIGHT:   Copyright 2026 Hermès Bélusca-Maïto <hermes.belusca-maito@reactos.org>
 */

#include "roslogo_ANSI.inc"
#include <reactos/buildno.h>
#include <reactos/version.h>

#include "strpad.h"

/* PUBLIC FUNCTIONS **********************************************************/

#define _STRINGIZE(x) #x
#define STRINGIZE(x) _STRINGIZE(x)

/* Like KERNEL_VERSION_STR (see version.cmake, buildno.h.cmake),
 * but without the "-dev" (KERNEL_VERSION_BUILD_TYPE) suffix. */
#define KERNEL_VERSION_STR_NO_BUILD_TYPE \
    STRINGIZE(KERNEL_VERSION_MAJOR) "." STRINGIZE(KERNEL_VERSION_MINOR) "." STRINGIZE(KERNEL_VERSION_PATCH_LEVEL) // "-" WINARCH

#define REACTOS_KERNEL_VERSION_STR  "ReactOS " KERNEL_VERSION_STR // KERNEL_VERSION_STR_NO_BUILD_TYPE

/* See CHAR NtBuildLab[] in ntoskrnl/ex/init.c */
#define NT_BUILD_LAB    KERNEL_VERSION_BUILD_STR "." REACTOS_COMPILER_NAME "_" REACTOS_COMPILER_VERSION

/**
 * @brief   Display the ReactOS logo: hardcoded banner and version.
 **/
VOID
DisplayReactOSLogo(
#ifdef ENHANCED_UI
    _In_ BOOLEAN SosEnabled
#else
    VOID
#endif
)
{
    /* MinWin txtbootvid example: "7758.0.amd64chk.winmain  Jun  4 2010  15:43:21" */
    static const CHAR build_banner[] = "Build " NT_BUILD_LAB "\n\n"; // " (Commit " KERNEL_VERSION_COMMIT_HASH ")\n\n";
    static const CHAR blankline[] = __SPACES_40;
#define BUILD_BANNER_LEN    (CONST_STR_LEN(build_banner) - 2) // '-2' for two '\n'
#define BLANKLINE_LEN       CONST_STR_LEN(blankline)
    C_ASSERT(BUILD_BANNER_LEN <= TEXT_WIDTH);
    C_ASSERT(BLANKLINE_LEN >= TEXT_WIDTH / 2);

    /* Display the hardcoded ReactOS banner */
#ifndef ENHANCED_UI
    VidDisplayString("\n"
                     REACTOS_LOGO_TXT
                     "\n");
#else // ENHANCED_UI
    /* Set the default text color to white for the banner */
    /*UCHAR PrevColor =*/ VidSetTextColor(BV_COLOR_WHITE);
    if (!SosEnabled)
        VidDisplayString("\n");
    DisplayColorLogo(REACTOS_LOGO_TXT
                     "\n",
                     ColorRunsPerLine, RTL_NUMBER_OF(ColorRunsPerLine));
    /* Display the ReactOS version only in non-SOS mode */
    if (!SosEnabled)
    {
#endif // !ENHANCED_UI
        /* Display the version with its first line centered */
        VidDisplayString(STR_CENTER(TEXT_WIDTH, REACTOS_KERNEL_VERSION_STR, "\n"
                         "                      Copyright 1996-" COPYRIGHT_YEAR " ReactOS Project\n\n"));
        /* Display the centered build banner */
        VidDisplayString(blankline + (BLANKLINE_LEN - (TEXT_WIDTH - BUILD_BANNER_LEN) / 2));
        VidDisplayString(build_banner);
#ifdef ENHANCED_UI
    }
    /* Restore the default text color -- use one that is closest
     * to default light gray with the ReactOS logo palette */
    VidSetTextColor(/*PrevColor*/BV_COLOR_LIGHT_BLUE);
#endif
#undef BUILD_BANNER_LEN
#undef BLANKLINE_LEN
}

/* EOF */
