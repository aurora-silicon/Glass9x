/* Glass9x GLGAME.EXE: freestanding i486 unmodified standard Win32 OpenGL 1.1
 * game-scene & state end-to-end verification client.
 *
 * Linked ONLY against system -lopengl32 -lgdi32 -luser32 -lkernel32 with zero
 * private Glass9x headers, zero private Glass9x calls, zero CRT, zero libgcc,
 * and zero dialogs. Entry point: WinMainCRTStartup@0.
 *
 * Pre-implementation failure modes and test specification live in glgame.md.
 *
 * Test sequence (real 320x240 CS_OWNDC Win32 window HDC, same setup and safe
 * Win9x-only COM1 0x3F8 logging discipline as drivers/graphics/compat/gltest.c):
 *   0. Window, GDI32 pixel format interop, WGL context, GL_VENDOR detection.
 *   1. defaults:   Khronos GL 1.1 initial state queries for vertex arrays,
 *                  attrib stack, raster position, line stipple, polygon stipple.
 *   2. scene:      Game scene using interleaved 28-byte GameVert (separate
 *                  glVertexPointer / glColorPointer / glTexCoordPointer with
 *                  non-zero stride), glDrawArrays (GL_TRIANGLE_STRIP with
 *                  GL_CULL_FACE, non-zero first, GL_QUADS blended HUD,
 *                  GL_COLOR_ARRAY disabled constant-color beacon),
 *                  glDrawElements (GL_UNSIGNED_SHORT depth-tested ridge &
 *                  GL_REPLACE textured crate, GL_UNSIGNED_INT GL_MODULATE
 *                  textured crate), disabled GL_VERTEX_ARRAY no-op, GL_RGBA
 *                  & GL_RGB readback before SwapBuffers(hdc).
 *   3. arrays_ext: High-index GL_UNSIGNED_BYTE (>=128), GL_UNSIGNED_SHORT
 *                  (>=256), GL_UNSIGNED_INT (>256), stride=0 (2,GL_SHORT) +
 *                  (3,GL_FLOAT) GL_TRIANGLE_FAN, stride=0 (2,GL_INT) +
 *                  (3,GL_UNSIGNED_BYTE) GL_QUAD_STRIP, interleaved
 *                  (3,GL_DOUBLE) + (4,GL_FLOAT) GL_POLYGON, count=0 no-ops.
 *   4. rasterpos:  glRasterPos2i ortho transform, color/texcoord latching vs
 *                  later mutations, glTranslatef + sub-viewport + glDepthRange,
 *                  clip invalidation on -X/+X/-Y/+Y/near-Z and recovery.
 *   5. stipple:    glLineStipple factor clamping [1,256] & pattern queries,
 *                  128-byte glPolygonStipple / glGetPolygonStipple round-trips,
 *                  GL_LINE_STIPPLE / GL_POLYGON_STIPPLE enable consistency.
 *   6. attrib:     glPushAttrib(0), stack underflow, 2-level nested LIFO with
 *                  selective mask isolation, full group restore, client-state
 *                  independence, stack overflow, and rendered pixel proof after
 *                  glPopAttrib().
 *   7. errors:     Khronos GL 1.1 error paths for client states, pointers
 *                  (with unchanged-state verification), DrawArrays/DrawElements,
 *                  and inside glBegin/glEnd for all new commands.
 *
 * Does not stop on the first assertion failure once the GL context is active;
 * emits detailed [GLGAME] FAIL lines, writes GLGAME.TXT (unless /nofile), and
 * emits [GLGAME] PASS with exit code 0 iff all checks and teardown succeed.
 *
 * Optional command-line switches:
 *   /nomarkers    Suppress COM1 0x3F8 output even on Windows 9x.
 *   /nofile       Skip writing the local text result file.
 *   /glass9x      Require GL_VENDOR == "Glass9x" (exit 10 otherwise).
 *   /out:<path>   Write result text file to <path> instead of sibling GLGAME.TXT.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef WINVER
#define WINVER 0x0400
#endif

#include <windows.h>
#include <GL/gl.h>

#define TEST_W    320
#define TEST_H    240
#define WND_CLASS "Glass9xGLGameWnd"

enum {
    EXIT_OK              = 0u,
    EXIT_WND_CLASS       = 1u,
    EXIT_WND_CREATE      = 2u,
    EXIT_WND_RECT        = 3u,
    EXIT_DC_GET          = 4u,
    EXIT_PF_CHOOSE       = 5u,
    EXIT_PF_SET          = 6u,
    EXIT_PF_VERIFY       = 7u,
    EXIT_CTX_CREATE      = 8u,
    EXIT_CTX_CURRENT     = 9u,
    EXIT_WRONG_VENDOR    = 10u,
    EXIT_GDI_INTEROP     = 11u,
    EXIT_INIT_GL_ERR     = 12u,
    EXIT_DEFAULTS_FAIL   = 13u,
    EXIT_SCENE_FAIL      = 14u,
    EXIT_ARRAYS_EXT_FAIL = 15u,
    EXIT_RASTERPOS_FAIL  = 16u,
    EXIT_STIPPLE_FAIL    = 17u,
    EXIT_ATTRIB_FAIL     = 18u,
    EXIT_ERRORS_FAIL     = 19u,
    EXIT_SWAP_FAILED     = 20u,
    EXIT_CLEANUP_FAILED  = 21u,
    EXIT_COMPAT_FAIL     = 22u
};

enum {
    VENDOR_OTHER     = 0,
    VENDOR_GLASS9X   = 1,
    VENDOR_MICROSOFT = 2
};

typedef struct {
    GLfloat x, y, z;        /* offset 0,  12 bytes */
    GLubyte r, g, b, a;     /* offset 12,  4 bytes */
    GLfloat u, v;           /* offset 16,  8 bytes */
    GLuint  pad_tag;        /* offset 24,  4 bytes (forces stride 28 != 24) */
} GameVert;

typedef struct {
    GLdouble x, y, z;       /* offset 0,  24 bytes */
    GLfloat  r, g, b, a;    /* offset 24, 16 bytes */
} DoubleVert;               /* total stride = 40 bytes */

typedef struct {
    int opt_nomarkers;
    int opt_nofile;
    int opt_require_glass9x;
    int opt_compat;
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

    int tol_exact;
    int tol_blend;

    DWORD pass_count;
    DWORD fail_count;

    int defaults_pass;
    int scene_pass;
    int arrays_ext_pass;
    int rasterpos_pass;
    int stipple_pass;
    int attrib_pass;
    int errors_pass;
    int swap_pass;
    int cleanup_pass;

    DWORD exit_code;
    char fail_stage[32];
    char fail_detail[160];
} GameReport;

/* Non-const initialized writable global guarantees non-zero PE32 BaseOfData. */
static volatile DWORD g_data_anchor = 0x39474D31u;
static int g_emit_com1;
static GameReport g_rep;
static char g_filebuf[8192];
static char g_fail_log[4096];
static unsigned g_fail_log_pos;

/* File-scope buffers keep every function's stack frame well below 4 KiB
 * (avoids MinGW-w64 ___chkstk_ms helper under -nostdlib). */
static GameVert g_hi_verts[264];
static GLubyte g_pat_a[128];
static GLubyte g_pat_b[128];
static GLubyte g_pat_c[128];
static GLubyte g_stipple_out[128];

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
    while (s[i] != '\0' && p + 1u < cap)
        buf[p++] = s[i++];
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

/* Safe Win9x-only COM1 0x3F8 logging (matches drivers/graphics/compat/gltest.c). */
static void com1_emit(const char *s) {
    if (!g_emit_com1 || !s)
        return;
    for (; *s; s++)
        __asm__ __volatile__("outb %%al,%%dx" : : "a"(*s), "d"((WORD)0x3f8));
}

/* Format float to signed milli-units (e.g. "-1.250") using pure signed int
 * arithmetic (USER32!wsprintfA lacks %f; avoids libgcc __fixunssfsi). */
static void fmt_f3(char *out, float v) {
    int neg = 0;
    float av;
    int scaled, whole, frac;
    if (!(v >= -1.0e5f && v <= 1.0e5f)) {
        copy_str_safe(out, 16u, "NaN");
        return;
    }
    if (v < 0.0f) {
        neg = 1;
        av = -v;
    } else {
        av = v;
    }
    scaled = (int)(av * 1000.0f + 0.5f);
    whole = scaled / 1000;
    frac = scaled % 1000;
    if (neg && scaled != 0)
        wsprintfA(out, "-%d.%03d", whole, frac);
    else
        wsprintfA(out, "%d.%03d", whole, frac);
}

static void record_setup_failure(const char *stage, DWORD code, const char *detail) {
    char line[224];
    g_rep.fail_count++;
    if (g_rep.exit_code == EXIT_OK) {
        g_rep.exit_code = code;
        copy_str_safe(g_rep.fail_stage, (unsigned)sizeof(g_rep.fail_stage), stage);
        copy_str_safe(g_rep.fail_detail, (unsigned)sizeof(g_rep.fail_detail), detail);
    }
    wsprintfA(line, "[GLGAME] FAIL %s: code=%lu %s\r\n",
              stage, (unsigned long)code, detail ? detail : "");
    com1_emit(line);
    append_str(g_fail_log, (unsigned)sizeof(g_fail_log), &g_fail_log_pos, line);
}

static void record_check_fail(const char *stage, DWORD stage_code,
                              DWORD *stage_fails, const char *check,
                              const char *detail) {
    char line[240];
    g_rep.fail_count++;
    if (stage_fails)
        (*stage_fails)++;
    if (g_rep.exit_code == EXIT_OK) {
        g_rep.exit_code = stage_code;
        copy_str_safe(g_rep.fail_stage, (unsigned)sizeof(g_rep.fail_stage), stage);
        wsprintfA(g_rep.fail_detail, "%s: %s", check, detail ? detail : "");
    }
    wsprintfA(line, "[GLGAME] FAIL %s.%s: %s\r\n",
              stage, check, detail ? detail : "");
    com1_emit(line);
    append_str(g_fail_log, (unsigned)sizeof(g_fail_log), &g_fail_log_pos, line);
}

static void record_check_pass(void) {
    g_rep.pass_count++;
}

static void finish_stage(const char *stage, DWORD stage_fails, int *pass_flag) {
    char line[96];
    if (stage_fails == 0u) {
        if (pass_flag)
            *pass_flag = 1;
        wsprintfA(line, "[GLGAME] %s ok\r\n", stage);
    } else {
        if (pass_flag)
            *pass_flag = 0;
        wsprintfA(line, "[GLGAME] %s fail count=%lu\r\n",
                  stage, (unsigned long)stage_fails);
    }
    com1_emit(line);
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
            copy_str_safe(out + last_sep + 1u, cap - (last_sep + 1u), "GLGAME.TXT");
            return;
        }
    }
    copy_str_safe(out, cap, "GLGAME.TXT");
}

static void parse_cmdline(void) {
    const char *p = GetCommandLineA();
    build_default_out_path(g_rep.out_path, (unsigned)sizeof(g_rep.out_path));
    if (!p)
        return;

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
        } else if (tok_eq_ci(tok, len, "/compat")) {
            g_rep.opt_compat = 1;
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

static void write_result_file(void) {
    unsigned pos = 0u;
    char line[192];
    HANDLE f;
    DWORD written = 0u;

    if (g_rep.opt_nofile || g_rep.out_path[0] == '\0')
        return;

    g_filebuf[0] = '\0';
    wsprintfA(line, "RESULT=%s\r\nEXIT_CODE=%lu\r\nPASS_CHECKS=%lu\r\nFAIL_CHECKS=%lu\r\n",
              (g_rep.exit_code == EXIT_OK && g_rep.fail_count == 0u) ? "PASS" : "FAIL",
              (unsigned long)g_rep.exit_code,
              (unsigned long)g_rep.pass_count,
              (unsigned long)g_rep.fail_count);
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
    wsprintfA(line, "DEFAULTS=%s\r\nSCENE=%s\r\nARRAYS_EXT=%s\r\nRASTERPOS=%s\r\n",
              g_rep.defaults_pass ? "PASS" : "FAIL",
              g_rep.scene_pass ? "PASS" : "FAIL",
              g_rep.arrays_ext_pass ? "PASS" : "FAIL",
              g_rep.rasterpos_pass ? "PASS" : "FAIL");
    append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    wsprintfA(line, "STIPPLE=%s\r\nATTRIB=%s\r\nERRORS=%s\r\nSWAP=%s\r\nCLEANUP=%s\r\n",
              g_rep.stipple_pass ? "PASS" : "FAIL",
              g_rep.attrib_pass ? "PASS" : "FAIL",
              g_rep.errors_pass ? "PASS" : "FAIL",
              g_rep.swap_pass ? "PASS" : "FAIL",
              g_rep.cleanup_pass ? "PASS" : "FAIL");
    append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    if (g_rep.exit_code != EXIT_OK) {
        wsprintfA(line, "FIRST_FAIL_STAGE=%s\r\nFIRST_FAIL_DETAIL=%s\r\n",
                  g_rep.fail_stage, g_rep.fail_detail);
        append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, line);
    }
    if (g_fail_log_pos > 0u) {
        append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, "FAILURE_LOG:\r\n");
        append_str(g_filebuf, (unsigned)sizeof(g_filebuf), &pos, g_fail_log);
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

static LRESULT CALLBACK glgame_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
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

/* ---- OpenGL assertion & utility helpers ---- */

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

static int near_f(float got, float exp_v, float eps) {
    float d = got - exp_v;
    if (d < 0.0f)
        d = -d;
    return (d <= eps) ? 1 : 0;
}

static void check_gl_err(const char *stage, DWORD code, DWORD *fails,
                         const char *tag, GLenum expected) {
    GLenum got = drain_gl_errors();
    if (got != expected) {
        char det[96];
        wsprintfA(det, "exp_err=0x%04X got_err=0x%04X",
                  (unsigned)expected, (unsigned)got);
        record_check_fail(stage, code, fails, tag, det);
    } else {
        record_check_pass();
    }
}

static void check_int_eq(const char *stage, DWORD code, DWORD *fails,
                         const char *tag, GLint got, GLint exp_v) {
    if (got != exp_v) {
        char det[96];
        wsprintfA(det, "exp=%ld (0x%04lX) got=%ld (0x%04lX)",
                  (long)exp_v, (unsigned long)exp_v,
                  (long)got, (unsigned long)got);
        record_check_fail(stage, code, fails, tag, det);
    } else {
        record_check_pass();
    }
}

static void check_bool_eq(const char *stage, DWORD code, DWORD *fails,
                          const char *tag, GLboolean got, GLboolean exp_v) {
    int gn = (got != GL_FALSE) ? 1 : 0;
    int en = (exp_v != GL_FALSE) ? 1 : 0;
    if (gn != en) {
        char det[64];
        wsprintfA(det, "exp=%d got=%d", en, gn);
        record_check_fail(stage, code, fails, tag, det);
    } else {
        record_check_pass();
    }
}

static void check_vec4_near(const char *stage, DWORD code, DWORD *fails,
                            const char *tag, const GLfloat got[4],
                            float e0, float e1, float e2, float e3, float eps) {
    if (!near_f(got[0], e0, eps) || !near_f(got[1], e1, eps) ||
        !near_f(got[2], e2, eps) || !near_f(got[3], e3, eps)) {
        char g0[16], g1[16], g2[16], g3[16];
        char x0[16], x1[16], x2[16], x3[16];
        char det[192];
        fmt_f3(g0, got[0]); fmt_f3(g1, got[1]); fmt_f3(g2, got[2]); fmt_f3(g3, got[3]);
        fmt_f3(x0, e0);     fmt_f3(x1, e1);     fmt_f3(x2, e2);     fmt_f3(x3, e3);
        wsprintfA(det, "exp=(%s,%s,%s,%s) got=(%s,%s,%s,%s)",
                  x0, x1, x2, x3, g0, g1, g2, g3);
        record_check_fail(stage, code, fails, tag, det);
    } else {
        record_check_pass();
    }
}

static void check_vec2_near(const char *stage, DWORD code, DWORD *fails,
                            const char *tag, const GLfloat got[2],
                            float e0, float e1, float eps) {
    if (!near_f(got[0], e0, eps) || !near_f(got[1], e1, eps)) {
        char g0[16], g1[16], x0[16], x1[16];
        char det[128];
        fmt_f3(g0, got[0]); fmt_f3(g1, got[1]);
        fmt_f3(x0, e0);     fmt_f3(x1, e1);
        wsprintfA(det, "exp=(%s,%s) got=(%s,%s)", x0, x1, g0, g1);
        record_check_fail(stage, code, fails, tag, det);
    } else {
        record_check_pass();
    }
}

static void check_pixel_rgba(const char *stage, DWORD code, DWORD *fails,
                             const char *tag, GLint x, GLint y,
                             unsigned er, unsigned eg, unsigned eb, int tol) {
    unsigned char px[4];
    GLenum err;
    char det[160];

    px[0] = px[1] = px[2] = px[3] = 0u;
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    err = drain_gl_errors();
    if (err != GL_NO_ERROR) {
        wsprintfA(det, "(%d,%d) glReadPixels RGBA err=0x%04X",
                  (int)x, (int)y, (unsigned)err);
        record_check_fail(stage, code, fails, tag, det);
        return;
    }
    if (abs_diff_u8(px[0], er) > tol ||
        abs_diff_u8(px[1], eg) > tol ||
        abs_diff_u8(px[2], eb) > tol) {
        wsprintfA(det, "(%d,%d) exp=(%u,%u,%u) got=(%u,%u,%u) tol=%d",
                  (int)x, (int)y, er, eg, eb,
                  (unsigned)px[0], (unsigned)px[1], (unsigned)px[2], tol);
        record_check_fail(stage, code, fails, tag, det);
        return;
    }
    record_check_pass();
}

static void check_pixel_rgb3(const char *stage, DWORD code, DWORD *fails,
                             const char *tag, GLint x, GLint y,
                             unsigned er, unsigned eg, unsigned eb, int tol) {
    unsigned char px[4];
    GLenum err;
    char det[160];

    px[0] = px[1] = px[2] = 0u;
    px[3] = 0x5Au; /* canary to ensure GL_RGB writes 3 bytes only */
    glReadPixels(x, y, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, px);
    err = drain_gl_errors();
    if (err != GL_NO_ERROR) {
        wsprintfA(det, "(%d,%d) glReadPixels RGB err=0x%04X",
                  (int)x, (int)y, (unsigned)err);
        record_check_fail(stage, code, fails, tag, det);
        return;
    }
    if (px[3] != 0x5Au ||
        abs_diff_u8(px[0], er) > tol ||
        abs_diff_u8(px[1], eg) > tol ||
        abs_diff_u8(px[2], eb) > tol) {
        wsprintfA(det, "(%d,%d) exp=(%u,%u,%u) got=(%u,%u,%u) canary=0x%02X tol=%d",
                  (int)x, (int)y, er, eg, eb,
                  (unsigned)px[0], (unsigned)px[1], (unsigned)px[2],
                  (unsigned)px[3], tol);
        record_check_fail(stage, code, fails, tag, det);
        return;
    }
    record_check_pass();
}

static void check_stipple_bytes(const char *stage, DWORD code, DWORD *fails,
                                const char *tag, const GLubyte got[128],
                                const GLubyte exp_pat[128]) {
    unsigned i;
    unsigned mismatches = 0u;
    unsigned first_idx = 0u;
    for (i = 0u; i < 128u; i++) {
        if (got[i] != exp_pat[i]) {
            if (mismatches == 0u)
                first_idx = i;
            mismatches++;
        }
    }
    if (mismatches != 0u) {
        char det[128];
        wsprintfA(det, "mismatches=%u first[%u] exp=0x%02X got=0x%02X",
                  mismatches, first_idx,
                  (unsigned)exp_pat[first_idx], (unsigned)got[first_idx]);
        record_check_fail(stage, code, fails, tag, det);
    } else {
        record_check_pass();
    }
}

static void init_stipple_patterns(void) {
    unsigned i;
    for (i = 0u; i < 128u; i++) {
        g_pat_a[i] = (GLubyte)((i * 37u + 13u) & 0xFFu);
        g_pat_b[i] = (GLubyte)(~g_pat_a[i]);
        g_pat_c[i] = (GLubyte)((i * 53u + 0x5Au) & 0xFFu);
    }
}

static void reset_ortho_state(void) {
    glViewport(0, 0, (GLsizei)TEST_W, (GLsizei)TEST_H);
    glDepthRange(0.0, 1.0);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, (GLdouble)TEST_W, 0.0, (GLdouble)TEST_H, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glShadeModel(GL_SMOOTH);
    glDisable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glClearDepth(1.0);
    glDisable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ZERO);
    glDisable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    (void)drain_gl_errors();
}

