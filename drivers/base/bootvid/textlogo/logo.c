/*
 * PROJECT:     ReactOS Text-Mode Boot Video Driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 *              or MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Text-Mode Boot Logo
 * COPYRIGHT:   Copyright 2026 Hermès Bélusca-Maïto <hermes.belusca-maito@reactos.org>
 */

#include "strpad.h"

#ifdef ENHANCED_UI

/* VERSION HELPERS ***********************************************************/

ULONG NtMajorVersion, NtMinorVersion, NtBuildNumber;

#define IsReactOS() TRUE

#define IS_XP_OR_LATER() \
    ((NtMajorVersion == 5 && NtMinorVersion >= 1) || (NtMajorVersion >= 6))

#endif // ENHANCED_UI


/* PUBLIC FUNCTIONS **********************************************************/

#ifdef ENHANCED_UI
/**
 * @brief   Display a text-mode logo in color mode.
 **/
VOID
NTAPI
DisplayColorLogo(
    _In_ PCSTR String,
    _In_ const USHORT ColorRunsPerLine[][2],
    _In_ ULONG NumberOfRuns)
{
    PCSTR ptr;
    ULONG RunIndex;
    CHAR Buffer[TEXT_WIDTH + 1];

    /* Start looping the string */
    while (*String)
    {
        /* Treat new-lines separately */
        ptr = String;
        while ((*ptr == '\n') && (ptr - String < RTL_NUMBER_OF(Buffer) - 1))
            ++ptr;
        if (ptr > String)
        {
            RtlCopyMemory(Buffer, String, (ptr - String) * sizeof(UCHAR));
            Buffer[ptr - String] = ANSI_NULL;
            VidDisplayString(Buffer);

            /* Restart a new text line */
            String = ptr;
            continue;
        }

        ptr = String;
        while (*ptr == '\r')
            ++ptr;
        if (ptr > String)
        {
            /* If a new-line does not follow we will clear the current row */
            if (*ptr == '\n')
            {
                Buffer[0] = '\r';
                Buffer[1] = '\n';
                Buffer[2] = ANSI_NULL;
            }
            else
            {
                Buffer[0] = '\r';
                Buffer[1] = ANSI_NULL;
            }
            VidDisplayString(Buffer);

            /* Restart a new text line */
            String = ptr;
            continue;
        }

        /* Display each color run */
        for (RunIndex = 0; RunIndex < NumberOfRuns; ++RunIndex)
        {
            UCHAR PrevColor = BV_COLOR_NONE;
            UCHAR Color = ColorRunsPerLine[RunIndex][0];
            ULONG RunLength = ColorRunsPerLine[RunIndex][1];
            ULONG CoordX = 0;

            ptr = String;
            while (*ptr && (*ptr != '\n') && (*ptr != '\r'))
            {
                if (!(ptr - String < RTL_NUMBER_OF(Buffer) - 1))
                    break; // Stop if we cannot fill in the buffer more.

                if (CoordX >= RunLength)
                    break; // Stop if we have ended this run.

                ++ptr, ++CoordX;
            }

            if (ptr > String)
            {
                RtlCopyMemory(Buffer, String, (ptr - String) * sizeof(UCHAR));
                Buffer[ptr - String] = ANSI_NULL;

                /* Display the string run with the corresponding color */
                if (Color < BV_COLOR_NONE)
                    PrevColor = VidSetTextColor(Color);
                VidDisplayString(Buffer);
                if (Color < BV_COLOR_NONE)
                    VidSetTextColor(PrevColor);

                String = ptr;
            }
        }

        /* Anything remaining on the line is displayed with the default color */
        ptr = String;
        while (*ptr && (*ptr != '\n') && (*ptr != '\r') && (ptr - String < RTL_NUMBER_OF(Buffer) - 1))
            ++ptr;
        if (ptr > String)
        {
            RtlCopyMemory(Buffer, String, (ptr - String) * sizeof(UCHAR));
            Buffer[ptr - String] = ANSI_NULL;

            /* Display the string run */
            VidDisplayString(Buffer);

            String = ptr;
        }
    }
}
#endif // ENHANCED_UI

#include "roslogo.c"

#define DisplayLogo(...)    DisplayReactOSLogo(__VA_ARGS__)


#ifdef ENHANCED_UI

