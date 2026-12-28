/* Glass9x GLTEST.EXE: freestanding i486 unmodified standard Win32 OpenGL 1.1
 * compatibility test and bounded benchmark client.
 *
 * Linked ONLY against system -lopengl32 -lgdi32 -luser32 -lkernel32 with zero
 * private G9 headers, zero private G9 calls, zero CRT, and zero dialogs.
 *
 * Automated test sequence (real 320x240 CS_OWNDC Win32 window HDC):
 *   1. GDI32 ChoosePixelFormat / SetPixelFormat / GetPixelFormat /
 *      DescribePixelFormat + WGL wglCreateContext / wglMakeCurrent +
 *      GL_DOUBLEBUFFER interop check.
 *   2. Textured 2x2 RGBA GL_NEAREST normalized affine UV + GL_REPLACE
 *      (contrasting dark vertex color proves GL_REPLACE vs GL_MODULATE),
 *      verified across all 4 texel centers + background via glReadPixels.
 *   3. Depth GL_LESS test (clear depth 1.0, mid pass, far pass/reject,
 *      near pass + depth write, mid-near reject over near & pass over mid,
 *      equal-Z strict reject under GL_LESS), verified via glReadPixels.
 *   4. GL_SRC_ALPHA / GL_ONE_MINUS_SRC_ALPHA blending: untextured alpha=128
 *      and alpha=0 plus textured 2x2 RGBA GL_REPLACE + GL_BLEND with alphas
 *      128/0/255/64, verified via glReadPixels, followed by GDI32 SwapBuffers.
 *   5. Fixed bounded timed loop of 20 simple opaque triangles + glFinish +
 *      SwapBuffers, reporting elapsed ms/us on Win9x COM1 and in GLTEST.TXT.
 *
 * Optional command-line switches:
 *   /nomarkers    Suppress COM1 0x3F8 output even on Windows 9x.
 *   /nofile       Skip writing the local text result file.
 *   /glass9x      Require GL_VENDOR == "Glass9x" (exit 10 otherwise).
 *   /out:<path>   Write result text file to <path> instead of sibling GLTEST.TXT.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef WINVER
#define WINVER 0x0400
#endif

#include <windows.h>
#include <GL/gl.h>

#define TEST_W       320
#define TEST_H       240
#define BENCH_TRIS   20u
#define WND_CLASS    "Glass9xGLTestWnd"

enum {
    EXIT_OK             = 0u,
    EXIT_WND_CLASS      = 1u,
    EXIT_WND_CREATE     = 2u,
    EXIT_WND_RECT       = 3u,
    EXIT_DC_GET         = 4u,
    EXIT_PF_CHOOSE      = 5u,
    EXIT_PF_SET         = 6u,
    EXIT_PF_VERIFY      = 7u,
    EXIT_CTX_CREATE     = 8u,
    EXIT_CTX_CURRENT    = 9u,
    EXIT_WRONG_VENDOR   = 10u,
    EXIT_GDI_INTEROP    = 11u,
    EXIT_INIT_GL_ERR    = 12u,
    EXIT_TEX_GL_ERR     = 13u,
    EXIT_TEX_READBACK   = 14u,
    EXIT_DEPTH_GL_ERR   = 15u,
    EXIT_DEPTH_READBACK = 16u,
    EXIT_BLEND_GL_ERR   = 17u,
    EXIT_BLEND_READBACK = 18u,
    EXIT_SWAP_FAILED    = 19u,
    EXIT_BENCH_GL_ERR   = 20u,
    EXIT_BENCH_SWAP     = 21u,
    EXIT_CLEANUP_FAILED = 22u
};

enum {
    VENDOR_OTHER     = 0,
    VENDOR_GLASS9X   = 1,
    VENDOR_MICROSOFT = 2
};

typedef struct {
    int opt_nomarkers;
    int opt_nofile;
    int opt_require_glass9x;
    char out_path[MAX_PATH];

    int vendor_kind;
    char vendor_str[64];
    char renderer_str[96];
    char version_str[64];

    int pf_index;
    int color_bits;
    int depth_bits;
    int double_buffer;
    int win_w;
    int win_h;

    int tex_pass;
    int depth_pass;
    int blend_pass;
    int swap_pass;
    int bench_pass;
    int cleanup_pass;

    int bench_used_qpc;
    DWORD bench_draw_ms;
    DWORD bench_draw_us;
    DWORD bench_swap_ms;
    DWORD bench_swap_us;
    DWORD bench_total_ms;
    DWORD bench_total_us;
    DWORD bench_tick_draw_ms;
    DWORD bench_tick_total_ms;

    DWORD exit_code;
    char fail_stage[32];
    char fail_detail[128];
} TestReport;

/* Non-const initialized writable global guarantees non-zero PE32 BaseOfData. */
static volatile DWORD g_data_anchor = 0x39475431u;
static int g_emit_com1;
static TestReport g_rep;
static char g_filebuf[2048];

/* ---- Freestanding helpers (zero CRT / zero libgcc) ---- */

static void zero_bytes(void *ptr, unsigned n) {
    volatile unsigned char *p = (volatile unsigned char *)ptr;
    unsigned i;
    for (i = 0u; i < n; i++)
        p[i] = 0u;
}

static void copy_str_safe(char *dst, unsigned cap, const char *src) {
    unsigned i = 0u;
    if (cap == 0u)
        return;
    if (src) {
        while (src[i] != '\0' && i + 1u < cap) {
            unsigned char c = (unsigned char)src[i];
            dst[i] = (c >= 32u && c < 127u) ? (char)c : '?';
            i++;
        }
    }
    dst[i] = '\0';
}

static int str_eq(const char *a, const char *b) {
    unsigned i = 0u;
    if (!a || !b)
        return 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i])
            return 0;
        i++;
    }
    return (a[i] == '\0' && b[i] == '\0') ? 1 : 0;
}

static int str_prefix(const char *s, const char *pfx) {
    unsigned i = 0u;
    if (!s || !pfx)
        return 0;
    while (pfx[i] != '\0') {
        if (s[i] != pfx[i])
            return 0;
        i++;
    }
    return 1;
}

