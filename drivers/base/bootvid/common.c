/*
 * PROJECT:     ReactOS Boot Video Driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Platform-independent common helpers and defines
 * COPYRIGHT:   Copyright 2010 Gregor Schneider <gregor.schneider@reactos.org>
 *              Copyright 2011 Rafal Harabien <rafalh@reactos.org>
 *              Copyright 2020 Stanislav Motylkov <x86corez@gmail.com>
 */

#include "precomp.h"

/* GLOBALS ********************************************************************/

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

/* PRIVATE FUNCTIONS **********************************************************/

/**
 * @brief
 * Blits an uncompressed 4-bpp bitmap on the screen.
 * (NOTE: 1-bpp monochrome bitmaps are currently unsupported.)
 *
 * @param[in]   Left
 * @param[in]   Top
 * Left and Top pixel positions where the bitmap is blitted.
 *
 * @param[in]   Width
 * @param[in]   Height
 * The pixel dimensions of the bitmap.
 *
 * @param[in]   pScanLine0
 * Points to the start of the *first* scanline (index 0) of the bitmap data,
 * i.e. to the top-left pixel.
 *
 * The bitmap can be stored in two orientations in memory, specified
 * by the sign of the @p lStride parameter.
 *
 * - In top-down orientation (lStride >= 0), the scanline 0 starts at the
 *   beginning of the bitmap data and coincides with the top-left pixel,
 *   while the bitmap data ends at:
 *      pScanLine0 + Height * lStride
 *   (or more conservatively, at:
 *      pScanLine0 + (Height - 1) * lStride + (Width * BitsPerPixel + 7) / 8
 *    when the padding of the last scanline is ignored).
 *
 * - In bottom-up orientation (lStride < 0), the scanline 0, pointing to the
 *   top-left pixel, is at the end of the bitmap data, while the beginning
 *   of the bitmap data coincides instead with the bottom-left pixel.
 *   In this case, the bitmap data ends at:
 *      pScanLine0 - lStride == pScanLine0 + abs(lStride)
 *   (or more conservatively, at:
 *      pScanLine0 + (Width * BitsPerPixel + 7) / 8
 *    when the padding of scanline 0 is ignored),
 *   and starts at:
 *      pScanLine0 + (Height - 1) * lStride
 *   (with lStride < 0, therefore the start is <= pScanLine0).
 *
 * See the VidBitBlt() implementation for an example.
 * See also:
 * https://learn.microsoft.com/en-us/windows/win32/directshow/top-down-vs--bottom-up-dibs
 * https://learn.microsoft.com/en-us/windows/win32/medfound/image-stride
 *
 * @param[in]   BitsPerPixel
 * The bitmap bit depth. Only 4-bpp bitmaps are currently supported.
 *
 * @param[in]   lStride
 * The horizontal stride in bytes (width + bytes padding) of the bitmap data.
 * The sign of lStride specifies the bitmap data orientation in memory:
 * - if lStride >= 0, the bitmap is in top-down orientation.
 * - if lStride <  0, the bitmap is in bottom-up orientation.
 * See the VidBitBlt() implementation for an example.
 *
 * @return  None.
 **/
static VOID
BitBlt(
    _In_ ULONG Left,
    _In_ ULONG Top,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _When_(Width == 0 || Height == 0, _In_)
    _When_(Width > 0 && Height > 0 && lStride >= 0,
        _In_reads_bytes_((Width * BitsPerPixel + 7) / 8 + (Height - 1) * lStride))
    _When_(Width > 0 && Height > 0 && lStride < 0,
        _In_ _At_(pScanLine0 + (Height - 1) * lStride,
             _In_reads_bytes_((Width * BitsPerPixel + 7) / 8 - (Height - 1) * lStride)))
        PUCHAR pScanLine0,
    _In_ _Pre_satisfies_(/*BitsPerPixel == 1 ||*/ BitsPerPixel == 4)
        ULONG BitsPerPixel,
    _In_ _Pre_satisfies_((lStride >= 0 &&  lStride >= (Width * BitsPerPixel + 7) / 8) ||
                         (lStride <  0 && -lStride >= (Width * BitsPerPixel + 7) / 8))
        LONG lStride)
{
    ULONG X, Y;
    PUCHAR InputBuffer;
    const ULONG Bottom = Top + Height;
    const ULONG Right = Left + Width;

    if ((Width == 0) || (Height == 0))
        return;

    if (BitsPerPixel != 4)
    {
        /* FIXME: TODO */
#if DBG
        DbgPrint("Unhandled BitBlt\n"
                 "%lux%lu @ (%lu,%lu)\n"
                 "Bits Per Pixel %lu\n"
                 "pScanLine0: 0x%p, lStride: %ld\n",
                 Width,
                 Height,
                 Left,
                 Top,
                 BitsPerPixel,
                 pScanLine0,
                 lStride);
#endif
        return;
    }

    PrepareForSetPixel();

    /* 4bpp blitting */
    for (Y = Top; Y < Bottom; ++Y)
    {
        ULONG PxlToggle = 0;
        UCHAR Colors = 0, Color;

        InputBuffer = pScanLine0;

        for (X = Left; X < Right; ++X)
        {
            if ((PxlToggle ^= 1))
            {
                /* Extract colors at every two pixels */
                Colors = *InputBuffer++;
                Color = Colors >> 4;
            }
            else
            {
                Color = Colors & 0x0F;
            }
            SetPixel(X, Y, Color);
        }

        /* Move the scanline up or down within bitmap bounds */
        if (Y+1 < Bottom)
            pScanLine0 += lStride;
    }
}

