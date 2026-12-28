/* Glass9x GLDEMO.EXE: independent illustrative E2E test client for G9XGL.DLL.
 *
 * Dynamically links G9XGL.DLL (app-local OpenGL 1.1 frontend) and G9XGPU.DLL
 * (parent backend) as a real Win32 client, renders a single known RGB-shaded
 * triangle via ordinary GL 1.1 calls, verifies explicit unsupported error
 * handling, verifies pixel readback through both g9_read() and glReadPixels(),
 * verifies wglSwapBuffers() -> g9_present() into a Win32 32-bit DIBSection,
 * and emits fixed sanitized [G9GL] COM1 markers on Windows 9x only.
 *
 * Options:
 *   /nomarkers  Suppress COM1 0x3F8 markers even on Windows 9x.
 *   /show       After the E2E check, display the triangle in a 320x240 window.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef WINVER
#define WINVER 0x0400
#endif

#include <windows.h>
#include <GL/gl.h>
#include "../g9xgpu.h"
#include "g9xgl.h"

#define DEMO_W 320u
#define DEMO_H 240u
#define CLEAR_ARGB 0xFF102030u

/* Non-const initialized global ensures non-zero PE32 BaseOfData on Win9x. */
static volatile DWORD g_data_anchor = 0x39474431u;
static int g_emit_com1;

static void zero_bytes(void *ptr, unsigned n) {
    volatile unsigned char *p = (volatile unsigned char *)ptr;
    unsigned i;
    for (i = 0u; i < n; i++)
        p[i] = 0u;
}

static int is_win9x(void) {
    OSVERSIONINFOA ovi;
    zero_bytes(&ovi, (unsigned)sizeof(ovi));
    ovi.dwOSVersionInfoSize = (DWORD)sizeof(ovi);
    if (!GetVersionExA(&ovi))
        return 0;
    return (ovi.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS &&
            ovi.dwMajorVersion == 4u) ? 1 : 0;
}

/* Emit fixed sanitized compile-time ASCII literals to COM1 on Win9x only. */
static void emit_marker(const char *s) {
    if (!g_emit_com1)
        return;
    for (; *s; s++)
        __asm__ __volatile__("outb %%al,%%dx" : : "a"(*s), "d"((WORD)0x3f8));
}

