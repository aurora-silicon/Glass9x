/* Win9x G9R1 client. The programmed I/O interface is optional. In particular,
 * never send commands to an unrecognized guest or a stock PC. */
#define WIN32_LEAN_AND_MEAN
#define WINVER 0x0400
#include <windows.h>
#include "../../tools/j516c/identity.h"
#include "protocol.h"
#include "g9xgpu.h"

enum {
    PRESENT_INVALID = 0,
    PRESENT_RAW = 1,
    PRESENT_DITHER4 = 2
};

static HANDLE owner;
static unsigned width, height;
static DWORD thread;
static int host_known;
static int stream;

/* Client mirrors of host G9Surface state, valid only while current(). */
static unsigned read_cursor = ~0u;
static unsigned *present_buf;
static unsigned present_cap;
static unsigned present_state;
static unsigned *tex_cache;
static unsigned tex_cache_cap;
static unsigned tex_w, tex_h;
static int tex_bound;
static int color_uniform;
static unsigned clear_color;
static int depth_uniform;
static unsigned clear_depth;

static unsigned get(WORD port) {
    unsigned word;
    __asm__ __volatile__("inl %%dx,%%eax" : "=a"(word) : "d"(port) : "memory");
    return word;
}

static void put(WORD port, unsigned val) {
    __asm__ __volatile__("outl %%eax,%%dx" : : "a"(val), "d"(port) : "memory");
}

static void send_words(const unsigned *src, unsigned count) {
    if (stream) {
        __asm__ volatile("cld; rep outsl" : "+S"(src), "+c"(count)
                          : "d"((WORD)G9_DATA) : "cc", "memory");
    } else {
        for (unsigned i = 0; i < count; ++i) put(G9_DATA, src[i]);
    }
}

static void read_words(unsigned *dst, unsigned count) {
    if (stream) {
        __asm__ volatile("cld; rep insl" : "+D"(dst), "+c"(count)
                          : "d"((WORD)G9_DATA) : "cc", "memory");
    } else {
        /* Older INS can lose one FIFO word on a faulting destination. */
        for (unsigned i = 0; i < count; ++i) dst[i] = get(G9_DATA);
    }
}

static void invalidate_caches(void) {
    read_cursor = ~0u;
    tex_w = tex_h = 0;
    color_uniform = 0;
    depth_uniform = 0;
    present_state = PRESENT_INVALID;
}

static int submit(unsigned op) {
    read_cursor = ~0u;
    put(G9_BASE, op);
    if (get(G9_STATUS) == 1) return 1;
    invalidate_caches();
    return 0;
}

static int current(void) {
    return owner && thread == GetCurrentThreadId();
}

static int recognized(void) {
    struct j516c_identity_report id;
    return (owner || j516c_probe_host(J516C_RUN_REQUIRE_G9_FW | J516C_RUN_REQUIRE_TARGET,
                                      &id) == J516C_OK) && get(G9_BASE) == G9_MAGIC;
}

static int host_ready(void) {
    if (host_known) return get(G9_BASE) == G9_MAGIC;
    host_known = recognized();
    return host_known;
}

const char *g9_renderer(void) {
    /* Cache only the immutable boot signature, never the live adapter state. */
    if (host_ready()) {
        switch (get(G9_ADAPTER)) {
        case G9_T6031: return "Apple M3 Max";
        case G9_COMPARATOR: return "Glass9x reference";
        }
    }
    return "Glass9x G9R1";
}

unsigned g9_timing(void) {
    /* Cache only the immutable boot signature, never the live display mode. */
    if (!host_known && !(host_known = recognized())) return 0;
    unsigned t = get(G9_TIMING);
    return ((t>>24)==60 || (t>>24)==120) && (t&0xffffffu)<=65536u ? t : 0;
}

int g9_begin(unsigned w, unsigned h) {
    struct j516c_identity_report id;
    if (owner || !w || w > G9_MAX_W || !h || h > G9_MAX_H ||
        j516c_probe_host(J516C_RUN_REQUIRE_G9_FW | J516C_RUN_REQUIRE_TARGET, &id) != J516C_OK ||
        get(G9_BASE) != G9_MAGIC) return 0;
    HANDLE mutex = CreateMutexA(NULL, FALSE, "Glass9xG9R1Surface");
    if (!mutex) return 0;
    DWORD result = WaitForSingleObject(mutex, 0);
    if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED) {
        CloseHandle(mutex);
        return 0;
    }
    /* Clear partial packets left by any previous client before starting. */
    put(G9_BASE, G9_CLOSE);
    put(G9_DATA, w);
    put(G9_DATA, h);
    if (!submit(G9_OPEN)) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
        return 0;
    }
    /* A legacy doorbell rejects this empty command without touching the surface. */
    put(G9_BASE, G9_QUERY_STREAM);
    stream = get(G9_STATUS) == G9_STREAM_V1;
    owner = mutex;
    thread = GetCurrentThreadId();
    width = w;
    height = h;
    host_known = 1;
    invalidate_caches();
    tex_bound = 0;
    /* G9_OPEN zeroes pixels (alpha 0, not opaque clear) and fills depth with 65535. */
    depth_uniform = 1;
    clear_depth = 65535u;
    return 1;
}

