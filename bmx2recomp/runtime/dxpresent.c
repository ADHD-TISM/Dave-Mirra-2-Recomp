/* FreeSync / G-Sync for the OpenGL renderer: present through a DXGI flip-model swap chain.
 *
 * SwapBuffers on a borderless full-screen window is composed by Windows (PresentMon: "Composed: Flip"),
 * so variable refresh stays off. Here OpenGL draws the window picture into an ordinary FBO (win_fbo, so
 * screenshots and the menu overlay work as before); at the present it is blitted, flipped upright, into a
 * D3D11 texture shared with OpenGL by WGL_NV_DX_interop2, copied into the swap chain's back buffer and
 * presented. Flip model can get "Independent Flip", which variable refresh needs; vsync off presents with
 * ALLOW_TEARING. Anything missing or failing: off, and gs_gl.c moves OpenGL to the game window and
 * SwapBuffers (BMX2_PRESENT=gl, read in gs_gl.c, starts there). */
#ifdef _WIN32
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <d3d11.h>
#include <dxgi1_5.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "rt.h"
#include "dxpresent.h"

#ifndef APIENTRY
#define APIENTRY
#endif
#define GL_FRAMEBUFFER_ 0x8D40
#define GL_READ_FRAMEBUFFER_ 0x8CA8
#define GL_DRAW_FRAMEBUFFER_ 0x8CA9
#define GL_RENDERBUFFER_ 0x8D41
#define GL_COLOR_ATTACHMENT0_ 0x8CE0
#define GL_FRAMEBUFFER_COMPLETE_ 0x8CD5
#define GL_RGBA8_ 0x8058
#define WGL_ACCESS_WRITE_DISCARD_NV 2

