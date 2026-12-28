/* Use only the public Win32, GL 1.1 and DirectX 7 entry points. Each
 * sample has an analytic answer independent of the firmware compositor. */
#define WINVER 0x0400
#define DIRECTDRAW_VERSION 0x0700
#define DIRECT3D_VERSION 0x0700
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d.h>
#include <GL/gl.h>

static void record(const char *s)
{
    for (; *s; ++s) __asm__ __volatile__("outb %%al,%%dx" : : "a"(*s),"d"((WORD)0x3f8));
}
#define REQUIRE(x) do { if (!(x)) return __LINE__; } while (0)
#define CHECK(x) REQUIRE(SUCCEEDED(x))
static char renderer[64];
static int enumerated;
static HRESULT CALLBACK adapter(char *desc, char *name, D3DDEVICEDESC7 *caps, void *ctx)
{
    (void)ctx;
    if (!lstrcmpA(desc,renderer) && !lstrcmpA(name,renderer) &&
        (caps->dpcTriCaps.dwTextureCaps & D3DPTEXTURECAPS_PERSPECTIVE) &&
        (caps->dpcTriCaps.dwTextureFilterCaps & D3DPTFILTERCAPS_MAGFLINEAR) &&
        (caps->dpcTriCaps.dwRasterCaps & D3DPRASTERCAPS_FOGVERTEX))
        ++enumerated;
    return D3DENUMRET_OK;
}

static int pixel(DWORD got, DWORD want)
{
    for (int i=0; i<24; i+=8) {
        int d=(int)((got>>i)&255)-(int)((want>>i)&255);
        if (d < -1 || d > 1) {
            char msg[64];
            wsprintfA(msg,"[QUALITY] pixel %08lx expected %08lx\r\n",got,want);
            record(msg);
            return 0;
        }
    }
    return 1;
}

