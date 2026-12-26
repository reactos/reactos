/*
 * PROJECT:     ReactOS API tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Test for NtGdiEngCreateBitmap
 * COPYRIGHT:   Copyright 2026 Oleg Dubinskiy <oleg.dubinskiy@reactos.org>
 */

#include "../win32nt.h"

START_TEST(NtGdiEngCreateBitmap)
{
    BYTE BitmapData[10] = {0x11, 0x22, 0x33};
    ULONG fl = BMF_TOPDOWN | BMF_NOZEROINIT;
    SIZEL sizl = {1, 1};
    PENTRY pEntry;
    HBITMAP hbmp;
    HDC hdcMem;

    /* Test simple params */
    ok((hbmp = NtGdiEngCreateBitmap(sizl, 0, BMF_1BPP, fl, NULL)) != NULL, "hbmp was NULL.\n");
    NtGdiEngDeleteSurface((HSURF)hbmp);

    /* Test all zero */
    sizl.cx = sizl.cy = 0;
    ok_ptr(NtGdiEngCreateBitmap(sizl, 0, 0, 0, NULL), NULL);

    /* Test cx == 0 */
    sizl.cy = 1;
    ok_ptr(NtGdiEngCreateBitmap(sizl, 0, BMF_1BPP, fl, NULL), NULL);

    /* Test negative cx */
    sizl.cx = -10;
    ok_ptr(NtGdiEngCreateBitmap(sizl, 0, BMF_1BPP, fl, NULL), NULL);

    /* Test cy == 0 */
    sizl.cx = 1;
    sizl.cy = 0;
    ok_ptr(NtGdiEngCreateBitmap(sizl, 0, BMF_1BPP, fl, NULL), NULL);

    /* Test negative cy */
    sizl.cy = -10;
    ok_ptr(NtGdiEngCreateBitmap(sizl, 0, BMF_1BPP, fl, NULL), NULL);

    /* Test negative cy and valid pvBits */
    fl &= ~BMF_NOZEROINIT;
    ok_ptr(NtGdiEngCreateBitmap(sizl, 0, BMF_1BPP, fl, BitmapData), NULL);

    /* Test negative cy and invalid pvBits */
    ok_ptr(NtGdiEngCreateBitmap(sizl, 0, BMF_1BPP, fl, (BYTE*)(LONG_PTR)0x80001234), NULL);

    /* Test huge size */
    sizl.cx = sizl.cy = 100000;
    fl |= BMF_NOZEROINIT;
    ok_ptr(NtGdiEngCreateBitmap(sizl, 12500, BMF_1BPP, fl, NULL), NULL);

    /* Test extra huge size */
    ok_ptr(NtGdiEngCreateBitmap(sizl, 400000, BMF_32BPP, fl, NULL), NULL);

    /* Test huge size and valid pvBits */
    fl &= ~BMF_NOZEROINIT;
    ok_ptr(NtGdiEngCreateBitmap(sizl, 12500, BMF_1BPP, fl, BitmapData), NULL);

    /* Test huge size and invalid pvBits */
    ok_ptr(NtGdiEngCreateBitmap(sizl, 12500, BMF_1BPP, fl, (BYTE*)(LONG_PTR)0x80001234), NULL);

    /* Test invalid iFormat */
    sizl.cx = sizl.cy = 1;
    fl |= BMF_NOZEROINIT;
    ok_ptr(NtGdiEngCreateBitmap(sizl, 0, 0, fl, NULL), NULL);
    ok_ptr(NtGdiEngCreateBitmap(sizl, 0, 11, fl, NULL), NULL);

    /* Test invalid lWidth */
    ok((hbmp = NtGdiEngCreateBitmap(sizl, 0x80001234, BMF_1BPP, fl, NULL)) != NULL, "hbmp was NULL.\n");
    NtGdiEngDeleteSurface((HSURF)hbmp);

    /* Test invalid lWidth and pvBits */
    fl &= ~BMF_NOZEROINIT;
    ok_ptr(NtGdiEngCreateBitmap(sizl, 0x80001234, BMF_1BPP, fl, (BYTE*)(LONG_PTR)0x80001234), NULL);

    /* Test invalid lWidth and valid pvBits */
    ok_ptr(NtGdiEngCreateBitmap(sizl, 0x80001234, BMF_1BPP, fl, BitmapData), NULL);

    /* Test bad pointer */
    ok_ptr(NtGdiEngCreateBitmap(sizl, 0, BMF_1BPP, fl, (BYTE*)(LONG_PTR)0x80001234), NULL);

    /* Test pointer alignment */
    ok_ptr(NtGdiEngCreateBitmap(sizl, 0, BMF_1BPP, fl, &BitmapData[1]), NULL);

    /* Test normal params */
    sizl.cx = 5;
    sizl.cy = 7;
    fl |= BMF_NOZEROINIT;
    ok((hbmp = NtGdiEngCreateBitmap(sizl, 0, BMF_4BPP, fl, NULL)) != NULL, "hbmp was NULL.\n");
    NtGdiEngDeleteSurface((HSURF)hbmp);

    /* Test bitmap buffer */
    fl &= ~BMF_NOZEROINIT;
    ok((hbmp = NtGdiEngCreateBitmap(sizl, 4, BMF_4BPP, fl, BitmapData)) != NULL, "hbmp was NULL.\n");
    ok((int)GDI_HANDLE_GET_TYPE(hbmp) == GDI_OBJECT_TYPE_BITMAP, "Expected GDI_OBJECT_TYPE_BITMAP, got %lu\n", GDI_HANDLE_GET_TYPE(hbmp));
    pEntry = &GdiHandleTable[GDI_HANDLE_GET_INDEX(hbmp)];
    ok(pEntry->einfo.pobj != NULL, "pEntry->einfo.pobj was NULL.\n");
    ok_long(pEntry->ObjectOwner.ulObj, GetCurrentProcessId());
    ok((hdcMem = CreateCompatibleDC(NULL)) != NULL, "hdcMem was NULL\n");
#if 0 // FIXME: these are failing on Windows
    ok_ptr(SelectObject(hdcMem, hbmp), NULL);
    ok(GetPixel(hdcMem, 0, 0) != CLR_INVALID, "pixel color was CLR_INVALID\n");
    BitmapData[0] = 0x44;
    ok_int(GetPixel(hdcMem, 0, 0), 0x44);
    ok(SelectObject(hdcMem, NULL) != NULL, "hbmp was NULL\n");
#endif
    ok_int(DeleteObject(hdcMem), TRUE);
    ok_int(DeleteObject(hbmp), TRUE);

    /* Test inversed (bottom-up) bitmap */
    fl &= ~BMF_TOPDOWN;
    ok((hbmp = NtGdiEngCreateBitmap(sizl, 0, BMF_4BPP, fl, NULL)) != NULL, "hbmp was NULL.\n");
    NtGdiEngDeleteSurface((HSURF)hbmp);
}