static HANDLE (WINAPI *DXOpenDevice)(void *);
static BOOL (WINAPI *DXCloseDevice)(HANDLE);
static HANDLE (WINAPI *DXRegisterObject)(HANDLE, void *, GLuint, GLenum, GLenum);
static BOOL (WINAPI *DXUnregisterObject)(HANDLE, HANDLE);
static BOOL (WINAPI *DXLockObjects)(HANDLE, GLint, HANDLE *);
static BOOL (WINAPI *DXUnlockObjects)(HANDLE, GLint, HANDLE *);
static void (APIENTRY *GenFramebuffers)(GLsizei, GLuint *);
static void (APIENTRY *DeleteFramebuffers)(GLsizei, const GLuint *);
static void (APIENTRY *BindFramebuffer)(GLenum, GLuint);
static void (APIENTRY *FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
static void (APIENTRY *FramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint);
static GLenum (APIENTRY *CheckFramebufferStatus)(GLenum);
static void (APIENTRY *GenRenderbuffers)(GLsizei, GLuint *);
static void (APIENTRY *DeleteRenderbuffers)(GLsizei, const GLuint *);
static void (APIENTRY *BlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);

static int on, tearing, have_frame, stuck, w_, h_;
static ID3D11Device *dev;
static ID3D11DeviceContext *ctx;
static IDXGISwapChain1 *sc;
static ID3D11Texture2D *tex;      /* shared with OpenGL as rb */
static HANDLE gl_dev, gl_obj;
static GLuint rb, dx_fbo, win_fbo, win_tex;

int dxp_on(void) { return __atomic_load_n(&on, __ATOMIC_ACQUIRE); }   /* the EE thread reads it too (set_fullscreen) */

/* 0: the driver kept tex for OpenGL; it is never handed to D3D11 again (stuck) */
static int unlock(void) {
    if (DXUnlockObjects(gl_dev, 1, &gl_obj)) return 1;
    LOG("gs: wglDXUnlockObjectsNV failed (%lu)\n", GetLastError());
    stuck = 1;
    return 0;
}
/* 0: the registration could not be undone (stuck); gl_obj, tex, rb and gl_dev are then kept as they are */
static int drop_frame_objects(void) {
    if (gl_obj && (stuck || !DXUnregisterObject(gl_dev, gl_obj))) {
        /* shortcut: the driver did not give the texture back, so it stays registered and alive until exit */
        stuck = 1;
        return 0;
    }
    gl_obj = 0;
    if (tex) { ID3D11Texture2D_Release(tex); tex = 0; }
    w_ = h_ = 0;
    return 1;
}
static void off(const char *why, unsigned long code) {
    LOG("gs: DXGI present off (%s, 0x%08lx): SwapBuffers, no variable refresh\n", why, code);
    if (gl_dev) drop_frame_objects();
    if (rb && !stuck) { DeleteRenderbuffers(1, &rb); rb = 0; }   /* never a renderbuffer still registered */
    if (dx_fbo) { DeleteFramebuffers(1, &dx_fbo); dx_fbo = 0; }
    if (win_fbo) { DeleteFramebuffers(1, &win_fbo); win_fbo = 0; }
    if (win_tex) { glDeleteTextures(1, &win_tex); win_tex = 0; }
    if (gl_dev && !stuck) { DXCloseDevice(gl_dev); gl_dev = 0; }
    /* the swap chain must be gone from the window before OpenGL presents there: release, then flush (D3D11
       destroys it late otherwise) */
    if (sc) { IDXGISwapChain1_Release(sc); sc = 0; }
    if (ctx) { ID3D11DeviceContext_ClearState(ctx); ID3D11DeviceContext_Flush(ctx); ID3D11DeviceContext_Release(ctx); ctx = 0; }
    if (dev) { ID3D11Device_Release(dev); dev = 0; }
    __atomic_store_n(&on, 0, __ATOMIC_RELEASE); have_frame = 0;
}

/* (re)make the frame objects at w x h; 0 and off on failure */
static int make(int w, int h) {
    if (!drop_frame_objects()) { off("wglDXUnregisterObjectNV", GetLastError()); return 0; }
    HRESULT hr = IDXGISwapChain1_ResizeBuffers(sc, 0, w, h, DXGI_FORMAT_UNKNOWN, tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0);
    if (FAILED(hr)) { off("ResizeBuffers", hr); return 0; }
    D3D11_TEXTURE2D_DESC td; memset(&td, 0, sizeof td);
    td.Width = w; td.Height = h; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    hr = ID3D11Device_CreateTexture2D(dev, &td, NULL, &tex);
    if (FAILED(hr)) { off("CreateTexture2D", hr); return 0; }
    gl_obj = DXRegisterObject(gl_dev, tex, rb, GL_RENDERBUFFER_, WGL_ACCESS_WRITE_DISCARD_NV);
    if (!gl_obj) { off("wglDXRegisterObjectNV", GetLastError()); return 0; }
    /* the interop renderbuffer has storage only while locked: checked so, for every new texture */
    if (!DXLockObjects(gl_dev, 1, &gl_obj)) { off("wglDXLockObjectsNV", GetLastError()); return 0; }
    BindFramebuffer(GL_FRAMEBUFFER_, dx_fbo);
    FramebufferRenderbuffer(GL_FRAMEBUFFER_, GL_COLOR_ATTACHMENT0_, GL_RENDERBUFFER_, rb);
    GLenum st = CheckFramebufferStatus(GL_FRAMEBUFFER_);
    BindFramebuffer(GL_FRAMEBUFFER_, 0);
    if (!unlock()) { off("wglDXUnlockObjectsNV", 0); return 0; }
    if (st != GL_FRAMEBUFFER_COMPLETE_) { off("shared FBO incomplete", st); return 0; }
    glBindTexture(GL_TEXTURE_2D, win_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8_, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    GLint tw = 0, th = 0;   /* a refused allocation can leave the old size, and the FBO still complete */
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &tw);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &th);
    if (tw != w || th != h) { off("window texture not made", (unsigned long)tw); return 0; }
    BindFramebuffer(GL_FRAMEBUFFER_, win_fbo);
    FramebufferTexture2D(GL_FRAMEBUFFER_, GL_COLOR_ATTACHMENT0_, GL_TEXTURE_2D, win_tex, 0);
    st = CheckFramebufferStatus(GL_FRAMEBUFFER_);
    BindFramebuffer(GL_FRAMEBUFFER_, 0);
    if (st != GL_FRAMEBUFFER_COMPLETE_) { off("window FBO incomplete", st); return 0; }
    w_ = w; h_ = h;
    return 1;
}