static int gl_test(HWND wnd)
{
    HDC dc=GetDC(wnd);
    PIXELFORMATDESCRIPTOR p={0};
    p.nSize=sizeof(p);
    p.nVersion=1;
    p.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER;
    p.cColorBits=24;
    p.cDepthBits=16;
    int pf=ChoosePixelFormat(dc,&p);
    REQUIRE(pf && SetPixelFormat(dc,pf,&p));
    HGLRC rc=wglCreateContext(dc);
    REQUIRE(rc && wglMakeCurrent(dc,rc));
    const char *gpu=(const char *)glGetString(GL_RENDERER);
    REQUIRE(gpu && (!lstrcmpA(gpu,"Apple M3 Max") || !lstrcmpA(gpu,"Glass9x reference")));
    lstrcpynA(renderer,gpu,sizeof(renderer));
    glViewport(0,0,64,64);
    glClearColor(0,0,0,1);
    glClear(GL_COLOR_BUFFER_BIT);
    const GLubyte image[]={255,0,0,255, 0,255,0,255, 0,0,255,255, 255,255,255,255};
    GLuint id;
    glGenTextures(1,&id);
    glBindTexture(GL_TEXTURE_2D,id);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,2,2,0,GL_RGBA,GL_UNSIGNED_BYTE,image);
    glEnable(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
    for (int i=0; i<4; ++i) {
        const DWORD expect[]={0x808080,0x808000,0xff0000,0x00ff00};
        float u=i==0 ? .5f : i==1 ? -1.0f : 0.0f;
        float v=i==0 ? .5f : .25f;
        float w=i==2 ? 4.0f : 1.0f;
        GLint filter=i<2 ? GL_LINEAR : GL_NEAREST, value=0;
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter);
        glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,&value);
        REQUIRE(value==filter && glGetError()==GL_NO_ERROR);
        glBegin(GL_TRIANGLES);
        glTexCoord2f(u,v); glVertex4f(-1,-1,0,1);
        glTexCoord2f(i<2 ? u : 1.0f,v); glVertex4f(w,-w,0,w);
        glTexCoord2f(u,v); glVertex4f(-1,1,0,1);
        glEnd();
        GLubyte rgb[4]={0};
        glReadPixels(36,6,1,1,GL_RGBA,GL_UNSIGNED_BYTE,rgb);
        REQUIRE(glGetError()==GL_NO_ERROR);
        REQUIRE(pixel(((DWORD)rgb[0]<<16)|((DWORD)rgb[1]<<8)|rgb[2],expect[i]));
    }
    const GLubyte mip[][4]={{64,192,32,255},{32,16,192,255}};
    glTexImage2D(GL_TEXTURE_2D,1,GL_RGBA,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,mip[0]);
    GLint width=0;
    glGetTexLevelParameteriv(GL_TEXTURE_2D,1,GL_TEXTURE_WIDTH,&width);
    REQUIRE(width==1 && glGetError()==GL_NO_ERROR);
    for (int i=0; i<2; ++i) {
        if (i) glTexSubImage2D(GL_TEXTURE_2D,1,0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,mip[i]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,
                        i ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST);
        glBegin(GL_TRIANGLES);
        glTexCoord2f(0,0); glVertex2f(-1,-1);
        glTexCoord2f(2,0); glVertex2f(-.9375f,-1);
        glTexCoord2f(0,2); glVertex2f(-1,-.9375f);
        glEnd();
        GLubyte rgb[4]={0};
        glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,rgb);
        REQUIRE(glGetError()==GL_NO_ERROR);
        REQUIRE(pixel(((DWORD)rgb[0]<<16)|((DWORD)rgb[1]<<8)|rgb[2],i ? 0x2010c0 : 0x40c020));
    }
    record("[QUALITY] mip replace pass\r\n");
    /* The last texel follows the old 512 KiB packet boundary once the
     * 24 control words are accounted for. An invalid redefinition must
     * leave both the image and its dimensions intact. */
    static GLubyte atlas[512u*256u][4];
    GLubyte *last=atlas[512u*256u-1u];
    last[0]=0x29; last[1]=0xc5; last[2]=0x80; last[3]=0xff;
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,512,256,0,GL_RGBA,GL_UNSIGNED_BYTE,atlas);
    REQUIRE(glGetError()==GL_NO_ERROR);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,512,257,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    REQUIRE(glGetError()==GL_INVALID_VALUE);
    glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_WIDTH,&width);
    REQUIRE(width==512 && glGetError()==GL_NO_ERROR);
    glBegin(GL_TRIANGLES);
    glTexCoord2f(1023.0f/1024.0f,511.0f/512.0f);
    glVertex2f(-1,-1); glVertex2f(1,-1); glVertex2f(-1,1);
    glEnd();
    GLubyte edge[4]={0};
    glReadPixels(12,12,1,1,GL_RGBA,GL_UNSIGNED_BYTE,edge);
    REQUIRE(glGetError()==GL_NO_ERROR);
    REQUIRE(edge[0]==last[0] && edge[1]==last[1] && edge[2]==last[2]);
    record("[QUALITY] atlas edge pass\r\n");
    glDeleteTextures(1,&id);
    REQUIRE(wglMakeCurrent(NULL,NULL) && wglDeleteContext(rc));
    ReleaseDC(wnd,dc);
    record("[QUALITY] GL filter seam perspective point pass\r\n");
    return 0;
}