static int tok_eq_ci(const char *start, unsigned len, const char *lit) {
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

static int tok_prefix_ci(const char *start, unsigned len, const char *pfx) {
    unsigned i = 0u;
    while (pfx[i] != '\0') {
        char a, b;
        if (i >= len)
            return 0;
        a = start[i];
        b = pfx[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z') b = (char)(b + ('a' - 'A'));
        if (a != b)
            return 0;
        i++;
    }
    return 1;
}

static void append_str(char *buf, unsigned cap, unsigned *pos, const char *s) {
    unsigned p = *pos;
    unsigned i = 0u;
    if (!s || p >= cap)
        return;
    while (s[i] != '\0' && p + 1u < cap) {
        buf[p++] = s[i++];
    }
    buf[p] = '\0';
    *pos = p;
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

/* Safe Win9x-only COM1 0x3F8 logging (matches tools/win9x/lab/verify.c). */
static void com1_emit(const char *s) {
    if (!g_emit_com1 || !s)
        return;
    for (; *s; s++)
        __asm__ __volatile__("outb %%al,%%dx" : : "a"(*s), "d"((WORD)0x3f8));
}

static void emit_stage_fail(const char *stage, DWORD code) {
    char line[96];
    wsprintfA(line, "[GLTEST] %s fail code=%lu\r\n", stage, (unsigned long)code);
    com1_emit(line);
}

static void record_failure(const char *stage, DWORD code, const char *detail) {
    if (g_rep.exit_code == EXIT_OK) {
        g_rep.exit_code = code;
        copy_str_safe(g_rep.fail_stage, (unsigned)sizeof(g_rep.fail_stage), stage);
        copy_str_safe(g_rep.fail_detail, (unsigned)sizeof(g_rep.fail_detail), detail);
    }
    emit_stage_fail(stage, code);
}

static void build_default_out_path(char *out, unsigned cap) {
    char mod[MAX_PATH];
    DWORD len, i, last_sep = 0u;
    int found_sep = 0;

    len = GetModuleFileNameA(NULL, mod, (DWORD)sizeof(mod));
    if (len > 0u && len < (DWORD)sizeof(mod)) {
        for (i = 0u; i < len; i++) {
            if (mod[i] == '\\' || mod[i] == '/') {
                last_sep = i;
                found_sep = 1;
            }
        }
        if (found_sep && last_sep + 12u < cap) {
            for (i = 0u; i <= last_sep; i++)
                out[i] = mod[i];
            copy_str_safe(out + last_sep + 1u, cap - (last_sep + 1u), "GLTEST.TXT");
            return;
        }
    }
    copy_str_safe(out, cap, "GLTEST.TXT");
}

static void parse_cmdline(void) {
    const char *p = GetCommandLineA();
    build_default_out_path(g_rep.out_path, (unsigned)sizeof(g_rep.out_path));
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
        if (tok_eq_ci(tok, len, "/nomarkers")) {
            g_rep.opt_nomarkers = 1;
        } else if (tok_eq_ci(tok, len, "/nofile")) {
            g_rep.opt_nofile = 1;
        } else if (tok_eq_ci(tok, len, "/glass9x")) {
            g_rep.opt_require_glass9x = 1;
        } else if (len > 5u && tok_prefix_ci(tok, len, "/out:")) {
            unsigned copy_len = len - 5u;
            unsigned k;
            if (copy_len >= (unsigned)sizeof(g_rep.out_path))
                copy_len = (unsigned)sizeof(g_rep.out_path) - 1u;
            for (k = 0u; k < copy_len; k++)
                g_rep.out_path[k] = tok[5u + k];
            g_rep.out_path[copy_len] = '\0';
        }
    }
}

/* Convert 64-bit QPC tick delta to microseconds using pure i486 x87 double
 * clamped to signed int (avoids libgcc __udivdi3 and __fixunsdfsi). */
static DWORD qpc_delta_to_us(LONGLONG delta, LONGLONG freq) {
    double us;
    if (delta <= 0 || freq <= 0)
        return 0u;
    us = ((double)delta * 1000000.0) / (double)freq;
    if (us >= 2000000000.0)
        return 2000000000u;
    if (us <= 0.0)
        return 0u;
    return (DWORD)(int)(us + 0.5);
}

static void write_result_file(void) {
    unsigned pos = 0u;
    char line[160];
    HANDLE f;
    DWORD written = 0u;

    if (g_rep.opt_nofile || g_rep.out_path[0] == '\0')
        return;

    g_filebuf[0] = '\0';
    wsprintfA(line, "RESULT=%s\r\n", (g_rep.exit_code == EXIT_OK) ? "PASS" : "FAIL");
    append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    wsprintfA(line, "EXIT_CODE=%lu\r\n", (unsigned long)g_rep.exit_code);
    append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    wsprintfA(line, "VENDOR=%s\r\n", g_rep.vendor_str[0] ? g_rep.vendor_str : "UNKNOWN");
    append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    wsprintfA(line, "RENDERER=%s\r\n", g_rep.renderer_str[0] ? g_rep.renderer_str : "UNKNOWN");
    append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    wsprintfA(line, "VERSION=%s\r\n", g_rep.version_str[0] ? g_rep.version_str : "UNKNOWN");
    append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    wsprintfA(line, "PIXEL_FORMAT=%d\r\nCOLOR_BITS=%d\r\nDEPTH_BITS=%d\r\nDOUBLEBUFFER=%d\r\n",
              g_rep.pf_index, g_rep.color_bits, g_rep.depth_bits, g_rep.double_buffer);
    append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    wsprintfA(line, "WINDOW_W=%d\r\nWINDOW_H=%d\r\n", g_rep.win_w, g_rep.win_h);
    append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    wsprintfA(line, "TEX_TEST=%s\r\nDEPTH_TEST=%s\r\nBLEND_TEST=%s\r\nSWAP_TEST=%s\r\n",
              g_rep.tex_pass ? "PASS" : "FAIL",
              g_rep.depth_pass ? "PASS" : "FAIL",
              g_rep.blend_pass ? "PASS" : "FAIL",
              g_rep.swap_pass ? "PASS" : "FAIL");
    append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    wsprintfA(line, "BENCH_TRIS=%lu\r\nBENCH_TIMER=%s\r\n",
              (unsigned long)BENCH_TRIS, g_rep.bench_used_qpc ? "QPC" : "TICK");
    append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    wsprintfA(line, "BENCH_DRAW_MS=%lu\r\nBENCH_DRAW_US=%lu\r\n",
              (unsigned long)g_rep.bench_draw_ms, (unsigned long)g_rep.bench_draw_us);
    append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    wsprintfA(line, "BENCH_SWAP_MS=%lu\r\nBENCH_SWAP_US=%lu\r\n",
              (unsigned long)g_rep.bench_swap_ms, (unsigned long)g_rep.bench_swap_us);
    append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    wsprintfA(line, "BENCH_TOTAL_MS=%lu\r\nBENCH_TOTAL_US=%lu\r\n",
              (unsigned long)g_rep.bench_total_ms, (unsigned long)g_rep.bench_total_us);
    append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    wsprintfA(line, "BENCH_TICK_DRAW_MS=%lu\r\nBENCH_TICK_TOTAL_MS=%lu\r\n",
              (unsigned long)g_rep.bench_tick_draw_ms,
              (unsigned long)g_rep.bench_tick_total_ms);
    append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    wsprintfA(line, "CLEANUP=%s\r\n", g_rep.cleanup_pass ? "PASS" : "FAIL");
    append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    if (g_rep.exit_code != EXIT_OK) {
        wsprintfA(line, "FAIL_STAGE=%s\r\nFAIL_DETAIL=%s\r\n",
                  g_rep.fail_stage, g_rep.fail_detail);
        append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    }

    f = CreateFileA(g_rep.out_path, GENERIC_WRITE, 0u, NULL, CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        (void)WriteFile(f, g_filebuf, pos, &written, NULL);
        (void)FlushFileBuffers(f);
        (void)CloseHandle(f);
    }
}

/* ---- Win32 window procedure (no dialogs, no blocking) ---- */

static LRESULT CALLBACK gltest_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND)
        return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static void pump_messages(HWND hwnd) {
    MSG msg;
    unsigned i;
    for (i = 0u; i < 64u; i++) {
        if (!PeekMessageA(&msg, hwnd, 0u, 0u, PM_REMOVE))
            break;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

/* ---- OpenGL drawing & readback helpers ---- */

static GLenum drain_gl_errors(void) {
    GLenum first = GL_NO_ERROR;
    unsigned guard;
    for (guard = 0u; guard < 16u; guard++) {
        GLenum err = glGetError();
        if (err == GL_NO_ERROR)
            break;
        if (first == GL_NO_ERROR)
            first = err;
    }
    return first;
}

static int abs_diff_u8(unsigned a, unsigned b) {
    return (a >= b) ? (int)(a - b) : (int)(b - a);
}

static int check_pixel_rgb(const char *tag, GLint x, GLint y,
                           unsigned er, unsigned eg, unsigned eb, int tol) {
    unsigned char px[4];
    GLenum err;

    px[0] = px[1] = px[2] = px[3] = 0u;
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    err = drain_gl_errors();
    if (err != GL_NO_ERROR) {
        wsprintfA(g_rep.fail_detail, "%s glReadPixels err=0x%04X", tag, (unsigned)err);
        return 0;
    }
    if (abs_diff_u8(px[0], er) > tol ||
        abs_diff_u8(px[1], eg) > tol ||
        abs_diff_u8(px[2], eb) > tol) {
        wsprintfA(g_rep.fail_detail,
                  "%s (%d,%d) exp=(%u,%u,%u) got=(%u,%u,%u) tol=%d",
                  tag, (int)x, (int)y, er, eg, eb,
                  (unsigned)px[0], (unsigned)px[1], (unsigned)px[2], tol);
        return 0;
    }
    return 1;
}

static void draw_quad_z(GLfloat x0, GLfloat y0, GLfloat x1, GLfloat y1, GLfloat z,
                        GLubyte r, GLubyte g, GLubyte b, GLubyte a) {
    glColor4ub(r, g, b, a);
    glBegin(GL_TRIANGLES);
        glVertex3f(x0, y0, z);
        glVertex3f(x1, y0, z);
        glVertex3f(x1, y1, z);

        glVertex3f(x0, y0, z);
        glVertex3f(x1, y1, z);
        glVertex3f(x0, y1, z);
    glEnd();
}

static void draw_tex_quad_z(GLfloat x0, GLfloat y0, GLfloat x1, GLfloat y1, GLfloat z,
                            GLubyte vr, GLubyte vg, GLubyte vb, GLubyte va) {
    glColor4ub(vr, vg, vb, va);
    glBegin(GL_TRIANGLES);
        glTexCoord2f(0.0f, 0.0f); glVertex3f(x0, y0, z);
        glTexCoord2f(1.0f, 0.0f); glVertex3f(x1, y0, z);
        glTexCoord2f(1.0f, 1.0f); glVertex3f(x1, y1, z);

        glTexCoord2f(0.0f, 0.0f); glVertex3f(x0, y0, z);
        glTexCoord2f(1.0f, 1.0f); glVertex3f(x1, y1, z);
        glTexCoord2f(0.0f, 1.0f); glVertex3f(x0, y1, z);
    glEnd();
}

static void setup_ortho_state(void) {
    glViewport(0, 0, (GLsizei)TEST_W, (GLsizei)TEST_H);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, (GLdouble)TEST_W, 0.0, (GLdouble)TEST_H, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glShadeModel(GL_SMOOTH);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
}

/* Public GL path. The reference GPU sees the transformed vertices, so use
 * known window-space colors to check the GL stage independently. */
static int check_game_frame(void) {
    static const GLfloat red[4] = {1, 0, 0, 1};
    static const GLfloat blue[4] = {0, 0, 1, 1};
    static const GLfloat zero[4] = {0, 0, 0, 1};
    static const GLubyte glyph[8] = {0xe0, 0, 0, 0, 0x40, 0, 0, 0};
    static const GLubyte stamp[4] = {11, 144, 217, 255};
    GLint buffer = 0;
    setup_ortho_state();
    GLdouble viewport[4];
    GLfloat vertices[6] = {0};
    GLvoid *pointer = NULL;
    glGetDoublev(GL_VIEWPORT, viewport);
    if (viewport[2] != TEST_W || viewport[3] != TEST_H) return 0;
    glPushClientAttrib(GL_CLIENT_ALL_ATTRIB_BITS);
    glVertexPointer(2, GL_FLOAT, 0, vertices);
    glEnableClientState(GL_VERTEX_ARRAY);
    glPushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);
    glDisableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(3, GL_FLOAT, 0, NULL);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
    glPopClientAttrib();
    glGetPointerv(GL_VERTEX_ARRAY_POINTER, &pointer);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &buffer);
    if (pointer != vertices || !glIsEnabled(GL_VERTEX_ARRAY) || buffer != 2) return 0;
    glPopClientAttrib();
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &buffer);
    if (glIsEnabled(GL_VERTEX_ARRAY) || buffer != 4 || glGetError()) return 0;
    com1_emit("[GLTEST] client stack ok\r\n");
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);
    glGetIntegerv(GL_DRAW_BUFFER, &buffer);
    if (buffer != GL_BACK) return 0;
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    /* Default light 0 looks down -Z. Eliminate material ambient reflection. */
    glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT, zero);
    glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, red);
    glEnable(GL_LIGHT0);
    glEnable(GL_LIGHTING);
    glNormal3f(0, 0, 1);
    draw_quad_z(4, 4, 50, 50, 0, 0, 255, 0, 255);
    glNormal3f(0, 0, -1);
    draw_quad_z(52, 4, 98, 50, 0, 0, 255, 0, 255);
    glDisable(GL_LIGHTING);
    glDisable(GL_LIGHT0);
    glNormal3f(0, 0, 1);
    if (!check_pixel_rgb("lit", 20, 24, 255, 0, 0, 1) ||
        !check_pixel_rgb("dark", 80, 24, 0, 0, 0, 1)) return 0;
    com1_emit("[GLTEST] light ok\r\n");
    glFogi(GL_FOG_MODE, GL_LINEAR);
    glFogf(GL_FOG_START, 0);
    glFogf(GL_FOG_END, 1);
    glFogfv(GL_FOG_COLOR, blue);
    glEnable(GL_FOG);
    draw_quad_z(100, 4, 146, 50, -0.5f, 255, 0, 0, 255);
    glDisable(GL_FOG);
    if (!check_pixel_rgb("fog", 120, 24, 128, 0, 128, 1)) return 0;
    com1_emit("[GLTEST] fog ok\r\n");

    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glClearDepth(1);
    glClear(GL_DEPTH_BUFFER_BIT);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_GREATER, 128.0f / 255.0f);
    draw_quad_z(170, 4, 218, 50, 0.5f, 255, 0, 0, 128);
    draw_quad_z(170, 4, 218, 50, 0.0f, 0, 255, 0, 129);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_DEPTH_TEST);
    if (!check_pixel_rgb("cutout", 190, 24, 0, 255, 0, 0)) return 0;
    com1_emit("[GLTEST] cutout ok\r\n");
    glColor3ub(255, 180, 20);
    glRasterPos2i(160, 120);
    glColor3ub(0, 255, 0);
    glScissor(161, 120, 8, 2);
    glEnable(GL_SCISSOR_TEST);
    glBitmap(3, 2, 0, 0, 5, 0, glyph);
    glDisable(GL_SCISSOR_TEST);
    glDrawPixels(1, 1, GL_RGBA, GL_UNSIGNED_BYTE, stamp);
    glRasterPos2i(-10, -10);
    glBitmap(3, 2, 0, 0, 0, 0, glyph);
    if (!check_pixel_rgb("clip", 160, 120, 0, 0, 0, 0) ||
        !check_pixel_rgb("bitmap", 162, 120, 255, 180, 20, 1) ||
        !check_pixel_rgb("stride", 161, 121, 255, 180, 20, 1) ||
        !check_pixel_rgb("gap", 162, 121, 0, 0, 0, 0) ||
        !check_pixel_rgb("advance", 165, 120, 11, 144, 217, 0)) return 0;
    com1_emit("[GLTEST] raster ok\r\n");
    /* Same target and depth left by the green alpha-test quad at Z=0.5. */
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glDepthFunc(GL_GREATER);
    draw_quad_z(170, 4, 218, 50, 0.5f, 255, 0, 255, 255);
    glDepthFunc(GL_GEQUAL);
    draw_quad_z(170, 4, 218, 50, -0.5f, 200, 80, 64, 255);
    if (!check_pixel_rgb("add", 190, 24, 200, 255, 64, 0)) return 0;
    glDepthFunc(GL_NOTEQUAL);
    draw_quad_z(170, 4, 218, 50, -0.5f, 255, 255, 255, 255);
    glDepthFunc(GL_EQUAL);
    glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_COLOR);
    draw_quad_z(170, 4, 218, 50, -0.5f, 128, 191, 0, 255);
    if (!check_pixel_rgb("lightmap", 190, 24, 100, 64, 64, 0)) return 0;
    glBlendFunc(GL_ONE, GL_ZERO);
    glDepthFunc(GL_LESS);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    com1_emit("[GLTEST] lightmap ok\r\n");
    return 1;
}