static void set_gv(GameVert *v, GLfloat x, GLfloat y, GLfloat z,
                   GLubyte r, GLubyte g, GLubyte b, GLubyte a,
                   GLfloat u, GLfloat tv, GLuint tag) {
    v->x = x; v->y = y; v->z = z;
    v->r = r; v->g = g; v->b = b; v->a = a;
    v->u = u; v->v = tv;
    v->pad_tag = tag;
}

static void setup_crate_texture(GLuint *out_tex) {
    static const GLubyte tex_crate[2u * 2u * 4u] = {
        /* row t=0 (bottom): s=0 Red, s=1 Green */
        240u,  20u,  30u, 255u,
         20u, 220u,  40u, 255u,
        /* row t=1 (top):    s=0 Blue, s=1 Yellow */
         30u,  50u, 230u, 255u,
        230u, 210u,  20u, 255u
    };
    GLuint tex = 0u;
    glGenTextures(1, &tex);
    *out_tex = tex;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, tex_crate);
}

/* ---- Stage 1: Initial Khronos OpenGL 1.1 State Queries ---- */

static void run_defaults_stage(void) {
    const char *S = "defaults";
    DWORD fails = 0u;
    GLint iv = -1;
    GLboolean bv = GL_FALSE;
    GLfloat v4[4];
    GLubyte exp_ff[128];
    unsigned i;

    (void)drain_gl_errors();

    /* Vertex array client-state defaults (OpenGL 1.1 Table 6.6). */
    check_bool_eq(S, EXIT_DEFAULTS_FAIL, &fails, "va_en", glIsEnabled(GL_VERTEX_ARRAY), GL_FALSE);
    check_bool_eq(S, EXIT_DEFAULTS_FAIL, &fails, "ca_en", glIsEnabled(GL_COLOR_ARRAY), GL_FALSE);
    check_bool_eq(S, EXIT_DEFAULTS_FAIL, &fails, "ta_en", glIsEnabled(GL_TEXTURE_COORD_ARRAY), GL_FALSE);
    check_gl_err(S, EXIT_DEFAULTS_FAIL, &fails, "arr_en_err", GL_NO_ERROR);

    iv = -1; glGetIntegerv(GL_VERTEX_ARRAY_SIZE, &iv);
    check_int_eq(S, EXIT_DEFAULTS_FAIL, &fails, "va_size", iv, 4);
    iv = -1; glGetIntegerv(GL_VERTEX_ARRAY_TYPE, &iv);
    check_int_eq(S, EXIT_DEFAULTS_FAIL, &fails, "va_type", iv, (GLint)GL_FLOAT);
    iv = -1; glGetIntegerv(GL_VERTEX_ARRAY_STRIDE, &iv);
    check_int_eq(S, EXIT_DEFAULTS_FAIL, &fails, "va_stride", iv, 0);

    iv = -1; glGetIntegerv(GL_COLOR_ARRAY_SIZE, &iv);
    check_int_eq(S, EXIT_DEFAULTS_FAIL, &fails, "ca_size", iv, 4);
    iv = -1; glGetIntegerv(GL_COLOR_ARRAY_TYPE, &iv);
    check_int_eq(S, EXIT_DEFAULTS_FAIL, &fails, "ca_type", iv, (GLint)GL_FLOAT);
    iv = -1; glGetIntegerv(GL_COLOR_ARRAY_STRIDE, &iv);
    check_int_eq(S, EXIT_DEFAULTS_FAIL, &fails, "ca_stride", iv, 0);

    iv = -1; glGetIntegerv(GL_TEXTURE_COORD_ARRAY_SIZE, &iv);
    check_int_eq(S, EXIT_DEFAULTS_FAIL, &fails, "ta_size", iv, 4);
    iv = -1; glGetIntegerv(GL_TEXTURE_COORD_ARRAY_TYPE, &iv);
    check_int_eq(S, EXIT_DEFAULTS_FAIL, &fails, "ta_type", iv, (GLint)GL_FLOAT);
    iv = -1; glGetIntegerv(GL_TEXTURE_COORD_ARRAY_STRIDE, &iv);
    check_int_eq(S, EXIT_DEFAULTS_FAIL, &fails, "ta_stride", iv, 0);
    check_gl_err(S, EXIT_DEFAULTS_FAIL, &fails, "arr_qry_err", GL_NO_ERROR);

    /* Server attrib stack defaults (OpenGL 1.1 Tables 6.20, 6.21). */
    iv = -1; glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &iv);
    check_int_eq(S, EXIT_DEFAULTS_FAIL, &fails, "attrib_depth", iv, 0);
    iv = 0; glGetIntegerv(GL_MAX_ATTRIB_STACK_DEPTH, &iv);
    if (iv < 16) {
        char det[64];
        wsprintfA(det, "exp>=16 got=%ld", (long)iv);
        record_check_fail(S, EXIT_DEFAULTS_FAIL, &fails, "attrib_max", det);
    } else {
        record_check_pass();
    }
    check_gl_err(S, EXIT_DEFAULTS_FAIL, &fails, "attrib_qry_err", GL_NO_ERROR);

    /* Current raster position defaults (OpenGL 1.1 Table 6.5). */
    v4[0] = v4[1] = v4[2] = v4[3] = -9.0f;
    glGetFloatv(GL_CURRENT_RASTER_POSITION, v4);
    check_vec4_near(S, EXIT_DEFAULTS_FAIL, &fails, "rpos_init", v4,
                    0.0f, 0.0f, 0.0f, 1.0f, 0.005f);
    bv = GL_FALSE; glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &bv);
    check_bool_eq(S, EXIT_DEFAULTS_FAIL, &fails, "rpos_valid_b", bv, GL_TRUE);
    iv = -1; glGetIntegerv(GL_CURRENT_RASTER_POSITION_VALID, &iv);
    check_int_eq(S, EXIT_DEFAULTS_FAIL, &fails, "rpos_valid_i", iv, 1);
    v4[0] = v4[1] = v4[2] = v4[3] = -9.0f;
    glGetFloatv(GL_CURRENT_RASTER_COLOR, v4);
    check_vec4_near(S, EXIT_DEFAULTS_FAIL, &fails, "rpos_col_init", v4,
                    1.0f, 1.0f, 1.0f, 1.0f, 0.005f);
    v4[0] = v4[1] = v4[2] = v4[3] = -9.0f;
    glGetFloatv(GL_CURRENT_RASTER_TEXTURE_COORDS, v4);
    check_vec4_near(S, EXIT_DEFAULTS_FAIL, &fails, "rpos_tex_init", v4,
                    0.0f, 0.0f, 0.0f, 1.0f, 0.005f);
    check_gl_err(S, EXIT_DEFAULTS_FAIL, &fails, "rpos_qry_err", GL_NO_ERROR);

    /* Stipple defaults (OpenGL 1.1 Table 6.10). */
    check_bool_eq(S, EXIT_DEFAULTS_FAIL, &fails, "line_stip_en",
                  glIsEnabled(GL_LINE_STIPPLE), GL_FALSE);
    check_bool_eq(S, EXIT_DEFAULTS_FAIL, &fails, "poly_stip_en",
                  glIsEnabled(GL_POLYGON_STIPPLE), GL_FALSE);
    iv = -1; glGetIntegerv(GL_LINE_STIPPLE_PATTERN, &iv);
    check_int_eq(S, EXIT_DEFAULTS_FAIL, &fails, "line_stip_pat", iv, 0xFFFF);
    iv = -1; glGetIntegerv(GL_LINE_STIPPLE_REPEAT, &iv);
    check_int_eq(S, EXIT_DEFAULTS_FAIL, &fails, "line_stip_rep", iv, 1);

    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    zero_bytes(g_stipple_out, (unsigned)sizeof(g_stipple_out));
    for (i = 0u; i < 128u; i++)
        exp_ff[i] = 0xFFu;
    glGetPolygonStipple(g_stipple_out);
    check_gl_err(S, EXIT_DEFAULTS_FAIL, &fails, "stip_qry_err", GL_NO_ERROR);
    check_stipple_bytes(S, EXIT_DEFAULTS_FAIL, &fails, "poly_stip_init",
                        g_stipple_out, exp_ff);

    finish_stage(S, fails, &g_rep.defaults_pass);
}

/* ---- Stage 2: Interleaved Game Scene (DrawArrays + DrawElements) ---- */

static void build_scene_verts(GameVert v[32]) {
    /* 0..3: Untextured ground GL_TRIANGLE_STRIP [16,144]x[16,104], z=0.0 (z_win=0.50) */
    set_gv(&v[0],  16.0f,  16.0f,  0.0f,  40u, 140u,  60u, 255u, 0.0f, 0.0f, 0xA55A0000u);
    set_gv(&v[1], 144.0f,  16.0f,  0.0f,  40u, 140u,  60u, 255u, 1.0f, 0.0f, 0xA55A0001u);
    set_gv(&v[2],  16.0f, 104.0f,  0.0f,  40u, 140u,  60u, 255u, 0.0f, 1.0f, 0xA55A0002u);
    set_gv(&v[3], 144.0f, 104.0f,  0.0f,  40u, 140u,  60u, 255u, 1.0f, 1.0f, 0xA55A0003u);

    /* 4..9: Untextured pad GL_TRIANGLES (first=4) [176,304]x[16,104], z=0.0 (z_win=0.50) */
    set_gv(&v[4], 176.0f,  16.0f,  0.0f,  40u,  80u, 200u, 255u, 0.0f, 0.0f, 0xA55A0004u);
    set_gv(&v[5], 304.0f,  16.0f,  0.0f,  40u,  80u, 200u, 255u, 1.0f, 0.0f, 0xA55A0005u);
    set_gv(&v[6], 304.0f, 104.0f,  0.0f,  40u,  80u, 200u, 255u, 1.0f, 1.0f, 0xA55A0006u);
    set_gv(&v[7], 176.0f,  16.0f,  0.0f,  40u,  80u, 200u, 255u, 0.0f, 0.0f, 0xA55A0007u);
    set_gv(&v[8], 304.0f, 104.0f,  0.0f,  40u,  80u, 200u, 255u, 1.0f, 1.0f, 0xA55A0008u);
    set_gv(&v[9], 176.0f, 104.0f,  0.0f,  40u,  80u, 200u, 255u, 0.0f, 1.0f, 0xA55A0009u);

    /* 10..13: Far untextured ridge [96,168]x[64,120], z=-0.6 (z_win=0.80), indexed USHORT */
    set_gv(&v[10],  96.0f,  64.0f, -0.6f, 180u,  60u, 160u, 255u, 0.0f, 0.0f, 0xA55A000Au);
    set_gv(&v[11], 168.0f,  64.0f, -0.6f, 180u,  60u, 160u, 255u, 1.0f, 0.0f, 0xA55A000Bu);
    set_gv(&v[12], 168.0f, 120.0f, -0.6f, 180u,  60u, 160u, 255u, 1.0f, 1.0f, 0xA55A000Cu);
    set_gv(&v[13],  96.0f, 120.0f, -0.6f, 180u,  60u, 160u, 255u, 0.0f, 1.0f, 0xA55A000Du);

    /* 14..17: Textured Crate 1 [16,112]x[128,224], z=+0.2, dark decoy color (GL_REPLACE) */
    set_gv(&v[14],  16.0f, 128.0f,  0.2f,  32u,  64u,  96u, 255u, 0.0f, 0.0f, 0xA55A000Eu);
    set_gv(&v[15], 112.0f, 128.0f,  0.2f,  32u,  64u,  96u, 255u, 1.0f, 0.0f, 0xA55A000Fu);
    set_gv(&v[16], 112.0f, 224.0f,  0.2f,  32u,  64u,  96u, 255u, 1.0f, 1.0f, 0xA55A0010u);
    set_gv(&v[17],  16.0f, 224.0f,  0.2f,  32u,  64u,  96u, 255u, 0.0f, 1.0f, 0xA55A0011u);

    /* 18..21: Textured Crate 2 local [0,96]x[0,96] (translated via glTranslatef to [144,240]x[128,224], z=+0.2) */
    set_gv(&v[18],   0.0f,   0.0f,  0.0f, 128u, 255u, 128u, 255u, 0.0f, 0.0f, 0xA55A0012u);
    set_gv(&v[19],  96.0f,   0.0f,  0.0f, 128u, 255u, 128u, 255u, 1.0f, 0.0f, 0xA55A0013u);
    set_gv(&v[20],  96.0f,  96.0f,  0.0f, 128u, 255u, 128u, 255u, 1.0f, 1.0f, 0xA55A0014u);
    set_gv(&v[21],   0.0f,  96.0f,  0.0f, 128u, 255u, 128u, 255u, 0.0f, 1.0f, 0xA55A0015u);

    /* 22..25: Translucent HUD visor [208,288]x[44,92], z=+0.6, alpha=128 over pad */
    set_gv(&v[22], 208.0f,  44.0f,  0.6f, 200u, 120u,  40u, 128u, 0.0f, 0.0f, 0xA55A0016u);
    set_gv(&v[23], 288.0f,  44.0f,  0.6f, 200u, 120u,  40u, 128u, 1.0f, 0.0f, 0xA55A0017u);
    set_gv(&v[24], 288.0f,  92.0f,  0.6f, 200u, 120u,  40u, 128u, 1.0f, 1.0f, 0xA55A0018u);
    set_gv(&v[25], 208.0f,  92.0f,  0.6f, 200u, 120u,  40u, 128u, 0.0f, 1.0f, 0xA55A0019u);

    /* 26..28: Constant-color beacon (decoy dark array color; GL_COLOR_ARRAY disabled) */
    set_gv(&v[26], 260.0f, 140.0f,  0.4f,  10u,  10u,  10u, 255u, 0.0f, 0.0f, 0xA55A001Au);
    set_gv(&v[27], 308.0f, 140.0f,  0.4f,  10u,  10u,  10u, 255u, 1.0f, 0.0f, 0xA55A001Bu);
    set_gv(&v[28], 284.0f, 212.0f,  0.4f,  10u,  10u,  10u, 255u, 0.5f, 1.0f, 0xA55A001Cu);

    /* 29..31: Red cover over sky probe (6,234), used ONLY with GL_VERTEX_ARRAY disabled */
    set_gv(&v[29],   0.0f, 224.0f,  0.9f, 250u,  10u,  10u, 255u, 0.0f, 0.0f, 0xA55A001Du);
    set_gv(&v[30],  32.0f, 240.0f,  0.9f, 250u,  10u,  10u, 255u, 1.0f, 0.0f, 0xA55A001Eu);
    set_gv(&v[31],   0.0f, 240.0f,  0.9f, 250u,  10u,  10u, 255u, 0.0f, 1.0f, 0xA55A001Fu);
}