static int dx_test(HWND wnd)
{
    IDirectDraw7 *dd;
    IDirect3D7 *d3d;
    IDirect3DDevice7 *dev;
    IDirectDrawSurface7 *rt,*tex;
    DDSURFACEDESC2 desc={0},lock={0};
    DDDEVICEIDENTIFIER2 ident;
    CHECK(DirectDrawCreateEx(NULL,(void **)&dd,&IID_IDirectDraw7,NULL));
    CHECK(IDirectDraw7_SetCooperativeLevel(dd,wnd,DDSCL_NORMAL));
    CHECK(IDirectDraw7_GetDeviceIdentifier(dd,&ident,0));
    REQUIRE(!lstrcmpA(ident.szDescription,renderer));
    CHECK(IDirectDraw7_QueryInterface(dd,&IID_IDirect3D7,(void **)&d3d));
    CHECK(IDirect3D7_EnumDevices(d3d,adapter,NULL));
    REQUIRE(enumerated==1);
    record("[QUALITY] adapter "); record(renderer); record("\r\n");
    DWORD hz=0;
    BOOL blank;
    CHECK(IDirectDraw7_GetMonitorFrequency(dd,&hz));
    REQUIRE(hz==60 || hz==120);
    REQUIRE(IDirectDraw7_WaitForVerticalBlank(dd,0,NULL)==DDERR_INVALIDPARAMS);
    CHECK(IDirectDraw7_WaitForVerticalBlank(dd,DDWAITVB_BLOCKBEGIN,NULL));
    CHECK(IDirectDraw7_GetVerticalBlankStatus(dd,&blank));
    CHECK(IDirectDraw7_WaitForVerticalBlank(dd,DDWAITVB_BLOCKEND,NULL));
    record("[QUALITY] retrace pass\r\n");
    desc.dwSize=sizeof(desc);
    desc.dwFlags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT;
    desc.dwWidth=desc.dwHeight=64;
    desc.ddsCaps.dwCaps=DDSCAPS_OFFSCREENPLAIN|DDSCAPS_3DDEVICE;
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&rt,NULL));
    desc.dwWidth=desc.dwHeight=2;
    desc.dwFlags |= DDSD_PIXELFORMAT | DDSD_TEXTURESTAGE;
    DDPIXELFORMAT *pf=&desc.ddpfPixelFormat;
    pf->dwSize=sizeof(*pf);
    pf->dwFlags=DDPF_RGB;
    pf->dwRGBBitCount=16;
    pf->dwRBitMask=0xf800;
    pf->dwGBitMask=0x7e0;
    pf->dwBBitMask=31;
    desc.ddsCaps.dwCaps=DDSCAPS_TEXTURE;
    desc.ddsCaps.dwCaps2=DDSCAPS2_TEXTUREMANAGE;
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&tex,NULL));
    IDirectDrawSurface7 *temp;
    desc.ddsCaps.dwCaps |= DDSCAPS_SYSTEMMEMORY;
    desc.ddsCaps.dwCaps2=0;
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&temp,NULL));
    HDC dc;
    lock.dwSize=sizeof(lock);
    CHECK(IDirectDrawSurface7_GetDC(temp,&dc));
    REQUIRE(IDirectDrawSurface7_Lock(temp,NULL,&lock,DDLOCK_WAIT,NULL)==DDERR_SURFACEBUSY);
    REQUIRE(SetPixel(dc,0,0,RGB(255,0,0))!=CLR_INVALID);
    REQUIRE(SetPixel(dc,1,0,RGB(0,255,0))!=CLR_INVALID);
    REQUIRE(SetPixel(dc,0,1,RGB(0,0,255))!=CLR_INVALID);
    REQUIRE(SetPixel(dc,1,1,RGB(255,255,255))!=CLR_INVALID);
    CHECK(IDirectDrawSurface7_ReleaseDC(temp,dc));
    CHECK(IDirectDrawSurface7_Blt(tex,NULL,temp,NULL,DDBLT_WAIT,NULL));
    IDirectDrawSurface7_Release(temp);
    CHECK(IDirectDrawSurface7_Lock(tex,NULL,&lock,DDLOCK_READONLY|DDLOCK_WAIT,NULL));
    WORD *a=(WORD *)lock.lpSurface;
    REQUIRE(lock.lPitch==4 && a[0]==0xf800 && a[1]==0x7e0 && a[2]==31 && a[3]==0xffff);
    CHECK(IDirectDrawSurface7_Unlock(tex,NULL));
    CHECK(IDirect3D7_CreateDevice(d3d,&IID_IDirect3DHALDevice,rt,&dev));
    DDSURFACEDESC2 zs={0};
    zs.dwSize=sizeof(zs);
    zs.dwFlags=DDSD_WIDTH|DDSD_HEIGHT|DDSD_CAPS|DDSD_PIXELFORMAT;
    zs.dwWidth=zs.dwHeight=64;
    zs.ddsCaps.dwCaps=DDSCAPS_ZBUFFER|DDSCAPS_VIDEOMEMORY;
    zs.ddpfPixelFormat.dwSize=sizeof(DDPIXELFORMAT);
    zs.ddpfPixelFormat.dwFlags=DDPF_ZBUFFER;
    zs.ddpfPixelFormat.dwZBufferBitDepth=16;
    zs.ddpfPixelFormat.dwZBitMask=65535;
    IDirectDrawSurface7 *depth;
    CHECK(IDirectDraw7_CreateSurface(dd,&zs,&depth,NULL));
    CHECK(IDirect3DDevice7_BeginScene(dev));
    REQUIRE(IDirectDrawSurface7_AddAttachedSurface(rt,depth)==DDERR_SURFACEBUSY);
    CHECK(IDirect3DDevice7_EndScene(dev));
    CHECK(IDirectDrawSurface7_AddAttachedSurface(rt,depth));
    CHECK(IDirect3DDevice7_SetRenderTarget(dev,rt,0));
    IDirectDrawSurface7_Release(depth);
