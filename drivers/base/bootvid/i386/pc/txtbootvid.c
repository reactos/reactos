/*
 * PROJECT:     ReactOS Text-Mode Boot Video Driver for VGA-compatible cards
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 *              or MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Main file
 * COPYRIGHT:   Copyright 2026 Hermès Bélusca-Maïto <hermes.belusca-maito@reactos.org>
 */

#include "precomp.h"

/* Enable this define for activating extended features (colors, text regions) */
#define ENHANCED_UI


/* GLOBALS *******************************************************************/

#define TEXT_WIDTH  (SCREEN_WIDTH / BOOTCHAR_WIDTH)         // 80
#define TEXT_HEIGHT (SCREEN_HEIGHT / (BOOTCHAR_HEIGHT + 1)) // 25

#define SCR2TXT_WIDTH_RATIO     (SCREEN_WIDTH / TEXT_WIDTH)
#define SCR2TXT_HEIGHT_RATIO    (SCREEN_HEIGHT / TEXT_HEIGHT)

#define MEM_TEXT_VGA        0xB8000
#define MEM_TEXT_VGA_SIZE   (0xC0000 - 0xB8000)

ULONG_PTR VgaRegisterBase = 0;
ULONG_PTR VgaBase = 0;

#ifdef ENHANCED_UI

/* Bitmap Header */
typedef struct tagBITMAPINFOHEADER
{
    ULONG biSize;
    LONG biWidth;
    LONG biHeight;
    USHORT biPlanes;
    USHORT biBitCount;
    ULONG biCompression;
    ULONG biSizeImage;
    LONG biXPelsPerMeter;
    LONG biYPelsPerMeter;
    ULONG biClrUsed;
    ULONG biClrImportant;
} BITMAPINFOHEADER, *PBITMAPINFOHEADER;

/* Supported bitmap compression formats */
#define BI_RGB  0
#define BI_RLE4 2

#define RGB(r, g, b)    ((RGBQUAD)(((UCHAR)(b) | ((USHORT)((UCHAR)(g))<<8)) | (((ULONG)(UCHAR)(r))<<16)))

#define GetRValue(quad)     ((UCHAR)(((quad)>>16) & 0xFF))
#define GetGValue(quad)     ((UCHAR)(((quad)>>8) & 0xFF))
#define GetBValue(quad)     ((UCHAR)((quad) & 0xFF))

typedef ULONG RGBQUAD;

/*
 * Boot video driver default palette is similar to the standard 16-color
 * CGA palette, but it has Red and Blue channels swapped, and also dark
 * and light gray colors swapped.
 */
const RGBQUAD VidpDefaultPalette[BV_MAX_COLORS] =
{
    RGB(  0,   0,   0), /* Black */
    RGB(128,   0,   0), /* Red */
    RGB(  0, 128,   0), /* Green */
    RGB(128, 128,   0), /* Brown */
    RGB(  0,   0, 128), /* Blue */
    RGB(128,   0, 128), /* Magenta */
    RGB(  0, 128, 128), /* Cyan */
    RGB(128, 128, 128), /* Dark Gray */
    RGB(192, 192, 192), /* Light Gray */
    RGB(255,   0,   0), /* Light Red */
    RGB(  0, 255,   0), /* Light Green */
    RGB(255, 255,   0), /* Yellow */
    RGB(  0,   0, 255), /* Light Blue */
    RGB(255,   0, 255), /* Light Magenta */
    RGB(  0, 255, 255), /* Light Cyan */
    RGB(255, 255, 255), /* White */
};

#endif // ENHANCED_UI

#define ATTR(cFore, cBack)              ((UCHAR)(((cBack) << 4) | (cFore)))
#define CHAR_ATTR(char, cFore, cBack)   ((USHORT)((UCHAR)(char) | (ATTR(cFore, cBack) << 8)))
#define GET_ATTR_(charattr)             ((charattr) >> 8)
#define GET_ATTR(charattr)              ((UCHAR)GET_ATTR_(charattr))
#define GET_FORE(charattr)              ((UCHAR)(GET_ATTR_(charattr) & 0x0F))
#define GET_BACK(charattr)              ((UCHAR)((GET_ATTR_(charattr) >> 4) & 0x0F))

/* PRIVATE FUNCTIONS *********************************************************/