static void run_scene_stage(HDC hdc, GLuint tex_crate) {
    static const GLushort idx_ridge[6]  = { 10u, 11u, 12u, 10u, 12u, 13u };
    static const GLushort idx_crate1[6] = { 14u, 15u, 16u, 14u, 16u, 17u };
    static const GLuint   idx_crate2[6] = { 18u, 19u, 20u, 18u, 20u, 21u };
    static const GLushort idx_noop[3]   = { 29u, 30u, 31u };
    const char *S = "scene";
    DWORD fails = 0u;
    GLint iv = -1;
    GLboolean bv = GL_FALSE;
    int tol = g_rep.tol_exact;
    int tolb = g_rep.tol_blend;
    GLsizei stride = (GLsizei)sizeof(GameVert);

    reset_ortho_state();
    build_scene_verts(g_hi_verts);

    glClearColor(20.0f / 255.0f, 30.0f / 255.0f, 50.0f / 255.0f, 1.0f);
    glClearDepth(1.0);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glEnable(GL_DEPTH_TEST);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    /* Bind interleaved GameVert via separate pointers with non-zero byte stride. */
    glVertexPointer(3, GL_FLOAT, stride, &g_hi_verts[0].x);
    glColorPointer(4, GL_UNSIGNED_BYTE, stride, &g_hi_verts[0].r);
    glTexCoordPointer(2, GL_FLOAT, stride, &g_hi_verts[0].u);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    check_gl_err(S, EXIT_SCENE_FAIL, &fails, "ptr_bind_err", GL_NO_ERROR);

    /* Verify pointer state queries reflect interleaved binding. */
    check_bool_eq(S, EXIT_SCENE_FAIL, &fails, "va_en", glIsEnabled(GL_VERTEX_ARRAY), GL_TRUE);
    bv = GL_FALSE; glGetBooleanv(GL_COLOR_ARRAY, &bv);
    check_bool_eq(S, EXIT_SCENE_FAIL, &fails, "ca_en_b", bv, GL_TRUE);
    iv = -1; glGetIntegerv(GL_VERTEX_ARRAY_SIZE, &iv);
    check_int_eq(S, EXIT_SCENE_FAIL, &fails, "va_size", iv, 3);
    iv = -1; glGetIntegerv(GL_VERTEX_ARRAY_TYPE, &iv);
    check_int_eq(S, EXIT_SCENE_FAIL, &fails, "va_type", iv, (GLint)GL_FLOAT);
    iv = -1; glGetIntegerv(GL_VERTEX_ARRAY_STRIDE, &iv);
    check_int_eq(S, EXIT_SCENE_FAIL, &fails, "va_stride", iv, (GLint)stride);
    iv = -1; glGetIntegerv(GL_COLOR_ARRAY_SIZE, &iv);
    check_int_eq(S, EXIT_SCENE_FAIL, &fails, "ca_size", iv, 4);
    iv = -1; glGetIntegerv(GL_COLOR_ARRAY_TYPE, &iv);
    check_int_eq(S, EXIT_SCENE_FAIL, &fails, "ca_type", iv, (GLint)GL_UNSIGNED_BYTE);
    iv = -1; glGetIntegerv(GL_COLOR_ARRAY_STRIDE, &iv);
    check_int_eq(S, EXIT_SCENE_FAIL, &fails, "ca_stride", iv, (GLint)stride);
    iv = -1; glGetIntegerv(GL_TEXTURE_COORD_ARRAY_SIZE, &iv);
    check_int_eq(S, EXIT_SCENE_FAIL, &fails, "ta_size", iv, 2);
    iv = -1; glGetIntegerv(GL_TEXTURE_COORD_ARRAY_TYPE, &iv);
    check_int_eq(S, EXIT_SCENE_FAIL, &fails, "ta_type", iv, (GLint)GL_FLOAT);
    iv = -1; glGetIntegerv(GL_TEXTURE_COORD_ARRAY_STRIDE, &iv);
    check_int_eq(S, EXIT_SCENE_FAIL, &fails, "ta_stride", iv, (GLint)stride);
    check_gl_err(S, EXIT_SCENE_FAIL, &fails, "ptr_qry_err", GL_NO_ERROR);

    /* 1. Ground strip via glDrawArrays(GL_TRIANGLE_STRIP) with GL_CULL_FACE enabled. */
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisable(GL_CULL_FACE);

    /* 2. Blue pad via glDrawArrays(GL_TRIANGLES) with non-zero first=4. */
    glDrawArrays(GL_TRIANGLES, 4, 6);

    /* 3. Far ridge via glDrawElements(GL_UNSIGNED_SHORT), partially occluded by ground. */
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, idx_ridge);

    /* 4. Textured Crate 1 via glDrawElements(GL_UNSIGNED_SHORT) + GL_REPLACE. */
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    check_bool_eq(S, EXIT_SCENE_FAIL, &fails, "ta_en",
                  glIsEnabled(GL_TEXTURE_COORD_ARRAY), GL_TRUE);
    glBindTexture(GL_TEXTURE_2D, tex_crate);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_TEXTURE_2D);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, idx_crate1);

    /* 5. Textured Crate 2 via glDrawElements(GL_UNSIGNED_INT) + GL_MODULATE
     *    + active ModelView translation (verifies MVP refresh in DrawElements). */
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glPushMatrix();
    glTranslatef(144.0f, 128.0f, 0.2f);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, idx_crate2);
    glPopMatrix();
    glDisable(GL_TEXTURE_2D);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);

    /* 6. Translucent HUD visor via glDrawArrays(GL_QUADS, first=22, count=4) + GL_BLEND. */
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_QUADS, 22, 4);
    glDisable(GL_BLEND);

    /* 7. Constant-color beacon with GL_COLOR_ARRAY disabled (re-set glColor4ub). */
    glDisableClientState(GL_COLOR_ARRAY);
    glColor4ub(220u, 160u, 40u, 255u);
    glDrawArrays(GL_TRIANGLES, 26, 3);

    /* 8. Disabled GL_VERTEX_ARRAY must be a clean no-op (must NOT paint sky red). */
    glDisableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glDrawArrays(GL_TRIANGLES, 29, 3);
    glDrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, idx_noop);
    glDisableClientState(GL_COLOR_ARRAY);

    glFinish();
    check_gl_err(S, EXIT_SCENE_FAIL, &fails, "draw_err", GL_NO_ERROR);

    /* Readback EVERY interior pixel BEFORE SwapBuffers(hdc). */
    check_pixel_rgba(S, EXIT_SCENE_FAIL, &fails, "sky",          6, 234,  20u,  30u,  50u, tol);
    check_pixel_rgba(S, EXIT_SCENE_FAIL, &fails, "floor_t1",    40,  40,  40u, 140u,  60u, tol);
    check_pixel_rgba(S, EXIT_SCENE_FAIL, &fails, "floor_t2",    84,  84,  40u, 140u,  60u, tol);
    check_pixel_rgba(S, EXIT_SCENE_FAIL, &fails, "pad_first4", 188,  32,  40u,  80u, 200u, tol);
    check_pixel_rgba(S, EXIT_SCENE_FAIL, &fails, "ridge_rej",  120,  84,  40u, 140u,  60u, tol);
    check_pixel_rgba(S, EXIT_SCENE_FAIL, &fails, "ridge_pass", 132, 112, 180u,  60u, 160u, tol);

    check_pixel_rgba(S, EXIT_SCENE_FAIL, &fails, "crate1_00",   40, 152, 240u,  20u,  30u, tol);
    check_pixel_rgba(S, EXIT_SCENE_FAIL, &fails, "crate1_10",   88, 152,  20u, 220u,  40u, tol);
    check_pixel_rgba(S, EXIT_SCENE_FAIL, &fails, "crate1_01",   40, 200,  30u,  50u, 230u, tol);
    check_pixel_rgba(S, EXIT_SCENE_FAIL, &fails, "crate1_11",   88, 200, 230u, 210u,  20u, tol);

    check_pixel_rgba(S, EXIT_SCENE_FAIL, &fails, "crate2_00",  168, 152, 120u,  20u,  15u, tol);
    check_pixel_rgba(S, EXIT_SCENE_FAIL, &fails, "crate2_10",  216, 152,  10u, 220u,  20u, tol);
    check_pixel_rgba(S, EXIT_SCENE_FAIL, &fails, "crate2_01",  168, 200,  15u,  50u, 115u, tol);
    check_pixel_rgba(S, EXIT_SCENE_FAIL, &fails, "crate2_11",  216, 200, 115u, 210u,  10u, tol);

    check_pixel_rgba(S, EXIT_SCENE_FAIL, &fails, "hud_blend",  248,  68, 120u, 100u, 120u, tolb);
    check_pixel_rgba(S, EXIT_SCENE_FAIL, &fails, "const_col",  284, 164, 220u, 160u,  40u, tol);
    check_pixel_rgb3(S, EXIT_SCENE_FAIL, &fails, "rgb3_read",   40, 152, 240u,  20u,  30u, tol);

    /* Present verified game scene via standard GDI32 SwapBuffers. */
    if (!SwapBuffers(hdc)) {
        record_check_fail(S, EXIT_SWAP_FAILED, &fails, "swap", "SwapBuffers returned FALSE");
        g_rep.swap_pass = 0;
    } else {
        g_rep.swap_pass = 1;
        record_check_pass();
    }

    finish_stage(S, fails, &g_rep.scene_pass);
}

/* ---- Stage 3: High-Index Types & Alternate Vertex/Color Array Formats ---- */

static void run_arrays_ext_stage(GLuint tex_crate) {
    static const GLubyte  idx_ub[6] = { 128u, 129u, 130u, 128u, 130u, 131u };
    static const GLushort idx_us[6] = { 256u, 257u, 258u, 256u, 258u, 259u };
    static const GLuint   idx_ui[6] = { 260u, 261u, 262u, 260u, 262u, 263u };
    static const GLshort  v_short[8] = { 16, 112, 80, 112, 80, 176, 16, 176 };
    static const GLfloat  c_flt3[12] = {
        240.0f / 255.0f, 200.0f / 255.0f, 30.0f / 255.0f,
        240.0f / 255.0f, 200.0f / 255.0f, 30.0f / 255.0f,
        240.0f / 255.0f, 200.0f / 255.0f, 30.0f / 255.0f,
        240.0f / 255.0f, 200.0f / 255.0f, 30.0f / 255.0f
    };
    static const GLint    v_int[8] = { 96, 112, 160, 112, 96, 176, 160, 176 };
    static const GLubyte  c_ub3[12] = {
        30u, 210u, 220u,
        30u, 210u, 220u,
        30u, 210u, 220u,
        30u, 210u, 220u
    };
    static const DoubleVert v_dbl[4] = {
        { 176.0, 112.0, 0.0, 210.0f / 255.0f, 90.0f / 255.0f, 230.0f / 255.0f, 1.0f },
        { 240.0, 112.0, 0.0, 210.0f / 255.0f, 90.0f / 255.0f, 230.0f / 255.0f, 1.0f },
        { 240.0, 176.0, 0.0, 210.0f / 255.0f, 90.0f / 255.0f, 230.0f / 255.0f, 1.0f },
        { 176.0, 176.0, 0.0, 210.0f / 255.0f, 90.0f / 255.0f, 230.0f / 255.0f, 1.0f }
    };
    static const GLfloat  v_tex_da[8] = { 256.0f, 16.0f, 304.0f, 16.0f, 304.0f, 64.0f, 256.0f, 64.0f };
    static const GLfloat  t_tex_da[8] = { 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f };
    const char *S = "arrays_ext";
    DWORD fails = 0u;
    GLint iv = -1;
    int tol = g_rep.tol_exact;

    reset_ortho_state();
    zero_bytes(g_hi_verts, (unsigned)sizeof(g_hi_verts));

    /* Tile 1 (indices 128..131): catches GL_UNSIGNED_BYTE sign-extension. */
    set_gv(&g_hi_verts[128], 16.0f, 16.0f, 0.0f, 230u,  40u,  50u, 255u, 0.0f, 0.0f, 128u);
    set_gv(&g_hi_verts[129], 80.0f, 16.0f, 0.0f, 230u,  40u,  50u, 255u, 1.0f, 0.0f, 129u);
    set_gv(&g_hi_verts[130], 80.0f, 80.0f, 0.0f, 230u,  40u,  50u, 255u, 1.0f, 1.0f, 130u);
    set_gv(&g_hi_verts[131], 16.0f, 80.0f, 0.0f, 230u,  40u,  50u, 255u, 0.0f, 1.0f, 131u);

    /* Tile 2 (indices 256..259): catches GL_UNSIGNED_SHORT 8-bit truncation. */
    set_gv(&g_hi_verts[256],  96.0f, 16.0f, 0.0f,  40u, 220u,  70u, 255u, 0.0f, 0.0f, 256u);
    set_gv(&g_hi_verts[257], 160.0f, 16.0f, 0.0f,  40u, 220u,  70u, 255u, 1.0f, 0.0f, 257u);
    set_gv(&g_hi_verts[258], 160.0f, 80.0f, 0.0f,  40u, 220u,  70u, 255u, 1.0f, 1.0f, 258u);
    set_gv(&g_hi_verts[259],  96.0f, 80.0f, 0.0f,  40u, 220u,  70u, 255u, 0.0f, 1.0f, 259u);

    /* Tile 3 (indices 260..263): catches GL_UNSIGNED_INT 16-bit stride bugs. */
    set_gv(&g_hi_verts[260], 176.0f, 16.0f, 0.0f,  50u,  90u, 235u, 255u, 0.0f, 0.0f, 260u);
    set_gv(&g_hi_verts[261], 240.0f, 16.0f, 0.0f,  50u,  90u, 235u, 255u, 1.0f, 0.0f, 261u);
    set_gv(&g_hi_verts[262], 240.0f, 80.0f, 0.0f,  50u,  90u, 235u, 255u, 1.0f, 1.0f, 262u);
    set_gv(&g_hi_verts[263], 176.0f, 80.0f, 0.0f,  50u,  90u, 235u, 255u, 0.0f, 1.0f, 263u);

    glClearColor(16.0f / 255.0f, 24.0f / 255.0f, 36.0f / 255.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, (GLsizei)sizeof(GameVert), &g_hi_verts[0].x);
    glColorPointer(4, GL_UNSIGNED_BYTE, (GLsizei)sizeof(GameVert), &g_hi_verts[0].r);

    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_BYTE, idx_ub);
    check_gl_err(S, EXIT_ARRAYS_EXT_FAIL, &fails, "idx_ub_err", GL_NO_ERROR);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, idx_us);
    check_gl_err(S, EXIT_ARRAYS_EXT_FAIL, &fails, "idx_us_err", GL_NO_ERROR);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, idx_ui);
    check_gl_err(S, EXIT_ARRAYS_EXT_FAIL, &fails, "idx_ui_err", GL_NO_ERROR);

    /* Zero-count draws must be valid no-ops. */
    glDrawArrays(GL_TRIANGLES, 0, 0);
    check_gl_err(S, EXIT_ARRAYS_EXT_FAIL, &fails, "da_zero_err", GL_NO_ERROR);
    glDrawElements(GL_TRIANGLES, 0, GL_UNSIGNED_SHORT, idx_us);
    check_gl_err(S, EXIT_ARRAYS_EXT_FAIL, &fails, "de_zero_err", GL_NO_ERROR);

    /* Tile 4: stride=0, (2, GL_SHORT) + (3, GL_FLOAT), GL_TRIANGLE_FAN. */
    glVertexPointer(2, GL_SHORT, 0, v_short);
    glColorPointer(3, GL_FLOAT, 0, c_flt3);
    iv = -1; glGetIntegerv(GL_VERTEX_ARRAY_SIZE, &iv);
    check_int_eq(S, EXIT_ARRAYS_EXT_FAIL, &fails, "short_va_sz", iv, 2);
    iv = -1; glGetIntegerv(GL_VERTEX_ARRAY_TYPE, &iv);
    check_int_eq(S, EXIT_ARRAYS_EXT_FAIL, &fails, "short_va_ty", iv, (GLint)GL_SHORT);
    iv = -1; glGetIntegerv(GL_VERTEX_ARRAY_STRIDE, &iv);
    check_int_eq(S, EXIT_ARRAYS_EXT_FAIL, &fails, "short_va_st", iv, 0);
    iv = -1; glGetIntegerv(GL_COLOR_ARRAY_SIZE, &iv);
    check_int_eq(S, EXIT_ARRAYS_EXT_FAIL, &fails, "flt3_ca_sz", iv, 3);
    iv = -1; glGetIntegerv(GL_COLOR_ARRAY_TYPE, &iv);
    check_int_eq(S, EXIT_ARRAYS_EXT_FAIL, &fails, "flt3_ca_ty", iv, (GLint)GL_FLOAT);
    glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
    check_gl_err(S, EXIT_ARRAYS_EXT_FAIL, &fails, "short_fan_err", GL_NO_ERROR);

    /* Tile 5: stride=0, (2, GL_INT) + (3, GL_UNSIGNED_BYTE), GL_QUAD_STRIP. */
    glVertexPointer(2, GL_INT, 0, v_int);
    glColorPointer(3, GL_UNSIGNED_BYTE, 0, c_ub3);
    glDrawArrays(GL_QUAD_STRIP, 0, 4);
    check_gl_err(S, EXIT_ARRAYS_EXT_FAIL, &fails, "int_qs_err", GL_NO_ERROR);

    /* Tile 6: interleaved (3, GL_DOUBLE) + (4, GL_FLOAT), GL_POLYGON. */
    glVertexPointer(3, GL_DOUBLE, (GLsizei)sizeof(DoubleVert), &v_dbl[0].x);
    glColorPointer(4, GL_FLOAT, (GLsizei)sizeof(DoubleVert), &v_dbl[0].r);
    glDrawArrays(GL_POLYGON, 0, 4);
    check_gl_err(S, EXIT_ARRAYS_EXT_FAIL, &fails, "dbl_poly_err", GL_NO_ERROR);

    /* Tile 7: textured glDrawArrays(GL_QUADS) with stride=0 texcoord array. */
    glDisableClientState(GL_COLOR_ARRAY);
    glColor4ub(32u, 64u, 96u, 255u);
    glVertexPointer(2, GL_FLOAT, 0, v_tex_da);
    glTexCoordPointer(2, GL_FLOAT, 0, t_tex_da);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glBindTexture(GL_TEXTURE_2D, tex_crate);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_TEXTURE_2D);
    glDrawArrays(GL_QUADS, 0, 4);
    check_gl_err(S, EXIT_ARRAYS_EXT_FAIL, &fails, "da_tex_err", GL_NO_ERROR);
    glDisable(GL_TEXTURE_2D);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glFinish();

    check_pixel_rgba(S, EXIT_ARRAYS_EXT_FAIL, &fails, "bg",           8,   8,  16u,  24u,  36u, tol);
    check_pixel_rgba(S, EXIT_ARRAYS_EXT_FAIL, &fails, "idx_ub_128",  48,  48, 230u,  40u,  50u, tol);
    check_pixel_rgba(S, EXIT_ARRAYS_EXT_FAIL, &fails, "idx_us_256", 128,  48,  40u, 220u,  70u, tol);
    check_pixel_rgba(S, EXIT_ARRAYS_EXT_FAIL, &fails, "idx_ui_260", 208,  48,  50u,  90u, 235u, tol);
    check_pixel_rgba(S, EXIT_ARRAYS_EXT_FAIL, &fails, "short_flt3",  48, 144, 240u, 200u,  30u, tol);
    check_pixel_rgba(S, EXIT_ARRAYS_EXT_FAIL, &fails, "int_ub3",    128, 144,  30u, 210u, 220u, tol);
    check_pixel_rgba(S, EXIT_ARRAYS_EXT_FAIL, &fails, "dbl_flt4",   208, 144, 210u,  90u, 230u, tol);
    check_pixel_rgba(S, EXIT_ARRAYS_EXT_FAIL, &fails, "da_tex_00",  268,  28, 240u,  20u,  30u, tol);
    check_pixel_rgba(S, EXIT_ARRAYS_EXT_FAIL, &fails, "da_tex_11",  292,  52, 230u, 210u,  20u, tol);

    finish_stage(S, fails, &g_rep.arrays_ext_pass);
}

