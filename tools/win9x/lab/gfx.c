/* Run only on the graphics lab image. Verify real pixels returned by the
 * firmware and a DIB copied into a Windows GDI memory DC. */
#define WIN32_LEAN_AND_MEAN
#define WINVER 0x0400
#include <windows.h>
#include "../../../drivers/graphics/g9xgpu.h"

static void event(const char *s) {
    for (; *s; ++s)
        __asm__ __volatile__("outb %%al,%%dx" : : "a"(*s), "d"((WORD)0x3f8));
}

static int check(unsigned x, unsigned y, unsigned color) {
    unsigned pixel;
    return g9_read(x, y, &pixel) && pixel == color;
}

/* Capture independent scalar reads before presenting. After the swap the
 * client may serve g9_read from the very DIB we are trying to verify. */
static int gdi(unsigned w, unsigned h, const POINT *samples, unsigned count) {
    unsigned expected[12];
    if (count > sizeof(expected)/sizeof(expected[0])) return 0;
    for (unsigned i = 0; i < count; ++i)
        if (!g9_read(samples[i].x, samples[i].y, &expected[i])) return 0;

    BITMAPINFO info = {0};
    HDC dc = CreateCompatibleDC(NULL);
    void *bits = NULL;
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -(LONG)h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    HBITMAP dib = CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,NULL,0);
    int ok = dc && dib && bits && SelectObject(dc,dib) && g9_present(dc,0,0);
    for (unsigned i = 0; ok && i < count; ++i) {
        unsigned c = expected[i];
        ok = GetPixel(dc, samples[i].x, samples[i].y) == RGB(c >> 16, c >> 8, c);
    }
    if (dc) DeleteDC(dc);
    if (dib) DeleteObject(dib);
    return ok;
}

static int test(void) {
    static const G9Vertex left[] = {{-4,-4,0,0xffe73b4b}, {64,0,0,0xffe73b4b},
                                    {0,64,0,0xffe73b4b}};
    static const G9Vertex right[] = {{0,64,0,0xff162b47}, {64,64,0,0xff162b47},
                                     {64,0,0,0xff162b47}};
    static const G9Vertex rgb[] = {{640,80,0,0xffff4433}, {140,720,0,0xff14ed90},
                                   {1140,720,0,0xff468aff}};
    unsigned pixel;
    if (g9_begin(1281,800) || !g9_begin(64,64)) return 0;
    if (!g9_clear(0xff0e1632) || g9_read(64,0,&pixel) ||
        !g9_triangle(left) || !check(2,2,0xffe73b4b) ||
        !check(63,63,0xff0e1632) || !check(31,32,0xff0e1632) ||
        !g9_triangle(right) || !check(31,32,0xff162b47)) return 0;
    event("[G9GFX] coverage pass\r\n");
    static const POINT small[] = {{2,2}, {63,63}, {31,32}};
    int dib = gdi(64,64,small,sizeof(small)/sizeof(small[0]));
    event(dib ? "[G9GFX] GDI pass\r\n" : "[G9GFX] GDI failed\r\n");
    g9_end();
    /* Check a 1000-page image, including a nominal 4 KiB boundary in
     * the gradient, consecutive scanlines, background and final pixel. */
    static const POINT large[] = {{0,0}, {640,400}, {767,401}, {768,401},
                                  {769,401}, {640,402}, {640,719}, {640,720},
                                  {1279,799}};
    if (!g9_begin(1280,800) || !g9_clear(0xff101d34) || !g9_triangle(rgb) ||
        !check(1279,799,0xff101d34) || !g9_read(640,400,&pixel) ||
        pixel != 0xff96807du ||
        !gdi(1280,800,large,sizeof(large)/sizeof(large[0])) || !g9_present(NULL,0,0)) return 0;
    event("[G9GFX] native surface 1280x800x32\r\n");
    /* Let the display refresh normally and give the lease time to expire.
     * The desktop must come back even before teardown. */
    Sleep(3000);
    return dib;
}

void WINAPI WinMainCRTStartup(void) {
    for (int i = 0; i < 240 && !FindWindowA("Shell_TrayWnd",NULL); ++i) Sleep(250);
    event("[G9GFX] start\r\n");
    int ok = test();
    g9_end();
    event(ok ? "[G9GFX] pass\r\n" : "[G9GFX] failed\r\n");
    ExitProcess(!ok);
}
