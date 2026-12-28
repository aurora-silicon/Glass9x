/* Standard DirectDraw 7 / Direct3D 7 imports only. Verify that a texture
 * survives a rejected draw and a subsequent blended pass through the HAL
 * interface. Check the rendered surface through Lock, with no private API. */
#define WINVER 0x0400
#define DIRECTDRAW_VERSION 0x0700
#define DIRECT3D_VERSION 0x0700
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d.h>
static void log_event(const char *s) {
    for (; *s; ++s) __asm__ __volatile__("outb %%al,%%dx" : : "a"(*s),"d"((WORD)0x3f8));
}
#define CHECK(call) do { if (FAILED(call)) return __LINE__; } while (0)
static HRESULT draw(IDirect3DDevice7 *dev, DWORD color, float z)
{
    struct { float x,y,z,rhw; DWORD color; float u,v; } v[]={
        {0,0,z,1,color,0,0},{128,0,z,1,color,2,0},{0,128,z,1,color,0,2}
    };
    return IDirect3DDevice7_DrawPrimitive(dev,D3DPT_TRIANGLELIST,
        D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1,v,3,0);
}
static int test(void)
{
    IDirectDraw7 *dd;
    IDirect3D7 *d3d;
    IDirect3DDevice7 *dev;
    IDirectDrawSurface7 *rt,*tex;
    DDSURFACEDESC2 desc={0},lock={0};
    HWND hwnd=CreateWindowA("STATIC","Direct3D 7",WS_POPUP,0,0,64,64,
                            NULL,NULL,GetModuleHandleA(NULL),NULL);
    if (!hwnd) return __LINE__;
    CHECK(DirectDrawCreateEx(NULL,(void **)&dd,&IID_IDirectDraw7,NULL));
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,hwnd,DDSCL_NORMAL));
    CHECK(IDirectDraw7_QueryInterface(dd,&IID_IDirect3D7,(void **)&d3d));
    desc.dwSize=sizeof(desc);
    desc.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT;
    desc.dwWidth=desc.dwHeight=64;
    desc.ddsCaps.dwCaps=DDSCAPS_OFFSCREENPLAIN|DDSCAPS_3DDEVICE;
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&rt,NULL));
    desc.dwWidth=desc.dwHeight=2;
    desc.ddsCaps.dwCaps=DDSCAPS_TEXTURE|DDSCAPS_SYSTEMMEMORY;
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&tex,NULL));
    lock.dwSize=sizeof(lock);
    CHECK(IDirectDrawSurface7_Lock(tex,NULL,&lock,DDLOCK_WAIT,NULL));
    DWORD *a=(DWORD *)lock.lpSurface, *b=(DWORD *)((BYTE *)a+lock.lPitch);
    a[0]=0xffff0000; a[1]=0xff00ff00;
    b[0]=0xff0000ff; b[1]=0xffffffff;
    CHECK(IDirectDrawSurface7_Unlock(tex,NULL));
    CHECK(IDirect3D7_CreateDevice(d3d,&IID_IDirect3DHALDevice,rt,&dev));
    CHECK(IDirect3DDevice7_Clear(dev,0,NULL,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0,1.0f,0));
#define SET(k,v) CHECK(IDirect3DDevice7_SetRenderState(dev,D3DRENDERSTATE_##k,v))
    SET(CULLMODE,D3DCULL_NONE);
    SET(ZENABLE,D3DZB_TRUE);
    SET(ZWRITEENABLE,TRUE);
    SET(ZFUNC,D3DCMP_LESS);
    CHECK(IDirect3DDevice7_BeginScene(dev));
    /* Rejection must preserve color AND depth for the following texture. */
    SET(ALPHAFUNC,D3DCMP_GREATER);
    SET(ALPHAREF,128);
    SET(ALPHATESTENABLE,TRUE);
    CHECK(draw(dev,0x80ff00ff,0.125f));
    CHECK(IDirect3DDevice7_SetTexture(dev,0,tex));
    CHECK(draw(dev,0xffffffff,0.5f));
    SET(ALPHATESTENABLE,FALSE);
    CHECK(IDirect3DDevice7_SetTexture(dev,0,NULL));
    CHECK(draw(dev,0xff000000,0.75f));
    SET(SRCBLEND,D3DBLEND_SRCALPHA);
    SET(DESTBLEND,D3DBLEND_INVSRCALPHA);
    SET(ALPHABLENDENABLE,TRUE);
    CHECK(draw(dev,0x80ff0000,0.25f));
    CHECK(IDirect3DDevice7_EndScene(dev));
    CHECK(IDirectDrawSurface7_Lock(rt,NULL,&lock,DDLOCK_READONLY|DDLOCK_WAIT,NULL));
    a=(DWORD *)((BYTE *)lock.lpSurface+lock.lPitch*8);
    b=(DWORD *)((BYTE *)lock.lpSurface+lock.lPitch*56);
    int ok=(a[8]&0xffffff)==0xff0000 && (a[56]&0xffffff)==0x807f00 &&
           (b[8]&0xffffff)==0x80007f && (b[56]&0xffffff)==0xff7f7f;
    CHECK(IDirectDrawSurface7_Unlock(rt,NULL));
    CHECK(IDirect3DDevice7_BeginScene(dev));
    SET(SRCBLEND,D3DBLEND_ONE);
    SET(DESTBLEND,D3DBLEND_ONE);
    SET(ZFUNC,D3DCMP_GREATER);
    CHECK(draw(dev,0xffffffff,0.125f));
    SET(ZFUNC,D3DCMP_GREATEREQUAL);
    CHECK(draw(dev,0xff2080ff,0.625f));
    SET(SRCBLEND,D3DBLEND_ZERO);
    SET(DESTBLEND,D3DBLEND_INVSRCCOLOR);
    SET(ZFUNC,D3DCMP_EQUAL);
    CHECK(draw(dev,0xff00ff80,0.625f));
    CHECK(IDirect3DDevice7_EndScene(dev));
    CHECK(IDirectDrawSurface7_Lock(rt,NULL,&lock,DDLOCK_READONLY|DDLOCK_WAIT,NULL));
    a=(DWORD *)((BYTE *)lock.lpSurface+lock.lPitch*8);
    b=(DWORD *)((BYTE *)lock.lpSurface+lock.lPitch*56);
    ok=ok && (a[8]&0xffffff)==0xff007f && (a[56]&0xffffff)==0xa0007f &&
             (b[8]&0xffffff)==0xa0007f && (b[56]&0xffffff)==0xff007f;
    CHECK(IDirectDrawSurface7_Unlock(rt,NULL));
    IDirect3DDevice7_Release(dev);
    IDirectDrawSurface7_Release(tex);
    IDirectDrawSurface7_Release(rt);
    IDirect3D7_Release(d3d);
    IDirectDraw7_Release(dd);
    DestroyWindow(hwnd);
    return ok ? 0 : __LINE__;
}
void WINAPI WinMainCRTStartup(void)
{
    int line=test();
    if (line) {
        char code[]="000\r\n";
        for (int k=2; k>=0; --k) { code[k]+=(char)(line%10); line/=10; }
        log_event("[DXTEST] failed line ");
        log_event(code);
        ExitProcess(1);
    }
    log_event("[DXTEST] cutout pass\r\n");
    log_event("[DXTEST] lightmap pass\r\n");
    log_event("[DXTEST] readback pass\r\n");
    ExitProcess(0);
}