/* ---- Stage 4: glRasterPos2i Transform, Latching & Frustum Clipping ---- */

static void run_rasterpos_stage(void) {
    const char *S = "rasterpos";
    DWORD fails = 0u;
    GLfloat v4[4];
    GLboolean bv = GL_FALSE;
    GLint iv = -1;

    reset_ortho_state();

    /* 1. Ortho identity transform + color/texcoord latching. */
    glColor4f(0.25f, 0.50f, 0.75f, 1.0f);
    glTexCoord2f(0.25f, 0.75f);
    glRasterPos2i(80, 60);
    check_gl_err(S, EXIT_RASTERPOS_FAIL, &fails, "ortho_err", GL_NO_ERROR);

    bv = GL_FALSE; glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &bv);
    check_bool_eq(S, EXIT_RASTERPOS_FAIL, &fails, "ortho_valid_b", bv, GL_TRUE);
    iv = -1; glGetIntegerv(GL_CURRENT_RASTER_POSITION_VALID, &iv);
    check_int_eq(S, EXIT_RASTERPOS_FAIL, &fails, "ortho_valid_i", iv, 1);

    v4[0] = v4[1] = v4[2] = v4[3] = -9.0f;
    glGetFloatv(GL_CURRENT_RASTER_POSITION, v4);
    check_vec4_near(S, EXIT_RASTERPOS_FAIL, &fails, "ortho_pos", v4,
                    80.0f, 60.0f, 0.5f, 1.0f, 0.01f);

    v4[0] = v4[1] = v4[2] = v4[3] = -9.0f;
    glGetFloatv(GL_CURRENT_RASTER_COLOR, v4);
    check_vec4_near(S, EXIT_RASTERPOS_FAIL, &fails, "ortho_col", v4,
                    0.25f, 0.50f, 0.75f, 1.0f, 0.01f);

    v4[0] = v4[1] = v4[2] = v4[3] = -9.0f;
    glGetFloatv(GL_CURRENT_RASTER_TEXTURE_COORDS, v4);
    check_vec4_near(S, EXIT_RASTERPOS_FAIL, &fails, "ortho_tex", v4,
                    0.25f, 0.75f, 0.0f, 1.0f, 0.01f);

    /* 2. Later glColor4f / glTexCoord2f MUST NOT mutate latched raster state. */
    glColor4f(1.0f, 0.0f, 0.0f, 0.5f);
    glTexCoord2f(0.9f, 0.1f);
    glGetFloatv(GL_CURRENT_RASTER_COLOR, v4);
    check_vec4_near(S, EXIT_RASTERPOS_FAIL, &fails, "latch_col", v4,
                    0.25f, 0.50f, 0.75f, 1.0f, 0.01f);
    glGetFloatv(GL_CURRENT_RASTER_TEXTURE_COORDS, v4);
    check_vec4_near(S, EXIT_RASTERPOS_FAIL, &fails, "latch_tex", v4,
                    0.25f, 0.75f, 0.0f, 1.0f, 0.01f);

    /* 3. Combined ModelView translate + sub-viewport + custom DepthRange(0.2, 0.8). */
    glViewport(16, 24, 160, 120);
    glDepthRange(0.2, 0.8);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, 160.0, 0.0, 120.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glTranslatef(10.0f, 20.0f, -0.5f);
    glRasterPos2i(30, 40);
    check_gl_err(S, EXIT_RASTERPOS_FAIL, &fails, "xform_err", GL_NO_ERROR);

    bv = GL_FALSE; glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &bv);
    check_bool_eq(S, EXIT_RASTERPOS_FAIL, &fails, "xform_valid", bv, GL_TRUE);
    glGetFloatv(GL_CURRENT_RASTER_POSITION, v4);
    /* eye=(40,60,-0.5,1), ndc=(-0.5,0,+0.5), win=(16+40, 24+60, 0.2+0.75*0.6, 1) */
    check_vec4_near(S, EXIT_RASTERPOS_FAIL, &fails, "xform_pos", v4,
                    56.0f, 84.0f, 0.65f, 1.0f, 0.01f);

    /* 4. Frustum clip invalidation on -X, +X, -Y, +Y, and near-Z (no GL error). */
    reset_ortho_state();
    glRasterPos2i(-10, 100);
    check_gl_err(S, EXIT_RASTERPOS_FAIL, &fails, "clip_negx_err", GL_NO_ERROR);
    bv = GL_TRUE; glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &bv);
    check_bool_eq(S, EXIT_RASTERPOS_FAIL, &fails, "clip_negx_valid", bv, GL_FALSE);

    glRasterPos2i(100, 100);
    bv = GL_FALSE; glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &bv);
    check_bool_eq(S, EXIT_RASTERPOS_FAIL, &fails, "recover_1", bv, GL_TRUE);

    glRasterPos2i(330, 100);
    check_gl_err(S, EXIT_RASTERPOS_FAIL, &fails, "clip_posx_err", GL_NO_ERROR);
    bv = GL_TRUE; glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &bv);
    check_bool_eq(S, EXIT_RASTERPOS_FAIL, &fails, "clip_posx_valid", bv, GL_FALSE);

    glRasterPos2i(100, 100);
    bv = GL_FALSE; glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &bv);
    check_bool_eq(S, EXIT_RASTERPOS_FAIL, &fails, "recover_2", bv, GL_TRUE);

    glRasterPos2i(100, -5);
    check_gl_err(S, EXIT_RASTERPOS_FAIL, &fails, "clip_negy_err", GL_NO_ERROR);
    bv = GL_TRUE; glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &bv);
    check_bool_eq(S, EXIT_RASTERPOS_FAIL, &fails, "clip_negy_valid", bv, GL_FALSE);

    glRasterPos2i(100, 100);
    bv = GL_FALSE; glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &bv);
    check_bool_eq(S, EXIT_RASTERPOS_FAIL, &fails, "recover_3", bv, GL_TRUE);

    glRasterPos2i(100, 250);
    check_gl_err(S, EXIT_RASTERPOS_FAIL, &fails, "clip_posy_err", GL_NO_ERROR);
    bv = GL_TRUE; glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &bv);
    check_bool_eq(S, EXIT_RASTERPOS_FAIL, &fails, "clip_posy_valid", bv, GL_FALSE);

    glRasterPos2i(100, 100);
    bv = GL_FALSE; glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &bv);
    check_bool_eq(S, EXIT_RASTERPOS_FAIL, &fails, "recover_4", bv, GL_TRUE);

    glTranslatef(0.0f, 0.0f, 2.0f); /* z_clip = -2.0 < -1.0 (outside near plane) */
    glRasterPos2i(100, 100);
    check_gl_err(S, EXIT_RASTERPOS_FAIL, &fails, "clip_nearz_err", GL_NO_ERROR);
    bv = GL_TRUE; glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &bv);
    check_bool_eq(S, EXIT_RASTERPOS_FAIL, &fails, "clip_nearz_valid", bv, GL_FALSE);

    glLoadIdentity();
    glRasterPos2i(64, 48);
    check_gl_err(S, EXIT_RASTERPOS_FAIL, &fails, "recover_final_err", GL_NO_ERROR);
    bv = GL_FALSE; glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &bv);
    check_bool_eq(S, EXIT_RASTERPOS_FAIL, &fails, "recover_final_valid", bv, GL_TRUE);
    glGetFloatv(GL_CURRENT_RASTER_POSITION, v4);
    check_vec4_near(S, EXIT_RASTERPOS_FAIL, &fails, "recover_final_pos", v4,
                    64.0f, 48.0f, 0.5f, 1.0f, 0.01f);

    /* 5. Perspective glFrustum: w_clip = 2.0 in front, and w_clip = -2.0 behind camera. */
    glViewport(0, 0, (GLsizei)TEST_W, (GLsizei)TEST_H);
    glDepthRange(0.0, 1.0);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glFrustum(-1.0, 1.0, -1.0, 1.0, 1.0, 5.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glTranslatef(0.0f, 0.0f, -2.0f);
    glRasterPos2i(0, 0);
    check_gl_err(S, EXIT_RASTERPOS_FAIL, &fails, "persp_err", GL_NO_ERROR);
    bv = GL_FALSE; glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &bv);
    check_bool_eq(S, EXIT_RASTERPOS_FAIL, &fails, "persp_valid", bv, GL_TRUE);
    glGetFloatv(GL_CURRENT_RASTER_POSITION, v4);
    /* clip=(0,0,0.5,2.0) -> ndc=(0,0,0.25) -> win=(160, 120, 0.625, 2.0) */
    check_vec4_near(S, EXIT_RASTERPOS_FAIL, &fails, "persp_pos", v4,
                    160.0f, 120.0f, 0.625f, 2.0f, 0.01f);

    glLoadIdentity();
    glTranslatef(0.0f, 0.0f, 2.0f); /* behind camera: w_clip = -2.0 < 0 -> invalid */
    glRasterPos2i(0, 0);
    check_gl_err(S, EXIT_RASTERPOS_FAIL, &fails, "persp_negw_err", GL_NO_ERROR);
    bv = GL_TRUE; glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &bv);
    check_bool_eq(S, EXIT_RASTERPOS_FAIL, &fails, "persp_negw_valid", bv, GL_FALSE);

    finish_stage(S, fails, &g_rep.rasterpos_pass);
}

/* ---- Stage 5: glLineStipple & glPolygonStipple / glGetPolygonStipple ---- */

static void check_stipple_cap_consistency(const char *stage, DWORD code, DWORD *fails,
                                          const char *tag, GLenum cap, GLbitfield bit) {
    GLenum err;
    GLboolean en;

    glEnable(cap);
    err = drain_gl_errors();
    en = glIsEnabled(cap);

    if (err == GL_NO_ERROR && en == GL_TRUE) {
        /* Supported enable state: verify glPushAttrib/glPopAttrib restores it. */
        record_check_pass();
        glPushAttrib(bit);
        glDisable(cap);
        check_bool_eq(stage, code, fails, tag, glIsEnabled(cap), GL_FALSE);
        glPopAttrib();
        check_bool_eq(stage, code, fails, tag, glIsEnabled(cap), GL_TRUE);
        glDisable(cap);
        check_gl_err(stage, code, fails, tag, GL_NO_ERROR);
        check_bool_eq(stage, code, fails, tag, glIsEnabled(cap), GL_FALSE);
    } else if (err == GL_INVALID_OPERATION && en == GL_FALSE) {
        /* Fail-closed unsupported rasterization cap: benign glDisable must succeed. */
        record_check_pass();
        glDisable(cap);
        check_gl_err(stage, code, fails, tag, GL_NO_ERROR);
        check_bool_eq(stage, code, fails, tag, glIsEnabled(cap), GL_FALSE);
    } else {
        char det[96];
        wsprintfA(det, "inconsistent err=0x%04X enabled=%d",
                  (unsigned)err, (en != GL_FALSE) ? 1 : 0);
        record_check_fail(stage, code, fails, tag, det);
        glDisable(cap);
        (void)drain_gl_errors();
    }
}

static void run_stipple_stage(void) {
    const char *S = "stipple";
    DWORD fails = 0u;
    GLint iv = -1;

    reset_ortho_state();

    /* 1. glLineStipple clamping to [1, 256] (Khronos GL 1.1: clamp, NOT error). */
    glLineStipple(0, (GLushort)0xA55Au);
    check_gl_err(S, EXIT_STIPPLE_FAIL, &fails, "ls_zero_err", GL_NO_ERROR);
    iv = -1; glGetIntegerv(GL_LINE_STIPPLE_REPEAT, &iv);
    check_int_eq(S, EXIT_STIPPLE_FAIL, &fails, "ls_zero_rep", iv, 1);
    iv = -1; glGetIntegerv(GL_LINE_STIPPLE_PATTERN, &iv);
    check_int_eq(S, EXIT_STIPPLE_FAIL, &fails, "ls_zero_pat", iv, 0xA55A);

    glLineStipple(-12, (GLushort)0x3C0Fu);
    check_gl_err(S, EXIT_STIPPLE_FAIL, &fails, "ls_neg_err", GL_NO_ERROR);
    iv = -1; glGetIntegerv(GL_LINE_STIPPLE_REPEAT, &iv);
    check_int_eq(S, EXIT_STIPPLE_FAIL, &fails, "ls_neg_rep", iv, 1);
    iv = -1; glGetIntegerv(GL_LINE_STIPPLE_PATTERN, &iv);
    check_int_eq(S, EXIT_STIPPLE_FAIL, &fails, "ls_neg_pat", iv, 0x3C0F);

    glLineStipple(500, (GLushort)0x00FFu);
    check_gl_err(S, EXIT_STIPPLE_FAIL, &fails, "ls_hi_err", GL_NO_ERROR);
    iv = -1; glGetIntegerv(GL_LINE_STIPPLE_REPEAT, &iv);
    check_int_eq(S, EXIT_STIPPLE_FAIL, &fails, "ls_hi_rep", iv, 256);
    iv = -1; glGetIntegerv(GL_LINE_STIPPLE_PATTERN, &iv);
    check_int_eq(S, EXIT_STIPPLE_FAIL, &fails, "ls_hi_pat", iv, 0x00FF);

    glLineStipple(7, (GLushort)0xF00Du);
    check_gl_err(S, EXIT_STIPPLE_FAIL, &fails, "ls_mid_err", GL_NO_ERROR);
    iv = -1; glGetIntegerv(GL_LINE_STIPPLE_REPEAT, &iv);
    check_int_eq(S, EXIT_STIPPLE_FAIL, &fails, "ls_mid_rep", iv, 7);
    iv = -1; glGetIntegerv(GL_LINE_STIPPLE_PATTERN, &iv);
    check_int_eq(S, EXIT_STIPPLE_FAIL, &fails, "ls_mid_pat", iv, 0xF00D);

    /* 2. glPolygonStipple / glGetPolygonStipple 128-byte exact round-trips. */
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glPolygonStipple(g_pat_a);
    check_gl_err(S, EXIT_STIPPLE_FAIL, &fails, "ps_set_a_err", GL_NO_ERROR);
    zero_bytes(g_stipple_out, (unsigned)sizeof(g_stipple_out));
    glGetPolygonStipple(g_stipple_out);
    check_gl_err(S, EXIT_STIPPLE_FAIL, &fails, "ps_get_a_err", GL_NO_ERROR);
    check_stipple_bytes(S, EXIT_STIPPLE_FAIL, &fails, "ps_roundtrip_a",
                        g_stipple_out, g_pat_a);

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glPolygonStipple(g_pat_b);
    check_gl_err(S, EXIT_STIPPLE_FAIL, &fails, "ps_set_b_err", GL_NO_ERROR);
    zero_bytes(g_stipple_out, (unsigned)sizeof(g_stipple_out));
    glGetPolygonStipple(g_stipple_out);
    check_gl_err(S, EXIT_STIPPLE_FAIL, &fails, "ps_get_b_err", GL_NO_ERROR);
    check_stipple_bytes(S, EXIT_STIPPLE_FAIL, &fails, "ps_roundtrip_b",
                        g_stipple_out, g_pat_b);

    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

    /* 3. Enable/disable consistency for GL_LINE_STIPPLE & GL_POLYGON_STIPPLE. */
    check_stipple_cap_consistency(S, EXIT_STIPPLE_FAIL, &fails,
                                  "line_cap", GL_LINE_STIPPLE, GL_LINE_BIT);
    check_stipple_cap_consistency(S, EXIT_STIPPLE_FAIL, &fails,
                                  "poly_cap", GL_POLYGON_STIPPLE, GL_POLYGON_BIT);

    /* A HUD strip continues the 0101 pattern across the middle vertex.
     * Scissor must discard the first pixel without shifting its phase. */
    {
        static const GLfloat hud[][2] = {
            {10.25f, 11.5f}, {13.25f, 11.5f}, {16.25f, 11.5f}, {18.5f, 11.5f}
        };
        static const GLubyte one[] = {3};
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_SCISSOR_TEST);
        glScissor(11, 10, 10, 4);
        glEnable(GL_LINE_STIPPLE);
        glLineStipple(1, 0x5555);
        glColor3f(1, 0, 0);
        glVertexPointer(2, GL_FLOAT, 0, hud);
        glEnableClientState(GL_VERTEX_ARRAY);
        glDrawArrays(GL_LINE_STRIP, 0, 3);
        glColor3f(0, 1, 0);
        glDrawElements(GL_POINTS, 1, GL_UNSIGNED_BYTE, one);
        glDisableClientState(GL_VERTEX_ARRAY);
        glDisable(GL_LINE_STIPPLE);
        glDisable(GL_SCISSOR_TEST);
        check_gl_err(S, EXIT_STIPPLE_FAIL, &fails, "hud_draw", GL_NO_ERROR);
        check_pixel_rgba(S, EXIT_STIPPLE_FAIL, &fails, "hud_clip", 10, 11, 0, 0, 0, 0);
        check_pixel_rgba(S, EXIT_STIPPLE_FAIL, &fails, "hud_on", 12, 11, 255, 0, 0, 0);
        check_pixel_rgba(S, EXIT_STIPPLE_FAIL, &fails, "hud_gap", 13, 11, 0, 0, 0, 0);
        check_pixel_rgba(S, EXIT_STIPPLE_FAIL, &fails, "hud_next", 14, 11, 255, 0, 0, 0);
        check_pixel_rgba(S, EXIT_STIPPLE_FAIL, &fails, "hud_point", 18, 11, 0, 255, 0, 0);
        check_pixel_rgba(S, EXIT_STIPPLE_FAIL, &fails, "hud_adjacent", 18, 12, 0, 0, 0, 0);
    }

    finish_stage(S, fails, &g_rep.stipple_pass);
}