/**
 * @brief
 * Blits an RLE-compressed 4-bpp bitmap on the screen.
 *
 * @param[in]   Left
 * @param[in]   Top
 * Left and Top pixel positions where the bitmap is blitted.
 *
 * @param[in]   Width
 * @param[in]   Height
 * The pixel dimensions of the bitmap.
 *
 * @param[in]   Buffer
 * Points to the RLE-compressed bitmap data.
 * The bitmap is always in top-down orientation in memory.
 *
 * @return  None.
 **/
static VOID
RleBitBlt(
    _In_ ULONG Left,
    _In_ ULONG Top,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ PUCHAR Buffer)
{
    ULONG YDelta;
    ULONG x;
    ULONG RleValue, NewRleValue;
    ULONG Color, Color2;
    ULONG i, j;
    ULONG Code;

    if ((Width == 0) || (Height == 0))
        return;

    PrepareForSetPixel();

    /* Set Y height and current X value and start loop */
    YDelta = Top + Height - 1;
    x = Left;
    for (;;)
    {
        /* Get the current value and advance in the buffer */
        RleValue = *Buffer;
        Buffer++;
        if (RleValue)
        {
            /* Check if we've gone past the edge */
            if ((x + RleValue) > (Width + Left))
            {
                /* Fixup the pixel value */
                RleValue = Left - x + Width;
            }

            /* Get the new value */
            NewRleValue = *Buffer;

            /* Get the two colors */
            Color = NewRleValue >> 4;
            Color2 = NewRleValue & 0xF;

            /* Increase buffer position */
            Buffer++;

            /* Check if we need to do a fill */
            if (Color == Color2)
            {
                /* Do a fill and continue the loop */
                RleValue += x;
                VidSolidColorFill(x, YDelta, RleValue - 1, YDelta, (UCHAR)Color);
                x = RleValue;
                continue;
            }

            /* Check if the pixel value is 1 or below */
            if (RleValue > 1)
            {
                /* Set loop variables */
                for (i = (RleValue - 2) / 2 + 1; i > 0; --i)
                {
                    /* Set the pixels */
                    SetPixel(x, YDelta, (UCHAR)Color);
                    x++;
                    SetPixel(x, YDelta, (UCHAR)Color2);
                    x++;

                    /* Decrease pixel value */
                    RleValue -= 2;
                }
            }

            /* Check if there is any value at all */
            if (RleValue)
            {
                /* Set the pixel and increase position */
                SetPixel(x, YDelta, (UCHAR)Color);
                x++;
            }

            /* Start over */
            continue;
        }

        /* Get the current pixel value */
        RleValue = *Buffer;
        Code = RleValue;
        switch (Code)
        {
            /* Case 0 */
            case 0:
            {
                /* Set new x value, decrease distance and restart */
                x = Left;
                YDelta--;
                Buffer++;
                continue;
            }

            /* Case 1 */
            case 1:
            {
                /* Done */
                return;
            }

            /* Case 2 */
            case 2:
            {
                /* Set new x value, decrease distance and restart */
                Buffer++;
                x += *Buffer;
                Buffer++;
                YDelta -= *Buffer;
                Buffer++;
                continue;
            }

            /* Other values */
            default:
            {
                Buffer++;
                break;
            }
        }

        /* Check if we've gone past the edge */
        if ((x + RleValue) > (Width + Left))
        {
            /* Set fixed up loop count */
            i = RleValue - Left - Width + x;

            /* Fixup pixel value */
            RleValue -= i;
        }
        else
        {
            /* Clear loop count */
            i = 0;
        }

        /* Check the value now */
        if (RleValue > 1)
        {
            /* Set loop variables */
            for (j = (RleValue - 2) / 2 + 1; j > 0; --j)
            {
                /* Get the new value */
                NewRleValue = *Buffer;

                /* Get the two colors */
                Color = NewRleValue >> 4;
                Color2 = NewRleValue & 0xF;

                /* Increase buffer position */
                Buffer++;

                /* Set the pixels */
                SetPixel(x, YDelta, (UCHAR)Color);
                x++;
                SetPixel(x, YDelta, (UCHAR)Color2);
                x++;

                /* Decrease pixel value */
                RleValue -= 2;
            }
        }

        /* Check if there is any value at all */
        if (RleValue)
        {
            /* Set the pixel and increase position */
            Color = *Buffer >> 4;
            Buffer++;
            SetPixel(x, YDelta, (UCHAR)Color);
            x++;
            i--;
        }

        /* Check loop count now */
        if ((LONG)i > 0)
        {
            /* Decrease it */
            i--;

            /* Set new position */
            Buffer = Buffer + (i / 2) + 1;
        }

        /* Check if we need to increase the buffer */
        if ((ULONG_PTR)Buffer & 1) Buffer++;
    }
}