/* ---- Test 1: 2x2 RGBA GL_NEAREST normalized affine UV + GL_REPLACE ---- */

static int run_texture_test(GLuint *out_tex, int tol_exact) {
    static const unsigned char tex_opaque[2u * 2u * 4u] = {
        /* row t=0 (bottom): s=0 Red, s=1 Green */
        240u,  20u,  30u, 255u,
         20u, 220u,  40u, 255u,
        /* row t=1 (top):    s=0 Blue, s=1 Yellow */
         30u,  50u, 230u, 255u,
        230u, 210u,  20u, 255u
    };
    GLuint tex = 0u;
    GLenum err;

    setup_ortho_state();
    glClearColor(16.0f / 255.0f, 32.0f / 255.0f, 48.0f / 255.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glGenTextures(1, &tex);
    *out_tex = tex;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, tex_opaque);
    glEnable(GL_TEXTURE_2D);

    /* Dark contrasting vertex color ensures GL_MODULATE would fail readback. */
    draw_tex_quad_z(16.0f, 16.0f, 144.0f, 144.0f, 0.0f, 32u, 64u, 96u, 255u);
    glFinish();

    err = drain_gl_errors();
    if (err != GL_NO_ERROR || tex == 0u || glIsEnabled(GL_TEXTURE_2D) != GL_TRUE) {
        char det[64];
        wsprintfA(det, "gl_err=0x%04X tex=%lu", (unsigned)err, (unsigned long)tex);
        record_failure("tex", EXIT_TEX_GL_ERR, det);
        glDisable(GL_TEXTURE_2D);
        return 0;
    }

    /* Probe background + all 4 texel centers (u,v in {0.25, 0.75}). */
    if (!check_pixel_rgb("tex_bg",  4,   4,  16u,  32u,  48u, tol_exact) ||
        !check_pixel_rgb("tex_00", 48,  48, 240u,  20u,  30u, tol_exact) ||
        !check_pixel_rgb("tex_10", 112, 48,  20u, 220u,  40u, tol_exact) ||
        !check_pixel_rgb("tex_01", 48, 112,  30u,  50u, 230u, tol_exact) ||
        !check_pixel_rgb("tex_11", 112, 112, 230u, 210u, 20u, tol_exact)) {
        record_failure("tex", EXIT_TEX_READBACK, g_rep.fail_detail);
        glDisable(GL_TEXTURE_2D);
        return 0;
    }

    glDisable(GL_TEXTURE_2D);
    g_rep.tex_pass = 1;
    com1_emit("[GLTEST] tex ok\r\n");
    return 1;
}