static BOOLEAN
VgaIsPresent(VOID)
{
    UCHAR OrgGCAddr, OrgReadMap, OrgBitMask;
    UCHAR OrgSCAddr, OrgMemMode;
    UCHAR i;

#if (NTDDI_VERSION >= NTDDI_WIN7)
    /* Check whether the current platform supports IO port access
     * and fail if not, since we won't be able to use VGA IO ports */
    if ((HALPRIVATEDISPATCH->Version >= 13) &&
        HalQueryIoPortAccessSupported && !HalQueryIoPortAccessSupported())
    {
        return FALSE;
    }
#endif

    /* Remember the original state of the Graphics Controller Address register */
    OrgGCAddr = __inpb(VGA_BASE_IO_PORT + GRAPH_ADDRESS_PORT);

    /*
     * Write the Read Map register with a known state so we can verify
     * that it isn't changed after we fool with the Bit Mask. This ensures
     * that we're dealing with indexed registers, since both the Read Map and
     * the Bit Mask are addressed at GRAPH_DATA_PORT.
     */
    __outpb(VGA_BASE_IO_PORT + GRAPH_ADDRESS_PORT, IND_READ_MAP);

    /*
     * If we can't read back the Graphics Address register setting we just
     * performed, it's not readable and this isn't a VGA.
     */
    if ((__inpb(VGA_BASE_IO_PORT + GRAPH_ADDRESS_PORT) & GRAPH_ADDR_MASK) != IND_READ_MAP)
        return FALSE;

    /*
     * Set the Read Map register to a known state.
     */
    OrgReadMap = __inpb(VGA_BASE_IO_PORT + GRAPH_DATA_PORT);
    __outpb(VGA_BASE_IO_PORT + GRAPH_DATA_PORT, READ_MAP_TEST_SETTING);

    /* Read it back... it should be the same */
    if (__inpb(VGA_BASE_IO_PORT + GRAPH_DATA_PORT) != READ_MAP_TEST_SETTING)
    {
        /*
         * The Read Map setting we just performed can't be read back; not a
         * VGA. Restore the default Read Map state and fail.
         */
        __outpb(VGA_BASE_IO_PORT + GRAPH_DATA_PORT, READ_MAP_DEFAULT);
        return FALSE;
    }

    /* Remember the original setting of the Bit Mask register */
    __outpb(VGA_BASE_IO_PORT + GRAPH_ADDRESS_PORT, IND_BIT_MASK);

    /* Read it back... it should be the same */
    if ((__inpb(VGA_BASE_IO_PORT + GRAPH_ADDRESS_PORT) & GRAPH_ADDR_MASK) != IND_BIT_MASK)
    {
        /*
         * The Graphics Address register setting we just made can't be read
         * back; not a VGA. Restore the default Read Map state and fail.
         */
        __outpb(VGA_BASE_IO_PORT + GRAPH_ADDRESS_PORT, IND_READ_MAP);
        __outpb(VGA_BASE_IO_PORT + GRAPH_DATA_PORT, READ_MAP_DEFAULT);
        return FALSE;
    }

    /* Read the VGA Data Register */
    OrgBitMask = __inpb(VGA_BASE_IO_PORT + GRAPH_DATA_PORT);

    /*
     * Set up the initial test mask we'll write to and read from the Bit Mask,
     * and loop on the bitmasks.
     */
    for (i = 0xBB; i; i >>= 1)
    {
        /* Write the test mask to the Bit Mask */
        __outpb(VGA_BASE_IO_PORT + GRAPH_DATA_PORT, i);

        /* Read it back... it should be the same */
        if (__inpb(VGA_BASE_IO_PORT + GRAPH_DATA_PORT) != i)
        {
            /*
             * The Bit Mask is not properly writable and readable; not a VGA.
             * Restore the Bit Mask and Read Map to their default states and fail.
             */
            __outpb(VGA_BASE_IO_PORT + GRAPH_DATA_PORT, BIT_MASK_DEFAULT);
            __outpb(VGA_BASE_IO_PORT + GRAPH_ADDRESS_PORT, IND_READ_MAP);
            __outpb(VGA_BASE_IO_PORT + GRAPH_DATA_PORT, READ_MAP_DEFAULT);
            return FALSE;
        }
    }

    /*
     * There's something readable at GRAPH_DATA_PORT; now switch back and
     * make sure that the Read Map register hasn't changed, to verify that
     * we're dealing with indexed registers.
     */
    __outpb(VGA_BASE_IO_PORT + GRAPH_ADDRESS_PORT, IND_READ_MAP);

    /* Read it back */
    if (__inpb(VGA_BASE_IO_PORT + GRAPH_DATA_PORT) != READ_MAP_TEST_SETTING)
    {
        /*
         * The Read Map is not properly writable and readable; not a VGA.
         * Restore the Bit Mask and Read Map to their default states, in case
         * this is an EGA, so subsequent writes to the screen aren't garbled.
         * Then fail.
         */
        __outpb(VGA_BASE_IO_PORT + GRAPH_DATA_PORT, READ_MAP_DEFAULT);
        __outpb(VGA_BASE_IO_PORT + GRAPH_ADDRESS_PORT, IND_BIT_MASK);
        __outpb(VGA_BASE_IO_PORT + GRAPH_DATA_PORT, BIT_MASK_DEFAULT);
        return FALSE;
    }

    /*
     * We've pretty surely verified the existence of the Bit Mask register.
     * Put the Graphics Controller back to the original state.
     */
    __outpb(VGA_BASE_IO_PORT + GRAPH_DATA_PORT, OrgReadMap);
    __outpb(VGA_BASE_IO_PORT + GRAPH_ADDRESS_PORT, IND_BIT_MASK);
    __outpb(VGA_BASE_IO_PORT + GRAPH_DATA_PORT, OrgBitMask);
    __outpb(VGA_BASE_IO_PORT + GRAPH_ADDRESS_PORT, OrgGCAddr);

    /*
     * Now, check for the existence of the Chain4 bit.
     */

    /*
     * Remember the original states of the Sequencer Address and Memory Mode
     * registers.
     */
    OrgSCAddr = __inpb(VGA_BASE_IO_PORT + SEQ_ADDRESS_PORT);
    __outpb(VGA_BASE_IO_PORT + SEQ_ADDRESS_PORT, IND_MEMORY_MODE);

    /* Read it back... it should be the same */
    if ((__inpb(VGA_BASE_IO_PORT + SEQ_ADDRESS_PORT) & SEQ_ADDR_MASK) != IND_MEMORY_MODE)
    {
        /*
         * Couldn't read back the Sequencer Address register setting
         * we just performed, fail.
         */
        return FALSE;
    }

    /* Read sequencer Data */
    OrgMemMode = __inpb(VGA_BASE_IO_PORT + SEQ_DATA_PORT);

    /*
     * Toggle the Chain4 bit and read back the result. This must be done during
     * sync reset, since we're changing the chaining state.
     */

    /* Begin sync reset */
    __outpw(VGA_BASE_IO_PORT + SEQ_ADDRESS_PORT, (IND_SYNC_RESET + (START_SYNC_RESET_VALUE << 8)));

    /* Toggle the Chain4 bit */
    __outpb(VGA_BASE_IO_PORT + SEQ_ADDRESS_PORT, IND_MEMORY_MODE);
    __outpb(VGA_BASE_IO_PORT + SEQ_DATA_PORT, OrgMemMode ^ CHAIN4_MASK);

    /* Read it back... it should be the same */
    if (__inpb(VGA_BASE_IO_PORT + SEQ_DATA_PORT) != (OrgMemMode ^ CHAIN4_MASK))
    {
        /*
         * Chain4 bit is not there, not a VGA.
         * Set text mode default for Memory Mode register.
         */
        __outpb(VGA_BASE_IO_PORT + SEQ_DATA_PORT, MEMORY_MODE_TEXT_DEFAULT);

        /* End sync reset */
        __outpw(VGA_BASE_IO_PORT + SEQ_ADDRESS_PORT, (IND_SYNC_RESET + (END_SYNC_RESET_VALUE << 8)));

        /* Fail */
        return FALSE;
    }

    /*
     * It's a VGA.
     */

    /* Restore the original Memory Mode setting */
    __outpb(VGA_BASE_IO_PORT + SEQ_DATA_PORT, OrgMemMode);

    /* End sync reset */
    __outpw(VGA_BASE_IO_PORT + SEQ_ADDRESS_PORT, (IND_SYNC_RESET + (END_SYNC_RESET_VALUE << 8)));

    /* Restore the original Sequencer Address setting */
    __outpb(VGA_BASE_IO_PORT + SEQ_ADDRESS_PORT, OrgSCAddr);

    /* VGA is present! */
    return TRUE;
}