/* ---- Stage 6: glPushAttrib / glPopAttrib Stack, Isolation & Pixel Proof ---- */

static void run_attrib_stage(GLuint tex_a, GLuint tex_b) {
    static const GLushort idx_crate1[6] = { 14u, 15u, 16u, 14u, 16u, 17u };
    const char *S = "attrib";
    DWORD fails = 0u;
    GLint iv = -1, max_depth = 0, vp[4], sc[4];
    GLboolean bv = GL_FALSE;
    GLfloat v4[4], v2[2], fv = -1.0f;
    int tol = g_rep.tol_exact;

    reset_ortho_state();

    /* 1. Empty mask glPushAttrib(0): valid, increments depth, restores nothing. */
    glDepthFunc(GL_LESS);
    glPushAttrib(0u);
    check_gl_err(S, EXIT_ATTRIB_FAIL, &fails, "push0_err", GL_NO_ERROR);
    iv = -1; glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "push0_depth", iv, 1);
    glDepthFunc(GL_LEQUAL);
    glPopAttrib();
    check_gl_err(S, EXIT_ATTRIB_FAIL, &fails, "pop0_err", GL_NO_ERROR);
    iv = -1; glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "pop0_depth", iv, 0);
    iv = -1; glGetIntegerv(GL_DEPTH_FUNC, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "pop0_no_restore", iv, (GLint)GL_LEQUAL);

    /* 2. Underflow at depth 0 must latch GL_STACK_UNDERFLOW without state corruption. */
    glPopAttrib();
    check_gl_err(S, EXIT_ATTRIB_FAIL, &fails, "underflow_err", GL_STACK_UNDERFLOW);
    iv = -1; glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "underflow_depth", iv, 0);
    iv = -1; glGetIntegerv(GL_DEPTH_FUNC, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "underflow_keep", iv, (GLint)GL_LEQUAL);

    /* 3. Establish Level-0 baseline across server attribute groups. */
    glViewport(0, 0, (GLsizei)TEST_W, (GLsizei)TEST_H);
    glDepthRange(0.0, 1.0);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, (GLdouble)TEST_W, 0.0, (GLdouble)TEST_H, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    glColor4f(0.25f, 0.50f, 0.75f, 1.0f);
    glTexCoord2f(0.25f, 0.50f);
    glRasterPos2i(40, 50);

    glClearColor(16.0f / 255.0f, 32.0f / 255.0f, 48.0f / 255.0f, 1.0f);
    glDisable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ZERO);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glClearDepth(1.0);

    glDisable(GL_SCISSOR_TEST);
    glScissor(10, 20, 100, 80);

    glDisable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glShadeModel(GL_SMOOTH);

    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex_a);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);

    glLineStipple(3, (GLushort)0xA55Au);
    glPolygonStipple(g_pat_a);
    check_gl_err(S, EXIT_ATTRIB_FAIL, &fails, "lvl0_setup_err", GL_NO_ERROR);

    /* Level 1: push GL_ALL_ATTRIB_BITS and mutate every group. */
    glPushAttrib(GL_ALL_ATTRIB_BITS);
    check_gl_err(S, EXIT_ATTRIB_FAIL, &fails, "lvl1_push_err", GL_NO_ERROR);
    iv = -1; glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "lvl1_depth", iv, 1);

    glColor4f(0.75f, 0.25f, 0.50f, 0.50f);
    glTexCoord2f(0.75f, 0.25f);
    glRasterPos2i(-20, -20); /* invalidates raster pos */

    glClearColor(64.0f / 255.0f, 96.0f / 255.0f, 128.0f / 255.0f, 1.0f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glDisable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glClearDepth(0.5);

    glViewport(16, 16, 200, 150);
    glDepthRange(0.25, 0.75);

    glEnable(GL_SCISSOR_TEST);
    glScissor(32, 48, 120, 90);

    glEnable(GL_CULL_FACE);
    glCullFace(GL_FRONT);
    glFrontFace(GL_CW);
    glShadeModel(GL_FLAT);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, tex_b);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDisable(GL_TEXTURE_2D);
    glMatrixMode(GL_PROJECTION);

    glLineStipple(9, (GLushort)0x1234u);
    glPolygonStipple(g_pat_b);
    check_gl_err(S, EXIT_ATTRIB_FAIL, &fails, "lvl1_mut_err", GL_NO_ERROR);

    /* Level 2: selective partial mask (ONLY depth + scissor). */
    glPushAttrib(GL_DEPTH_BUFFER_BIT | GL_SCISSOR_BIT);
    check_gl_err(S, EXIT_ATTRIB_FAIL, &fails, "lvl2_push_err", GL_NO_ERROR);
    iv = -1; glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "lvl2_depth", iv, 2);

    /* Mutate BOTH masked (depth/scissor) and unmasked (cull/stipple) groups. */
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_ALWAYS);
    glDepthMask(GL_TRUE);
    glClearDepth(0.25);
    glDisable(GL_SCISSOR_TEST);
    glScissor(0, 0, 64, 64);

    glCullFace(GL_FRONT_AND_BACK);
    glLineStipple(15, (GLushort)0x000Fu);
    glPolygonStipple(g_pat_c);

    /* Pop Level 2 -> Level 1: ONLY depth + scissor restore; cull + stipple persist! */
    glPopAttrib();
    check_gl_err(S, EXIT_ATTRIB_FAIL, &fails, "lvl2_pop_err", GL_NO_ERROR);
    iv = -1; glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "lvl2_pop_depth", iv, 1);

    check_bool_eq(S, EXIT_ATTRIB_FAIL, &fails, "iso_depth_en", glIsEnabled(GL_DEPTH_TEST), GL_FALSE);
    iv = -1; glGetIntegerv(GL_DEPTH_FUNC, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "iso_depth_fn", iv, (GLint)GL_LEQUAL);
    bv = GL_TRUE; glGetBooleanv(GL_DEPTH_WRITEMASK, &bv);
    check_bool_eq(S, EXIT_ATTRIB_FAIL, &fails, "iso_depth_mask", bv, GL_FALSE);
    fv = -1.0f; glGetFloatv(GL_DEPTH_CLEAR_VALUE, &fv);
    if (!near_f(fv, 0.5f, 0.01f)) {
        char got_s[16], det[64];
        fmt_f3(got_s, fv);
        wsprintfA(det, "exp=0.500 got=%s", got_s);
        record_check_fail(S, EXIT_ATTRIB_FAIL, &fails, "iso_depth_clr", det);
    } else {
        record_check_pass();
    }
    check_bool_eq(S, EXIT_ATTRIB_FAIL, &fails, "iso_sc_en", glIsEnabled(GL_SCISSOR_TEST), GL_TRUE);
    sc[0] = sc[1] = sc[2] = sc[3] = -1;
    glGetIntegerv(GL_SCISSOR_BOX, sc);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "iso_sc_x", sc[0], 32);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "iso_sc_y", sc[1], 48);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "iso_sc_w", sc[2], 120);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "iso_sc_h", sc[3], 90);

    /* Unmasked groups MUST remain at Level-2 mutations! */
    iv = -1; glGetIntegerv(GL_CULL_FACE_MODE, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "iso_unmasked_cull", iv, (GLint)GL_FRONT_AND_BACK);
    iv = -1; glGetIntegerv(GL_LINE_STIPPLE_REPEAT, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "iso_unmasked_lsr", iv, 15);
    iv = -1; glGetIntegerv(GL_LINE_STIPPLE_PATTERN, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "iso_unmasked_lsp", iv, 0x000F);
    zero_bytes(g_stipple_out, (unsigned)sizeof(g_stipple_out));
    glGetPolygonStipple(g_stipple_out);
    check_stipple_bytes(S, EXIT_ATTRIB_FAIL, &fails, "iso_unmasked_ps",
                        g_stipple_out, g_pat_c);

    /* Pop Level 1 -> Level 0: ALL server groups MUST restore to Level-0 values. */
    glPopAttrib();
    check_gl_err(S, EXIT_ATTRIB_FAIL, &fails, "lvl1_pop_err", GL_NO_ERROR);
    iv = -1; glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "lvl1_pop_depth", iv, 0);

    glGetFloatv(GL_CURRENT_COLOR, v4);
    check_vec4_near(S, EXIT_ATTRIB_FAIL, &fails, "rest_cur_col", v4,
                    0.25f, 0.50f, 0.75f, 1.0f, 0.01f);
    glGetFloatv(GL_CURRENT_TEXTURE_COORDS, v4);
    check_vec4_near(S, EXIT_ATTRIB_FAIL, &fails, "rest_cur_tc", v4,
                    0.25f, 0.50f, 0.0f, 1.0f, 0.01f);
    bv = GL_FALSE; glGetBooleanv(GL_CURRENT_RASTER_POSITION_VALID, &bv);
    check_bool_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_rpos_val", bv, GL_TRUE);
    glGetFloatv(GL_CURRENT_RASTER_POSITION, v4);
    check_vec4_near(S, EXIT_ATTRIB_FAIL, &fails, "rest_rpos", v4,
                    40.0f, 50.0f, 0.5f, 1.0f, 0.01f);

    glGetFloatv(GL_COLOR_CLEAR_VALUE, v4);
    check_vec4_near(S, EXIT_ATTRIB_FAIL, &fails, "rest_clr_col", v4,
                    16.0f / 255.0f, 32.0f / 255.0f, 48.0f / 255.0f, 1.0f, 0.01f);
    check_bool_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_blend_en", glIsEnabled(GL_BLEND), GL_FALSE);
    iv = -1; glGetIntegerv(GL_BLEND_SRC, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_blend_src", iv, (GLint)GL_ONE);
    iv = -1; glGetIntegerv(GL_BLEND_DST, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_blend_dst", iv, (GLint)GL_ZERO);

    check_bool_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_depth_en", glIsEnabled(GL_DEPTH_TEST), GL_TRUE);
    iv = -1; glGetIntegerv(GL_DEPTH_FUNC, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_depth_fn", iv, (GLint)GL_LESS);
    bv = GL_FALSE; glGetBooleanv(GL_DEPTH_WRITEMASK, &bv);
    check_bool_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_depth_mask", bv, GL_TRUE);

    vp[0] = vp[1] = vp[2] = vp[3] = -1;
    glGetIntegerv(GL_VIEWPORT, vp);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_vp_x", vp[0], 0);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_vp_y", vp[1], 0);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_vp_w", vp[2], TEST_W);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_vp_h", vp[3], TEST_H);
    v2[0] = v2[1] = -1.0f;
    glGetFloatv(GL_DEPTH_RANGE, v2);
    check_vec2_near(S, EXIT_ATTRIB_FAIL, &fails, "rest_drange", v2, 0.0f, 1.0f, 0.005f);

    check_bool_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_sc_en", glIsEnabled(GL_SCISSOR_TEST), GL_FALSE);
    glGetIntegerv(GL_SCISSOR_BOX, sc);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_sc_x", sc[0], 10);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_sc_w", sc[2], 100);

    check_bool_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_cull_en", glIsEnabled(GL_CULL_FACE), GL_FALSE);
    iv = -1; glGetIntegerv(GL_CULL_FACE_MODE, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_cull_mode", iv, (GLint)GL_BACK);
    iv = -1; glGetIntegerv(GL_FRONT_FACE, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_ff", iv, (GLint)GL_CCW);
    iv = -1; glGetIntegerv(GL_SHADE_MODEL, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_shade", iv, (GLint)GL_SMOOTH);
    iv = -1; glGetIntegerv(GL_MATRIX_MODE, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_matmode", iv, (GLint)GL_MODELVIEW);

    check_bool_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_tex_en", glIsEnabled(GL_TEXTURE_2D), GL_TRUE);
    iv = -1; glGetIntegerv(GL_TEXTURE_BINDING_2D, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_tex_bind", iv, (GLint)tex_a);
    iv = -1; glGetTexEnviv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_tex_env", iv, (GLint)GL_REPLACE);
    iv = -1; glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_tex_wraps", iv, (GLint)GL_CLAMP);
    iv = -1; glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_tex_wrapt", iv, (GLint)GL_CLAMP);

    iv = -1; glGetIntegerv(GL_LINE_STIPPLE_REPEAT, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_ls_rep", iv, 3);
    iv = -1; glGetIntegerv(GL_LINE_STIPPLE_PATTERN, &iv);
    check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "rest_ls_pat", iv, 0xA55A);
    zero_bytes(g_stipple_out, (unsigned)sizeof(g_stipple_out));
    glGetPolygonStipple(g_stipple_out);
    check_stipple_bytes(S, EXIT_ATTRIB_FAIL, &fails, "rest_ps",
                        g_stipple_out, g_pat_a);
    check_gl_err(S, EXIT_ATTRIB_FAIL, &fails, "rest_qry_err", GL_NO_ERROR);

    /* 4. Client state (GL_VERTEX_ARRAY) MUST NOT be reverted by glPushAttrib. */
    glDisableClientState(GL_VERTEX_ARRAY);
    glPushAttrib(GL_ALL_ATTRIB_BITS);
    glEnableClientState(GL_VERTEX_ARRAY);
    glPopAttrib();
    check_bool_eq(S, EXIT_ATTRIB_FAIL, &fails, "client_indep",
                  glIsEnabled(GL_VERTEX_ARRAY), GL_TRUE);
    glDisableClientState(GL_VERTEX_ARRAY);
    check_gl_err(S, EXIT_ATTRIB_FAIL, &fails, "client_indep_err", GL_NO_ERROR);

    /* 5. Stack overflow past GL_MAX_ATTRIB_STACK_DEPTH (bounded at 64). */
    max_depth = 0;
    glGetIntegerv(GL_MAX_ATTRIB_STACK_DEPTH, &max_depth);
    if (max_depth >= 16 && max_depth <= 64) {
        int k;
        int push_ok = 1;
        for (k = 0; k < max_depth; k++) {
            glPushAttrib(GL_DEPTH_BUFFER_BIT);
            if (drain_gl_errors() != GL_NO_ERROR) {
                char det[64];
                wsprintfA(det, "premature error at push %d/%d", k + 1, (int)max_depth);
                record_check_fail(S, EXIT_ATTRIB_FAIL, &fails, "overflow_fill", det);
                push_ok = 0;
                break;
            }
        }
        if (push_ok) {
            record_check_pass();
            iv = -1; glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &iv);
            check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "overflow_at_max", iv, max_depth);
            glPushAttrib(GL_DEPTH_BUFFER_BIT);
            check_gl_err(S, EXIT_ATTRIB_FAIL, &fails, "overflow_err", GL_STACK_OVERFLOW);
            iv = -1; glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &iv);
            check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "overflow_depth_kept", iv, max_depth);
        }
        iv = 0;
        glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &iv);
        for (k = 0; k < (int)iv && k < 64; k++)
            glPopAttrib();
        check_gl_err(S, EXIT_ATTRIB_FAIL, &fails, "overflow_drain_err", GL_NO_ERROR);
        iv = -1; glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &iv);
        check_int_eq(S, EXIT_ATTRIB_FAIL, &fails, "overflow_drain_0", iv, 0);
    }

    /* 6. End-to-end rendered pixel proof after glPopAttrib(). */
    reset_ortho_state();
    build_scene_verts(g_hi_verts);
    glClearColor(24.0f / 255.0f, 48.0f / 255.0f, 72.0f / 255.0f, 1.0f);
    glClearDepth(1.0);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glBindTexture(GL_TEXTURE_2D, tex_a);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_TEXTURE_2D);

    glPushAttrib(GL_ALL_ATTRIB_BITS);
    /* Sabotage every render state that affects output pixels. */
    glClearColor(1.0f, 0.0f, 0.0f, 1.0f);
    glDepthFunc(GL_NEVER);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_FRONT_AND_BACK);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, 1, 1);
    glViewport(0, 0, 16, 16);
    glDisable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex_b);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glPopAttrib();

    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glVertexPointer(3, GL_FLOAT, (GLsizei)sizeof(GameVert), &g_hi_verts[0].x);
    glColorPointer(4, GL_UNSIGNED_BYTE, (GLsizei)sizeof(GameVert), &g_hi_verts[0].r);
    glTexCoordPointer(2, GL_FLOAT, (GLsizei)sizeof(GameVert), &g_hi_verts[0].u);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, idx_crate1);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glFinish();
    check_gl_err(S, EXIT_ATTRIB_FAIL, &fails, "render_proof_err", GL_NO_ERROR);

    check_pixel_rgba(S, EXIT_ATTRIB_FAIL, &fails, "render_bg",  8,   8,  24u,  48u,  72u, tol);
    check_pixel_rgba(S, EXIT_ATTRIB_FAIL, &fails, "render_00", 40, 152, 240u,  20u,  30u, tol);
    check_pixel_rgba(S, EXIT_ATTRIB_FAIL, &fails, "render_11", 88, 200, 230u, 210u,  20u, tol);

    /* Ensure attrib stack is drained to 0 before Stage 7. */
    iv = 0;
    glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &iv);
    while (iv > 0) {
        glPopAttrib();
        iv--;
    }
    (void)drain_gl_errors();

    finish_stage(S, fails, &g_rep.attrib_pass);
}