/* ---- Test 2: Depth GL_LESS test including far reject & equal-Z reject ---- */

static int run_depth_test(int tol_exact) {
    GLenum err;

    setup_ortho_state();
    glClearColor(16.0f / 255.0f, 32.0f / 255.0f, 48.0f / 255.0f, 1.0f);
    glClearDepth(1.0);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glEnable(GL_DEPTH_TEST);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    /* Under glOrtho(0,320,0,240,-1,1): z_win = 0.5 * (1 - z_obj).
     * 1. Mid-Z Green (z_obj=0.0 -> z_win=0.50) over [40,200]x[40,200]. */
    draw_quad_z(40.0f, 40.0f, 200.0f, 200.0f, 0.0f, 30u, 200u, 60u, 255u);
    /* 2. Far-Z Red (z_obj=-0.6 -> z_win=0.80) over [120,280]x[40,200]:
     *    rejected over Mid-Z [120,200], passes over clear [200,280]. */
    draw_quad_z(120.0f, 40.0f, 280.0f, 200.0f, -0.6f, 240u, 20u, 20u, 255u);
    /* 3. Near-Z Blue (z_obj=+0.6 -> z_win=0.20) over [60,140]x[60,140]:
     *    passes over Mid-Z and updates depth buffer to 0.20. */
    draw_quad_z(60.0f, 60.0f, 140.0f, 140.0f, 0.6f, 20u, 60u, 240u, 255u);
    /* 4. Mid-Near Yellow (z_obj=+0.1 -> z_win=0.45) over [100,180]x[100,180]:
     *    rejected over Near-Z [100,140]x[100,140], passes over Mid-Z [140,180]x[140,180]. */
    draw_quad_z(100.0f, 100.0f, 180.0f, 180.0f, 0.1f, 240u, 240u, 20u, 255u);
    /* 5. Equal-Z Magenta (z_obj=+0.6 -> z_win=0.20) over [70,100]x[70,100]:
     *    strictly rejected under GL_LESS (0.20 == 0.20). */
    draw_quad_z(70.0f, 70.0f, 100.0f, 100.0f, 0.6f, 220u, 20u, 220u, 255u);
    glFinish();

    err = drain_gl_errors();
    if (err != GL_NO_ERROR || glIsEnabled(GL_DEPTH_TEST) != GL_TRUE) {
        char det[64];
        wsprintfA(det, "gl_err=0x%04X", (unsigned)err);
        record_failure("depth", EXIT_DEPTH_GL_ERR, det);
        glDisable(GL_DEPTH_TEST);
        return 0;
    }

    if (!check_pixel_rgb("z_bg",        10,  10,  16u,  32u,  48u, tol_exact) ||
        !check_pixel_rgb("z_mid",       50,  50,  30u, 200u,  60u, tol_exact) ||
        !check_pixel_rgb("z_far_pass", 240, 120, 240u,  20u,  20u, tol_exact) ||
        !check_pixel_rgb("z_far_rej",  160,  60,  30u, 200u,  60u, tol_exact) ||
        !check_pixel_rgb("z_near_pass", 85, 120,  20u,  60u, 240u, tol_exact) ||
        !check_pixel_rgb("z_midn_rej", 120, 120,  20u,  60u, 240u, tol_exact) ||
        !check_pixel_rgb("z_midn_ok",  160, 160, 240u, 240u,  20u, tol_exact) ||
        !check_pixel_rgb("z_eq_rej",    85,  85,  20u,  60u, 240u, tol_exact)) {
        record_failure("depth", EXIT_DEPTH_READBACK, g_rep.fail_detail);
        glDisable(GL_DEPTH_TEST);
        return 0;
    }

    glDisable(GL_DEPTH_TEST);
    g_rep.depth_pass = 1;
    com1_emit("[GLTEST] depth ok\r\n");
    return 1;
}