#ifdef ENHANCED_UI

static UCHAR AttrToDacMap[VIDEO_MAX_PALETTE_REGISTER + 1] =
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};

static VOID
SetPaletteEntryRGB(
    _In_ ULONG Id,
    _In_ RGBQUAD Rgb)
{
    if (Id >= RTL_NUMBER_OF(AttrToDacMap))
        return;

    /* Set the DAC palette index mapped from the text-mode attribute index */
    __outpb(VGA_BASE_IO_PORT + DAC_ADDRESS_WRITE_PORT, AttrToDacMap[Id]);

    /* Set RGB colors */
    __outpb(VGA_BASE_IO_PORT + DAC_DATA_REG_PORT, GetRValue(Rgb) >> 2);
    __outpb(VGA_BASE_IO_PORT + DAC_DATA_REG_PORT, GetGValue(Rgb) >> 2);
    __outpb(VGA_BASE_IO_PORT + DAC_DATA_REG_PORT, GetBValue(Rgb) >> 2);
}

VOID
InitPaletteWithTable(
    _In_reads_(Count) const ULONG* Table,
    _In_ ULONG Count)
{
    const ULONG* Entry = Table;
    ULONG i;

    /* Ensure the PEL mask is set (we do this because we don't explicitly
     * set the video mode registers, as in the standard VGA bootvid) */
    __outpb(VGA_BASE_IO_PORT + DAC_PIXEL_MASK_PORT, 0xFF);

    for (i = 0; i < Count; ++i, ++Entry)
        SetPaletteEntryRGB(i, *Entry);
}

static VOID
InitializePalette(VOID)
{
    ULONG i;
    UCHAR AttrCtrl;

    /*
     * Disable blinking text attribute so that 16 colors can be used
     * for text background. NOTE: VirtualBox doesn't support blinking
     * and always considers 16 colors to be available.
     */
    /* Reset the Attribute Controller toggle back to index mode */
    (void)__inpb(VGA_BASE_IO_PORT + ATT_INITIALIZE_PORT_COLOR);
    /* Get the Attribute Mode Control Register; keep the video ON */
    __outpb(VGA_BASE_IO_PORT + ATT_ADDRESS_PORT, 0x10 | VIDEO_ENABLE);
    AttrCtrl = __inpb(VGA_BASE_IO_PORT + ATT_DATA_READ_PORT);
    /* The Attribute Controller toggle should have stayed in data mode.
     * NOTE: If you encounter weird behaviour on broken hardware, you would
     * need to reset the toggle again and write again the register address. */
    /* Disable the blink mode in the Attribute Mode Control Register */
    __outpb(VGA_BASE_IO_PORT + ATT_DATA_WRITE_PORT, AttrCtrl & ~0x08);

    /*
     * Retrieve the text Attribute Index -> DAC Index mapping currently
     * set up on the hardware. It is used for mapping the index of the
     * palette entry being set in InitPaletteWithTable()/SetPaletteEntryRGB().
     *
     * In text mode, the attributes indices 0x0-0xF don't map directly to
     * the DAC entries 0x0-0xF, but usually maps as follows (EGA Palette):
     *
     * Attribute Index  Default Color               Default DAC Index
     * 0x0-0x5          Black through Magenta       0-5   (0x00-0x05)
     * 0x6              Brown                       20    (0x14)
     * 0x7              Light Gray                  7     (0x07)
     * 0x8-0xF          Dark Gray through White     56-63 (0x38-0x3F)
     */
    for (i = 0; i < RTL_NUMBER_OF(AttrToDacMap); ++i)
    {
        /* Set the Attribute Controller toggle to index mode */
        (void)__inpb(VGA_BASE_IO_PORT + ATT_INITIALIZE_PORT_COLOR);
        /* Get the Attribute Index -> DAC Index mapping; keep the video ON */
        __outpb(VGA_BASE_IO_PORT + ATT_ADDRESS_PORT, (UCHAR)i | VIDEO_ENABLE);
        AttrToDacMap[i] = __inpb(VGA_BASE_IO_PORT + ATT_DATA_READ_PORT);
    }

    /* For safety, reset the Attribute Controller toggle back to index mode */
    (void)__inpb(VGA_BASE_IO_PORT + ATT_INITIALIZE_PORT_COLOR);

    /* Initialize the default palette */
    InitPaletteWithTable(VidpDefaultPalette, RTL_NUMBER_OF(VidpDefaultPalette));
}