/* ---- Stage 7: Khronos Error Paths & State Preservation ---- */

static void run_errors_stage(void) {
    static const GLushort idx_ok[3] = { 0u, 1u, 2u };
    const char *S = "errors";
    DWORD fails = 0u;
    GLint iv = -1;
    GLsizei stride = (GLsizei)sizeof(GameVert);

    reset_ortho_state();
    build_scene_verts(g_hi_verts);

    /* 1. Invalid client-state enums (server cap & unknown enum). */
    glEnableClientState(GL_DEPTH_TEST);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "ecs_depth_enum", GL_INVALID_ENUM);
    glDisableClientState((GLenum)0xDEADBEEFu);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "dcs_bad_enum", GL_INVALID_ENUM);

    /* 2. Pointer validation errors + state preservation. */
    glVertexPointer(3, GL_FLOAT, stride, &g_hi_verts[0].x);
    glColorPointer(4, GL_UNSIGNED_BYTE, stride, &g_hi_verts[0].r);
    glTexCoordPointer(2, GL_FLOAT, stride, &g_hi_verts[0].u);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "ptr_valid_err", GL_NO_ERROR);

    glVertexPointer(1, GL_FLOAT, 0, &g_hi_verts[0].x);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "vp_sz1", GL_INVALID_VALUE);
    glVertexPointer(5, GL_FLOAT, 0, &g_hi_verts[0].x);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "vp_sz5", GL_INVALID_VALUE);
    glVertexPointer(3, GL_UNSIGNED_BYTE, 0, &g_hi_verts[0].x);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "vp_bad_ty", GL_INVALID_ENUM);
    glVertexPointer(3, GL_FLOAT, -4, &g_hi_verts[0].x);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "vp_neg_st", GL_INVALID_VALUE);

    glColorPointer(2, GL_FLOAT, 0, &g_hi_verts[0].r);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "cp_sz2", GL_INVALID_VALUE);
    glColorPointer(5, GL_UNSIGNED_BYTE, 0, &g_hi_verts[0].r);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "cp_sz5", GL_INVALID_VALUE);
    glColorPointer(4, (GLenum)0x9999u, 0, &g_hi_verts[0].r);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "cp_bad_ty", GL_INVALID_ENUM);
    glColorPointer(4, GL_UNSIGNED_BYTE, -4, &g_hi_verts[0].r);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "cp_neg_st", GL_INVALID_VALUE);

    glTexCoordPointer(0, GL_FLOAT, 0, &g_hi_verts[0].u);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "tp_sz0", GL_INVALID_VALUE);
    glTexCoordPointer(5, GL_FLOAT, 0, &g_hi_verts[0].u);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "tp_sz5", GL_INVALID_VALUE);
    glTexCoordPointer(2, GL_UNSIGNED_BYTE, 0, &g_hi_verts[0].u);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "tp_bad_ty", GL_INVALID_ENUM);
    glTexCoordPointer(2, GL_FLOAT, -8, &g_hi_verts[0].u);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "tp_neg_st", GL_INVALID_VALUE);

    /* Confirm all 9 pointer fields survived invalid calls untouched. */
    iv = -1; glGetIntegerv(GL_VERTEX_ARRAY_SIZE, &iv);
    check_int_eq(S, EXIT_ERRORS_FAIL, &fails, "keep_va_sz", iv, 3);
    iv = -1; glGetIntegerv(GL_VERTEX_ARRAY_TYPE, &iv);
    check_int_eq(S, EXIT_ERRORS_FAIL, &fails, "keep_va_ty", iv, (GLint)GL_FLOAT);
    iv = -1; glGetIntegerv(GL_VERTEX_ARRAY_STRIDE, &iv);
    check_int_eq(S, EXIT_ERRORS_FAIL, &fails, "keep_va_st", iv, (GLint)stride);

    iv = -1; glGetIntegerv(GL_COLOR_ARRAY_SIZE, &iv);
    check_int_eq(S, EXIT_ERRORS_FAIL, &fails, "keep_ca_sz", iv, 4);
    iv = -1; glGetIntegerv(GL_COLOR_ARRAY_TYPE, &iv);
    check_int_eq(S, EXIT_ERRORS_FAIL, &fails, "keep_ca_ty", iv, (GLint)GL_UNSIGNED_BYTE);
    iv = -1; glGetIntegerv(GL_COLOR_ARRAY_STRIDE, &iv);
    check_int_eq(S, EXIT_ERRORS_FAIL, &fails, "keep_ca_st", iv, (GLint)stride);

    iv = -1; glGetIntegerv(GL_TEXTURE_COORD_ARRAY_SIZE, &iv);
    check_int_eq(S, EXIT_ERRORS_FAIL, &fails, "keep_ta_sz", iv, 2);
    iv = -1; glGetIntegerv(GL_TEXTURE_COORD_ARRAY_TYPE, &iv);
    check_int_eq(S, EXIT_ERRORS_FAIL, &fails, "keep_ta_ty", iv, (GLint)GL_FLOAT);
    iv = -1; glGetIntegerv(GL_TEXTURE_COORD_ARRAY_STRIDE, &iv);
    check_int_eq(S, EXIT_ERRORS_FAIL, &fails, "keep_ta_st", iv, (GLint)stride);

    /* 3. glDrawArrays / glDrawElements invalid arguments. */
    glEnableClientState(GL_VERTEX_ARRAY);
    glDrawArrays((GLenum)0x9999u, 0, 3);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "da_bad_mode", GL_INVALID_ENUM);
    glDrawArrays(GL_TRIANGLES, 0, -1);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "da_neg_cnt", GL_INVALID_VALUE);

    glDrawElements((GLenum)0x9999u, 3, GL_UNSIGNED_SHORT, idx_ok);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "de_bad_mode", GL_INVALID_ENUM);
    glDrawElements(GL_TRIANGLES, -3, GL_UNSIGNED_SHORT, idx_ok);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "de_neg_cnt", GL_INVALID_VALUE);
    glDrawElements(GL_TRIANGLES, 3, GL_FLOAT, idx_ok);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "de_ty_flt", GL_INVALID_ENUM);
    glDrawElements(GL_TRIANGLES, 3, GL_SHORT, idx_ok);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "de_ty_short", GL_INVALID_ENUM);

    glLineWidth(0);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "line_width", GL_INVALID_VALUE);
    glPointSize(-1);
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "point_size", GL_INVALID_VALUE);

    /* 4. Commands forbidden inside glBegin/glEnd -> GL_INVALID_OPERATION. */
    glBegin(GL_TRIANGLES);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glEnd();
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "begin_da", GL_INVALID_OPERATION);

    glBegin(GL_TRIANGLES);
    glDrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, idx_ok);
    glEnd();
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "begin_de", GL_INVALID_OPERATION);

    glBegin(GL_TRIANGLES);
    glPushAttrib(GL_DEPTH_BUFFER_BIT);
    glEnd();
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "begin_push_attr", GL_INVALID_OPERATION);
    iv = -1; glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &iv);
    check_int_eq(S, EXIT_ERRORS_FAIL, &fails, "begin_push_depth", iv, 0);

    glBegin(GL_TRIANGLES);
    glPopAttrib();
    glEnd();
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "begin_pop_attr", GL_INVALID_OPERATION);

    glBegin(GL_TRIANGLES);
    glRasterPos2i(10, 10);
    glEnd();
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "begin_rpos", GL_INVALID_OPERATION);

    glBegin(GL_TRIANGLES);
    glLineStipple(2, (GLushort)0xAAAAu);
    glEnd();
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "begin_lstip", GL_INVALID_OPERATION);

    glBegin(GL_TRIANGLES);
    glPolygonStipple(g_pat_a);
    glEnd();
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "begin_pstip", GL_INVALID_OPERATION);

    glBegin(GL_TRIANGLES);
    glGetPolygonStipple(g_stipple_out);
    glEnd();
    check_gl_err(S, EXIT_ERRORS_FAIL, &fails, "begin_gpstip", GL_INVALID_OPERATION);

    glDisableClientState(GL_VERTEX_ARRAY);
    finish_stage(S, fails, &g_rep.errors_pass);
}

/* =========================================================================
 * Opt-in OpenGL 1.1 Compatibility E2E Suite (/compat only; never runs in
 * the default 32-draw / 270-check GLGAME trace).
 * ========================================================================= */

static GLuint g_compat_sel_buf[64];
static GLfloat g_compat_fb_buf[128];
static GLfloat g_compat_read_f[4 * 4 * 4];
static GLubyte g_compat_tex_rb[4 * 4 * 4];

static void compat_setup_2d(void) {
    glViewport(0, 0, TEST_W, TEST_H);
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, (GLdouble)TEST_W, 0.0, (GLdouble)TEST_H, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glShadeModel(GL_SMOOTH);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_1D);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_LIGHTING);
    glDisable(GL_COLOR_MATERIAL);
    glDisable(GL_FOG);
    glDisable(GL_COLOR_LOGIC_OP);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_CLIP_PLANE0);
    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    glDisable(GL_AUTO_NORMAL);
    glDisable(GL_MAP1_VERTEX_3);
    glDisable(GL_MAP2_VERTEX_3);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glBlendFunc(GL_ONE, GL_ZERO);
    glPixelZoom(1.0f, 1.0f);
    glPixelTransferi(GL_MAP_COLOR, 0);
    glPixelTransferf(GL_RED_SCALE, 1.0f);
    glPixelTransferf(GL_GREEN_SCALE, 1.0f);
    glPixelTransferf(GL_BLUE_SCALE, 1.0f);
    glPixelTransferf(GL_ALPHA_SCALE, 1.0f);
    glPixelTransferf(GL_RED_BIAS, 0.0f);
    glPixelTransferf(GL_GREEN_BIAS, 0.0f);
    glPixelTransferf(GL_BLUE_BIAS, 0.0f);
    glPixelTransferf(GL_ALPHA_BIAS, 0.0f);
    glPixelStorei(GL_PACK_SWAP_BYTES, 0);
    glPixelStorei(GL_PACK_LSB_FIRST, 0);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glPixelStorei(GL_PACK_SKIP_ROWS, 0);
    glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_SWAP_BYTES, 0);
    glPixelStorei(GL_UNPACK_LSB_FIRST, 0);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    (void)drain_gl_errors();
}

static void run_compat_overloads(void) {
    static const char S[] = "compat_overloads";
    DWORD fails = 0u;
    GLfloat fv[4];
    GLint iv = 0;
    GLboolean bv = GL_FALSE;
    static const GLbyte c_red[3] = { 127, -128, -128 };
    static const GLushort c_yel[3] = { 65535u, 65535u, 0u };
    static const GLuint c_cyn[4] = { 0u, 4294967295u, 4294967295u, 4294967295u };
    static const GLint rv1[2] = { 120, 120 }, rv2[2] = { 160, 160 };
    static const GLboolean ef_false = GL_FALSE;

    compat_setup_2d();
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    /* Signed/unsigned color overloads + glRect* + glVertex4i/4s */
    glColor3bv(c_red);
    glRectf(10.0f, 10.0f, 50.0f, 50.0f);

    glColor4s(0, 32767, 0, 32767);
    glRecti(60, 10, 100, 50);

    glColor4i(0, 0, 2147483647, 2147483647);
    glRects(110, 10, 150, 50);

    glColor3usv(c_yel);
    glRectd(160.0, 10.0, 200.0, 50.0);

    glColor4uiv(c_cyn);
    glRectiv(rv1, rv2);

    /* Projective glVertex4i (w=2 halves coords: [20..60]x[120..160]) */
    glColor3f(1.0f, 0.0f, 1.0f);
    glBegin(GL_QUADS);
        glVertex4i(40, 240, 0, 2);
        glVertex4i(120, 240, 0, 2);
        glVertex4s(120, 320, 0, 2);
        glVertex4s(40, 320, 0, 2);
    glEnd();

    /* Normal, TexCoord 1/3/4, EdgeFlag, Index state queries */
    glNormal3b(0, 127, 0);
    glGetFloatv(GL_CURRENT_NORMAL, fv);
    check_vec2_near(S, EXIT_COMPAT_FAIL, &fails, "norm3b_xy", fv, 0.0f, 1.0f, 0.02f);
    glNormal3s(0, 0, 32767);
    glNormal3d(0.0, 0.0, 1.0);

    glTexCoord4f(0.5f, 1.0f, 0.25f, 2.0f);
    glGetFloatv(GL_CURRENT_TEXTURE_COORDS, fv);
    check_vec4_near(S, EXIT_COMPAT_FAIL, &fails, "tc4f", fv, 0.5f, 1.0f, 0.25f, 2.0f, 0.001f);
    glTexCoord1f(0.75f);
    glGetFloatv(GL_CURRENT_TEXTURE_COORDS, fv);
    check_vec4_near(S, EXIT_COMPAT_FAIL, &fails, "tc1f", fv, 0.75f, 0.0f, 0.0f, 1.0f, 0.001f);

    glEdgeFlagv(&ef_false);
    glGetBooleanv(GL_EDGE_FLAG, &bv);
    check_bool_eq(S, EXIT_COMPAT_FAIL, &fails, "edge_flag_f", bv, GL_FALSE);
    glEdgeFlag(GL_TRUE);

    glIndexi(17);
    glGetIntegerv(GL_CURRENT_INDEX, &iv);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "cur_index", iv, 17);
    glClearIndex(5.0f);
    glGetIntegerv(GL_INDEX_CLEAR_VALUE, &iv);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "clear_index", iv, 5);
    glIndexMask(0x55u);
    glGetIntegerv(GL_INDEX_WRITEMASK, &iv);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "index_mask", iv, 0x55);
    glIndexMask(0xFFFFFFFFu);

    glFinish();
    check_gl_err(S, EXIT_COMPAT_FAIL, &fails, "err", GL_NO_ERROR);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "c3b_red", 30, 30, 255u, 0u, 0u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "c4s_grn", 80, 30, 0u, 255u, 0u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "c4i_blu", 130, 30, 0u, 0u, 255u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "c3us_yel", 180, 30, 255u, 255u, 0u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "c4ui_cyn", 140, 140, 0u, 255u, 255u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "v4i_mag", 40, 140, 255u, 0u, 255u, 2);

    finish_stage(S, fails, NULL);
}