static int arg_eq_ci(const char *start, unsigned len, const char *lit) {
    unsigned i = 0u;
    while (lit[i] != '\0') {
        char a, b;
        if (i >= len)
            return 0;
        a = start[i];
        b = lit[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z') b = (char)(b + ('a' - 'A'));
        if (a != b)
            return 0;
        i++;
    }
    return (i == len) ? 1 : 0;
}

static void parse_cmdline(int *opt_nomarkers, int *opt_show) {
    const char *p = GetCommandLineA();
    *opt_nomarkers = 0;
    *opt_show = 0;
    if (!p)
        return;

    /* Skip executable name (argv[0]). */
    if (*p == '"') {
        p++;
        while (*p && *p != '"')
            p++;
        if (*p == '"')
            p++;
    } else {
        while (*p && *p != ' ' && *p != '\t')
            p++;
    }

    while (*p) {
        const char *tok;
        unsigned len = 0u;
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        tok = p;
        while (*p && *p != ' ' && *p != '\t') {
            p++;
            len++;
        }
        if (arg_eq_ci(tok, len, "/nomarkers"))
            *opt_nomarkers = 1;
        else if (arg_eq_ci(tok, len, "/show"))
            *opt_show = 1;
    }
}

static unsigned chan_a(unsigned argb) { return (argb >> 24) & 0xFFu; }
static unsigned chan_r(unsigned argb) { return (argb >> 16) & 0xFFu; }
static unsigned chan_g(unsigned argb) { return (argb >> 8) & 0xFFu; }
static unsigned chan_b(unsigned argb) { return argb & 0xFFu; }

static void draw_known_triangle(void) {
    glViewport(0, 0, (GLsizei)DEMO_W, (GLsizei)DEMO_H);
    glClearColor(16.0f / 255.0f, 32.0f / 255.0f, 48.0f / 255.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, (GLdouble)DEMO_W, 0.0, (GLdouble)DEMO_H, -1.0, 1.0);

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glPushMatrix();
    glTranslatef(160.0f, 120.0f, 0.0f);

    glShadeModel(GL_SMOOTH);
    glBegin(GL_TRIANGLES);
        /* Top apex: OpenGL (160, 210) -> G9 top-left (160, 30), pure Red */
        glColor3f(1.0f, 0.0f, 0.0f);
        glVertex3f(0.0f, 90.0f, 0.0f);
        /* Bottom-left: OpenGL (60, 30) -> G9 top-left (60, 210), pure Green */
        glColor3f(0.0f, 1.0f, 0.0f);
        glVertex3f(-100.0f, -90.0f, 0.0f);
        /* Bottom-right: OpenGL (260, 30) -> G9 top-left (260, 210), pure Blue */
        glColor3f(0.0f, 0.0f, 1.0f);
        glVertex3f(100.0f, -90.0f, 0.0f);
    glEnd();

    glPopMatrix();
    glFlush();
}

static int verify_unsupported_and_errors(HDC hdc) {
    GLuint tex = 0u;

    /* Single-context limit: second context must fail cleanly. */
    if (wglCreateContext(hdc) != NULL)
        return 0;

    /* Supported fixed-function depth, blend, and 2D texture state toggles
     * (no extra GPU draws so the single-draw probe trace stays unchanged). */
    glEnable(GL_DEPTH_TEST);
    if (glGetError() != GL_NO_ERROR || glIsEnabled(GL_DEPTH_TEST) != GL_TRUE)
        return 0;
    glDepthFunc(GL_LEQUAL);
    if (glGetError() != GL_NO_ERROR)
        return 0;
    glDepthFunc(GL_GREATER);
    if (glGetError() != GL_NO_ERROR)
        return 0;
    glDepthFunc(GL_LESS);
    glDepthMask(GL_FALSE);
    glDepthMask(GL_TRUE);
    glClearDepth(1.0);
    glClear(GL_DEPTH_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST);
    if (glGetError() != GL_NO_ERROR || glIsEnabled(GL_DEPTH_TEST) != GL_FALSE)
        return 0;

    glEnable(GL_BLEND);
    if (glGetError() != GL_NO_ERROR || glIsEnabled(GL_BLEND) != GL_TRUE)
        return 0;
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    if (glGetError() != GL_NO_ERROR)
        return 0;
    glBlendFunc(GL_ONE, GL_ONE);
    if (glGetError() != GL_NO_ERROR)
        return 0;
    glBlendFunc(GL_ONE, GL_ZERO);
    glDisable(GL_BLEND);
    if (glGetError() != GL_NO_ERROR || glIsEnabled(GL_BLEND) != GL_FALSE)
        return 0;

    glEnable(GL_TEXTURE_2D);
    if (glGetError() != GL_NO_ERROR || glIsEnabled(GL_TEXTURE_2D) != GL_TRUE)
        return 0;
    glGenTextures(1, &tex);
    if (glGetError() != GL_NO_ERROR || tex == 0u || glIsTexture(tex))
        return 0;
    glBindTexture(GL_TEXTURE_2D, tex);
    if (!glIsTexture(tex)) return 0;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    if (glGetError() != GL_NO_ERROR)
        return 0;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    if (glGetError() != GL_NO_ERROR)
        return 0;
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDeleteTextures(1, &tex);
    if (glIsTexture(tex)) return 0;
    glDisable(GL_TEXTURE_2D);
    if (glGetError() != GL_NO_ERROR || glIsEnabled(GL_TEXTURE_2D) != GL_FALSE)
        return 0;

    /* Known unsupported capabilities: glEnable fails with GL_INVALID_OPERATION. */
    glEnable(GL_STENCIL_TEST);
    if (glGetError() != GL_INVALID_OPERATION || glIsEnabled(GL_STENCIL_TEST) != GL_FALSE)
        return 0;

    /* Benign glDisable of already-disabled unsupported capabilities must succeed. */
    glDisable(GL_STENCIL_TEST);
    if (glGetError() != GL_NO_ERROR)
        return 0;

    /* Stencil clear and a nested primitive remain invalid operations;
     * GL_TEXTURE matrix stack is now supported. */
    glClear(GL_STENCIL_BUFFER_BIT);
    if (glGetError() != GL_INVALID_OPERATION)
        return 0;

    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    if (glGetError() != GL_NO_ERROR)
        return 0;

    glBegin(GL_LINES);
    glBegin(GL_TRIANGLES);
    glEnd();
    if (glGetError() != GL_INVALID_OPERATION)
        return 0;

    /* Unknown enum & invalid negative viewport dimensions. */
    glEnable((GLenum)0xDEADBEEFu);
    if (glGetError() != GL_INVALID_ENUM)
        return 0;

    glViewport(0, 0, -1, 100);
    if (glGetError() != GL_INVALID_VALUE)
        return 0;

    return (glGetError() == GL_NO_ERROR) ? 1 : 0;
}

static int run_e2e_probe(void) {
    BITMAPINFO bmi;
    PIXELFORMATDESCRIPTOR pfd, pfd_desc;
    HDC hdc = NULL;
    HBITMAP hbmp = NULL;
    HGDIOBJ old_obj = NULL;
    DWORD *dib_bits = NULL;
    HGLRC hglrc = NULL;
    int pf;
    GLint vp[4], dims[2], depth_bits = -1, max_tex = -1;
    unsigned bg0 = 0u, bg1 = 0u, bg2 = 0u, bg3 = 0u;
    unsigned top_px = 0u, bl_px = 0u, br_px = 0u, mid_px = 0u;
    unsigned char rgba[4], rgb[3], bgra[4];
    int ok = 1;

    emit_marker("[G9GL] start\r\n");

    hdc = CreateCompatibleDC(NULL);
    if (!hdc) {
        emit_marker("[G9GL] ctx fail\r\n");
        emit_marker("[G9GL] fail\r\n");
        return 0;
    }

    zero_bytes(&bmi, (unsigned)sizeof(bmi));
    bmi.bmiHeader.biSize = (DWORD)sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = (LONG)DEMO_W;
    bmi.bmiHeader.biHeight = -(LONG)DEMO_H; /* top-down 32-bit DIB */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    hbmp = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, (void **)&dib_bits, NULL, 0u);
    if (!hbmp || !dib_bits) {
        DeleteDC(hdc);
        emit_marker("[G9GL] ctx fail\r\n");
        emit_marker("[G9GL] fail\r\n");
        return 0;
    }
    old_obj = SelectObject(hdc, hbmp);
    zero_bytes(dib_bits, DEMO_W * DEMO_H * 4u);

    zero_bytes(&pfd, (unsigned)sizeof(pfd));
    pfd.nSize = (WORD)sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_BITMAP | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 24;

    pf = wglChoosePixelFormat(hdc, &pfd);
    zero_bytes(&pfd_desc, (unsigned)sizeof(pfd_desc));
    if (pf != 1 ||
        !wglSetPixelFormat(hdc, pf, &pfd) ||
        wglGetPixelFormat(hdc) != 1 ||
        wglDescribePixelFormat(hdc, 1, (UINT)sizeof(pfd_desc), &pfd_desc) != 1 ||
        pfd_desc.cDepthBits != 16 ||
        pfd_desc.cColorBits != 24) {
        ok = 0;
    }

    if (ok) {
        hglrc = wglCreateContext(hdc);
        if (!hglrc || !wglMakeCurrent(hdc, hglrc) ||
            wglGetCurrentContext() != hglrc || wglGetCurrentDC() != hdc) {
            ok = 0;
        }
    }

    if (ok) {
        if (glGetError() != GL_NO_ERROR ||
            glGetString(GL_VENDOR) == NULL ||
            glGetString(GL_RENDERER) == NULL ||
            glGetString(GL_VERSION) == NULL ||
            glGetString(GL_EXTENSIONS) == NULL) {
            ok = 0;
        } else {
            glGetIntegerv(GL_VIEWPORT, vp);
            glGetIntegerv(GL_MAX_VIEWPORT_DIMS, dims);
            glGetIntegerv(GL_DEPTH_BITS, &depth_bits);
            glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_tex);
            if (vp[0] != 0 || vp[1] != 0 || vp[2] != (GLint)DEMO_W || vp[3] != (GLint)DEMO_H ||
                dims[0] != 640 || dims[1] != 480 || depth_bits != 16 || max_tex != 256 ||
                glGetError() != GL_NO_ERROR) {
                ok = 0;
            }
        }
    }

    emit_marker(ok ? "[G9GL] ctx ok\r\n" : "[G9GL] ctx fail\r\n");
    if (!ok)
        goto cleanup;

    if (!verify_unsupported_and_errors(hdc)) {
        ok = 0;
        emit_marker("[G9GL] err fail\r\n");
        goto cleanup;
    }
    emit_marker("[G9GL] err ok\r\n");

    draw_known_triangle();
    if (glGetError() != GL_NO_ERROR) {
        ok = 0;
        emit_marker("[G9GL] draw fail\r\n");
        goto cleanup;
    }
    emit_marker("[G9GL] draw ok\r\n");

    /* Direct parent backend readback checks (G9 top-left coordinates). */
    if (!g9_read(10u, 10u, &bg0) || !g9_read(309u, 229u, &bg1) ||
        !g9_read(160u, 10u, &bg2) || !g9_read(160u, 225u, &bg3) ||
        !g9_read(160u, 40u, &top_px) ||
        !g9_read(78u, 204u, &bl_px) ||
        !g9_read(241u, 204u, &br_px) ||
        !g9_read(160u, 150u, &mid_px)) {
        ok = 0;
    } else {
        /* Exact background clear verification */
        if (bg0 != CLEAR_ARGB || bg1 != CLEAR_ARGB ||
            bg2 != CLEAR_ARGB || bg3 != CLEAR_ARGB)
            ok = 0;
        /* Top apex interior: strongly Red */
        if (chan_a(top_px) != 0xFFu ||
            chan_r(top_px) < 220u || chan_g(top_px) > 25u || chan_b(top_px) > 25u)
            ok = 0;
        /* Bottom-left interior: strongly Green */
        if (chan_a(bl_px) != 0xFFu ||
            chan_g(bl_px) < 200u || chan_r(bl_px) > 25u || chan_b(bl_px) > 35u)
            ok = 0;
        /* Bottom-right interior: strongly Blue */
        if (chan_a(br_px) != 0xFFu ||
            chan_b(br_px) < 200u || chan_r(br_px) > 25u || chan_g(br_px) > 35u)
            ok = 0;
        /* Centroid (160, 150): interpolated RGB (~84, ~85, ~86) */
        if (chan_a(mid_px) != 0xFFu ||
            chan_r(mid_px) < 80u || chan_r(mid_px) > 89u ||
            chan_g(mid_px) < 80u || chan_g(mid_px) > 89u ||
            chan_b(mid_px) < 80u || chan_b(mid_px) > 89u)
            ok = 0;
    }
    emit_marker(ok ? "[G9GL] readback ok\r\n" : "[G9GL] readback fail\r\n");
    if (!ok)
        goto cleanup;

    /* GL frontend readback consistency against g9_read (bottom-left GL origin). */
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(160, (GLint)(DEMO_H - 1u - 40u), 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glReadPixels(160, (GLint)(DEMO_H - 1u - 150u), 1, 1, GL_RGB, GL_UNSIGNED_BYTE, rgb);
    glReadPixels(10, (GLint)(DEMO_H - 1u - 10u), 1, 1, GL_BGRA_EXT, GL_UNSIGNED_BYTE, bgra);

    if (glGetError() != GL_NO_ERROR ||
        rgba[0] != chan_r(top_px) || rgba[1] != chan_g(top_px) ||
        rgba[2] != chan_b(top_px) || rgba[3] != 0xFFu ||
        rgb[0] != chan_r(mid_px) || rgb[1] != chan_g(mid_px) || rgb[2] != chan_b(mid_px) ||
        bgra[0] != chan_b(CLEAR_ARGB) || bgra[1] != chan_g(CLEAR_ARGB) ||
        bgra[2] != chan_r(CLEAR_ARGB) || bgra[3] != 0xFFu) {
        ok = 0;
    }
    emit_marker(ok ? "[G9GL] glread ok\r\n" : "[G9GL] glread fail\r\n");
    if (!ok)
        goto cleanup;

    /* Present via wglSwapBuffers -> g9_present(hdc, 0, 0) into 32bpp DIBSection. */
    if (!wglSwapBuffers(hdc)) {
        ok = 0;
    } else {
        GdiFlush();
        if ((dib_bits[10u * DEMO_W + 10u] & 0x00FFFFFFu) != (CLEAR_ARGB & 0x00FFFFFFu) ||
            (dib_bits[40u * DEMO_W + 160u] & 0x00FFFFFFu) != (top_px & 0x00FFFFFFu) ||
            (dib_bits[150u * DEMO_W + 160u] & 0x00FFFFFFu) != (mid_px & 0x00FFFFFFu)) {
            ok = 0;
        }
    }
    emit_marker(ok ? "[G9GL] present ok\r\n" : "[G9GL] present fail\r\n");

cleanup:
    {
        int clean_ok = 1;
        if (hglrc) {
            if (!wglMakeCurrent(NULL, NULL) || wglGetCurrentContext() != NULL)
                clean_ok = 0;
            if (!wglDeleteContext(hglrc))
                clean_ok = 0;
        }
        if (old_obj)
            SelectObject(hdc, old_obj);
        if (hbmp)
            DeleteObject(hbmp);
        if (hdc)
            DeleteDC(hdc);
        emit_marker(clean_ok ? "[G9GL] cleanup ok\r\n" : "[G9GL] cleanup fail\r\n");
        if (!clean_ok)
            ok = 0;
    }

    emit_marker(ok ? "[G9GL] pass\r\n" : "[G9GL] fail\r\n");
    return ok;
}

