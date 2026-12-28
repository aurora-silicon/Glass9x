/* Win9x G9R1 client. The programmed I/O interface is optional. In particular,
 * never send commands to an unrecognized guest or a stock PC. */
#define WIN32_LEAN_AND_MEAN
#define WINVER 0x0400
#include <windows.h>
#include "../../tools/j516c/identity.h"
#include "protocol.h"
#include "g9xgpu.h"

static HANDLE owner;
static unsigned width, height;
static DWORD thread;

static unsigned get(WORD port) {
    unsigned word;
    __asm__ __volatile__("inl %%dx,%%eax" : "=a"(word) : "d"(port) : "memory");
    return word;
}

static void put(WORD port, unsigned val) {
    __asm__ __volatile__("outl %%eax,%%dx" : : "a"(val), "d"(port) : "memory");
}

static int submit(unsigned op) {
    put(G9_BASE, op);
    return get(G9_STATUS) == 1;
}

static int current(void) {
    return owner && thread == GetCurrentThreadId();
}

static int recognized(void) {
    struct j516c_identity_report id;
    return (owner || j516c_probe_host(J516C_RUN_REQUIRE_G9_FW | J516C_RUN_REQUIRE_TARGET,
                                      &id) == J516C_OK) && get(G9_BASE) == G9_MAGIC;
}

const char *g9_renderer(void) {
    if (recognized()) {
        switch (get(G9_ADAPTER)) {
        case G9_T6031: return "Apple M3 Max";
        case G9_COMPARATOR: return "Glass9x reference";
        }
    }
    return "Glass9x G9R1";
}

unsigned g9_timing(void) {
    /* Cache only the immutable boot signature, never the live display mode. */
    static int known;
    if (!known && !(known = recognized())) return 0;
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
    owner = mutex;
    thread = GetCurrentThreadId();
    width = w;
    height = h;
    return 1;
}

void g9_end(void) {
    if (current()) {
        put(G9_BASE, G9_CLOSE);
        ReleaseMutex(owner);
        CloseHandle(owner);
        owner = NULL;
        width = height = thread = 0;
    }
}

int g9_clear(unsigned argb) {
    if (!current()) return 0;
    put(G9_DATA, argb);
    return submit(G9_CLEAR);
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
    for (unsigned i = 0; i < 3; i++) {
        put(G9_DATA, fixed(v[i].x));
        put(G9_DATA, fixed(v[i].y));
        put(G9_DATA, v[i].argb);
    }
    return submit(G9_DRAW);
}

static unsigned depth(float z) { return (unsigned)(z*65535.0f + 0.5f); }

int g9_depth_clear(float z) {
    if (!current() || !(z >= 0 && z <= 1)) return 0;
    put(G9_DATA, depth(z));
    return submit(G9_Z_CLEAR);
}

int g9_triangle_ex(const G9VertexEx *v, unsigned flags) {
    return g9_triangle_fx(v, flags, NULL);
}