static void run_compat_tex_fog(void) {
    static const char S[] = "compat_tex_fog";
    DWORD fails = 0u;
    GLuint t2 = 0u, t1 = 0u, tcopy = 0u, tint = 0u;
    static const GLubyte tex2x2[16] = {
        255u, 0u, 0u, 255u,    0u, 255u, 0u, 255u,
        0u, 0u, 255u, 255u,    255u, 255u, 0u, 255u
    };
    static const GLubyte tex1d[8] = {
        220u, 30u, 40u, 255u,  40u, 220u, 50u, 255u
    };
    static const GLubyte tex_int_px[4] = { 128u, 128u, 128u, 128u };
    static const GLfloat obj_s[4] = { 1.0f / 40.0f, 0.0f, 0.0f, -10.0f / 40.0f };
    static const GLfloat obj_t[4] = { 0.0f, 1.0f / 40.0f, 0.0f, -60.0f / 40.0f };
    static const GLfloat blue_fog[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    GLfloat fval = 0.0f;
    GLint ival = 0;
    GLclampf prio = 0.75f;
    GLboolean res_arr[2] = { GL_FALSE, GL_FALSE };
    GLuint bad_id = 99999u;

    compat_setup_2d();
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    /* 1. Proxy texture 2D valid vs oversized */
    glTexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glGetTexLevelParameterfv(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &fval);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "proxy_ok", (GLint)(fval + 0.5f), 64);
    glTexImage2D(GL_PROXY_TEXTURE_2D, 0, GL_RGBA, 2048, 2048, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glGetTexLevelParameteriv(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &ival);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "proxy_over", ival, 0);

    /* 2. GL_TEXTURE matrix + glTexGen (GL_OBJECT_LINEAR) + priority/residency */
    glGenTextures(1, &t2);
    glBindTexture(GL_TEXTURE_2D, t2);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex2x2);

    glPrioritizeTextures(1, &t2, &prio);
    glGetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_PRIORITY, &fval);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "tex_prio", near_f(fval, 0.75f, 0.01f) ? 1 : 0, 1);
    check_bool_eq(S, EXIT_COMPAT_FAIL, &fails, "tex_res_ok",
                  glAreTexturesResident(1, &t2, res_arr), GL_TRUE);
    check_bool_eq(S, EXIT_COMPAT_FAIL, &fails, "tex_res_bad",
                  glAreTexturesResident(1, &bad_id, res_arr), GL_FALSE);
    check_gl_err(S, EXIT_COMPAT_FAIL, &fails, "tex_res_bad_err", GL_INVALID_VALUE);

    /* Shift (0.25, 0.25) by (+0.5, +0.5) via GL_TEXTURE matrix -> samples texel (1,1) Yellow */
    glEnable(GL_TEXTURE_2D);
    glMatrixMode(GL_TEXTURE);
    glPushMatrix();
    glTranslatef(0.5f, 0.5f, 0.0f);
    glGetIntegerv(GL_TEXTURE_STACK_DEPTH, &ival);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "tex_depth", ival, 2);
    glMatrixMode(GL_MODELVIEW);
    glBegin(GL_QUADS);
        glTexCoord2f(0.25f, 0.25f); glVertex2f(10.0f, 10.0f);
        glTexCoord2f(0.25f, 0.25f); glVertex2f(50.0f, 10.0f);
        glTexCoord2f(0.25f, 0.25f); glVertex2f(50.0f, 50.0f);
        glTexCoord2f(0.25f, 0.25f); glVertex2f(10.0f, 50.0f);
    glEnd();
    glMatrixMode(GL_TEXTURE);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);

    /* glTexGen GL_OBJECT_LINEAR maps [10..50]x[60..100] -> [0..1]x[0..1] */
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, obj_s);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, obj_t);
    glGetTexGeniv(GL_S, GL_TEXTURE_GEN_MODE, &ival);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "texgen_mode", ival, GL_OBJECT_LINEAR);
    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glRectf(10.0f, 60.0f, 50.0f, 100.0f);
    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);

    /* 3. GL_TEXTURE_1D upload, sampling, and 2D precedence over 1D */
    glDisable(GL_TEXTURE_2D);
    glGenTextures(1, &t1);
    glBindTexture(GL_TEXTURE_1D, t1);
    glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    glTexImage1D(GL_TEXTURE_1D, 0, GL_RGBA, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex1d);
    glEnable(GL_TEXTURE_1D);
    glBegin(GL_QUADS);
        glTexCoord1f(0.0f); glVertex2f(60.0f, 10.0f);
        glTexCoord1f(1.0f); glVertex2f(100.0f, 10.0f);
        glTexCoord1f(1.0f); glVertex2f(100.0f, 50.0f);
        glTexCoord1f(0.0f); glVertex2f(60.0f, 50.0f);
    glEnd();
    glDisable(GL_TEXTURE_1D);

    /* 4. glCopyTexImage2D + glGetTexImage + render copied texture */
    glGenTextures(1, &tcopy);
    glBindTexture(GL_TEXTURE_2D, tcopy);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 28, 28, 2, 2, 0);
    zero_bytes(g_compat_tex_rb, 16u);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, g_compat_tex_rb);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "gettex_r", (GLint)g_compat_tex_rb[0], 255);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "gettex_g", (GLint)g_compat_tex_rb[1], 255);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "gettex_b", (GLint)g_compat_tex_rb[2], 0);

    /* 5. GL_INTENSITY internal format */
    glGenTextures(1, &tint);
    glBindTexture(GL_TEXTURE_2D, tint);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_INTENSITY, 2, 2, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, tex_int_px);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTENSITY_SIZE, &ival);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "intensity_bits", ival, 8);
    glEnable(GL_TEXTURE_2D);
    glBegin(GL_QUADS);
        glTexCoord2f(0.25f, 0.25f); glVertex2f(110.0f, 10.0f);
        glTexCoord2f(0.75f, 0.25f); glVertex2f(150.0f, 10.0f);
        glTexCoord2f(0.75f, 0.75f); glVertex2f(150.0f, 50.0f);
        glTexCoord2f(0.25f, 0.75f); glVertex2f(110.0f, 50.0f);
    glEnd();
    glDisable(GL_TEXTURE_2D);

    /* 6. GLQuake glBlendFunc(GL_DST_COLOR, GL_ZERO) lightmap multiply */
    glColor3ub(200u, 100u, 50u);
    glRectf(160.0f, 10.0f, 200.0f, 50.0f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_DST_COLOR, GL_ZERO);
    glColor3ub(128u, 128u, 128u);
    glRectf(160.0f, 10.0f, 200.0f, 50.0f);
    glDisable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ZERO);

    /* 7. Post-texture hardware GL_FOG on GL_REPLACE red texel at z=-0.5 -> (128, 0, 128) */
    glBindTexture(GL_TEXTURE_2D, t2);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_TEXTURE_2D);
    glFogi(GL_FOG_MODE, GL_LINEAR);
    glFogf(GL_FOG_START, 0.0f);
    glFogf(GL_FOG_END, 1.0f);
    glFogfv(GL_FOG_COLOR, blue_fog);
    glEnable(GL_FOG);
    glBegin(GL_QUADS);
        glTexCoord2f(0.25f, 0.25f); glVertex3f(210.0f, 10.0f, -0.5f);
        glTexCoord2f(0.25f, 0.25f); glVertex3f(250.0f, 10.0f, -0.5f);
        glTexCoord2f(0.25f, 0.25f); glVertex3f(250.0f, 50.0f, -0.5f);
        glTexCoord2f(0.25f, 0.25f); glVertex3f(210.0f, 50.0f, -0.5f);
    glEnd();
    glDisable(GL_FOG);

    /* 8. Wide GL_REPEAT UV span [-50, +50] (> 64) subdivision test */
    glBegin(GL_QUADS);
        glTexCoord2f(-50.0f, 0.25f); glVertex2f(260.0f, 10.0f);
        glTexCoord2f(50.0f, 0.25f);  glVertex2f(300.0f, 10.0f);
        glTexCoord2f(50.0f, 0.25f);  glVertex2f(300.0f, 50.0f);
        glTexCoord2f(-50.0f, 0.25f); glVertex2f(260.0f, 50.0f);
    glEnd();
    glDisable(GL_TEXTURE_2D);

    glFinish();
    check_gl_err(S, EXIT_COMPAT_FAIL, &fails, "err", GL_NO_ERROR);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "texmat_yel", 30, 30, 255u, 255u, 0u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "texgen_00_red", 20, 70, 255u, 0u, 0u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "texgen_11_yel", 40, 90, 255u, 255u, 0u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "tex1d_left", 70, 30, 220u, 30u, 40u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "tex1d_right", 90, 30, 40u, 220u, 50u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "intensity_128", 130, 30, 128u, 128u, 128u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "dstcol_mul", 180, 30, 100u, 50u, 25u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "tex_fog_purp", 230, 30, 128u, 0u, 128u, 2);

    glDeleteTextures(1, &t2);
    glDeleteTextures(1, &t1);
    glDeleteTextures(1, &tcopy);
    glDeleteTextures(1, &tint);
    finish_stage(S, fails, NULL);
}

static void run_compat_clip_mat_mask(void) {
    static const char S[] = "compat_clip_mat_mask";
    DWORD fails = 0u;
    static const GLdouble plane_x[4] = { 1.0, 0.0, 0.0, -30.0 };
    GLdouble got_eq[4] = { 0.0, 0.0, 0.0, 0.0 };
    static const GLfloat zero[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    static const GLfloat red[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
    GLint iv = 0;

    compat_setup_2d();
    glClearColor(10.0f / 255.0f, 20.0f / 255.0f, 30.0f / 255.0f, 1.0f);
    glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    /* 1. User clip plane: x >= 30 clips left half of [10..50]x[10..50] */
    glClipPlane(GL_CLIP_PLANE0, plane_x);
    glGetClipPlane(GL_CLIP_PLANE0, got_eq);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "clip_eq_d", (GLint)(got_eq[3] - 0.5), -30);
    glEnable(GL_CLIP_PLANE0);
    glColor3ub(240u, 40u, 40u);
    glRectf(10.0f, 10.0f, 50.0f, 50.0f);
    glDisable(GL_CLIP_PLANE0);

    /* 2. GL_COLOR_MATERIAL tracking & glMaterial override ordering */
    glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT, zero);
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, zero);
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    glNormal3f(0.0f, 0.0f, 1.0f);
    glColorMaterial(GL_FRONT_AND_BACK, GL_DIFFUSE);
    glColor3f(0.0f, 1.0f, 0.0f);
    glEnable(GL_COLOR_MATERIAL);
    glRectf(60.0f, 10.0f, 80.0f, 50.0f);  /* lit green */
    glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, red);
    glRectf(80.0f, 10.0f, 100.0f, 50.0f); /* overridden red */
    glColor3f(0.0f, 0.0f, 1.0f);
    glRectf(100.0f, 10.0f, 120.0f, 50.0f);/* tracked blue */
    glDisable(GL_COLOR_MATERIAL);
    glDisable(GL_LIGHT0);
    glDisable(GL_LIGHTING);

    /* 3. glColorMask Z-prepass (0,0,0,0) and partial channel mask (1,0,0,1) */
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glColor3ub(255u, 255u, 0u);
    glBegin(GL_QUADS);
        glVertex3f(130.0f, 10.0f, 0.5f);
        glVertex3f(170.0f, 10.0f, 0.5f);
        glVertex3f(170.0f, 50.0f, 0.5f);
        glVertex3f(130.0f, 50.0f, 0.5f);
    glEnd();
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    /* Farther quad at z=0.0 must be rejected by Z-prepass */
    glColor3ub(255u, 0u, 255u);
    glBegin(GL_QUADS);
        glVertex3f(130.0f, 10.0f, 0.0f);
        glVertex3f(170.0f, 10.0f, 0.0f);
        glVertex3f(170.0f, 50.0f, 0.0f);
        glVertex3f(130.0f, 50.0f, 0.0f);
    glEnd();
    glDisable(GL_DEPTH_TEST);

    glColor3ub(0u, 100u, 200u);
    glRectf(180.0f, 10.0f, 210.0f, 50.0f);
    glColorMask(GL_TRUE, GL_FALSE, GL_FALSE, GL_TRUE);
    glColor3ub(255u, 255u, 255u);
    glRectf(180.0f, 10.0f, 210.0f, 50.0f);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    /* 4. glPolygonMode(GL_LINE) with glRectf -> outline only, no diagonal */
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    glColor3ub(250u, 250u, 250u);
    glRectf(220.5f, 10.5f, 250.5f, 40.5f);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

    /* 5. glPolygonOffset coplanar decal wins under GL_LESS */
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glColor3ub(100u, 0u, 0u);
    glBegin(GL_QUADS);
        glVertex3f(10.0f, 70.0f, 0.0f); glVertex3f(50.0f, 70.0f, 0.0f);
        glVertex3f(50.0f, 110.0f, 0.0f); glVertex3f(10.0f, 110.0f, 0.0f);
    glEnd();
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-2.0f, -10.0f);
    glColor3ub(0u, 220u, 0u);
    glBegin(GL_QUADS);
        glVertex3f(10.0f, 70.0f, 0.0f); glVertex3f(50.0f, 70.0f, 0.0f);
        glVertex3f(50.0f, 110.0f, 0.0f); glVertex3f(10.0f, 110.0f, 0.0f);
    glEnd();
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_DEPTH_TEST);

    /* 6. GL_COLOR_LOGIC_OP (GL_XOR) */
    glColor3ub(15u, 240u, 85u);
    glRectf(60.0f, 70.0f, 100.0f, 110.0f);
    glLogicOp(GL_XOR);
    glEnable(GL_COLOR_LOGIC_OP);
    glColor3ub(240u, 15u, 170u);
    glRectf(60.0f, 70.0f, 100.0f, 110.0f);
    glDisable(GL_COLOR_LOGIC_OP);

    /* 7. GL_DITHER + glHint state & GL_HINT_BIT push/pop */
    check_bool_eq(S, EXIT_COMPAT_FAIL, &fails, "dither_def", glIsEnabled(GL_DITHER), GL_TRUE);
    glHint(GL_FOG_HINT, GL_NICEST);
    glPushAttrib(GL_HINT_BIT);
    glHint(GL_FOG_HINT, GL_FASTEST);
    glPopAttrib();
    glGetIntegerv(GL_FOG_HINT, &iv);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "hint_pop", iv, GL_NICEST);

    glFinish();
    check_gl_err(S, EXIT_COMPAT_FAIL, &fails, "err", GL_NO_ERROR);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "clip_out", 20, 30, 10u, 20u, 30u, 1);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "clip_in", 40, 30, 240u, 40u, 40u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "cmat_grn", 70, 30, 0u, 255u, 0u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "cmat_red", 90, 30, 255u, 0u, 0u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "cmat_blu", 110, 30, 0u, 0u, 255u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "zpre_bg", 150, 30, 10u, 20u, 30u, 1);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "cmask_r", 195, 30, 255u, 100u, 200u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "wire_edge", 235, 10, 250u, 250u, 250u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "wire_mid_empty", 235, 25, 10u, 20u, 30u, 1);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "poly_offset_grn", 30, 90, 0u, 220u, 0u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "logic_xor_wht", 80, 90, 255u, 255u, 255u, 1);

    finish_stage(S, fails, NULL);
}

static void run_compat_pixels(void) {
    static const char S[] = "compat_pixels";
    DWORD fails = 0u;
    /* 4x4 RGBA image; sub-rect (skip_pixels=1, skip_rows=1, w=2, h=2) is green/blue/cyan/white */
    static const GLubyte grid4[4 * 4 * 4] = {
        0u,0u,0u,255u,   0u,0u,0u,255u,    0u,0u,0u,255u,    0u,0u,0u,255u,
        0u,0u,0u,255u,   0u,200u,0u,255u,  0u,0u,200u,255u,  0u,0u,0u,255u,
        0u,0u,0u,255u,   0u,200u,200u,255u,200u,200u,200u,255u,0u,0u,0u,255u,
        0u,0u,0u,255u,   0u,0u,0u,255u,    0u,0u,0u,255u,    0u,0u,0u,255u
    };
    static const GLubyte src2[2 * 4] = {
        200u, 0u, 0u, 255u,   0u, 0u, 200u, 255u
    };
    static const GLfloat map_inv[2] = { 1.0f, 0.0f };
    GLfloat map_out[2] = { 0.0f, 0.0f };

    compat_setup_2d();
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    /* 1. PixelStore ROW_LENGTH/SKIP_PIXELS/SKIP_ROWS + glPixelZoom(4, 4) */
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 4);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 1);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 1);
    glPixelZoom(4.0f, 4.0f);
    glRasterPos2i(10, 10);
    glDrawPixels(2, 2, GL_RGBA, GL_UNSIGNED_BYTE, grid4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    glPixelZoom(1.0f, 1.0f);

    /* 2. PixelTransfer scale/bias + PixelMap + GL_MAP_COLOR */
    glPixelTransferf(GL_RED_SCALE, 0.5f);
    glPixelTransferf(GL_GREEN_BIAS, 0.5f);
    glRasterPos2i(40, 10);
    glDrawPixels(2, 1, GL_RGBA, GL_UNSIGNED_BYTE, src2);
    glPixelTransferf(GL_RED_SCALE, 1.0f);
    glPixelTransferf(GL_GREEN_BIAS, 0.0f);

    glPixelMapfv(GL_PIXEL_MAP_R_TO_R, 2, map_inv);
    glPixelMapfv(GL_PIXEL_MAP_G_TO_G, 2, map_inv);
    glPixelMapfv(GL_PIXEL_MAP_B_TO_B, 2, map_inv);
    glPixelMapfv(GL_PIXEL_MAP_A_TO_A, 2, map_inv);
    glGetPixelMapfv(GL_PIXEL_MAP_R_TO_R, map_out);
    check_vec2_near(S, EXIT_COMPAT_FAIL, &fails, "pmap_rb", map_out, 1.0f, 0.0f, 0.001f);
    glPixelTransferi(GL_MAP_COLOR, 1);
    glRasterPos2i(50, 10);
    glDrawPixels(1, 1, GL_RGBA, GL_UNSIGNED_BYTE, src2); /* red -> (0, 255, 255) */
    glPixelTransferi(GL_MAP_COLOR, 0);

    /* 3. Overlapping glCopyPixels (shift 8x8 block right by 4 pixels) */
    glRasterPos2i(14, 10);
    glCopyPixels(10, 10, 8, 8, GL_COLOR);

    /* 4. GL_FLOAT glReadPixels with PACK_ROW_LENGTH & PACK_SKIP_PIXELS */
    glPixelStorei(GL_PACK_ROW_LENGTH, 4);
    glPixelStorei(GL_PACK_SKIP_PIXELS, 2);
    zero_bytes(g_compat_read_f, (unsigned)sizeof(g_compat_read_f));
    glReadPixels(40, 10, 1, 1, GL_RGB, GL_FLOAT, g_compat_read_f);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
    check_vec2_near(S, EXIT_COMPAT_FAIL, &fails, "readf_rg",
                    &g_compat_read_f[2 * 3], 100.0f / 255.0f, 128.0f / 255.0f, 0.02f);

    glFinish();
    check_gl_err(S, EXIT_COMPAT_FAIL, &fails, "err", GL_NO_ERROR);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "subrect_zoom", 11, 11, 0u, 200u, 0u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "copy_overlap_g", 15, 11, 0u, 200u, 0u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "copy_overlap_b", 19, 11, 0u, 0u, 200u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "copy_overlap_w", 19, 15, 200u, 200u, 200u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "xfer_sb", 40, 10, 100u, 128u, 0u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "map_inv_cyn", 50, 10, 0u, 255u, 255u, 2);

    finish_stage(S, fails, NULL);
}