void g9_end(void) {
    if (current()) {
        put(G9_BASE, G9_CLOSE);
        ReleaseMutex(owner);
        CloseHandle(owner);
        if (present_buf) {
            GlobalFree(present_buf);
            present_buf = NULL;
            present_cap = 0;
        }
        if (tex_cache) {
            GlobalFree(tex_cache);
            tex_cache = NULL;
            tex_cache_cap = 0;
        }
        invalidate_caches();
        tex_bound = 0;
        stream = 0;
        owner = NULL;
        width = height = thread = 0;
    }
}

int g9_clear(unsigned argb) {
    if (!current()) return 0;
    unsigned opaque = argb | 0xff000000u;
    if (color_uniform && clear_color == opaque) return 1;
    color_uniform = 0;
    present_state = PRESENT_INVALID;
    put(G9_DATA, argb);
    if (!submit(G9_CLEAR)) return 0;
    color_uniform = 1;
    clear_color = opaque;
    return 1;
}

static unsigned fixed(float f) {
    int value = (int)(f*16.0f + (f < 0 ? -0.5f : 0.5f));
    return (unsigned)(value + (int)G9_POINT_BIAS);
}

int g9_triangle(const G9Vertex *v) {
    if (!v || !current()) return 0;
    for (unsigned i = 0; i < 3; i++) {
        if (!(v[i].x >= -8191 && v[i].x <= 8191 && v[i].y >= -8191 && v[i].y <= 8191 &&
              v[i].z >= 0 && v[i].z <= 1)) return 0;
    }
    color_uniform = 0;
    present_state = PRESENT_INVALID;
    for (unsigned i = 0; i < 3; i++) {
        put(G9_DATA, fixed(v[i].x));
        put(G9_DATA, fixed(v[i].y));
        put(G9_DATA, v[i].argb);
    }
    return submit(G9_DRAW);
}

static unsigned depth(float z) { return (unsigned)(int)(z*65535.0f + 0.5f); }

int g9_depth_clear(float z) {
    if (!current() || !(z >= 0 && z <= 1)) return 0;
    unsigned zd = depth(z);
    if (depth_uniform && clear_depth == zd) return 1;
    depth_uniform = 0;
    put(G9_DATA, zd);
    if (!submit(G9_Z_CLEAR)) return 0;
    depth_uniform = 1;
    clear_depth = zd;
    return 1;
}

int g9_triangle_ex(const G9VertexEx *v, unsigned flags) {
    return g9_triangle_fx(v, flags, NULL);
}

int g9_triangle_fx(const G9VertexEx *v, unsigned flags, const unsigned *fx) {
    if (!!(flags & G9_EFFECTS) != !!fx) return 0;
    if (fx) for (unsigned i=0; i<3; ++i)
        if (!G9_VALID_FX(flags,fx[i])) return 0;
    if (!v || !current() || !G9_VALID_DRAW_FLAGS(flags) ||
        ((flags & G9_TEX) ? !tex_bound : (flags & 224u) != 0)) return 0;
    for (unsigned i = 0; i < 3; i++) {
        if (!(v[i].x >= -8191 && v[i].x <= 8191 && v[i].y >= -8191 && v[i].y <= 8191 &&
              v[i].z >= 0 && v[i].z <= 1)) return 0;
        if ((flags & G9_TEX) && !(v[i].u >= -32 && v[i].u <= 32 &&
                                   v[i].v >= -32 && v[i].v <= 32)) return 0;
    }
    color_uniform = 0;
    present_state = PRESENT_INVALID;
    if (flags & G9_ZWRITE) depth_uniform = 0;
    for (unsigned i = 0; i < 3; i++) {
        put(G9_DATA, fixed(v[i].x));
        put(G9_DATA, fixed(v[i].y));
        put(G9_DATA, v[i].argb);
    }
    put(G9_DATA, flags);
    unsigned use_z = flags & (G9_ZTEST | G9_ZWRITE);
    unsigned use_tex = flags & G9_TEX;
    for (unsigned i = 0; i < 3; i++) {
        put(G9_DATA, use_z ? depth(v[i].z) : 0u);
        put(G9_DATA, use_tex ? (unsigned)(int)((v[i].u+32.0f)*1024.0f+0.5f) : 0u);
        put(G9_DATA, use_tex ? (unsigned)(int)((v[i].v+32.0f)*1024.0f+0.5f) : 0u);
    }
    if (fx) for (unsigned i=0; i<3; ++i) put(G9_DATA,fx[i]);
    return submit(fx ? G9_DRAW_FX : G9_DRAW_EX);
}