#endif // ENHANCED_UI

VOID
DisplayCharacter(
    _In_ CHAR Character,
    _In_ ULONG Left,
    _In_ ULONG Top,
    _In_ ULONG TextColor,
    _In_ ULONG BackColor)
{
    PUSHORT CharPtr;
    USHORT Char;

    /* Convert pixel to text cell coordinates */
    Left /= SCR2TXT_WIDTH_RATIO;
    Top  /= SCR2TXT_HEIGHT_RATIO;

    /* Set the character with specified color or transparent */
    CharPtr = ((PUSHORT)VgaBase + Top * TEXT_WIDTH + Left);

#ifdef ENHANCED_UI
    /* Check if the background color is transparent */
    if (BackColor >= BV_COLOR_NONE)
    {
        /* Read the character/attributes to retrieve the existing background color */
#if defined(_M_IX86) || defined(_M_AMD64)
        Char = *CharPtr;
#else
        Char = READ_REGISTER_USHORT(CharPtr);
#endif
        BackColor = GET_BACK(Char);
    }
    Char = CHAR_ATTR(Character, (TextColor & 0x0F), (BackColor & 0x0F));
#else // !ENHANCED_UI
    /* NOTE: The VGA default hardware palette maps attribute 7 (BV_COLOR_DARK_GRAY) to light gray */
    Char = CHAR_ATTR(Character, BV_COLOR_DARK_GRAY, BV_COLOR_BLACK);
#endif // ENHANCED_UI

#if defined(_M_IX86) || defined(_M_AMD64)
    *CharPtr = Char;
#else
    WRITE_REGISTER_USHORT(CharPtr, Char);
#endif
}

VOID
DoScroll(
    _In_ ULONG Scroll)
{
    PUSHORT OldPosition, NewPosition;
#ifdef ENHANCED_UI
    ULONG Left, Top, Right, Bottom;
    ULONG Y, RowSize;

    /* Convert pixel to text cell coordinates.
     * Depend on the adjusted values set in VidSetScrollRegion(). */
    Left = VidpScrollRegion.Left / SCR2TXT_WIDTH_RATIO;
    Top  = VidpScrollRegion.Top  / SCR2TXT_HEIGHT_RATIO;
    Right  = VidpScrollRegion.Right / SCR2TXT_WIDTH_RATIO;
    Bottom = VidpScrollRegion.Bottom / SCR2TXT_HEIGHT_RATIO;
    Scroll /= SCR2TXT_HEIGHT_RATIO;

    RowSize = (Right - Left + 1);

    /* Calculate the position in memory for the row */
    OldPosition = ((PUSHORT)VgaBase + (Top + Scroll) * TEXT_WIDTH + Left);
    NewPosition = ((PUSHORT)VgaBase + Top * TEXT_WIDTH + Left);

    /* Start loop */
    for (Y = Top + Scroll; Y <= Bottom; ++Y)
    {
        /* Scroll the row */
#if defined(_M_IX86) || defined(_M_AMD64)
        __movsw(NewPosition, OldPosition, RowSize);
#else
        // RtlCopyDeviceMemory(NewPosition, OldPosition, RowSize * sizeof(USHORT));
        for (ULONG i = 0; i < RowSize; ++i)
            WRITE_REGISTER_USHORT(NewPosition + i, READ_REGISTER_USHORT(OldPosition + i));
#endif
        OldPosition += TEXT_WIDTH;
        NewPosition += TEXT_WIDTH;
    }

#else // !ENHANCED_UI
    ULONG RowSize;

    /* Convert pixel to text cell coordinates */
    Scroll /= SCR2TXT_HEIGHT_RATIO;

    RowSize = TEXT_WIDTH * (TEXT_HEIGHT - Scroll);

    /* Calculate the position in memory for the row */
    OldPosition = ((PUSHORT)VgaBase + Scroll * TEXT_WIDTH);
    NewPosition = (PUSHORT)VgaBase;

#if defined(_M_IX86) || defined(_M_AMD64)
    __movsw(NewPosition, OldPosition, RowSize);
#else
    // RtlCopyDeviceMemory(NewPosition, OldPosition, RowSize * sizeof(USHORT));
    for (; RowSize--; NewPosition++, OldPosition++)
        WRITE_REGISTER_USHORT(NewPosition, READ_REGISTER_USHORT(OldPosition));
#endif
#endif // ENHANCED_UI
}

VOID
PreserveRow(
    _In_ ULONG CurrentTop,
    _In_ ULONG Height,
    _In_ BOOLEAN Restore)
{
    PUSHORT OldPosition, NewPosition;
    ULONG Count;

    /* Convert pixel to text cell coordinates */
    CurrentTop /= SCR2TXT_HEIGHT_RATIO;

    if (Restore)
    {
        /* Restore the row by copying back the contents saved off-screen */
        OldPosition = ((PUSHORT)VgaBase + TEXT_HEIGHT * TEXT_WIDTH);
        NewPosition = ((PUSHORT)VgaBase + CurrentTop * TEXT_WIDTH);
    }
    else
    {
        /* Preserve the row by saving its contents off-screen */
        OldPosition = ((PUSHORT)VgaBase + CurrentTop * TEXT_WIDTH);
        NewPosition = ((PUSHORT)VgaBase + TEXT_HEIGHT * TEXT_WIDTH);
    }

    /* Set the count and copy every character cell back to the other position */
    // Height /= SCR2TXT_HEIGHT_RATIO;
    // Count = Height * TEXT_WIDTH;
    Count = 1 * TEXT_WIDTH;
#if defined(_M_IX86) || defined(_M_AMD64)
    __movsw(NewPosition, OldPosition, Count);
#else
    // RtlCopyDeviceMemory(NewPosition, OldPosition, Count * sizeof(USHORT));
    for (; Count--; NewPosition++, OldPosition++)
        WRITE_REGISTER_USHORT(NewPosition, READ_REGISTER_USHORT(OldPosition));
#endif
}