#if DBG && 0
VOID
DbgShowColorPalette(VOID)
{
    /*
     * BV_COLOR_BLACK          : 0
     * BV_COLOR_RED            : 1
     * BV_COLOR_GREEN          : 2
     * BV_COLOR_BROWN          : 3
     * BV_COLOR_BLUE           : 4
     * BV_COLOR_MAGENTA        : 5
     * BV_COLOR_CYAN           : 6
     * BV_COLOR_DARK_GRAY      : 7
     * BV_COLOR_LIGHT_GRAY     : 8
     * BV_COLOR_LIGHT_RED      : 9
     * BV_COLOR_LIGHT_GREEN    : 10
     * BV_COLOR_YELLOW         : 11
     * BV_COLOR_LIGHT_BLUE     : 12
     * BV_COLOR_LIGHT_MAGENTA  : 13
     * BV_COLOR_LIGHT_CYAN     : 14
     * BV_COLOR_WHITE          : 15
     */
    UCHAR i;
    for (i = 0; i < BV_MAX_COLORS; ++i)
    {
        DisplayCharacter(' ',
                         SCREEN_WIDTH - (BV_MAX_COLORS - i) * BOOTCHAR_WIDTH,
                         0,
                         BV_COLOR_WHITE, BV_COLOR_BLACK + i);
        DisplayCharacter((i <= 9 ? '0' : 'A'-10) + i,
                         SCREEN_WIDTH - (BV_MAX_COLORS - i) * BOOTCHAR_WIDTH,
                         BOOTCHAR_HEIGHT + 1,
                         BV_COLOR_WHITE, BV_COLOR_BLACK);
    }
}
#endif // DBG

/**
 * @brief
 * For VidBitBlt()/BitBltBootBmp(), determine whether we are in boot stage.
 * Set by VidInitialize() and reset by VidResetDisplay().
 **/
static BOOLEAN InBootStage = FALSE;

/**
 * @brief
 * Minimal "hack" support for ReactOS and Windows boot logo and animation.
 *
 * Since we don't support generic bitmap blitting, we detect specific
 * cases and generate instead corresponding patterns on the screen.
 **/