/* ---- Test 3: GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA blending ---- */

static int run_blend_test(GLuint *out_tex, int tol_exact, int tol_blend) {
    /* Over opaque base (40, 80, 200):
     *   tex(0,0): (200, 40, 80, 128) -> (120,  60, 140)
     *   tex(1,0): (240,240, 10,   0) -> ( 40,  80, 200)
     *   tex(0,1): (220,180, 30, 255) -> (220, 180,  30)
     *   tex(1,1): (200,200, 40,  64) -> ( 80, 110, 160) */
    static const unsigned char tex_alpha[2u * 2u * 4u] = {
        200u,  40u,  80u, 128u,
        240u, 240u,  10u,   0u,
        220u, 180u,  30u, 255u,
        200u, 200u,  40u,  64u
    };
    GLuint tex = 0u;
    GLenum err;

    setup_ortho_state();
    glClearColor(40.0f / 255.0f, 80.0f / 255.0f, 200.0f / 255.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    /* Untextured vertex alpha=128 over (40,80,200) -> (120,100,120). */
    draw_quad_z(20.0f, 40.0f, 100.0f, 180.0f, 0.0f, 200u, 120u, 40u, 128u);
    /* Untextured vertex alpha=0 over (40,80,200) -> unchanged (40,80,200). */
    draw_quad_z(120.0f, 40.0f, 200.0f, 180.0f, 0.0f, 250u, 10u, 10u, 0u);

    /* Textured 2x2 RGBA GL_REPLACE + GL_BLEND (dark low-alpha vertex color
     * proves GL_REPLACE supplies both texel RGB and texel alpha). */
    glGenTextures(1, &tex);
    *out_tex = tex;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, tex_alpha);
    glEnable(GL_TEXTURE_2D);

    draw_tex_quad_z(220.0f, 60.0f, 300.0f, 140.0f, 0.0f, 10u, 10u, 10u, 10u);
    glFinish();

    err = drain_gl_errors();
    if (err != GL_NO_ERROR || tex == 0u || glIsEnabled(GL_BLEND) != GL_TRUE) {
        char det[64];
        wsprintfA(det, "gl_err=0x%04X tex=%lu", (unsigned)err, (unsigned long)tex);
        record_failure("blend", EXIT_BLEND_GL_ERR, det);
        glDisable(GL_TEXTURE_2D);
        glDisable(GL_BLEND);
        return 0;
    }

    if (!check_pixel_rgb("blend_bg",   10,  10,  40u,  80u, 200u, tol_exact) ||
        !check_pixel_rgb("blend_v128", 60, 110, 120u, 100u, 120u, tol_blend) ||
        !check_pixel_rgb("blend_v0",  160, 110,  40u,  80u, 200u, tol_exact) ||
        !check_pixel_rgb("blend_t00", 240,  80, 120u,  60u, 140u, tol_blend) ||
        !check_pixel_rgb("blend_t10", 280,  80,  40u,  80u, 200u, tol_exact) ||
        !check_pixel_rgb("blend_t01", 240, 120, 220u, 180u,  30u, tol_exact) ||
        !check_pixel_rgb("blend_t11", 280, 120,  80u, 110u, 160u, tol_blend)) {
        record_failure("blend", EXIT_BLEND_READBACK, g_rep.fail_detail);
        glDisable(GL_TEXTURE_2D);
        glDisable(GL_BLEND);
        return 0;
    }

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    g_rep.blend_pass = 1;
    com1_emit("[GLTEST] blend ok\r\n");
    return 1;
}