/* PUBLIC FUNCTIONS ***********************************************************/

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
    /* Invoke the helper function, expecting a 4bpp format buffer */
    BitBlt(Left, Top, Width, Height, Buffer, 4, (LONG)Stride);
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
     * Invoke the helper function, expecting a 4bpp format buffer.
     * Contrary to VidBufferToScreenBlt(), the buffer Stride (in bytes)
     * is derived from the Width (in pixels).
     *
     * Note that Windows 8+ could have simply used VidBufferToScreenBlt() with
     * a suitable Stride parameter instead of introducing a brand-new export...
     */
    BitBlt(Left, Top, Width, Height, Buffer, 4, (Width + 1) / 2);
}
#endif // (BOOTVID_EXPORTS_VERSION >= _WIN32_WINNT_WIN8) || __REACTOS__

VOID
NTAPI
VidBitBlt(
    _In_ PUCHAR Buffer,
    _In_ ULONG Left,
    _In_ ULONG Top)
{
    PBITMAPINFOHEADER BitmapInfoHeader;
    PUCHAR BitmapOffset;
    ULONG PaletteCount;

    /* Get the bitmap header */
    BitmapInfoHeader = (PBITMAPINFOHEADER)Buffer;

    /* Initialize the palette */
    PaletteCount = BitmapInfoHeader->biClrUsed ?
                   BitmapInfoHeader->biClrUsed : BV_MAX_COLORS;
    InitPaletteWithTable((PULONG)(Buffer + BitmapInfoHeader->biSize),
                         PaletteCount);

    /* Make sure we can support this bitmap */
    ASSERT((BitmapInfoHeader->biBitCount * BitmapInfoHeader->biPlanes) <= 4);

    /* Retrieve the start of the bitmap data */
    BitmapOffset = Buffer + sizeof(BITMAPINFOHEADER) + PaletteCount * sizeof(ULONG);

    /* Check the compression of the bitmap */
    if (BitmapInfoHeader->biCompression == BI_RLE4)
    {
        RleBitBlt(Left,
                  Top,
                  BitmapInfoHeader->biWidth,
                  BitmapInfoHeader->biHeight,
                  BitmapOffset);
    }
    else
    {
        /* Calculate the signed stride in bytes, aligned up to 32 bits */
        LONG lStride;
        lStride = ALIGN_UP_BY(BitmapInfoHeader->biBitCount * BitmapInfoHeader->biWidth, 32) >> 3;

        if (BitmapInfoHeader->biHeight < 0)
        {
            /* Top-down DIB: make the height positive */
            BitmapInfoHeader->biHeight *= -1;
        }
        else
        {
            /* Bottom-up DIB: adjust the start of the bitmap data and negate the stride */
            BitmapOffset += ((BitmapInfoHeader->biHeight - 1) * lStride);
            lStride *= -1;
        }

        BitBlt(Left,
               Top,
               BitmapInfoHeader->biWidth,
               BitmapInfoHeader->biHeight,
               BitmapOffset,
               BitmapInfoHeader->biBitCount,
               lStride);
    }
}
