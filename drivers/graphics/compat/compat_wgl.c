/* Glass9x app-local OPENGL32.DLL WGL 1.1 compatibility complement.
 *
 * Compiled alongside sibling ../gl/g9xgl.c into ../build/OPENGL32.DLL without
 * modifying ../gl/. Each entry point below is enabled via compat_wgl_defs.h
 * only when absent from ../gl/g9xgl.def, preventing duplicate-symbol collisions
 * as sibling ../gl/g9xgl.c evolves.
 */
#define _GDI32_
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef WINVER
#define WINVER 0x0400
#endif

#include <windows.h>
#include "compat_wgl_defs.h"

/* Defined by sibling ../gl/g9xgl.c (not declared in MinGW <wingdi.h>). */
extern BOOL WINAPI wglSwapBuffers(HDC hdc);

/* Non-exported internal shims resolved ahead of -lgdi32.
 * Sibling ../gl/g9xgl.c falls back to GDI32!GetPixelFormat and
 * GDI32!DescribePixelFormat when built as standalone G9XGL.DLL. When built
 * into app-local OPENGL32.DLL, GDI32 forwards those calls right back into
 * OPENGL32!wglGetPixelFormat and OPENGL32!wglDescribePixelFormat, causing
 * infinite mutual recursion and stack overflow whenever GetPixelFormat is
 * called before SetPixelFormat or DescribePixelFormat/SetPixelFormat is probed
 * for iPixelFormat != 1. Resolving them internally breaks that loop cleanly
 * without modifying ../gl/g9xgl.c. */
int WINAPI GetPixelFormat(HDC hdc) {
    (void)hdc;
    return 0;
}

int WINAPI DescribePixelFormat(HDC hdc, int iPixelFormat, UINT nBytes,
                               LPPIXELFORMATDESCRIPTOR ppfd) {
    (void)hdc;
    (void)iPixelFormat;
    (void)nBytes;
    (void)ppfd;
    SetLastError(ERROR_INVALID_PARAMETER);
    return 0;
}

#ifdef COMPAT_NEED_wglCopyContext
BOOL WINAPI wglCopyContext(HGLRC hglrcSrc, HGLRC hglrcDst, UINT mask) {
    (void)hglrcSrc;
    (void)hglrcDst;
    (void)mask;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
#endif

#ifdef COMPAT_NEED_wglCreateLayerContext
HGLRC WINAPI wglCreateLayerContext(HDC hdc, int iLayerPlane) {
    if (iLayerPlane == 0)
        return wglCreateContext(hdc);
    SetLastError(ERROR_NOT_SUPPORTED);
    return NULL;
}
#endif

#ifdef COMPAT_NEED_wglDescribeLayerPlane
BOOL WINAPI wglDescribeLayerPlane(HDC hdc, int iPixelFormat, int iLayerPlane,
                                  UINT nBytes, LPLAYERPLANEDESCRIPTOR plpd) {
    (void)hdc;
    (void)iPixelFormat;
    (void)iLayerPlane;
    (void)nBytes;
    (void)plpd;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
#endif

#ifdef COMPAT_NEED_wglGetDefaultProcAddress
PROC WINAPI wglGetDefaultProcAddress(LPCSTR lpszProc) {
    return wglGetProcAddress(lpszProc);
}
#endif

#ifdef COMPAT_NEED_wglGetLayerPaletteEntries
int WINAPI wglGetLayerPaletteEntries(HDC hdc, int iLayerPlane, int iStart,
                                     int cEntries, COLORREF *pcr) {
    (void)hdc;
    (void)iLayerPlane;
    (void)iStart;
    (void)cEntries;
    (void)pcr;
    SetLastError(ERROR_NOT_SUPPORTED);
    return 0;
}
#endif

#ifdef COMPAT_NEED_wglRealizeLayerPalette
BOOL WINAPI wglRealizeLayerPalette(HDC hdc, int iLayerPlane, BOOL bRealize) {
    (void)hdc;
    (void)iLayerPlane;
    (void)bRealize;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
#endif

#ifdef COMPAT_NEED_wglSetLayerPaletteEntries
int WINAPI wglSetLayerPaletteEntries(HDC hdc, int iLayerPlane, int iStart,
                                     int cEntries, CONST COLORREF *pcr) {
    (void)hdc;
    (void)iLayerPlane;
    (void)iStart;
    (void)cEntries;
    (void)pcr;
    SetLastError(ERROR_NOT_SUPPORTED);
    return 0;
}
#endif

#ifdef COMPAT_NEED_wglShareLists
BOOL WINAPI wglShareLists(HGLRC hglrc1, HGLRC hglrc2) {
    (void)hglrc1;
    (void)hglrc2;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
#endif

#ifdef COMPAT_NEED_wglSwapLayerBuffers
BOOL WINAPI wglSwapLayerBuffers(HDC hdc, UINT fuPlanes) {
    if (fuPlanes == WGL_SWAP_MAIN_PLANE)
        return wglSwapBuffers(hdc);
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
#endif

#ifdef COMPAT_NEED_wglSwapMultipleBuffers
DWORD WINAPI wglSwapMultipleBuffers(UINT cBuffers, CONST WGLSWAP *pBuffers) {
    UINT i;
    DWORD swapped = 0u;
    if (cBuffers == 0u)
        return 0u;
    if (!pBuffers || cBuffers > WGL_SWAPMULTIPLE_MAX) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0u;
    }
    for (i = 0u; i < cBuffers; i++) {
        if (pBuffers[i].uiFlags != WGL_SWAP_MAIN_PLANE) {
            SetLastError(ERROR_NOT_SUPPORTED);
            return 0u;
        }
    }
    for (i = 0u; i < cBuffers; i++) {
        if (!wglSwapBuffers(pBuffers[i].hdc))
            return swapped;
        swapped++;
    }
    return swapped;
}
#endif

#ifdef COMPAT_NEED_wglUseFontBitmapsA
BOOL WINAPI wglUseFontBitmapsA(HDC hdc, DWORD dwFirst, DWORD dwCount, DWORD listBase) {
    (void)hdc;
    (void)dwFirst;
    (void)dwCount;
    (void)listBase;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
#endif

#ifdef COMPAT_NEED_wglUseFontBitmapsW
BOOL WINAPI wglUseFontBitmapsW(HDC hdc, DWORD dwFirst, DWORD dwCount, DWORD listBase) {
    (void)hdc;
    (void)dwFirst;
    (void)dwCount;
    (void)listBase;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
#endif

#ifdef COMPAT_NEED_wglUseFontOutlinesA
BOOL WINAPI wglUseFontOutlinesA(HDC hdc, DWORD first, DWORD count, DWORD listBase,
                                FLOAT deviation, FLOAT extrusion, int format,
                                LPGLYPHMETRICSFLOAT lpgmf) {
    (void)hdc;
    (void)first;
    (void)count;
    (void)listBase;
    (void)deviation;
    (void)extrusion;
    (void)format;
    (void)lpgmf;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
#endif

#ifdef COMPAT_NEED_wglUseFontOutlinesW
BOOL WINAPI wglUseFontOutlinesW(HDC hdc, DWORD first, DWORD count, DWORD listBase,
                                FLOAT deviation, FLOAT extrusion, int format,
                                LPGLYPHMETRICSFLOAT lpgmf) {
    (void)hdc;
    (void)first;
    (void)count;
    (void)listBase;
    (void)deviation;
    (void)extrusion;
    (void)format;
    (void)lpgmf;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
#endif

/* Keep translation unit non-empty under -Wpedantic if all stubs are native. */
typedef int g9x_compat_wgl_nonempty;