int g9_triangle_fx(const G9VertexEx *v, unsigned flags, const unsigned *fx) {
    if (!!(flags & G9_EFFECTS) != !!fx) return 0;
    if (fx) for (unsigned i=0; i<3; ++i)
        if (!G9_VALID_FX(flags,fx[i])) return 0;
    if (!v || !current() || !G9_VALID_DRAW_FLAGS(flags)) return 0;
    for (unsigned i = 0; i < 3; i++) {
        if (!(v[i].x >= -8191 && v[i].x <= 8191 && v[i].y >= -8191 && v[i].y <= 8191 &&
              v[i].z >= 0 && v[i].z <= 1)) return 0;
        if ((flags & G9_TEX) && !(v[i].u >= -32 && v[i].u <= 32 &&
                                   v[i].v >= -32 && v[i].v <= 32)) return 0;
    }
    for (unsigned i = 0; i < 3; i++) {
        put(G9_DATA, fixed(v[i].x));
        put(G9_DATA, fixed(v[i].y));
        put(G9_DATA, v[i].argb);
    }
    put(G9_DATA, flags);
    for (unsigned i = 0; i < 3; i++) {
        put(G9_DATA, depth(v[i].z));
        put(G9_DATA, (flags & G9_TEX) ? (unsigned)((v[i].u+32)*1024+0.5f) : 0);
        put(G9_DATA, (flags & G9_TEX) ? (unsigned)((v[i].v+32)*1024+0.5f) : 0);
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
    for (unsigned j=0; j<h; ++j)
        for (unsigned i=0; i<w; ++i) put(G9_DATA, src[j*pitch+i]);
    return 1;
}

int g9_texture(unsigned w,unsigned h,const unsigned *argb) {
    return current() && upload(w,h,argb,w) && submit(G9_BIND);
}

int g9_blit(unsigned x,unsigned y,unsigned w,unsigned h,unsigned argb,
            const unsigned *src,unsigned pitch) {
    if (!current() || !w || !h || w>width || h>height || x>width-w || y>height-h) return 0;
    if (src && !upload(w,h,src,pitch)) return 0;
    put(G9_DATA,x);
    put(G9_DATA,y);
    put(G9_DATA,w);
    put(G9_DATA,h);
    put(G9_DATA,argb);
    put(G9_DATA,src ? G9_COPY_RECT : G9_FILL_RECT);
    return submit(G9_RECT);
}

static int seek(unsigned x, unsigned y) {
    if (!current() || x >= width || y >= height) return 0;
    put(G9_DATA, x);
    put(G9_DATA, y);
    return submit(G9_READ);
}

int g9_read(unsigned x, unsigned y, unsigned *argb) {
    if (!argb || !seek(x,y)) return 0;
    *argb = get(G9_DATA);
    return 1;
}

int g9_present(void *hdc, int x, int y) {
    if (!current()) return 0;
    if (!hdc) return x == 0 && y == 0 && submit(G9_SHOW);
    if (!seek(0,0)) return 0;
    unsigned count = width*height;
    unsigned *pixels = (unsigned *)GlobalAlloc(GMEM_FIXED, count*sizeof(unsigned));
    if (!pixels) return 0;
    /* Separate the I/O read from each store so a page fault cannot consume
     * a FIFO word twice. Use a top-down DIB for the ordinary windowed path. */
    for (unsigned i = 0; i < count; i++) {
        unsigned value = get(G9_DATA);
        pixels[i] = value;
    }
    /* A VGA desktop truncates dark RGB values to black. Apply a fixed
     * spatial threshold only to the temporary DIB sent to that desktop.
     * G9_READ and the original color buffer remain full precision. */
    /* A memory DC can advertise desktop caps even with a 32-bit DIB
     * selected. Only quantize on the way to an actual screen DC. */
    if (GetObjectType((HDC)hdc) == OBJ_DC &&
        GetDeviceCaps((HDC)hdc, TECHNOLOGY) == DT_RASDISPLAY &&
        GetDeviceCaps((HDC)hdc, BITSPIXEL) * GetDeviceCaps((HDC)hdc, PLANES) == 4) {
        static const unsigned char threshold[4][4] = {
            {  4, 68, 20, 84 }, { 100, 36, 116, 52 },
            { 28, 92, 12, 76 }, { 124, 60, 108, 44 }
        };
        for (unsigned row = 0; row < height; ++row) {
            unsigned *p = pixels + row * width;
            for (unsigned col = 0; col < width; ++col) {
                unsigned c = p[col];
                if (c & 0x00808080u) continue;
                unsigned t = threshold[row & 3][col & 3];
                p[col] = (((c >> 16) & 255u) >= t ? 0x800000u : 0u) |
                         (((c >>  8) & 255u) >= t ? 0x008000u : 0u) |
                         (( c        & 255u) >= t ? 0x000080u : 0u);
            }
        }
    }
    BITMAPINFO info = {0};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -(LONG)height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    int lines = SetDIBitsToDevice((HDC)hdc, x, y, width, height, 0, 0, 0, height,
                                  pixels, &info, DIB_RGB_COLORS);
    GlobalFree(pixels);
    return lines == (int)height;
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE module, DWORD reason, LPVOID reserved) {
    (void)module;
    (void)reserved;
    if (reason == DLL_PROCESS_DETACH) g9_end();
    return TRUE;
}