static int upload(unsigned w, unsigned h, const unsigned *src, unsigned pitch) {
    if (!src || !G9_FITS_IMAGE(w,h) || pitch < w ||
        pitch > 0x3fffffffu/h) return 0;
    put(G9_DATA,w);
    put(G9_DATA,h);
    if (!submit(G9_UPLOAD)) return 0;
    if (pitch == w) {
        send_words(src, w * h);
    } else {
        for (unsigned j = 0; j < h; ++j) {
            const unsigned *row = src + j * pitch;
            send_words(row, w);
        }
    }
    return 1;
}

int g9_texture(unsigned w, unsigned h, const unsigned *argb) {
    if (!current() || !argb || !G9_FITS_IMAGE(w, h)) return 0;
    unsigned count = w * h;
    if (tex_w == w && tex_h == h && tex_cache) {
        unsigned i = 0;
        while (i < count && tex_cache[i] == argb[i]) ++i;
        if (i == count) return 1;
    }
    if (tex_cache_cap < count) {
        unsigned *buf = (unsigned *)GlobalAlloc(GMEM_FIXED, count * sizeof(unsigned));
        if (buf) {
            if (tex_cache) GlobalFree(tex_cache);
            tex_cache = buf;
            tex_cache_cap = count;
            tex_w = tex_h = 0;
        }
    }
    put(G9_DATA, w);
    put(G9_DATA, h);
    if (!submit(G9_UPLOAD)) return 0;
    /* Invalidate before overwriting or uncached streaming so no stale entry survives. */
    tex_w = tex_h = 0;
    unsigned *dst = (tex_cache && tex_cache_cap >= count) ? tex_cache : NULL;
    if (dst) {
        unsigned *out = dst, n = count;
        const unsigned *in = argb;
        __asm__ volatile("cld; rep movsl" : "+D"(out), "+S"(in), "+c"(n)
                          : : "cc", "memory");
    }
    send_words(dst ? dst : argb, count);
    if (!submit(G9_BIND)) return 0;
    tex_bound = 1;
    if (dst) {
        tex_w = w;
        tex_h = h;
    }
    return 1;
}

int g9_blit(unsigned x,unsigned y,unsigned w,unsigned h,unsigned argb,
            const unsigned *src,unsigned pitch) {
    if (!current() || !w || !h || w>width || h>height || x>width-w || y>height-h) return 0;
    if (src) {
        if (w > G9_TILE || h > G9_TILE) return 0;
        if (!upload(w,h,src,pitch)) return 0;
    }
    color_uniform = 0;
    present_state = PRESENT_INVALID;
    put(G9_DATA,x);
    put(G9_DATA,y);
    put(G9_DATA,w);
    put(G9_DATA,h);
    put(G9_DATA,argb);
    put(G9_DATA,src ? G9_COPY_RECT : G9_FILL_RECT);
    return submit(G9_RECT);
}

static int seek_pos(unsigned x, unsigned y, unsigned pos) {
    if (read_cursor == pos) return 1;
    put(G9_DATA, x);
    put(G9_DATA, y);
    if (!submit(G9_READ)) return 0;
    read_cursor = pos;
    return 1;
}

int g9_read(unsigned x, unsigned y, unsigned *argb) {
    if (!argb || !current() || x >= width || y >= height) return 0;
    if (color_uniform) {
        *argb = clear_color;
        return 1;
    }
    unsigned pos = y * width + x;
    if (present_state == PRESENT_RAW && present_buf) {
        *argb = present_buf[pos];
        return 1;
    }
    if (!seek_pos(x, y, pos)) return 0;
    unsigned value = get(G9_DATA);
    read_cursor = pos + 1u;
    *argb = value;
    return 1;
}

static unsigned dither4_dark(unsigned c, unsigned row, unsigned col) {
    static const unsigned char threshold[4][4] = {
        {  4, 68, 20, 84 }, { 100, 36, 116, 52 },
        { 28, 92, 12, 76 }, { 124, 60, 108, 44 }
    };
    unsigned t = threshold[row & 3u][col & 3u];
    return (((c >> 16) & 255u) >= t ? 0x800000u : 0u) |
           (((c >>  8) & 255u) >= t ? 0x008000u : 0u) |
           (( c        & 255u) >= t ? 0x000080u : 0u);
}