/* PUBLIC FUNCTIONS **********************************************************/

#include "textlogo/logo.c"

BOOLEAN
NTAPI
VidInitializeEx(
    _In_ INT Phase,
    _In_ BOOLEAN SetMode,
    _In_opt_ PVOID LoaderBlock)
{
    ULONG_PTR Context = 0;
    PHYSICAL_ADDRESS TranslatedAddress;
    PHYSICAL_ADDRESS NullAddress = {{0, 0}}, VgaAddress;
    ULONG AddressSpace;
    BOOLEAN Result;

    UNREFERENCED_PARAMETER(LoaderBlock);

    if (Phase <= 0) // (Phase == -1 || Phase == 0)
    {
        /* Always use direct address without mapping the VGA register address */
        VgaRegisterBase = 0;

        /* Verify whether this is VGA space */
        if (!VgaIsPresent())
            return FALSE;

        if (Phase == -1)
        {
            /* Always use direct address without mapping */
            VgaBase = (ULONG_PTR)MEM_TEXT_VGA;
        }
        else // (Phase == 0)
        {
            VgaAddress.LowPart = MEM_TEXT_VGA;
            VgaAddress.HighPart = 0;

            /* Try to map the VGA memory base; if it fails, fall back to direct */
            VgaBase = (ULONG_PTR)MmMapIoSpace(VgaAddress,
                                              MEM_TEXT_VGA_SIZE,
                                              MmNonCached);
            if (!VgaBase)
                VgaBase = (ULONG_PTR)MEM_TEXT_VGA; //return FALSE;
        }

        /* Don't perform further initialization for now */
        return TRUE;
    }

    /* If the VGA memory base was previously mapped in phase 0,
     * unmap it in phase >= 1 to find the updated VGA space mapping. */
    if (VgaBase && VgaBase != (ULONG_PTR)MEM_TEXT_VGA)
        MmUnmapIoSpace((PVOID)VgaBase, MEM_TEXT_VGA_SIZE);

    /* Make sure a bus translation function is available */
    if (!HalFindBusAddressTranslation)
        return FALSE;

    /* Loop trying to find possible VGA base addresses */
    while (TRUE)
    {
        /* Get the VGA register address */
        AddressSpace = 1;
        Result = HalFindBusAddressTranslation(NullAddress,
                                              &AddressSpace,
                                              &TranslatedAddress,
                                              &Context,
                                              TRUE);
        if (!Result)
            return FALSE;

        if (!AddressSpace)
        {
            /* This is I/O space, we need to map it */
            VgaRegisterBase = (ULONG_PTR)MmMapIoSpace(TranslatedAddress,
                                                      0x400, MmNonCached);
        }
        else
        {
            /* The base is the translated address, no need to map I/O space */
            VgaRegisterBase = TranslatedAddress.LowPart;
        }

        /* Verify whether this is VGA space */
        if (VgaIsPresent())
        {
            /* Translate the VGA memory address */
            VgaAddress.LowPart = MEM_TEXT_VGA;
            VgaAddress.HighPart = 0;
            AddressSpace = 0;
            Result = HalFindBusAddressTranslation(VgaAddress,
                                                  &AddressSpace,
                                                  &TranslatedAddress,
                                                  &Context,
                                                  FALSE);
            if (Result)
                break;
        }
        else
        {
            /* It's not, so unmap the I/O space if we mapped it */
            if (!AddressSpace)
                MmUnmapIoSpace((PVOID)VgaRegisterBase, 0x400);
        }

        /* Continue searching for another valid address */
    }

    /* Success, set the VGA memory base */
    if (!AddressSpace)
    {
        /* This is I/O space, we need to map it */
        VgaBase = (ULONG_PTR)MmMapIoSpace(TranslatedAddress,
                                          MEM_TEXT_VGA_SIZE,
                                          MmNonCached);
    }
    else
    {
        /* The base is the translated address, no need to map I/O space */
        VgaBase = TranslatedAddress.LowPart;
    }

    /* Check whether we have to set the video mode */
    if (SetMode)
    {
        /* Reset the display */
        VidResetDisplay(TRUE);

#ifndef ENHANCED_UI
        /* Display the text-mode boot logo */
        DisplayLogo();
#endif
    }
#ifdef ENHANCED_UI
    /* We are invoked during boot.
     * NOTE: Do it only now because the VidResetDisplay() above reset it. */
    InitBootLogo(TRUE);
#endif

    return TRUE;
}

VOID
ResetDisplay(
    _In_ BOOLEAN SetMode)
{
#ifdef ENHANCED_UI
    /* We are invoked post-boot */
    InitBootLogo(FALSE);

    /* Re-initialize the palette and fill the screen black */
    InitializePalette();
    VidSolidColorFill(0, 0, SCREEN_WIDTH - 1, SCREEN_HEIGHT - 1, BV_COLOR_BLACK);
#else
    // ClearTextBuffer();
    /* Fill with character ' ' and default color.
     * NOTE: The VGA default hardware palette maps attribute 7 (BV_COLOR_DARK_GRAY) to light gray. */
    PUSHORT CharPtr = (PUSHORT)VgaBase;
    USHORT Char = CHAR_ATTR(' ', BV_COLOR_DARK_GRAY, BV_COLOR_BLACK);
#if defined(_M_IX86) || defined(_M_AMD64)
    __stosw(CharPtr, Char, TEXT_WIDTH * TEXT_HEIGHT);
#else
    for (ULONG Count = TEXT_WIDTH * TEXT_HEIGHT; Count > 0; --Count)
        WRITE_REGISTER_USHORT(CharPtr++, Char);
#endif
#endif // ENHANCED_UI
}

