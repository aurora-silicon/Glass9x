/* Win9x end-to-end readback. Run only on a disposable J516c lab image.
 * No addresses or user-controlled strings go to COM1. */
#define WIN32_LEAN_AND_MEAN
#define WINVER 0x0400
#include <windows.h>
#include "../../../drivers/graphics/g9xgpu.h"

static void marker(const char *s)
{
    for (; *s; ++s) __asm__ __volatile__("outb %%al,%%dx" : : "a"(*s), "d"((WORD)0x3f8));
}
static void number(unsigned value)
{
    char s[12];
    char *p=s+sizeof(s);
    *--p=0;
    do { *--p='0'+value%10; value/=10; } while(value);
    marker(p);
}
static int pixel(unsigned x, unsigned y, unsigned color)
{
    unsigned p;
    return g9_read(x,y,&p) && p==color;
}
static int tri(unsigned color, float z, unsigned flags)
{
    G9VertexEx v[]={{0,0,z,color,0,0},{128,0,z,color,2,0},{0,128,z,color,0,2}};
    return g9_triangle_ex(v,flags);
}
static unsigned run(void)
{
    static const unsigned image[]={0xffff0000,0xff00ff00,0xff0000ff,0xffffffff};
    if (!g9_begin(64,64) || !g9_clear(0) || !g9_depth_clear(1)) return 1;
    const unsigned mask=G9_ZTEST|G9_ZWRITE;
    if (!g9_texture(2,2,image) || !tri(0xffffffff,0.25f,mask|G9_TEX|G9_REPLACE) ||
        !pixel(8,8,image[0]) || !pixel(56,8,image[1]) ||
        !pixel(8,56,image[2]) || !pixel(56,56,image[3])) return 2;
    marker("[G9PIPE] texture pass\r\n");
    if (!tri(0xff000000,0.75f,mask) || !pixel(8,8,image[0]) ||
        !tri(0xffffffff,0.25f,mask) || !pixel(8,8,image[0]) ||
        !tri(0xff0000ff,0.25f,mask|G9_LEQUAL) || !pixel(8,8,0xff0000ff)) return 3;
    marker("[G9PIPE] depth pass\r\n");
    if (!tri(0x80ff0000,0.125f,G9_ZTEST|G9_BLEND) || !pixel(8,8,0xff80007f) ||
        !tri(0xff00ffff,0.20f,mask|G9_TEX|G9_REPEAT_U|G9_REPEAT_V) ||
        !pixel(8,8,0xff000000) || !pixel(8,56,image[2])) return 4;
    marker("[G9PIPE] blend pass\r\n");
    if (g9_blit(63,0,2,2,0,image,2) || !g9_blit(5,7,32,32,0xff123456,NULL,0) ||
        !g9_blit(6,9,2,2,0,image,2) || !pixel(5,7,0xff123456) ||
        !pixel(6,9,image[0]) || !pixel(7,10,image[3]) || !pixel(36,38,0xff123456)) return 5;
    marker("[G9PIPE] blit pass\r\n");
    g9_end();
    if (!g9_begin(320,240)) return 6;
    DWORD start=GetTickCount();
    for (unsigned i=0;i<24;i++) {
        if (!g9_blit(0,0,320,240,(i&1)?0xff3366cc:0xffdd8844,NULL,0)) return 7;
    }
    DWORD ms=GetTickCount()-start;
    if (!pixel(319,239,0xff3366cc) || !pixel(0,0,0xff3366cc)) return 8;
    marker("[G9PIPE] fills=24 size=320x240 ms=");
    number(ms);
    marker("\r\n");
    return 0;
}
void WINAPI WinMainCRTStartup(void)
{
    marker("[G9PIPE] start\r\n");
    unsigned rc=run();
    g9_end();
    if (rc) { marker("[G9PIPE] failure "); number(rc); marker("\r\n"); }
    else marker("[G9PIPE] pass\r\n");
    ExitProcess(rc);
}