VOID
BitBltBootBmp(
    _In_ ULONG Left,
    _In_ ULONG Top,
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    static BOOLEAN bFirstLogoBlit = TRUE;
    static BOOLEAN SosEnabled = FALSE;

    /* Not in boot stage? Bail out */
    if (!InBootStage)
    {
#if 0
        static const CHAR szShutdown[] = "The system may be powered off now.";
        VidDisplayStringXY(szShutdown,
                           (TEXT_WIDTH - CONST_STR_LEN(szShutdown) - 1)/2 * SCR2TXT_WIDTH_RATIO,
                           SCREEN_HEIGHT/2, TRUE);
#endif
        return;
    }

    /*
     * ReactOS, Windows XP/2003, Vista+: When initializing the boot animation,
     * the rotating bar bitmap of size 22x9 is VidBitBlt()'ed at (0,0), so as
     * to cache its on-screen dots and display them later for the animation.
     * Detect this case and generate a pattern on the screen, so that the
     * animation code can retrieve and use it.
     */
    if (IS_XP_OR_LATER() && (Left == 0 && Top == 0 && Width == 22 && Height == 9))
    {
        /*
         * Windows XP/2003 boot palette:
         *
         * Home palette - khaki-green gradient:
         * BV_COLOR_BLUE (dark khaki)
         *     < BV_COLOR_DARK_GRAY (light khaki)
         *         < BV_COLOR_YELLOW (light green)
         *
         * Professional palette - blue gradient:
         * BV_COLOR_BROWN (dark blue)
         *     < BV_COLOR_LIGHT_GRAY (lighter blue)
         *         < BV_COLOR_LIGHT_GREEN (blue-gray)
         *
         * Server palette - gray gradient:
         * BV_COLOR_GREEN (dark gray)
         *     < BV_COLOR_CYAN (lighter gray)
         *         < BV_COLOR_LIGHT_MAGENTA (light gray)
         */
        const ULONG DotsColorsWks[3] = {BV_COLOR_BLUE , BV_COLOR_DARK_GRAY , BV_COLOR_YELLOW       };
        const ULONG DotsColorsPro[3] = {BV_COLOR_BROWN, BV_COLOR_LIGHT_GRAY, BV_COLOR_LIGHT_GREEN  };
        const ULONG DotsColorsSrv[3] = {BV_COLOR_GREEN, BV_COLOR_CYAN      , BV_COLOR_LIGHT_MAGENTA};
        const ULONG* RotBarColors;
        CHAR RotBarDot;

        /* Use an appropriate status bar color */
        if (IsReactOS() || (NtMajorVersion < 6))
        {
            if (SharedUserData->NtProductType == NtProductWinNt)
            {
                /* See https://www.geoffchappell.com/studies/windows/km/ntoskrnl/api/ex/exinit/productsuite.htm */
                //if (ExVerifySuite(Personal)) // Only available on WinXP and later.
                if (SharedUserData->SuiteMask & VER_SUITE_PERSONAL)
                    RotBarColors = DotsColorsWks; /* Workstation/Home product */
                else
                    RotBarColors = DotsColorsPro; /* Professional product */
            }
            else // NtProductLanManNt or NtProductServer
            {
                RotBarColors = DotsColorsSrv; /* Server product */
            }
        }
        else
        {
            RotBarColors = DotsColorsWks; /* Vista+: use the same as WinXP Home */
        }

        /*
         * Possible dot patterns:
         * ♦♦♦  - \x04
         * •••  - \x07
         * ○○○  - \x09
         * ☼☼☼  - \x0F
         * ║║║  - \xBA
         * ∙∙∙  - \xF9
         * ···  - \xFA
         * ■■■  - \xFE
         *
         * For reference, see https://int10h.org/oldschool-pc-fonts/fontlist/font?ibm_vga_8x16
         */
        if (IsReactOS() || (NtMajorVersion < 6))
            RotBarDot = '\xFE'; // ReactOS, Windows XP/2003
        else
            RotBarDot = '\xBA'; // Vista+
#define ROTBAR_DOT_BLT(i) \
    DisplayCharacter(RotBarDot, (i)*BOOTCHAR_WIDTH, 0, RotBarColors[i], BV_COLOR_BLACK)
        /* Display the three status bar dots at the top left corner */
        ROTBAR_DOT_BLT(0); ROTBAR_DOT_BLT(1); ROTBAR_DOT_BLT(2);
#undef ROTBAR_DOT_BLT
        return;
    }
    else
    /*
     * Windows 2000/XP/2003, Vista+, ReactOS: In SOS mode, a product banner
     * bitmap of size 640x120 (Win2000) / 640x55 (WinXP+) is VidBitBlt()'ed
     * at (0,0). Detect this case and display the product name instead.
     */
    if (Left == 0 && Top == 0 && Width == 640 && (Height == 55 || Height == 120))
    {
        if ((NtMajorVersion < 5) || (NtMajorVersion == 5 && NtMinorVersion == 0))
        {
            /* Windows 2000: Fill the product banner region in white */
            VidSolidColorFill(Left, Top,
                              Left + Width - 1, Top + Height - 1,
                              BV_COLOR_WHITE);
        }
        else
        {
            /* Retrieve the color used for painting the bottom bar.
             * Check few pixels before the bottom-right corner, because
             * Windows 2000 creates the bottom bar with a 2-pixel border
             * from the left/right and bottom sides. */
            USHORT CharAttr;
            VidScreenToBufferBlt((PUCHAR)&CharAttr,
                                 SCREEN_WIDTH - 1 - 2, SCREEN_HEIGHT - 1 - 2,
                                 1, 1, sizeof(CharAttr));

            /* Fill the product banner region with the background color */
            VidSolidColorFill(Left, Top,
                              Left + Width - 1, Top + Height - 1,
                              GET_BACK(CharAttr));
        }

        /* Manually display the product name */
        //if (Height == 120)
        if ((NtMajorVersion < 5) || (NtMajorVersion == 5 && NtMinorVersion == 0) || (NtMajorVersion >= 6))
        {
            /* Windows 2000, or Vista+: Center the string */
            Left = (TEXT_WIDTH - CONST_STR_LEN(REACTOS_KERNEL_VERSION_STR) - 1)/2 * SCR2TXT_WIDTH_RATIO;
        }
        else
        {
            /* ReactOS, Windows XP/2003: Right-align the string */
            Left = (TEXT_WIDTH - CONST_STR_LEN(REACTOS_KERNEL_VERSION_STR) - 1) * SCR2TXT_WIDTH_RATIO;
        }
        VidDisplayStringXY(REACTOS_KERNEL_VERSION_STR,
                           Left, Top + BOOTCHAR_HEIGHT + 1, TRUE);

        /* This is the banner in SOS mode; remember this
         * for not displaying the whole ReactOS version */
        SosEnabled = TRUE;
        return;
    }
    else
    if (IS_XP_OR_LATER() && (Left == 0 && Top == 419 && Width == 640 && Height <= 3))
    {
        /* This is a band in SOS mode (640x3 for Workstation or 640x2 for Server);
         * remember this for not displaying the whole ReactOS version */
        SosEnabled = TRUE;
        __fallthrough;
    }
    if (_InterlockedExchange8((PCHAR)&bFirstLogoBlit, FALSE))
    {
        /*
         * Display the text-mode boot logo.
         *
         * Note that we don't check for e.g.
         * Left == 0 && Top == 0 && Width == 640 && Height == 480 ,
         * because different versions of Windows and ReactOS use different
         * sizes and placements for their boot logo:
         *
         * - Windows NT 5/2000 Betas use a 321x209 logo;
         * - At some point it became full-screen, at 640x480, and this is also
         *   the case in Windows XP/2003, and Vista+ (in "NOVGA" boot disabled).
         * - ReactOS composes its boot screen with several blitted images.
         */
        DisplayLogo(SosEnabled);
    }
}

VOID
InitBootLogo(
    _In_ BOOLEAN InBoot)
{
    /* Set the flag for BitBltBootBmp() */
    InBootStage = InBoot;
    if (!InBootStage)
        return;

    /* Check the current NT version */
    //(void)PsGetVersion(&NtMajorVersion, &NtMinorVersion, &NtBuildNumber, NULL);
    NtMajorVersion = SharedUserData->NtMajorVersion;
    NtMinorVersion = SharedUserData->NtMinorVersion;
    if (NtMajorVersion > 6)
        NtBuildNumber = (*(PULONG)(KI_USER_SHARED_DATA + 0x0260)); // NtBuildNumber
    else
        NtBuildNumber = 0;
}

#endif // ENHANCED_UI

/* EOF */