#ifdef G9_TRACE_SWAPS
/* Opt-in single-client lab trace. Never log handles, addresses or pixels. */
static void trace_swap(void)
{
    static DWORD count;
    static const char hex[] = "0123456789ABCDEF";
    char line[] = "[G9SWAP] 00000000 00000000\r\n";
    if (count >= 4096) return;
    if (!count && stream) {
        const char marker[] = "[G9STREAM] enabled\r\n";
        for (unsigned i = 0; i < sizeof(marker)-1; ++i)
            __asm__ volatile("outb %%al, %%dx" :: "a"(marker[i]), "d"((WORD)0x3f8));
    }
    ++count;
    if (count > 16 && (count & 15)) return;
    DWORD tick = GetTickCount();
    for (unsigned i = 0; i < 8; ++i) {
        line[16-i] = hex[(count >> (4*i)) & 15];
        line[25-i] = hex[(tick >> (4*i)) & 15];
    }
    for (unsigned i = 0; i < sizeof(line)-1; ++i)
        __asm__ volatile("outb %%al, %%dx" :: "a"(line[i]), "d"((WORD)0x3f8));
}
#endif

int g9_present(void *hdc, int x, int y) {
    if (!current()) return 0;
    if (!hdc) return x == 0 && y == 0 && submit(G9_SHOW);
    unsigned w = width, h = height, count = w * h;
    if (present_cap < count) {
        unsigned *buf = (unsigned *)GlobalAlloc(GMEM_FIXED, count*sizeof(unsigned));
        if (!buf) return 0;
        if (present_buf) GlobalFree(present_buf);
        present_buf = buf;
        present_cap = count;
        present_state = PRESENT_INVALID;
    }
    unsigned *buf = present_buf;
    /* A VGA desktop truncates dark RGB values to black. Apply a fixed
     * spatial threshold only to the temporary DIB sent to that desktop.
     * G9_READ and the original color buffer remain full precision. */
    /* A memory DC can advertise desktop caps even with a 32-bit DIB
     * selected. Only quantize on the way to an actual screen DC. */
    int need_dither = GetObjectType((HDC)hdc) == OBJ_DC &&
                      GetDeviceCaps((HDC)hdc, TECHNOLOGY) == DT_RASDISPLAY &&
                      GetDeviceCaps((HDC)hdc, BITSPIXEL) * GetDeviceCaps((HDC)hdc, PLANES) == 4;
    unsigned want_state = need_dither ? PRESENT_DITHER4 : PRESENT_RAW;
    if (present_state != want_state) {
        if (color_uniform) {
            if (!need_dither || (clear_color & 0x00808080u)) {
                for (unsigned i = 0; i < count; ++i) buf[i] = clear_color;
            } else {
                unsigned pat[4][4];
                for (unsigned r = 0; r < 4u; ++r)
                    for (unsigned c = 0; c < 4u; ++c)
                        pat[r][c] = dither4_dark(clear_color, r, c);
                for (unsigned row = 0; row < h; ++row) {
                    unsigned *p = buf + row * w;
                    const unsigned *pr = pat[row & 3u];
                    for (unsigned col = 0; col < w; ++col)
                        p[col] = pr[col & 3u];
                }
            }
            present_state = want_state;
        } else {
            if (present_state != PRESENT_RAW) {
                if (!seek_pos(0, 0, 0)) return 0;
                present_state = PRESENT_INVALID;
                read_words(buf, count);
                read_cursor = count;
                present_state = PRESENT_RAW;
            }
            if (need_dither) {
                for (unsigned row = 0; row < h; ++row) {
                    unsigned *p = buf + row * w;
                    for (unsigned col = 0; col < w; ++col) {
                        unsigned c = p[col];
                        if (!(c & 0x00808080u)) p[col] = dither4_dark(c, row, col);
                    }
                }
                present_state = PRESENT_DITHER4;
            }
        }
    }
    BITMAPINFO info = {0};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -(LONG)h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    int lines = SetDIBitsToDevice((HDC)hdc, x, y, w, h, 0, 0, 0, h,
                                  buf, &info, DIB_RGB_COLORS);
#ifdef G9_TRACE_SWAPS
    if (lines == (int)h) trace_swap();
#endif
    return lines == (int)h;
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE module, DWORD reason, LPVOID reserved) {
    (void)module;
    (void)reserved;
    if (reason == DLL_PROCESS_DETACH) g9_end();
    return TRUE;
}