/* Optional interactive window display (/show) exercising real Window DC path. */
static HGLRC g_win_rc;
static HDC g_win_dc;

static LRESULT CALLBACK demo_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC paint_dc = BeginPaint(hwnd, &ps);
        if (g_win_rc && g_win_dc && wglMakeCurrent(g_win_dc, g_win_rc)) {
            draw_known_triangle();
            wglSwapBuffers(paint_dc);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_KEYDOWN && wp == VK_ESCAPE) {
        DestroyWindow(hwnd);
        return 0;
    }
    if (msg == WM_DESTROY) {
        if (g_win_rc) {
            wglMakeCurrent(NULL, NULL);
            wglDeleteContext(g_win_rc);
            g_win_rc = NULL;
        }
        if (g_win_dc) {
            ReleaseDC(hwnd, g_win_dc);
            g_win_dc = NULL;
        }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static void show_window_demo(void) {
    WNDCLASSA wc;
    RECT rc;
    HWND hwnd;
    MSG msg;
    PIXELFORMATDESCRIPTOR pfd;
    int pf;
    HINSTANCE hinst = GetModuleHandleA(NULL);

    zero_bytes(&wc, (unsigned)sizeof(wc));
    wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = demo_wndproc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = "G9XGLDemoWnd";
    if (!RegisterClassA(&wc))
        return;

    rc.left = 0;
    rc.top = 0;
    rc.right = (LONG)DEMO_W;
    rc.bottom = (LONG)DEMO_H;
    AdjustWindowRect(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);

    hwnd = CreateWindowExA(0u, "G9XGLDemoWnd", "Glass9x G9XGL Demo",
                           WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                           CW_USEDEFAULT, CW_USEDEFAULT,
                           (int)(rc.right - rc.left), (int)(rc.bottom - rc.top),
                           NULL, NULL, hinst, NULL);
    if (!hwnd)
        return;

    g_win_dc = GetDC(hwnd);
    if (g_win_dc) {
        zero_bytes(&pfd, (unsigned)sizeof(pfd));
        pfd.nSize = (WORD)sizeof(pfd);
        pfd.nVersion = 1;
        pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        pfd.iPixelType = PFD_TYPE_RGBA;
        pfd.cColorBits = 24;
        pf = wglChoosePixelFormat(g_win_dc, &pfd);
        if (pf == 1 && wglSetPixelFormat(g_win_dc, pf, &pfd))
            g_win_rc = wglCreateContext(g_win_dc);
    }

    InvalidateRect(hwnd, NULL, FALSE);
    UpdateWindow(hwnd);
    while (GetMessageA(&msg, NULL, 0u, 0u) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

void WINAPI WinMainCRTStartup(void) {
    int opt_nomarkers = 0;
    int opt_show = 0;
    int passed;

    g_data_anchor ^= 1u;
    parse_cmdline(&opt_nomarkers, &opt_show);
    g_emit_com1 = (!opt_nomarkers && is_win9x()) ? 1 : 0;

    passed = run_e2e_probe();
    if (passed && opt_show)
        show_window_demo();

    ExitProcess(passed ? 0u : 1u);
}