/* ---- Test 4: Bounded timed loop of 20 simple triangles + glFinish + SwapBuffers ---- */

static int run_benchmark(HDC hdc) {
    LARGE_INTEGER freq, q0, q1, q2;
    DWORD tc0, tc1, tc2;
    int has_qpc = 0;
    unsigned i;
    GLenum err;
    char line[128];

    setup_ortho_state();
    glClearColor(12.0f / 255.0f, 18.0f / 255.0f, 28.0f / 255.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glFinish();
    (void)drain_gl_errors();

    zero_bytes(&freq, (unsigned)sizeof(freq));
    zero_bytes(&q0, (unsigned)sizeof(q0));
    zero_bytes(&q1, (unsigned)sizeof(q1));
    zero_bytes(&q2, (unsigned)sizeof(q2));
    if (QueryPerformanceFrequency(&freq) && freq.QuadPart > 0)
        has_qpc = 1;

    tc0 = GetTickCount();
    if (has_qpc)
        (void)QueryPerformanceCounter(&q0);

    glBegin(GL_TRIANGLES);
    for (i = 0u; i < BENCH_TRIS; i++) {
        GLfloat bx = 20.0f + (GLfloat)(i * 8u);
        GLfloat by = 24.0f + (GLfloat)(i * 4u);
        GLubyte r = (GLubyte)(220u - i * 8u);
        GLubyte g = (GLubyte)(40u + i * 9u);
        GLubyte b = (GLubyte)(60u + ((i * 13u) & 0x7Fu));

        glColor3ub(r, g, b);
        glVertex2f(bx + 40.0f, by + 84.0f);
        glColor3ub(g, b, r);
        glVertex2f(bx, by);
        glColor3ub(b, r, g);
        glVertex2f(bx + 80.0f, by);
    }
    glEnd();
    glFinish();

    if (has_qpc)
        (void)QueryPerformanceCounter(&q1);
    tc1 = GetTickCount();

    if (!SwapBuffers(hdc)) {
        record_failure("bench", EXIT_BENCH_SWAP, "SwapBuffers returned FALSE");
        return 0;
    }

    if (has_qpc)
        (void)QueryPerformanceCounter(&q2);
    tc2 = GetTickCount();

    err = drain_gl_errors();
    if (err != GL_NO_ERROR) {
        char det[64];
        wsprintfA(det, "gl_err=0x%04X", (unsigned)err);
        record_failure("bench", EXIT_BENCH_GL_ERR, det);
        return 0;
    }

    g_rep.bench_tick_draw_ms = (DWORD)(tc1 - tc0);
    g_rep.bench_tick_total_ms = (DWORD)(tc2 - tc0);
    if (has_qpc && q1.QuadPart >= q0.QuadPart && q2.QuadPart >= q1.QuadPart) {
        g_rep.bench_used_qpc = 1;
        g_rep.bench_draw_us = qpc_delta_to_us(q1.QuadPart - q0.QuadPart, freq.QuadPart);
        g_rep.bench_swap_us = qpc_delta_to_us(q2.QuadPart - q1.QuadPart, freq.QuadPart);
        g_rep.bench_total_us = qpc_delta_to_us(q2.QuadPart - q0.QuadPart, freq.QuadPart);
        g_rep.bench_draw_ms = (g_rep.bench_draw_us + 500u) / 1000u;
        g_rep.bench_swap_ms = (g_rep.bench_swap_us + 500u) / 1000u;
        g_rep.bench_total_ms = (g_rep.bench_total_us + 500u) / 1000u;
    } else {
        g_rep.bench_used_qpc = 0;
        g_rep.bench_draw_ms = g_rep.bench_tick_draw_ms;
        g_rep.bench_total_ms = g_rep.bench_tick_total_ms;
        g_rep.bench_swap_ms = (g_rep.bench_total_ms >= g_rep.bench_draw_ms)
                                  ? (g_rep.bench_total_ms - g_rep.bench_draw_ms)
                                  : 0u;
        g_rep.bench_draw_us = g_rep.bench_draw_ms * 1000u;
        g_rep.bench_swap_us = g_rep.bench_swap_ms * 1000u;
        g_rep.bench_total_us = g_rep.bench_total_ms * 1000u;
    }

    g_rep.bench_pass = 1;
    wsprintfA(line, "[GLTEST] bench %lu tris draw_ms=%lu swap_ms=%lu total_ms=%lu draw_us=%lu\r\n",
              (unsigned long)BENCH_TRIS,
              (unsigned long)g_rep.bench_draw_ms,
              (unsigned long)g_rep.bench_swap_ms,
              (unsigned long)g_rep.bench_total_ms,
              (unsigned long)g_rep.bench_draw_us);
    com1_emit(line);
    return 1;
}

/* ---- Main entry point (freestanding, no CRT, no dialogs, auto-exit) ---- */

void WINAPI WinMainCRTStartup(void) {
    HINSTANCE hinst;
    WNDCLASSA wc;
    RECT rc;
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU |
                  WS_CLIPCHILDREN | WS_CLIPSIBLINGS;
    HWND hwnd = NULL;
    HDC hdc = NULL;
    HGLRC hglrc = NULL;
    PIXELFORMATDESCRIPTOR pfd, pfd_actual;
    GLint vp[4], dbl = 0, zbits = 0;
    GLuint tex0 = 0u, tex1 = 0u;
    int pf = 0;
    int class_reg = 0;
    int tol_exact = 8;
    int tol_blend = 10;
    int clean_ok = 1;
    char line[96];

    g_data_anchor ^= 1u;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);

    zero_bytes(&g_rep, (unsigned)sizeof(g_rep));
    parse_cmdline();
    g_emit_com1 = (!g_rep.opt_nomarkers && is_win9x()) ? 1 : 0;

    com1_emit("[GLTEST] start\r\n");

    hinst = GetModuleHandleA(NULL);
    zero_bytes(&wc, (unsigned)sizeof(wc));
    wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = gltest_wndproc;
    wc.hInstance = hinst;
    wc.lpszClassName = WND_CLASS;

    if (!RegisterClassA(&wc)) {
        record_failure("window", EXIT_WND_CLASS, "RegisterClassA failed");
        goto cleanup;
    }
    class_reg = 1;

    rc.left = 0;
    rc.top = 0;
    rc.right = (LONG)TEST_W;
    rc.bottom = (LONG)TEST_H;
    AdjustWindowRect(&rc, style, FALSE);

    hwnd = CreateWindowExA(0u, WND_CLASS, "Glass9x GLTEST",
                           style | WS_VISIBLE,
                           32, 32,
                           (int)(rc.right - rc.left), (int)(rc.bottom - rc.top),
                           NULL, NULL, hinst, NULL);
    if (!hwnd) {
        record_failure("window", EXIT_WND_CREATE, "CreateWindowExA failed");
        goto cleanup;
    }

    ShowWindow(hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd);
    UpdateWindow(hwnd);
    pump_messages(hwnd);

    zero_bytes(&rc, (unsigned)sizeof(rc));
    if (!GetClientRect(hwnd, &rc)) {
        record_failure("window", EXIT_WND_RECT, "GetClientRect failed");
        goto cleanup;
    }
    g_rep.win_w = (int)(rc.right - rc.left);
    g_rep.win_h = (int)(rc.bottom - rc.top);
    if (g_rep.win_w != TEST_W || g_rep.win_h != TEST_H) {
        wsprintfA(line, "client=%dx%d exp=%dx%d", g_rep.win_w, g_rep.win_h, TEST_W, TEST_H);
        record_failure("window", EXIT_WND_RECT, line);
        goto cleanup;
    }

    hdc = GetDC(hwnd);
    if (!hdc) {
        record_failure("window", EXIT_DC_GET, "GetDC failed");
        goto cleanup;
    }
    com1_emit("[GLTEST] window ok\r\n");

    /* Standard Win32 GDI32 pixel format negotiation (routes via GDI32 -> OPENGL32).
     * Verify GetPixelFormat on a fresh DC returns 0 (also catches circular
     * GDI32 <-> OPENGL32 GetPixelFormat recursion). */
    if (GetPixelFormat(hdc) != 0) {
        record_failure("pf", EXIT_PF_VERIFY, "initial GetPixelFormat != 0");
        goto cleanup;
    }

    zero_bytes(&pfd, (unsigned)sizeof(pfd));
    pfd.nSize = (WORD)sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 24;
    pfd.cDepthBits = 16;
    pfd.iLayerType = PFD_MAIN_PLANE;

    pf = ChoosePixelFormat(hdc, &pfd);
    if (pf <= 0) {
        record_failure("pf", EXIT_PF_CHOOSE, "ChoosePixelFormat returned 0");
        goto cleanup;
    }
    if (!SetPixelFormat(hdc, pf, &pfd)) {
        record_failure("pf", EXIT_PF_SET, "SetPixelFormat returned FALSE");
        goto cleanup;
    }
    if (GetPixelFormat(hdc) != pf) {
        record_failure("pf", EXIT_PF_VERIFY, "GetPixelFormat mismatch");
        goto cleanup;
    }
    zero_bytes(&pfd_actual, (unsigned)sizeof(pfd_actual));
    if (DescribePixelFormat(hdc, pf, (UINT)sizeof(pfd_actual), &pfd_actual) <= 0 ||
        (pfd_actual.dwFlags & PFD_SUPPORT_OPENGL) == 0u ||
        pfd_actual.iPixelType != PFD_TYPE_RGBA) {
        record_failure("pf", EXIT_PF_VERIFY, "DescribePixelFormat invalid");
        goto cleanup;
    }
    g_rep.pf_index = pf;
    g_rep.color_bits = (int)pfd_actual.cColorBits;
    g_rep.depth_bits = (int)pfd_actual.cDepthBits;
    com1_emit("[GLTEST] pf ok\r\n");

    hglrc = wglCreateContext(hdc);
    if (!hglrc) {
        record_failure("ctx", EXIT_CTX_CREATE, "wglCreateContext returned NULL");
        goto cleanup;
    }
    if (!wglMakeCurrent(hdc, hglrc) ||
        wglGetCurrentContext() != hglrc ||
        wglGetCurrentDC() != hdc) {
        record_failure("ctx", EXIT_CTX_CURRENT, "wglMakeCurrent failed");
        goto cleanup;
    }
    com1_emit("[GLTEST] ctx ok\r\n");

    copy_str_safe(g_rep.vendor_str, (unsigned)sizeof(g_rep.vendor_str),
                  (const char *)glGetString(GL_VENDOR));
    copy_str_safe(g_rep.renderer_str, (unsigned)sizeof(g_rep.renderer_str),
                  (const char *)glGetString(GL_RENDERER));
    copy_str_safe(g_rep.version_str, (unsigned)sizeof(g_rep.version_str),
                  (const char *)glGetString(GL_VERSION));

    if (str_eq(g_rep.vendor_str, "Glass9x")) {
        g_rep.vendor_kind = VENDOR_GLASS9X;
        tol_exact = 1;
        tol_blend = 2;
        com1_emit("[GLTEST] vendor glass9x\r\n");
    } else if (str_prefix(g_rep.vendor_str, "Microsoft")) {
        g_rep.vendor_kind = VENDOR_MICROSOFT;
        com1_emit("[GLTEST] vendor microsoft\r\n");
    } else {
        g_rep.vendor_kind = VENDOR_OTHER;
        com1_emit("[GLTEST] vendor other\r\n");
    }

    if (g_rep.opt_require_glass9x && g_rep.vendor_kind != VENDOR_GLASS9X) {
        record_failure("vendor", EXIT_WRONG_VENDOR, g_rep.vendor_str);
        goto cleanup;
    }

    vp[0] = vp[1] = vp[2] = vp[3] = 0;
    glGetIntegerv(GL_VIEWPORT, vp);
    glGetIntegerv(GL_DOUBLEBUFFER, &dbl);
    glGetIntegerv(GL_DEPTH_BITS, &zbits);
    g_rep.double_buffer = (int)dbl;
    if (zbits > 0)
        g_rep.depth_bits = (int)zbits;

    {
        GLenum err = drain_gl_errors();
        if (err != GL_NO_ERROR || vp[2] != TEST_W || vp[3] != TEST_H ||
            g_rep.vendor_str[0] == '\0') {
            wsprintfA(line, "err=0x%04X vp=%dx%d", (unsigned)err, (int)vp[2], (int)vp[3]);
            record_failure("init", EXIT_INIT_GL_ERR, line);
            goto cleanup;
        }
    }

    /* Confirm GDI32 SetPixelFormat routed PFD_DOUBLEBUFFER into active GL DLL. */
    if (dbl != 1) {
        record_failure("gdi", EXIT_GDI_INTEROP, "GL_DOUBLEBUFFER!=1 after GDI SetPixelFormat");
        goto cleanup;
    }

    if (!check_game_frame()) {
        com1_emit("[GLTEST] game frame failed\r\n");
        record_failure("game", EXIT_INIT_GL_ERR, g_rep.fail_detail);
        goto cleanup;
    }
    if (!run_texture_test(&tex0, tol_exact))
        goto cleanup;
    if (!run_depth_test(tol_exact))
        goto cleanup;
    if (!run_blend_test(&tex1, tol_exact, tol_blend))
        goto cleanup;

    /* Verify standard GDI32 SwapBuffers succeeds on the verified frame. */
    if (!SwapBuffers(hdc)) {
        record_failure("swap", EXIT_SWAP_FAILED, "SwapBuffers returned FALSE");
        goto cleanup;
    }
    g_rep.swap_pass = 1;
    com1_emit("[GLTEST] swap ok\r\n");

    if (!run_benchmark(hdc))
        goto cleanup;

cleanup:
    if (hglrc) {
        if (wglGetCurrentContext() == hglrc) {
            if (tex1 != 0u)
                glDeleteTextures(1, &tex1);
            if (tex0 != 0u)
                glDeleteTextures(1, &tex0);
            (void)drain_gl_errors();
        }
        if (!wglMakeCurrent(NULL, NULL) || wglGetCurrentContext() != NULL)
            clean_ok = 0;
        if (!wglDeleteContext(hglrc))
            clean_ok = 0;
    }
    if (hdc && hwnd) {
        if (ReleaseDC(hwnd, hdc) == 0)
            clean_ok = 0;
    }
    if (hwnd) {
        if (!DestroyWindow(hwnd))
            clean_ok = 0;
    }
    if (class_reg)
        (void)UnregisterClassA(WND_CLASS, hinst);

    g_rep.cleanup_pass = clean_ok;
    if (!clean_ok) {
        record_failure("cleanup", EXIT_CLEANUP_FAILED, "context or window teardown failed");
    } else {
        com1_emit("[GLTEST] cleanup ok\r\n");
    }

    write_result_file();

    if (g_rep.exit_code == EXIT_OK) {
        com1_emit("[GLTEST] pass\r\n");
    } else {
        wsprintfA(line, "[GLTEST] fail code=%lu\r\n", (unsigned long)g_rep.exit_code);
        com1_emit(line);
    }

    ExitProcess(g_rep.exit_code);
}