#define SET(k,v) CHECK(IDirect3DDevice7_SetRenderState(dev,D3DRENDERSTATE_##k,v))
    SET(CULLMODE,D3DCULL_NONE);
    SET(ZENABLE,D3DZB_FALSE);
    SET(FOGCOLOR,0x0000ff);
    CHECK(IDirect3DDevice7_SetTexture(dev,0,tex));
    for (int i=0; i<5; ++i) {
        const DWORD expect[]={0x808080,0xff0000,0x00ff00,0x80007f,0xff0000};
        float u=i==0 ? .5f : 0, v=i==0 ? .5f : .25f;
        float right=i==0 ? u : i<=2 ? 1.0f : 0.0f;
        struct { float x,y,z,rhw; DWORD color,spec; float u,v; } tri[]={
            {0,0,.5f,1,~0u,0x80000000,u,v},
            {64,0,.5f,.25f,~0u,0x80000000,right,v},
            {0,64,.5f,1,~0u,0x80000000,u,v}
        };
        SET(TEXTUREPERSPECTIVE,i==1);
        SET(FOGENABLE,i==3);
        DWORD fog=0;
        CHECK(IDirect3DDevice7_GetRenderState(dev,D3DRENDERSTATE_FOGENABLE,&fog));
        REQUIRE(fog==(DWORD)(i==3));
        CHECK(IDirect3DDevice7_SetTextureStageState(dev,0,D3DTSS_MAGFILTER,i ? D3DTFG_POINT : D3DTFG_LINEAR));
        CHECK(IDirect3DDevice7_SetTextureStageState(dev,0,D3DTSS_MINFILTER,i ? D3DTFN_POINT : D3DTFN_LINEAR));
        CHECK(IDirect3DDevice7_Clear(dev,0,NULL,D3DCLEAR_TARGET,0,1,0));
        CHECK(IDirect3DDevice7_BeginScene(dev));
        CHECK(IDirect3DDevice7_DrawPrimitive(dev,D3DPT_TRIANGLELIST,D3DFVF_TLVERTEX,tri,3,0));
        CHECK(IDirect3DDevice7_EndScene(dev));
        CHECK(IDirectDrawSurface7_Lock(rt,NULL,&lock,DDLOCK_READONLY|DDLOCK_WAIT,NULL));
        DWORD got=((DWORD *)((BYTE *)lock.lpSurface+6*lock.lPitch))[36];
        CHECK(IDirectDrawSurface7_Unlock(rt,NULL));
        REQUIRE(pixel(got,expect[i]));
    }
    /* The SDK multipass path supplies two coordinate sets with stage 1
     * disabled. Pass two selects its map by changing stream zero. */
    float pos[][3]={{-1,1,.25f},{1,1,.25f},{-1,-1,.25f}};
    float uv[][2]={{.5f,.5f},{.5f,.5f},{.5f,.5f}};
    DWORD color[]={~0u,~0u,~0u};
    D3DDRAWPRIMITIVESTRIDEDDATA streams={0};
    streams.position.lpvData=pos;
    streams.position.dwStride=sizeof(pos[0]);
    streams.diffuse.lpvData=color;
    streams.diffuse.dwStride=sizeof(color[0]);
    streams.textureCoords[0].lpvData=uv;
    streams.textureCoords[0].dwStride=sizeof(uv[0]);
    SET(LIGHTING,FALSE);
    SET(ALPHABLENDENABLE,TRUE);
    SET(SRCBLEND,D3DBLEND_ZERO);
    SET(DESTBLEND,D3DBLEND_SRCCOLOR);
    CHECK(IDirect3DDevice7_SetTextureStageState(dev,0,D3DTSS_MAGFILTER,D3DTFG_LINEAR));
    CHECK(IDirect3DDevice7_Clear(dev,0,NULL,D3DCLEAR_TARGET,0xff4080c0,1,0));
    CHECK(IDirect3DDevice7_BeginScene(dev));
    CHECK(IDirect3DDevice7_DrawPrimitiveStrided(dev,D3DPT_TRIANGLELIST,
          D3DFVF_XYZ|D3DFVF_DIFFUSE|D3DFVF_TEX2,&streams,3,0));
    CHECK(IDirect3DDevice7_EndScene(dev));
    CHECK(IDirectDrawSurface7_Lock(rt,NULL,&lock,DDLOCK_READONLY|DDLOCK_WAIT,NULL));
    DWORD product=((DWORD *)((BYTE *)lock.lpSurface+6*lock.lPitch))[36];
    CHECK(IDirectDrawSurface7_Unlock(rt,NULL));
    REQUIRE(pixel(product,0x204060));
    record("[QUALITY] late D16 and multiply pass\r\n");
    /* Stage is an allocation hint. The second pass still binds slot 0. */
    IDirectDrawSurface7 *light=NULL;
    desc.ddsCaps.dwCaps=DDSCAPS_TEXTURE;
    desc.ddsCaps.dwCaps2=DDSCAPS2_TEXTUREMANAGE;
    desc.dwTextureStage=8;
    REQUIRE(FAILED(IDirectDraw7_CreateSurface(dd,&desc,&light,NULL)) && !light);
    desc.dwTextureStage=1;
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&light,NULL));
    CHECK(IDirectDrawSurface7_GetSurfaceDesc(light,&desc));
    REQUIRE((desc.dwFlags&DDSD_TEXTURESTAGE) && desc.dwTextureStage==1);
    desc.dwFlags=DDSD_WIDTH|DDSD_HEIGHT|DDSD_CAPS|DDSD_PIXELFORMAT|DDSD_TEXTURESTAGE;
    desc.ddsCaps.dwCaps=DDSCAPS_TEXTURE|DDSCAPS_SYSTEMMEMORY;
    desc.ddsCaps.dwCaps2=0;
    CHECK(IDirectDraw7_CreateSurface(dd,&desc,&temp,NULL));
    CHECK(IDirectDrawSurface7_Lock(temp,NULL,&lock,DDLOCK_WAIT,NULL));
    REQUIRE(lock.lPitch==4);
    a=(WORD *)lock.lpSurface;
    a[0]=a[1]=a[2]=a[3]=0x07e0;
    CHECK(IDirectDrawSurface7_Unlock(temp,NULL));
    CHECK(IDirectDrawSurface7_Blt(light,NULL,temp,NULL,DDBLT_WAIT,NULL));
    IDirectDrawSurface7_Release(temp);
    REQUIRE(IDirect3DDevice7_SetTexture(dev,1,light)==DDERR_UNSUPPORTED);
    CHECK(IDirect3DDevice7_SetTexture(dev,0,light));
    IDirectDrawSurface7_Release(light);
    CHECK(IDirect3DDevice7_BeginScene(dev));
    CHECK(IDirect3DDevice7_DrawPrimitiveStrided(dev,D3DPT_TRIANGLELIST,
          D3DFVF_XYZ|D3DFVF_DIFFUSE|D3DFVF_TEX2,&streams,3,0));
    CHECK(IDirect3DDevice7_EndScene(dev));
    CHECK(IDirectDrawSurface7_Lock(rt,NULL,&lock,DDLOCK_READONLY|DDLOCK_WAIT,NULL));
    product=((DWORD *)((BYTE *)lock.lpSurface+6*lock.lPitch))[36];
    CHECK(IDirectDrawSurface7_Unlock(rt,NULL));
    REQUIRE(pixel(product,0x004000));
    record("[QUALITY] lightmap hint pass\r\n");
    IDirect3DDevice7_Release(dev);
    IDirectDrawSurface7_Release(tex);
    IDirectDrawSurface7_Release(rt);
    IDirect3D7_Release(d3d);
    IDirectDraw7_Release(dd);
    record("[QUALITY] D3D filter perspective affine fog disable pass\r\n");
    return 0;
}

void WINAPI WinMainCRTStartup(void)
{
    record("[QUALITY] start\r\n");
    HWND w=CreateWindowA("STATIC","Graphics quality",WS_POPUP,0,0,64,64,
                          NULL,NULL,GetModuleHandleA(NULL),NULL);
    int line=w ? gl_test(w) : __LINE__;
    if (!line) line=dx_test(w);
    if (w) DestroyWindow(w);
    if (line) {
        char msg[64];
        wsprintfA(msg,"[QUALITY] failed line %d\r\n",line);
        record(msg);
        ExitProcess(1);
    }
    record("[QUALITY] pass\r\n");
    ExitProcess(0);
}