static int has_ext(const char *s, const char *e) {   /* a whole name in a space-separated list */
    size_t n = strlen(e);
    for (const char *p = s; p && (p = strstr(p, e)); p += n)
        if ((p == s || p[-1] == ' ') && (p[n] == ' ' || !p[n])) return 1;
    return 0;
}

/* the OpenGL context is current on a hidden window; wnd has no pixel format */
int dxp_init(HWND wnd) {
    const char *(WINAPI *exts)(HDC) = (const char *(WINAPI *)(HDC))(void *)wglGetProcAddress("wglGetExtensionsStringARB");
    if ((uintptr_t)exts <= 3 || (intptr_t)exts == -1 || !has_ext(exts(wglGetCurrentDC()), "WGL_NV_DX_interop2")) {
        LOG("gs: no WGL_NV_DX_interop2: SwapBuffers, no variable refresh\n"); return 0;
    }
    /* some drivers return 1, 2, 3 or -1 for a missing function */
#define P(v, n) *(void **)&v = (void *)wglGetProcAddress(n); \
    if ((uintptr_t)v <= 3 || (intptr_t)v == -1) { LOG("gs: no %s: SwapBuffers, no variable refresh\n", n); return 0; }
    P(DXOpenDevice, "wglDXOpenDeviceNV") P(DXCloseDevice, "wglDXCloseDeviceNV")
    P(DXRegisterObject, "wglDXRegisterObjectNV") P(DXUnregisterObject, "wglDXUnregisterObjectNV")
    P(DXLockObjects, "wglDXLockObjectsNV") P(DXUnlockObjects, "wglDXUnlockObjectsNV")
    P(GenFramebuffers, "glGenFramebuffers") P(DeleteFramebuffers, "glDeleteFramebuffers")
    P(BindFramebuffer, "glBindFramebuffer") P(FramebufferTexture2D, "glFramebufferTexture2D")
    P(FramebufferRenderbuffer, "glFramebufferRenderbuffer") P(CheckFramebufferStatus, "glCheckFramebufferStatus")
    P(GenRenderbuffers, "glGenRenderbuffers") P(DeleteRenderbuffers, "glDeleteRenderbuffers")
    P(BlitFramebuffer, "glBlitFramebuffer")
#undef P
    HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, NULL, 0,
                                   D3D11_SDK_VERSION, &dev, NULL, &ctx);
    if (FAILED(hr)) { off("no D3D11 device", hr); return 0; }
    gl_dev = DXOpenDevice(dev);   /* fails if OpenGL runs on another GPU than D3D11's default one */
    if (!gl_dev) { off("wglDXOpenDeviceNV failed", GetLastError()); return 0; }
    IDXGIDevice1 *dd = NULL; IDXGIAdapter *ad = NULL; IDXGIFactory2 *f2 = NULL; IDXGIFactory5 *f5 = NULL;
    hr = ID3D11Device_QueryInterface(dev, &IID_IDXGIDevice1, (void **)&dd);
    if (SUCCEEDED(hr)) { IDXGIDevice1_SetMaximumFrameLatency(dd, 1); hr = IDXGIDevice1_GetAdapter(dd, &ad); }
    if (SUCCEEDED(hr)) hr = IDXGIAdapter_GetParent(ad, &IID_IDXGIFactory2, (void **)&f2);
    if (SUCCEEDED(hr) && SUCCEEDED(IDXGIFactory2_QueryInterface(f2, &IID_IDXGIFactory5, (void **)&f5))) {
        BOOL t = FALSE;
        if (SUCCEEDED(IDXGIFactory5_CheckFeatureSupport(f5, DXGI_FEATURE_PRESENT_ALLOW_TEARING, &t, sizeof t))) tearing = t != 0;
        IDXGIFactory5_Release(f5);
    }
    const char *step = "no flip-model swap chain";
    if (SUCCEEDED(hr)) {
        DXGI_SWAP_CHAIN_DESC1 d; memset(&d, 0, sizeof d);
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count = 1;
        d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.BufferCount = 2;
        d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        d.Flags = tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
        hr = IDXGIFactory2_CreateSwapChainForHwnd(f2, (IUnknown *)dev, wnd, &d, NULL, NULL, &sc);
        /* the game does its own borderless Alt+Enter (gs_gl.c): DXGI must not switch to exclusive full screen */
        if (SUCCEEDED(hr)) { step = "MakeWindowAssociation"; hr = IDXGIFactory2_MakeWindowAssociation(f2, wnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES); }
    }
    if (f2) IDXGIFactory2_Release(f2);
    if (ad) IDXGIAdapter_Release(ad);
    if (dd) IDXGIDevice1_Release(dd);
    if (FAILED(hr)) { off(step, hr); return 0; }
    GenFramebuffers(1, &win_fbo); GenFramebuffers(1, &dx_fbo); GenRenderbuffers(1, &rb);
    glGenTextures(1, &win_tex);
    /* the first frame objects now: a driver that refuses the shared texture falls back at start-up */
    RECT cr; GetClientRect(wnd, &cr);
    if (cr.right > 0 && cr.bottom > 0 && !make(cr.right, cr.bottom)) return 0;
    __atomic_store_n(&on, 1, __ATOMIC_RELEASE);
    LOG("gs: presenting through DXGI flip model (variable refresh possible%s)\n", tearing ? ", tearing allowed with vsync off" : "");
    return 1;
}