#undef VidSetScrollRegion
VOID
NTAPI
VidSetScrollRegion(
    _In_ ULONG Left,
    _In_ ULONG Top,
    _In_ ULONG Right,
    _In_ ULONG Bottom)
{
#ifdef ENHANCED_UI
    /* In text-mode, only allow changing Top/Bottom,
     * but keep Left/Right to their default values. */
    UNREFERENCED_PARAMETER(Left);
    UNREFERENCED_PARAMETER(Right);

    /* Clamp the pixel coordinates to multiples of text cell sizes */
  //Left  = min(Left , TEXT_WIDTH * SCR2TXT_WIDTH_RATIO - 1);
  //Right = min(Right, TEXT_WIDTH * SCR2TXT_WIDTH_RATIO - 1);
    Top    = min(Top   , TEXT_HEIGHT * SCR2TXT_HEIGHT_RATIO - 1);
    Bottom = min(Bottom, TEXT_HEIGHT * SCR2TXT_HEIGHT_RATIO - 1);
  //ASSERT(Left  < SCREEN_WIDTH);
  //ASSERT(Right < SCREEN_WIDTH);
    ASSERT(Top    < SCREEN_HEIGHT);
    ASSERT(Bottom < SCREEN_HEIGHT);

    if (/*(Left > Right) ||*/ (Top > Bottom))
        return;

    /*
     * Align the pixel region to text cell boundaries to make
     * VidDisplayString() and DoScroll() behaviour more accurate.
     * The pixel coordinates are endpoint-inclusive.
     *
     * NOTE: These formulae over-estimate the Right/Bottom boundaries
     * a bit, so as to make their size more inclusive compared to those
     * in VidSolidColorFill().
     */
  //Left = (Left / SCR2TXT_WIDTH_RATIO) * SCR2TXT_WIDTH_RATIO;
    Top  = (Top / SCR2TXT_HEIGHT_RATIO) * SCR2TXT_HEIGHT_RATIO;
  //Right  = ((Right + 1) / SCR2TXT_WIDTH_RATIO) * SCR2TXT_WIDTH_RATIO - 1;
    Bottom = ((Bottom + 1) / SCR2TXT_HEIGHT_RATIO) * SCR2TXT_HEIGHT_RATIO - 1;

    /* Set the scroll region */
  //VidpScrollRegion.Left = Left;
    VidpScrollRegion.Top  = Top;
  //VidpScrollRegion.Right  = Right;
    VidpScrollRegion.Bottom = Bottom;

    /* Set the current X and Y */
    VidpCurrentX = VidpScrollRegion.Left;
    VidpCurrentY = VidpScrollRegion.Top;

#else // !ENHANCED_UI
    /* Don't change the scroll region nor the current X and Y */
    UNREFERENCED_PARAMETER(Left);
    UNREFERENCED_PARAMETER(Top);
    UNREFERENCED_PARAMETER(Right);
    UNREFERENCED_PARAMETER(Bottom);
#endif // ENHANCED_UI
}

#if (NTDDI_VERSION >= NTDDI_WIN8) || defined(__REACTOS__)
// NOTE: This API would have been much more useful if it were exposing the current cursor position instead!
NTSTATUS
NTAPI
VidGetTextInformation(
    _Out_ PULONG DispSizeX,
    _Out_ PULONG DispSizeY,
    _Out_ PULONG FontSizeX,
    _Out_ PULONG FontSizeY)
{
    if (!(DispSizeX && DispSizeY && FontSizeX && FontSizeY))
        return STATUS_INVALID_PARAMETER;

    *DispSizeX = TEXT_WIDTH;
    *DispSizeY = TEXT_HEIGHT;
    *FontSizeX = BOOTCHAR_WIDTH;
    *FontSizeY = BOOTCHAR_HEIGHT + 1;

    return STATUS_SUCCESS;
}
#endif // (NTDDI_VERSION >= NTDDI_WIN8) || __REACTOS__

VOID
NTAPI
VidCleanUp(VOID)
{
    /* Nothing to do, the graphics controller's registers aren't altered */
    NOTHING;
}