static void run_compat_dlist_eval_sf(void) {
    static const char S[] = "compat_dlist_eval_sf";
    DWORD fails = 0u;
    GLuint base, l_sub;
    GLfloat va[8] = { 10.0f, 10.0f, 40.0f, 10.0f, 40.0f, 40.0f, 10.0f, 40.0f };
    static const GLubyte call_seq[2] = { 0u, 1u };
    static const GLfloat patch[2 * 2 * 3] = {
        60.0f, 10.0f, 0.0f,   60.0f, 50.0f, 0.0f,
        100.0f, 10.0f, 0.0f,  100.0f, 50.0f, 0.0f
    };
    static const GLfloat loop_v[6] = {
        120.5f, 10.5f,  160.5f, 10.5f,  160.5f, 50.5f
    };
    static const GLfloat zero[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    static const GLfloat grn[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
    GLint hits, fb_cnt, iv = 0;
    GLvoid *ptr = NULL;

    compat_setup_2d();
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    /* 1. Display lists: compile-time vertex array deref + nesting + CallLists + ListBase */
    base = glGenLists(3);
    check_bool_eq(S, EXIT_COMPAT_FAIL, &fails, "is_list_gen", glIsList(base), GL_TRUE);
    l_sub = base + 2u;
    glNewList(l_sub, GL_COMPILE);
        glColor3ub(255u, 128u, 0u);
    glEndList();

    glVertexPointer(2, GL_FLOAT, 0, va);
    glEnableClientState(GL_VERTEX_ARRAY);
    glNewList(base, GL_COMPILE);
        glCallList(l_sub);
        glDrawArrays(GL_QUADS, 0, 4);
    glEndList();
    glDisableClientState(GL_VERTEX_ARRAY);
    /* Mutate source array after compilation to prove compile-time dereference */
    va[0] = va[1] = va[2] = va[3] = va[4] = va[5] = va[6] = va[7] = 0.0f;

    glNewList(base + 1u, GL_COMPILE);
        glColor3ub(0u, 180u, 255u);
        glRectf(10.0f, 60.0f, 40.0f, 90.0f);
    glEndList();

    glPushAttrib(GL_LIST_BIT);
    glListBase(base);
    glCallLists(2, GL_UNSIGNED_BYTE, call_seq);
    glPopAttrib();
    glGetIntegerv(GL_LIST_BASE, &iv);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "list_base_pop", iv, 0);
    glDeleteLists(base, 3);
    check_bool_eq(S, EXIT_COMPAT_FAIL, &fails, "is_list_del", glIsList(base), GL_FALSE);

    /* 2. 2D Bezier evaluator + GL_AUTO_NORMAL + lighting */
    glMap2f(GL_MAP2_VERTEX_3, 0.0f, 1.0f, 6, 2, 0.0f, 1.0f, 3, 2, patch);
    glEnable(GL_MAP2_VERTEX_3);
    glEnable(GL_AUTO_NORMAL);
    glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT, zero);
    glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, grn);
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, zero);
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    glMapGrid2f(2, 0.0f, 1.0f, 2, 0.0f, 1.0f);
    glEvalMesh2(GL_FILL, 0, 2, 0, 2);
    glDisable(GL_LIGHT0);
    glDisable(GL_LIGHTING);
    glDisable(GL_AUTO_NORMAL);
    glDisable(GL_MAP2_VERTEX_3);

    /* 3. glDrawArrays(GL_LINE_LOOP) closing segment (160.5,50.5)->(120.5,10.5) hits (140,30) */
    glColor3ub(255u, 255u, 0u);
    glVertexPointer(2, GL_FLOAT, 0, loop_v);
    glEnableClientState(GL_VERTEX_ARRAY);
    glDrawArrays(GL_LINE_LOOP, 0, 3);
    glDisableClientState(GL_VERTEX_ARRAY);

    /* 4. Selection mode */
    zero_bytes(g_compat_sel_buf, (unsigned)sizeof(g_compat_sel_buf));
    glSelectBuffer(64, g_compat_sel_buf);
    glGetPointerv(GL_SELECTION_BUFFER_POINTER, &ptr);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "sel_ptr", (ptr == (GLvoid *)g_compat_sel_buf) ? 1 : 0, 1);
    (void)glRenderMode(GL_SELECT);
    glInitNames();
    glPushName(11u);
    glLoadName(77u);
    glRectf(10.0f, 10.0f, 50.0f, 50.0f);
    glLoadName(88u);
    glRectf(400.0f, 400.0f, 450.0f, 450.0f); /* outside frustum -> no hit */
    hits = glRenderMode(GL_RENDER);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "sel_hits", hits, 1);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "sel_depth", (GLint)g_compat_sel_buf[0], 1);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "sel_name", (GLint)g_compat_sel_buf[3], 77);

    /* 5. Feedback mode + glPassThrough */
    zero_bytes(g_compat_fb_buf, (unsigned)sizeof(g_compat_fb_buf));
    glFeedbackBuffer(128, GL_3D_COLOR, g_compat_fb_buf);
    glGetPointerv(GL_FEEDBACK_BUFFER_POINTER, &ptr);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "fb_ptr", (ptr == (GLvoid *)g_compat_fb_buf) ? 1 : 0, 1);
    (void)glRenderMode(GL_FEEDBACK);
    glPassThrough(99.5f);
    glColor3f(1.0f, 0.5f, 0.0f);
    glBegin(GL_TRIANGLES);
        glVertex2f(10.0f, 10.0f);
        glVertex2f(30.0f, 10.0f);
        glVertex2f(20.0f, 30.0f);
    glEnd();
    fb_cnt = glRenderMode(GL_RENDER);
    /* 2 (pass-through) + 2 (poly hdr) + 3*7 (3D_COLOR verts) = 25 floats */
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "fb_cnt", fb_cnt, 25);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "fb_pt_tok", (GLint)g_compat_fb_buf[0], GL_PASS_THROUGH_TOKEN);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "fb_pt_val", near_f(g_compat_fb_buf[1], 99.5f, 0.01f) ? 1 : 0, 1);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "fb_poly_tok", (GLint)g_compat_fb_buf[2], GL_POLYGON_TOKEN);

    /* 6. Honest fail-closed accum & stencil checks */
    glClearAccum(0.25f, 0.5f, 0.75f, 1.0f);
    check_gl_err(S, EXIT_COMPAT_FAIL, &fails, "clear_accum_ok", GL_NO_ERROR);
    glAccum(GL_LOAD, 1.0f);
    check_gl_err(S, EXIT_COMPAT_FAIL, &fails, "accum_fail_closed", GL_INVALID_OPERATION);

    glClearStencil(3);
    glStencilFunc(GL_EQUAL, 2, 0x0Fu);
    glStencilMask(0xFFu);
    glStencilOp(GL_KEEP, GL_INCR, GL_REPLACE);
    glPushAttrib(GL_STENCIL_BUFFER_BIT);
    glStencilFunc(GL_NEVER, 0, 0u);
    glPopAttrib();
    glGetIntegerv(GL_STENCIL_FUNC, &iv);
    check_int_eq(S, EXIT_COMPAT_FAIL, &fails, "stencil_state_pop", iv, GL_EQUAL);
    glEnable(GL_STENCIL_TEST);
    check_gl_err(S, EXIT_COMPAT_FAIL, &fails, "stencil_en_fail", GL_INVALID_OPERATION);

    glFinish();
    check_gl_err(S, EXIT_COMPAT_FAIL, &fails, "err", GL_NO_ERROR);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "dl_va_orange", 25, 25, 255u, 128u, 0u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "dl_lists_sky", 25, 75, 0u, 180u, 255u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "eval_patch_grn", 80, 30, 0u, 255u, 0u, 2);
    check_pixel_rgba(S, EXIT_COMPAT_FAIL, &fails, "line_loop_close", 140, 30, 255u, 255u, 0u, 2);

    finish_stage(S, fails, NULL);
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
    GLuint tex_crate = 0u, tex_alt = 0u;
    static const GLubyte tex_white[2u * 2u * 4u] = {
        255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u,
        255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u
    };
    int pf = 0;
    int class_reg = 0;
    int clean_ok = 1;
    char line[128];

    g_data_anchor ^= 1u;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);

    zero_bytes(&g_rep, (unsigned)sizeof(g_rep));
    g_fail_log[0] = '\0';
    g_fail_log_pos = 0u;
    g_rep.tol_exact = 8;
    g_rep.tol_blend = 10;

    parse_cmdline();
    g_emit_com1 = (!g_rep.opt_nomarkers && is_win9x()) ? 1 : 0;

    com1_emit("[GLGAME] start\r\n");

    hinst = GetModuleHandleA(NULL);
    zero_bytes(&wc, (unsigned)sizeof(wc));
    wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = glgame_wndproc;
    wc.hInstance = hinst;
    wc.lpszClassName = WND_CLASS;

    if (!RegisterClassA(&wc)) {
        record_setup_failure("window", EXIT_WND_CLASS, "RegisterClassA failed");
        goto cleanup;
    }
    class_reg = 1;

    rc.left = 0;
    rc.top = 0;
    rc.right = (LONG)TEST_W;
    rc.bottom = (LONG)TEST_H;
    AdjustWindowRect(&rc, style, FALSE);

    hwnd = CreateWindowExA(0u, WND_CLASS, "Glass9x GLGAME",
                           style | WS_VISIBLE,
                           32, 32,
                           (int)(rc.right - rc.left), (int)(rc.bottom - rc.top),
                           NULL, NULL, hinst, NULL);
    if (!hwnd) {
        record_setup_failure("window", EXIT_WND_CREATE, "CreateWindowExA failed");
        goto cleanup;
    }

    ShowWindow(hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd);
    UpdateWindow(hwnd);
    pump_messages(hwnd);

    zero_bytes(&rc, (unsigned)sizeof(rc));
    if (!GetClientRect(hwnd, &rc)) {
        record_setup_failure("window", EXIT_WND_RECT, "GetClientRect failed");
        goto cleanup;
    }
    g_rep.win_w = (int)(rc.right - rc.left);
    g_rep.win_h = (int)(rc.bottom - rc.top);
    if (g_rep.win_w != TEST_W || g_rep.win_h != TEST_H) {
        wsprintfA(line, "client=%dx%d exp=%dx%d",
                  g_rep.win_w, g_rep.win_h, TEST_W, TEST_H);
        record_setup_failure("window", EXIT_WND_RECT, line);
        goto cleanup;
    }

    hdc = GetDC(hwnd);
    if (!hdc) {
        record_setup_failure("window", EXIT_DC_GET, "GetDC failed");
        goto cleanup;
    }
    com1_emit("[GLGAME] window ok\r\n");

    if (GetPixelFormat(hdc) != 0) {
        record_setup_failure("pf", EXIT_PF_VERIFY, "initial GetPixelFormat != 0");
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
        record_setup_failure("pf", EXIT_PF_CHOOSE, "ChoosePixelFormat returned 0");
        goto cleanup;
    }
    if (!SetPixelFormat(hdc, pf, &pfd)) {
        record_setup_failure("pf", EXIT_PF_SET, "SetPixelFormat returned FALSE");
        goto cleanup;
    }
    if (GetPixelFormat(hdc) != pf) {
        record_setup_failure("pf", EXIT_PF_VERIFY, "GetPixelFormat mismatch");
        goto cleanup;
    }
    zero_bytes(&pfd_actual, (unsigned)sizeof(pfd_actual));
    if (DescribePixelFormat(hdc, pf, (UINT)sizeof(pfd_actual), &pfd_actual) <= 0 ||
        (pfd_actual.dwFlags & PFD_SUPPORT_OPENGL) == 0u ||
        pfd_actual.iPixelType != PFD_TYPE_RGBA) {
        record_setup_failure("pf", EXIT_PF_VERIFY, "DescribePixelFormat invalid");
        goto cleanup;
    }
    g_rep.pf_index = pf;
    g_rep.color_bits = (int)pfd_actual.cColorBits;
    g_rep.depth_bits = (int)pfd_actual.cDepthBits;
    com1_emit("[GLGAME] pf ok\r\n");

    hglrc = wglCreateContext(hdc);
    if (!hglrc) {
        record_setup_failure("ctx", EXIT_CTX_CREATE, "wglCreateContext returned NULL");
        goto cleanup;
    }
    if (!wglMakeCurrent(hdc, hglrc) ||
        wglGetCurrentContext() != hglrc ||
        wglGetCurrentDC() != hdc) {
        record_setup_failure("ctx", EXIT_CTX_CURRENT, "wglMakeCurrent failed");
        goto cleanup;
    }
    com1_emit("[GLGAME] ctx ok\r\n");

    copy_str_safe(g_rep.vendor_str, (unsigned)sizeof(g_rep.vendor_str),
                  (const char *)glGetString(GL_VENDOR));
    copy_str_safe(g_rep.renderer_str, (unsigned)sizeof(g_rep.renderer_str),
                  (const char *)glGetString(GL_RENDERER));
    copy_str_safe(g_rep.version_str, (unsigned)sizeof(g_rep.version_str),
                  (const char *)glGetString(GL_VERSION));

    if (str_eq(g_rep.vendor_str, "Glass9x")) {
        g_rep.vendor_kind = VENDOR_GLASS9X;
        g_rep.tol_exact = 1;
        g_rep.tol_blend = 2;
        com1_emit("[GLGAME] vendor glass9x\r\n");
    } else if (str_prefix(g_rep.vendor_str, "Microsoft")) {
        g_rep.vendor_kind = VENDOR_MICROSOFT;
        com1_emit("[GLGAME] vendor microsoft\r\n");
    } else {
        g_rep.vendor_kind = VENDOR_OTHER;
        com1_emit("[GLGAME] vendor other\r\n");
    }

    if (g_rep.opt_require_glass9x && g_rep.vendor_kind != VENDOR_GLASS9X) {
        record_setup_failure("vendor", EXIT_WRONG_VENDOR, g_rep.vendor_str);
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
            record_setup_failure("init", EXIT_INIT_GL_ERR, line);
        }
    }
    if (dbl != 1) {
        record_setup_failure("gdi", EXIT_GDI_INTEROP,
                             "GL_DOUBLEBUFFER!=1 after GDI SetPixelFormat");
    }

    init_stipple_patterns();

    if (g_rep.opt_compat) {
        run_compat_overloads();
        run_compat_tex_fog();
        run_compat_clip_mat_mask();
        run_compat_pixels();
        run_compat_dlist_eval_sf();
    } else {
        /* Stage 1 runs BEFORE any state mutation so true GL 1.1 defaults are checked. */
        run_defaults_stage();

        /* Create shared test textures for Scene & Attrib stages. */
        setup_crate_texture(&tex_crate);
        glGenTextures(1, &tex_alt);
        glBindTexture(GL_TEXTURE_2D, tex_alt);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, tex_white);
        (void)drain_gl_errors();

        /* Run all remaining stages without stopping on earlier assertion failures. */
        run_scene_stage(hdc, tex_crate);
        run_arrays_ext_stage(tex_crate);
        run_rasterpos_stage();
        run_stipple_stage();
        run_attrib_stage(tex_crate, tex_alt);
        run_errors_stage();
    }

cleanup:
    if (hglrc) {
        if (wglGetCurrentContext() == hglrc) {
            if (tex_alt != 0u)
                glDeleteTextures(1, &tex_alt);
            if (tex_crate != 0u)
                glDeleteTextures(1, &tex_crate);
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
        record_setup_failure("cleanup", EXIT_CLEANUP_FAILED,
                             "context or window teardown failed");
    } else {
        com1_emit("[GLGAME] cleanup ok\r\n");
    }

    write_result_file();

    if (g_rep.opt_compat) {
        wsprintfA(line, "[GLGAME] compat summary pass=%lu fail=%lu\r\n",
                  (unsigned long)g_rep.pass_count, (unsigned long)g_rep.fail_count);
    } else {
        wsprintfA(line, "[GLGAME] summary pass=%lu fail=%lu\r\n",
                  (unsigned long)g_rep.pass_count, (unsigned long)g_rep.fail_count);
    }
    com1_emit(line);

    if (g_rep.exit_code == EXIT_OK && g_rep.fail_count == 0u) {
        com1_emit("[GLGAME] PASS\r\n");
        ExitProcess(EXIT_OK);
    } else {
        DWORD code = (g_rep.exit_code != EXIT_OK) ? g_rep.exit_code : 1u;
        wsprintfA(line, "[GLGAME] FAIL code=%lu fails=%lu\r\n",
                  (unsigned long)code, (unsigned long)g_rep.fail_count);
        com1_emit(line);
        ExitProcess(code);
    }
}