unsigned dxp_begin(int w, int h) {
    have_frame = 0;
    if (!on || w <= 0 || h <= 0) return 0;
    if ((w != w_ || h != h_) && !make(w, h)) return 0;
    have_frame = 1;
    return win_fbo;
}

/* only after a dxp_begin that returned the FBO: no picture, no present (pace() in kernel.c keeps the time) */
int dxp_present(int interval) {
    if (!on || !have_frame) return 0;
    have_frame = 0;
    {   /* BMX2_DXP_FAIL=<n> (test): DXGI turns off at present n, as a failed Present would */
        static long fail_at = -1, n;
        if (fail_at < 0) { const char *e = getenv("BMX2_DXP_FAIL"); fail_at = e ? atol(e) : 0; }
        if (fail_at && ++n == fail_at) { off("BMX2_DXP_FAIL test", 0); return 0; }
    }
    if (!DXLockObjects(gl_dev, 1, &gl_obj)) { off("wglDXLockObjectsNV", GetLastError()); return 0; }
    BindFramebuffer(GL_READ_FRAMEBUFFER_, win_fbo);
    BindFramebuffer(GL_DRAW_FRAMEBUFFER_, dx_fbo);
    /* OpenGL rows run bottom-up, D3D rows top-down */
    BlitFramebuffer(0, 0, w_, h_, 0, h_, w_, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    BindFramebuffer(GL_FRAMEBUFFER_, 0);
    if (!unlock()) { off("wglDXUnlockObjectsNV", 0); return 0; }   /* unlock flushes OpenGL's work on tex */
    ID3D11Texture2D *bb = NULL;
    HRESULT hr = IDXGISwapChain1_GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&bb);
    if (FAILED(hr)) { off("GetBuffer", hr); return 0; }
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)bb, (ID3D11Resource *)tex);
    ID3D11Texture2D_Release(bb);
    hr = IDXGISwapChain1_Present(sc, interval, interval == 0 && tearing ? DXGI_PRESENT_ALLOW_TEARING : 0);
    if (hr == DXGI_STATUS_OCCLUDED) return 0;
    if (FAILED(hr)) { off("Present", hr); return 0; }
    return 1;
}
#endif