VOID
NTAPI
VidSolidColorFill(
    _In_ ULONG Left,
    _In_ ULONG Top,
    _In_ ULONG Right,
    _In_ ULONG Bottom,
    _In_ UCHAR Color)
{
#ifdef ENHANCED_UI
    ULONG Y, RowSize;

    /* Clamp the pixel coordinates to multiples of text cell sizes */
    Left  = min(Left , TEXT_WIDTH * SCR2TXT_WIDTH_RATIO - 1);
    Right = min(Right, TEXT_WIDTH * SCR2TXT_WIDTH_RATIO - 1);
    Top    = min(Top   , TEXT_HEIGHT * SCR2TXT_HEIGHT_RATIO - 1);
    Bottom = min(Bottom, TEXT_HEIGHT * SCR2TXT_HEIGHT_RATIO - 1);
    ASSERT(Left  < SCREEN_WIDTH);
    ASSERT(Right < SCREEN_WIDTH);
    ASSERT(Top    < SCREEN_HEIGHT);
    ASSERT(Bottom < SCREEN_HEIGHT);

    if ((Left > Right) || (Top > Bottom))
        return;

    /*
     * Convert pixel to text cell coordinates (endpoint-inclusive).
     * For Right/Bottom coordinates, determine them based on Left/Top
     * so that their text cell coordinates keep their length ratios.
     *
     * NOTE: With positive integers, C-language division *AND* x - y >= 0,
     * (x - y) / ratio == (x - y + ratio) / ratio - 1
     */
    Right   = (Right - Left) / SCR2TXT_WIDTH_RATIO; /* Width in pixels and converted to number of text cells */
    Left   /= SCR2TXT_WIDTH_RATIO; // == 8          /* Convert Left to text cells */
    Right  += Left;                                 /* Deduce Right from the Width */
    Bottom  = (Bottom - Top) / SCR2TXT_HEIGHT_RATIO; /* Height in pixels and converted to number of text cells */
    Top    /= SCR2TXT_HEIGHT_RATIO; // == 19        /* Convert Top to text cells */
    Bottom += Top;                                  /* Deduce Bottom from the Height */

    /*
     * TODO: Consider using characters '▐' (\xDE), '█' (\xDB) and '▌' (\xDD),
     * as well as '▄' (\xDC), '▀' (\xDF), with suitable color, for improving
     * the drawing of pixel regions that cross between character cells.
     * (Sadly, no quadrant characters are available in standard text font.)
     */

    RowSize = (Right - Left + 1);

    /* Fill with character ' ' and specified color */
    PUSHORT CharPtr = ((PUSHORT)VgaBase + Top * TEXT_WIDTH + Left);
    USHORT Char = CHAR_ATTR(' ', BV_COLOR_LIGHT_GRAY, Color);
    for (Y = Top; Y <= Bottom; ++Y)
    {
#if defined(_M_IX86) || defined(_M_AMD64)
        __stosw(CharPtr, Char, RowSize);
#else
        for (ULONG i = 0; i < RowSize; ++i)
            WRITE_REGISTER_USHORT(CharPtr + i, Char);
#endif
        CharPtr += TEXT_WIDTH;
    }

#else // !ENHANCED_UI
    UNREFERENCED_PARAMETER(Left);
    UNREFERENCED_PARAMETER(Top);
    UNREFERENCED_PARAMETER(Right);
    UNREFERENCED_PARAMETER(Bottom);
    UNREFERENCED_PARAMETER(Color);
#endif // ENHANCED_UI
}

VOID
NTAPI
VidScreenToBufferBlt(
    _Out_writes_bytes_all_(Height * Stride) PUCHAR Buffer,
    _In_ ULONG Left,
    _In_ ULONG Top,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ ULONG Stride)
{
    if ((Width == 0) || (Height == 0) || (Stride == 0))
        return;

    /* Clear the destination buffer */
    RtlZeroMemory(Buffer, Height * Stride);

#ifdef ENHANCED_UI
    /* Clamp the pixel coordinates to multiples of text cell sizes */
    Left = min(Left, TEXT_WIDTH * SCR2TXT_WIDTH_RATIO - 1);
    Top  = min(Top , TEXT_HEIGHT * SCR2TXT_HEIGHT_RATIO - 1);
    ASSERT(Left < SCREEN_WIDTH);
    ASSERT(Top  < SCREEN_HEIGHT);

    /* Convert pixel/sizes to text cell coordinates */
    Left  /= SCR2TXT_WIDTH_RATIO; // == 8
    Width  = (Width + SCR2TXT_WIDTH_RATIO - 1) / SCR2TXT_WIDTH_RATIO;
    Top   /= SCR2TXT_HEIGHT_RATIO; // == 19
    Height = (Height + SCR2TXT_HEIGHT_RATIO - 1) / SCR2TXT_HEIGHT_RATIO;

    /* Align the Stride down and the Buffer up on USHORT boundary */
    Stride = ALIGN_DOWN(Stride, USHORT);
    Buffer = ALIGN_UP_POINTER(Buffer, USHORT);

    /* Cap the Width (number of horizontal text cells) with respect to the
     * buffer Stride (in bytes). One cell is sizeof(USHORT) bytes large. */
    Width = min(Width, Stride / sizeof(USHORT));

    if ((Left > TEXT_WIDTH) || (Top > TEXT_HEIGHT))
        return;
    if ((Width == 0) || (Height == 0) || (Stride == 0))
        return;

    /* Copy the characters/attributes */
    PUSHORT CharPtr = ((PUSHORT)VgaBase + Top * TEXT_WIDTH + Left);
    for (ULONG y = 0; y < Height; ++y)
    {
        PUSHORT OutputBuffer = (PUSHORT)Buffer;
#if defined(_M_IX86) || defined(_M_AMD64)
        __movsw(OutputBuffer, CharPtr, Width);
#else
        // RtlCopyDeviceMemory(OutputBuffer, CharPtr, Width * sizeof(USHORT));
        for (ULONG i = 0; i < Width; ++i)
            OutputBuffer[i] = READ_REGISTER_USHORT(CharPtr + i);
#endif
        CharPtr += TEXT_WIDTH;
        Buffer += Stride;
    }

    /*
     * TODO: Currently we store the screen cell contents in a "packed" manner,
     * the way they are stored in the text screen buffer. 1 cell corresponds
     * to 2 bytes (1 byte character, 1 byte attributes).
     * The caller of VidScreenToBufferBlt() and VidBufferToScreenBlt(), however,
     * thinks the data stored in the buffer are 4bpp pixels, i.e. two successive
     * pixels take one byte. To implement horizontal rotating bars, some callers
     * will initially read the pixels buffer with VidScreenToBufferBlt() (with
     * e.g. Left == 0, Width == 640), and expecting 4bpp format, will invoke
     * VidBufferToScreenBlt() by giving an offset buffer
     *   (Buffer + (640 - 10)/2 and Width == 10, for example, for keeping
     *    the last 10 pixels)
     * to be blitted back at Left == 0.
     *
     * With the way we currently store the screen, there would be no data at
     * this offset in the buffer. Then such a VidBufferToScreenBlt() operation
     * would display a black region.
     *
     * One solution to this problem would be to store sparsely and duplicate
     * the screen contents to cover the whole given buffer, so that whenever
     * a caller performs such an operation as described above, data would be
     * present in the buffer.
     */

#else // !ENHANCED_UI
    UNREFERENCED_PARAMETER(Left);
    UNREFERENCED_PARAMETER(Top);
    UNREFERENCED_PARAMETER(Width);
#endif // ENHANCED_UI
}

VOID
NTAPI
VidBufferToScreenBlt(
    _In_reads_bytes_(Height * Stride) PUCHAR Buffer,
    _In_ ULONG Left,
    _In_ ULONG Top,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ ULONG Stride)
{
#ifdef ENHANCED_UI
    /* Clamp the pixel coordinates to multiples of text cell sizes */
    Left = min(Left, TEXT_WIDTH * SCR2TXT_WIDTH_RATIO - 1);
    Top  = min(Top , TEXT_HEIGHT * SCR2TXT_HEIGHT_RATIO - 1);
    ASSERT(Left < SCREEN_WIDTH);
    ASSERT(Top  < SCREEN_HEIGHT);

    /* Convert pixel/sizes to text cell coordinates */
    Left  /= SCR2TXT_WIDTH_RATIO; // == 8
    Width  = (Width + SCR2TXT_WIDTH_RATIO - 1) / SCR2TXT_WIDTH_RATIO;
    Top   /= SCR2TXT_HEIGHT_RATIO; // == 19
    Height = (Height + SCR2TXT_HEIGHT_RATIO - 1) / SCR2TXT_HEIGHT_RATIO;

    /* Align the Stride down and the Buffer up on USHORT boundary */
    Stride = ALIGN_DOWN(Stride, USHORT);
    Buffer = ALIGN_UP_POINTER(Buffer, USHORT);

    /* Cap the Width (number of horizontal text cells) with respect to the
     * buffer Stride (in bytes). One cell is sizeof(USHORT) bytes large. */
    Width = min(Width, Stride / sizeof(USHORT));

    if ((Left > TEXT_WIDTH) || (Top > TEXT_HEIGHT))
        return;
    if ((Width == 0) || (Height == 0) || (Stride == 0))
        return;

    /* Copy the characters/attributes */
    PUSHORT CharPtr = ((PUSHORT)VgaBase + Top * TEXT_WIDTH + Left);
    for (ULONG y = 0; y < Height; ++y)
    {
        PUSHORT InputBuffer = (PUSHORT)Buffer;
#if defined(_M_IX86) || defined(_M_AMD64)
        __movsw(CharPtr, InputBuffer, Width);
#else
        // RtlCopyDeviceMemory(CharPtr, InputBuffer, Width * sizeof(USHORT));
        for (ULONG i = 0; i < Width; ++i)
            WRITE_REGISTER_USHORT(CharPtr + i, InputBuffer[i]);
#endif
        CharPtr += TEXT_WIDTH;
        Buffer += Stride;
    }

#else // !ENHANCED_UI
    UNREFERENCED_PARAMETER(Buffer);
    UNREFERENCED_PARAMETER(Left);
    UNREFERENCED_PARAMETER(Top);
    UNREFERENCED_PARAMETER(Width);
    UNREFERENCED_PARAMETER(Height);
    UNREFERENCED_PARAMETER(Stride);
#endif // ENHANCED_UI
}

#if (BOOTVID_EXPORTS_VERSION >= _WIN32_WINNT_WIN8) || defined(__REACTOS__)
VOID
NTAPI
VidBitBltEx(
    _In_ ULONG Left,
    _In_ ULONG Top,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_reads_bytes_(Height * ((Width + 1) / 2)) PUCHAR Buffer)
{
    /*
     * Invoke VidBufferToScreenBlt(), expecting a 4bpp format buffer.
     * The buffer Stride (in bytes) is derived from the Width (in pixels).
     *
     * Note that Windows 8+ could have simply used VidBufferToScreenBlt() with
     * a suitable Stride parameter instead of introducing a brand-new export...
     */
    VidBufferToScreenBlt(Buffer, Left, Top, Width, Height, (Width + 1) / 2);
}
#endif // (BOOTVID_EXPORTS_VERSION >= _WIN32_WINNT_WIN8) || __REACTOS__

VOID
NTAPI
VidBitBlt(
    _In_ PUCHAR Buffer,
    _In_ ULONG Left,
    _In_ ULONG Top)
{
#ifdef ENHANCED_UI
    PBITMAPINFOHEADER BitmapInfoHeader;
    ULONG PaletteCount;

    /* Get the bitmap header */
    BitmapInfoHeader = (PBITMAPINFOHEADER)Buffer;

    /* Initialize the palette */
    PaletteCount = BitmapInfoHeader->biClrUsed ?
                   BitmapInfoHeader->biClrUsed : BV_MAX_COLORS;
    InitPaletteWithTable((PULONG)(Buffer + BitmapInfoHeader->biSize),
                         PaletteCount);

    /* Check the compression of the bitmap */
    if (BitmapInfoHeader->biCompression != BI_RLE4)
    {
        /* If the height is negative, make it positive in the header */
        if (BitmapInfoHeader->biHeight < 0)
            BitmapInfoHeader->biHeight *= -1; /* Top-down DIB */
    }

    /* Minimal support for ReactOS and Windows boot logo and animation bitmaps */
    BitBltBootBmp(Left, Top, BitmapInfoHeader->biWidth, BitmapInfoHeader->biHeight);

    //DbgShowColorPalette();

#else // !ENHANCED_UI
    UNREFERENCED_PARAMETER(Buffer);
    UNREFERENCED_PARAMETER(Left);
    UNREFERENCED_PARAMETER(Top);
#endif // ENHANCED_UI
}

/* EOF */
