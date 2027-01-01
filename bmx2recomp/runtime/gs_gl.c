/* GS back end on the GPU (OpenGL 3.3 core via WGL).
 *
 * - Each GS frame buffer the game draws to is a render target: an RGBA8
 *   texture + FBO of (FBW*64) x 1024 GS pixels at the internal scale. Z buffers
 *   are DEPTH32F textures keyed on ZBP; Z is written from the shader.
 * - Draws arrive as batches with one gs_draw_state; the fragment shader does
 *   texturing (texelFetch, GS wrap modes, bilinear by hand), TFX, fog, alpha
 *   test (two passes when AFAIL keeps something) and builds the GS blend
 *   (A-B)*C+D with dual-source blending.
 * - Local memory (gs_vram) stays the truth for everything not drawn on the
 *   GPU. Host uploads are mirrored into overlapping targets of the same
 *   layout; anything that reads memory a dirty target covers (texture decode,
 *   CLUT load, transfers) first downloads that target. Textures that are a
 *   target are sampled straight from it (copied first if it is also the one
 *   being drawn to).
 * - Decoded textures are cached on TEX0/CLUT/TEXA and a per-page write
 *   generation. */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include "dxpresent.h"
#elif defined(__ANDROID__)
/* Android: OpenGL ES 3.2, EGL on the app's surface; the shaders are the desktop ones with compile()'s prefix */
#include "plat.h"
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <android/native_window.h>
#else
/* Linux: SDL2 window + OpenGL 3.3 core context (GLX or EGL, SDL's choice); GL 1.1 from libGL */
#include "plat.h"
#define GL_GLEXT_LEGACY       /* no glext.h: the newer functions and constants are this file's own, as on Windows */
#include <GL/gl.h>
#include <SDL.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#define glActiveTexture gsgl_glActiveTexture   /* Mesa's gl.h declares this GL 1.3 function; ours is a loaded pointer */
#endif
#include <stdlib.h>
#include <stdio.h>
#include <stddef.h>
#include "rt.h"
#include "gs.h"
#include "config.h"
#ifdef __x86_64__
#include <x86intrin.h>
#else
static inline u64 __rdtsc(void) { u64 t; __asm__ volatile("mrs %0, cntvct_el0" : "=r"(t)); return t; }   /* the timing logs' clock */
#endif
#include <math.h>
#ifndef _WIN32
#define dxp_on() 0   /* the DXGI present (dxpresent.c) is Windows only */
#endif

#ifndef APIENTRY
#define APIENTRY
#endif
#ifdef __ANDROID__
#define GL_SRC1_COLOR 0x88F9
#define glClearDepth(d) glClearDepthf((GLfloat)(d))
/* only the two uses in this file: a pixel-pack read, and a debug check that ES cannot do */
static GLsizeiptr pack_bytes;
#define glMapBuffer(t, a) glMapBufferRange((t), 0, pack_bytes, GL_MAP_READ_BIT)
#define glGetTexImage(t, l, f, y, p) ((void)(p))
static PFNGLGETQUERYOBJECTUI64VEXTPROC glGetQueryObjectui64v_;   /* GS_FRAME_TIMES: EXT_disjoint_timer_query */
#define glGetQueryObjectui64v(q, n, p) glGetQueryObjectui64v_((q), (n), (GLuint64 *)(p))
#define GLF(X)
#else
typedef char GLchar;
typedef ptrdiff_t GLsizeiptr;
#define GL_RGBA32F 0x8814
#define GL_TEXTURE0 0x84C0
#define GL_VERTEX_SHADER 0x8B31
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_FRAMEBUFFER 0x8D40
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_RGBA8 0x8058
#define GL_DEPTH_COMPONENT32F 0x8CAC
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_FUNC_ADD 0x8006
#define GL_FUNC_SUBTRACT 0x800A
#define GL_FUNC_REVERSE_SUBTRACT 0x800B
#define GL_SRC1_COLOR 0x88F9
#define GL_ARRAY_BUFFER 0x8892
#define GL_PIXEL_PACK_BUFFER 0x88EB
#define GL_STREAM_READ 0x88E1
#define GL_READ_ONLY 0x88B8
#define GL_STREAM_DRAW 0x88E0
#define GL_DEPTH_COMPONENT 0x1902

#define GLF(X) \
    X(GLuint, glCreateShader, (GLenum)) \
    X(void, glShaderSource, (GLuint, GLsizei, const GLchar *const *, const GLint *)) \
    X(void, glCompileShader, (GLuint)) \
    X(void, glGetShaderiv, (GLuint, GLenum, GLint *)) \
    X(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *)) \
    X(GLuint, glCreateProgram, (void)) \
    X(void, glAttachShader, (GLuint, GLuint)) \
    X(void, glLinkProgram, (GLuint)) \
    X(void, glGetProgramiv, (GLuint, GLenum, GLint *)) \
    X(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *)) \
    X(void, glUseProgram, (GLuint)) \
    X(GLint, glGetUniformLocation, (GLuint, const GLchar *)) \
    X(void, glUniform1i, (GLint, GLint)) \
    X(void, glUniform1f, (GLint, GLfloat)) \
    X(void, glUniform2f, (GLint, GLfloat, GLfloat)) \
    X(void, glUniform3f, (GLint, GLfloat, GLfloat, GLfloat)) \
    X(void, glUniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat)) \
    X(void, glUniform2i, (GLint, GLint, GLint)) \
    X(void, glUniform4i, (GLint, GLint, GLint, GLint, GLint)) \
    X(void, glUniform4ui, (GLint, GLuint, GLuint, GLuint, GLuint)) \
    X(void, glGenVertexArrays, (GLsizei, GLuint *)) \
    X(void, glBindVertexArray, (GLuint)) \
    X(void, glGenBuffers, (GLsizei, GLuint *)) \
    X(void, glBindBuffer, (GLenum, GLuint)) \
    X(void, glBufferData, (GLenum, GLsizeiptr, const void *, GLenum)) \
    X(void *, glMapBuffer, (GLenum, GLenum)) \
    X(GLboolean, glUnmapBuffer, (GLenum)) \
    X(void, glDeleteBuffers, (GLsizei, const GLuint *)) \
    X(void, glBufferSubData, (GLenum, ptrdiff_t, GLsizeiptr, const void *)) \
    X(void, glVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *)) \
    X(void, glEnableVertexAttribArray, (GLuint)) \
    X(void, glDisableVertexAttribArray, (GLuint)) \
    X(void, glVertexAttrib4f, (GLuint, GLfloat, GLfloat, GLfloat, GLfloat)) \
    X(void, glGenFramebuffers, (GLsizei, GLuint *)) \
    X(void, glDeleteFramebuffers, (GLsizei, const GLuint *)) \
    X(void, glBindFramebuffer, (GLenum, GLuint)) \
    X(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) \
    X(GLenum, glCheckFramebufferStatus, (GLenum)) \
    X(void, glBlitFramebuffer, (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum)) \
    X(void, glDrawBuffers, (GLsizei, const GLenum *)) \
    X(void, glBlendEquationSeparate, (GLenum, GLenum)) \
    X(void, glBlendFuncSeparate, (GLenum, GLenum, GLenum, GLenum)) \
    X(void, glActiveTexture, (GLenum)) \
    X(void, glGenQueries, (GLsizei, GLuint *)) \
    X(void, glBeginQuery, (GLenum, GLuint)) \
    X(void, glEndQuery, (GLenum)) \
    X(void, glGetQueryObjectui64v, (GLuint, GLenum, unsigned long long *))
#define X(r, n, a) static r (APIENTRY *n) a;
GLF(X)
#undef X
#endif
/* 1: GL_EXT_shader_framebuffer_fetch, 2: GL_ARM_shader_framebuffer_fetch: the draw shader reads the
 * pixel it draws over and blends by itself (phone GPUs without dual-source blending; it also does
 * colour wrap and FBMSK bits, so wrap_begin/wrap_end are not used). 0: dual-source blending. */
static int g_fbfetch;

/* A laptop with two graphics chips runs a program on the integrated one unless
 * the program asks for the other. These exported variables are the drivers'
 * documented request for the dedicated chip (NVIDIA Optimus, AMD Switchable
 * Graphics); they change no system setting and do nothing with one chip. The
 * chip the context got is in the log line "gs: OpenGL ... (<renderer>)". */
#ifdef _WIN32
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
#endif

/* ---- window --------------------------------------------------------------- */
static int shown, S = 2;
static BOOL (WINAPI *swap_interval_fn)(int);
static int vsync_interval, frames_since_check;
static double swap_wait_ms;
static int ff_now;   /* fast-forward (kernel.c), as the present last read it; graphics thread only */
static u64 n_presents, n_present_gaps, n_present_gaps_late; static double present_gap_max;
static void choose_vsync(void);
#ifdef _WIN32
static HWND wnd;
static HDC dc;
static HGLRC glrc;
static int (WINAPI *get_interval_fn)(void);
static HWND helper;                 /* hidden window the context starts on while DXGI presents (gsgl_init); EE thread */
static volatile LONG helper_drop;   /* OpenGL left the helper: gsgl_pump (its thread) destroys it */
static volatile LONG gl_dead;       /* no way left to show the picture: gsgl_pump ends the game (code 5) */
static int no_ctx;                  /* graphics thread: not even the helper's context could be made current again */
static int force_gl;                /* gsgl_init's second try: SwapBuffers on a new game window */
extern volatile int gsgl_in_ring_wait;   /* gsthread.c: the EE thread takes sent messages while it waits for the GS stage */
static void wgl_or_dead(void);

/* FULL_* on the window's monitor (F11 or Alt+Enter: a window, and back to the last of the other two).
   With SwapBuffers Borderless is one row taller than the monitor (a driver may take a window of exactly the
   monitor's size for exclusive fullscreen); that row (the client's bottom one) gets no picture. The DXGI present
   (dxpresent.c) needs no extra row: its exact-size window gets independent flip */
static RECT saved_rect; static int is_full, last_full = FULL_ON, reapply;
static int extra_row;   /* 1 while the window may be borderless's height: set before growing, cleared after shrinking */
static int row_now;     /* the window has the row now (EE thread) */
static void set_fullscreen(HWND h, int on) {
    if (on < FULL_OFF || on >= FULL_N || (on == is_full && !reapply)) return;
    int row = on == FULL_BORDERLESS && !dxp_on();
    if (row) __atomic_store_n(&extra_row, 1, __ATOMIC_RELEASE);
    if (on) {
        if (!is_full) GetWindowRect(h, &saved_rect);
        MONITORINFO mi = { sizeof mi };
        GetMonitorInfoA(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
        SetWindowLongA(h, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(h, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top + row, SWP_FRAMECHANGED);
    } else {
        SetWindowLongA(h, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPos(h, NULL, saved_rect.left, saved_rect.top, saved_rect.right - saved_rect.left,
                     saved_rect.bottom - saved_rect.top, SWP_FRAMECHANGED | SWP_NOZORDER);
    }
    if (!row) __atomic_store_n(&extra_row, 0, __ATOMIC_RELEASE);
    row_now = row;
    __atomic_store_n(&is_full, on, __ATOMIC_RELEASE); if (on) last_full = on;
    LOG("gs: window mode: %s\n", ((const char *[]){ "windowed", "fullscreen", "borderless" })[on]);
}
static void toggle_fullscreen(HWND h) { set_fullscreen(h, is_full ? FULL_OFF : last_full); }
/* DXGI turned off while Borderless (exact size, no row): give it the SwapBuffers row back. EE thread only */
static volatile LONG refit;   /* set by the graphics thread (wgl_or_dead); gsgl_pump calls refit_borderless */
static void refit_borderless(HWND h) {
    if (is_full != FULL_BORDERLESS || row_now || dxp_on()) return;
    reapply = 1; set_fullscreen(h, FULL_BORDERLESS); reapply = 0;   /* same mode again, now with the row */
}
/* the client rows that show the picture (any thread): all but borderless's extra row; y0 = the first of them from
   the bottom (OpenGL). During a switch a window of the old height may lose its bottom row for a frame, never more */
static void picture_rows(int ch, int *y0, int *n) { int ex = __atomic_load_n(&extra_row, __ATOMIC_ACQUIRE) && ch > 1; *y0 = ex; *n = ch - ex; }

int menu_on_key(WPARAM vk, LPARAM l); int menu_save_pending(void);

/* BMX2_WATCH_PID=<pid>: the launcher's program (one-folder build), which RecompLauncher's Close Game ends. When that
 * process ends, close the window as its close button does (menu settings kept), and end the game if it is still
 * running WATCH_WAIT_MS later; before the window exists there is nothing to save, so the game just ends. Set up at
 * the very start of main (gsgl_watch_program), read once. */
#define WATCH_WAIT_MS 10000
static DWORD WINAPI watch_program(LPVOID p) {
    WaitForSingleObject((HANDLE)p, INFINITE);
    LOG("gs: the program that started the game has ended: closing the game\n");
    HWND w = *(HWND volatile *)&wnd;   /* one read: wnd is set once on the main thread (gsgl_init), never cleared */
    if (!w) { LOG("gs: no window yet: the game ends\n"); TerminateProcess(GetCurrentProcess(), 1); }
    PostMessageA(w, WM_CLOSE, 0, 0);
    Sleep(WATCH_WAIT_MS);
    LOG("gs: the game did not close within %d s: it was ended\n", WATCH_WAIT_MS / 1000);
    TerminateProcess(GetCurrentProcess(), 1);
    return 0;
}
static ULONGLONG created(HANDLE h) {
    FILETIME c, x, k, u;
    return GetProcessTimes(h, &c, &x, &k, &u) ? ((ULONGLONG)c.dwHighDateTime << 32) | c.dwLowDateTime : 0;
}
void gsgl_watch_program(void) {
    const char *e = getenv("BMX2_WATCH_PID");
    DWORD pid = e ? (DWORD)strtoul(e, NULL, 10) : 0;
    if (!pid) return;
    HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    DWORD err = h ? 0 : GetLastError();
    /* gone already (error 87), or the id now names a newer process: the program ended before the game started */
    ULONGLONG them = h ? created(h) : 0, us = created(GetCurrentProcess());
    if (err == ERROR_INVALID_PARAMETER || (them && us && them > us)) {
        LOG("gs: the program that started the game has already ended: the game ends\n");
        exit(1);
    }
    if (!h) { LOG("gs: cannot open process %lu (error %lu): not watched\n", (unsigned long)pid, (unsigned long)err); return; }
    HANDLE t = CreateThread(NULL, 0, watch_program, h, 0, NULL);
    if (t) CloseHandle(t); else CloseHandle(h);
}

int gsgl_screenshot_key_free(void); void gsgl_request_screenshot(void);   /* F12 screenshots, below */
void menu_on_mouse(int click, int x, int y, int w, int h);
static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_MOUSEMOVE || m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN) {   /* the in-game menu */
        RECT r; int y0, ph;
        if (GetClientRect(h, &r)) { picture_rows(r.bottom, &y0, &ph); menu_on_mouse(m == WM_LBUTTONDOWN ? 1 : m == WM_RBUTTONDOWN ? 2 : 0, (short)LOWORD(l), (short)HIWORD(l), r.right, ph); }
    }
    switch (m) {
    case WM_MOUSEACTIVATE: { extern volatile int g_menu_visible; if (g_menu_visible && LOWORD(l) == HTCLIENT) return MA_ACTIVATEANDEAT; break; }   /* the click that brings the window back chooses nothing */
    case WM_KEYDOWN:
        if (w == VK_F11) { toggle_fullscreen(h); return 0; }
        if (w == VK_F12 && gsgl_screenshot_key_free()) {   /* a held key does not repeat the shot */
            if (!(l & (1 << 30))) gsgl_request_screenshot();
            return 0;
        }
        if (menu_on_key(w, l)) return 0;   /* Esc opens the in-game menu; while open it takes the keys */
        break;
    case WM_SYSKEYDOWN: if (w == VK_RETURN && (l & (1 << 29))) { toggle_fullscreen(h); return 0; } break;
    /* Alt and F10 can be pad buttons (bmx2.ini keys): no system-menu mode, no mnemonic beeps; Alt+F4 still closes */
    case WM_SYSCOMMAND:
        if ((w & 0xfff0) == SC_KEYMENU) return 0;
        if (gl_dead) return 0;   /* the game is ending (gsgl_pump) */
        if (gsgl_in_ring_wait) {   /* move and size run a modal loop: never inside a wait for the GS stage, later instead */
            if (!PostMessageA(h, m, w, l)) LOG("gs: window command 0x%04x dropped (error %lu)\n", (unsigned)(w & 0xFFF0), GetLastError());
            return 0;
        }
        break;
    case WM_SYSCHAR: return 0;
    case WM_CLOSE: {
        extern volatile LONG g_crashing;   /* crash.c: a crash report is under way; it ends the game itself */
        if (g_crashing) return 0;
        LOG("gs: window closed\n"); menu_save_pending(); exit(0);   /* settings changed in an open menu are kept */
    }
    case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); return 0; }
    case WM_ERASEBKGND: return 1;
    }
    return DefWindowProcA(h, m, w, l);
}

/* Which monitor the window opens on (bmx2.ini monitor, gs_monitor_pick below):
 *   auto (the default): a 3440x1440 monitor, else any non-primary one, else the primary one;
 *   primary: the primary one;
 *   anything else: the first monitor whose own name (from the monitor, e.g. "AW3418DW") contains it,
 *   ignoring case; the primary one if none is connected.
 * One monitor: gsgl_init still fits the window into its work area. Windows' device names
 * (\\.\DISPLAYn) change between boots; the monitor's own name does not. */
static RECT mon_rect, prim_rect; static int mon_found, prim_found; static char mon_name[64], prim_name[64];

/* Present watchdog, log only: a present (SwapBuffers) that takes over 1 s is logged by a watcher
 * thread while it is still stuck, with what may explain it (window mode, monitor, idle time), and
 * again when it ends. It changes nothing in the game. Seen: rare freezes inside the AMD driver's
 * present. The graphics thread only stores numbers (no logging, no locks: it never waits on the
 * watcher); the watcher does all the logging, so its lines come in order.
 * pw_start: the present's start (QPC), 0 outside a present; pw_frame: the game's frame count when
 * it began (with the graphics threads on, the picture swapped can be a frame or two older).
 * pw_over counts presents that took over 1 s, counted by the graphics thread when one ends;
 * pw_end holds the latest of them as one 64-bit record: its number (16 bits), frame (24 bits) and
 * milliseconds (24 bits, capped), written in one store, so a line never mixes two. Window mode
 * and monitor are read when the line is written (the player could change them meanwhile). At a
 * normal exit, an "ended" line not yet written is lost; the count on the frames: line has it. */
static volatile LONGLONG pw_start, pw_end;
static volatile LONG pw_over;
static volatile u64 pw_frame;
static LONGLONG pw_freq;
static DWORD WINAPI present_watch(LPVOID p) {
    (void)p;
    LONGLONG logged = 0; unsigned ends_seen = 0;   /* record number 0: none yet */
    for (;;) {
        Sleep(250);
        LONGLONG s = InterlockedCompareExchange64(&pw_start, 0, 0);   /* an atomic read */
        if (s && s != logged) {
            LARGE_INTEGER now; QueryPerformanceCounter(&now);
            u64 fr = pw_frame;
            /* the same present still: pw_frame belongs to it (else the next present may have set it) */
            if (now.QuadPart - s >= pw_freq && InterlockedCompareExchange64(&pw_start, 0, 0) == s) {
                logged = s;
                SYSTEMTIME st; GetLocalTime(&st);
                HWND w = *(HWND volatile *)&wnd;
                int fm = __atomic_load_n(&is_full, __ATOMIC_ACQUIRE);
                const char *mode = !w ? "no window" : IsIconic(w) ? "minimized" : fm == FULL_BORDERLESS ? "borderless" : fm ? "fullscreen" : "windowed";
                MONITORINFOEXA mi; mi.cbSize = sizeof mi; mi.szDevice[0] = 0;
                if (w) GetMonitorInfoA(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), (MONITORINFO *)&mi);
                LASTINPUTINFO li = { sizeof li, 0 };
                double idle = GetLastInputInfo(&li) ? (GetTickCount() - li.dwTime) / 1000.0 : -1;
                LOG("gs: present stuck for over 1 s at %02u:%02u:%02u, frame %llu: %s on %s (started on %s), last input %.0f s ago\n",
                    st.wHour, st.wMinute, st.wSecond, (unsigned long long)fr, mode, mi.szDevice[0] ? mi.szDevice : "?",
                    mon_found ? mon_name : "the default monitor", idle);
            }
        }
        unsigned long long rec = (unsigned long long)InterlockedCompareExchange64(&pw_end, 0, 0);
        unsigned seq = (unsigned)(rec >> 48);
        if (seq != ends_seen) {   /* a new record; the numbers in between ended since the last check */
            SYSTEMTIME st; GetLocalTime(&st);
            LOG("gs: a present over 1 s ended by %02u:%02u:%02u: %.1f s, frame %lu%s\n", st.wHour, st.wMinute, st.wSecond,
                (double)(rec & 0xffffff) / 1000.0, (unsigned long)((rec >> 24) & 0xffffff),
                ((seq - ends_seen) & 0xffff) > 1 ? " (and others since the last line)" : "");
            ends_seen = seq;
        }
    }
    return 0;
}
static void present_watch_start(void) {
    LARGE_INTEGER f; QueryPerformanceFrequency(&f); pw_freq = f.QuadPart;
    HANDLE t = CreateThread(NULL, 64 << 10, present_watch, NULL, 0, NULL);
    if (t) CloseHandle(t);
}
/* the graphics thread, right around SwapBuffers */
static LONGLONG present_watch_begin(void) {
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    pw_frame = g_frame;
    InterlockedExchange64(&pw_start, t.QuadPart ? t.QuadPart : 1);   /* a full barrier: pw_frame is visible first */
    return t.QuadPart;
}
static void present_watch_end(LONGLONG t0) {
    InterlockedExchange64(&pw_start, 0);
    if (!pw_freq) return;
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    if (t.QuadPart - t0 >= pw_freq) {
        double ms = (double)(t.QuadPart - t0) * 1000.0 / (double)pw_freq;
        unsigned long long m = ms < 16777215.0 ? (unsigned long long)ms : 0xffffff;   /* 4.6 hours at most */
        unsigned long long n = (unsigned long long)(InterlockedIncrement(&pw_over) & 0xffff);   /* this record's number */
        InterlockedExchange64(&pw_end, (LONGLONG)((n << 48) | ((pw_frame & 0xffffff) << 24) | m));
    }
}
int gsgl_presents_over_1s(void) { return (int)InterlockedCompareExchange(&pw_over, 0, 0); }
typedef struct { char name[64], key[72]; char dev[32]; RECT work; int primary, w, h; } mon_t;
static mon_t mons[16]; static int nmons;
static void friendly_name(const char *dev, char *out, size_t n) {   /* the monitor's own name for \\.\DISPLAYn */
    out[0] = 0;
    static DISPLAYCONFIG_PATH_INFO paths[128]; static DISPLAYCONFIG_MODE_INFO modes[256];   /* start-up only, one thread */
    UINT32 np = 0, nm = 0; LONG rc = ERROR_INSUFFICIENT_BUFFER;
    for (int tries = 0; tries < 3 && rc == ERROR_INSUFFICIENT_BUFFER; tries++) {   /* a dock or a monitor changing meanwhile */
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS || !np || np > 128 || nm > 256) return;
        rc = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths, &nm, modes, NULL);
    }
    if (rc != ERROR_SUCCESS) return;
    for (UINT32 i = 0; i < np; i++) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME s = { 0 };
        s.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME; s.header.size = sizeof s;
        s.header.adapterId = paths[i].sourceInfo.adapterId; s.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&s.header) != ERROR_SUCCESS) continue;
        char sd[64]; WideCharToMultiByte(CP_UTF8, 0, s.viewGdiDeviceName, -1, sd, sizeof sd, NULL, NULL);
        if (_stricmp(sd, dev)) continue;
        DISPLAYCONFIG_TARGET_DEVICE_NAME t = { 0 };
        t.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME; t.header.size = sizeof t;
        t.header.adapterId = paths[i].targetInfo.adapterId; t.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&t.header) == ERROR_SUCCESS && t.monitorFriendlyDeviceName[0]) {
            char full[256];   /* the whole name (64 wide characters at most), then cut to fit, always ended */
            if (WideCharToMultiByte(CP_UTF8, 0, t.monitorFriendlyDeviceName, -1, full, sizeof full, NULL, NULL) > 0)
                snprintf(out, n, "%s", full);
        }
        return;
    }
}
static BOOL CALLBACK mon_cb(HMONITOR m, HDC d, LPRECT r, LPARAM p) {
    (void)d; (void)r; (void)p;
    MONITORINFOEXA mi; mi.cbSize = sizeof mi;
    if (!GetMonitorInfoA(m, (MONITORINFO *)&mi)) return TRUE;
    if (nmons >= 16) {   /* past the list: the primary one is still known */
        if (mi.dwFlags & MONITORINFOF_PRIMARY) { prim_rect = mi.rcWork; prim_found = 1; snprintf(prim_name, sizeof prim_name, "%s", mi.szDevice); }
        return TRUE;
    }
    mon_t *o = &mons[nmons++];
    snprintf(o->dev, sizeof o->dev, "%s", mi.szDevice);
    friendly_name(mi.szDevice, o->name, sizeof o->name);
    if (!o->name[0]) snprintf(o->name, sizeof o->name, "%s", mi.szDevice);   /* no name from the monitor */
    { void monitor_cut_name(char *); monitor_cut_name(o->name); }
    o->work = mi.rcWork; o->primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    o->w = mi.rcMonitor.right - mi.rcMonitor.left; o->h = mi.rcMonitor.bottom - mi.rcMonitor.top;
    if (o->primary) { prim_rect = mi.rcWork; prim_found = 1; snprintf(prim_name, sizeof prim_name, "%s", o->name); }
    return TRUE;
}
/* menu.c's Monitor row: the monitors found at start-up, by key (name, or "Name#k" for a repeated name) */
int gsgl_monitor_count(void) { return nmons; }
const char *gsgl_monitor_name(int i) { return i >= 0 && i < nmons ? mons[i].key : ""; }
/* menu.c's Copy log row: UTF-8 text onto the clipboard as Unicode text (EE thread, which owns the window); 1 = done */
int gsgl_clipboard_set(const char *utf8) {
    int wn = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    if (wn <= 0) return 0;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (size_t)wn * sizeof(wchar_t));
    if (!g) return 0;
    wchar_t *w = GlobalLock(g);
    if (!w) { GlobalFree(g); return 0; }
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, wn);
    GlobalUnlock(g);
    if (!OpenClipboard(wnd)) { GlobalFree(g); return 0; }
    int ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, g) != NULL;
    CloseClipboard();
    if (!ok) GlobalFree(g);   /* the clipboard owns it only once SetClipboardData took it */
    return ok;
}

/* menu.c: window state and settings it changes (EE thread, which owns the window) */
int gsgl_window_shown(void) { return wnd && shown; }
int gsgl_is_fullscreen(void) { return is_full; }
void gsgl_set_fullscreen(int on) { if (wnd && shown) set_fullscreen(wnd, on); }
static volatile int vsync_recheck;
void gsgl_recheck_vsync(void) { __atomic_store_n(&vsync_recheck, 1, __ATOMIC_RELEASE); }   /* menu thread: taken by an exchange at the present */
int gsgl_has_focus(void) { return wnd && shown && GetForegroundWindow() == wnd; }

void gsgl_pump(void) {
    MSG m;
    if (gl_dead) {   /* no picture can be shown any more: end as a closed window, with exit code 5 */
        extern volatile LONG g_crashing;
        if (!g_crashing) { LOG("gs: the game ends: no way left to show the picture\n"); menu_save_pending(); exit(5); }
    }
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); }
    if (InterlockedExchange(&refit, 0)) refit_borderless(wnd);
    if (helper && InterlockedExchange(&helper_drop, 0)) {
        if (DestroyWindow(helper)) helper = NULL;
        else LOG("gs: the hidden start-up window stays (error %lu)\n", GetLastError());
    }
}
static void client_size(int *w, int *h) { RECT cr; GetClientRect(wnd, &cr); *w = cr.right; *h = cr.bottom; }
void gsgl_client_size(int *w, int *h) { int y0; client_size(w, h); picture_rows(*h, &y0, h); }   /* menu.c, MENU_TEST: the picture's rows */
static void swap_now(void) { SwapBuffers(dc); }
#define GL_PROC(n) wglGetProcAddress(n)
#elif defined(__ANDROID__)
/* ---- surface on Android: EGL -------------------------------------------------- */
int menu_on_key(WPARAM vk, LPARAM l); int menu_save_pending(void);
ANativeWindow *g_android_window;   /* set by the app (android/app/jni.c) before the game starts */
int g_android_hz = 60;             /* the display's refresh rate, from the app */
static EGLDisplay egl_dpy; static EGLContext egl_ctx; static EGLSurface egl_surf, egl_pbuf; static EGLConfig egl_cfg;
static int is_full = 1;
static volatile int vsync_recheck;
/* The app's surface comes and goes (home button, screen off). The app hands each change
 * over with gsgl_android_surface; the thread that owns the context takes it at the start of
 * its next present (surf_service), drawing to a small off-screen surface while there is none.
 * The app waits for a lost surface to be let go: Android requires that before it returns. */
#include <pthread.h>
static pthread_mutex_t surf_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t surf_cond = PTHREAD_COND_INITIALIZER;
static ANativeWindow *surf_want;
static volatile unsigned surf_req, surf_ack;
static int egl_up;   /* egl_start done: presents serve the requests */
void gsgl_android_surface(ANativeWindow *w) {   /* the app's UI thread; w: a reference the game takes over, or NULL */
    pthread_mutex_lock(&surf_lock);
    if (surf_want) ANativeWindow_release(surf_want);   /* one not yet taken */
    surf_want = w;
    unsigned r = __atomic_add_fetch(&surf_req, 1, __ATOMIC_ACQ_REL);
    if (!w && egl_up) {
        struct timespec t; clock_gettime(CLOCK_REALTIME, &t); t.tv_sec += 2;
        while ((int)(__atomic_load_n(&surf_ack, __ATOMIC_ACQUIRE) - r) < 0)   /* a later request taken also covers this one */
            if (pthread_cond_timedwait(&surf_cond, &surf_lock, &t)) { LOG("gs: the surface went before the game let it go\n"); break; }
    }
    pthread_mutex_unlock(&surf_lock);
}
static void surf_service(void) {   /* the context's thread */
    unsigned r = __atomic_load_n(&surf_req, __ATOMIC_ACQUIRE);
    if (r == __atomic_load_n(&surf_ack, __ATOMIC_ACQUIRE)) return;
    pthread_mutex_lock(&surf_lock);   /* only to take the request: the EGL work runs outside the lock */
    r = surf_req;
    ANativeWindow *w = surf_want; surf_want = NULL;
    pthread_mutex_unlock(&surf_lock);
    eglMakeCurrent(egl_dpy, egl_pbuf, egl_pbuf, egl_ctx);
    if (egl_surf != egl_pbuf) eglDestroySurface(egl_dpy, egl_surf);
    egl_surf = egl_pbuf;
    if (g_android_window) ANativeWindow_release(g_android_window);
    g_android_window = w;
    if (w) {
        EGLSurface s = eglCreateWindowSurface(egl_dpy, egl_cfg, w, NULL);
        if (s && eglMakeCurrent(egl_dpy, s, s, egl_ctx)) egl_surf = s;
        else { LOG("gs: cannot draw on the new surface (EGL error %x)\n", eglGetError()); if (s) eglDestroySurface(egl_dpy, s); eglMakeCurrent(egl_dpy, egl_pbuf, egl_pbuf, egl_ctx); }
        __atomic_store_n(&vsync_interval, -1, __ATOMIC_RELEASE); __atomic_store_n(&vsync_recheck, 1, __ATOMIC_RELEASE);   /* the swap interval belongs to the surface */
    }
    LOG("gs: %s at frame %llu\n", egl_surf != egl_pbuf ? "drawing on the new surface" : "no surface: drawing off screen", (unsigned long long)g_frame);
    pthread_mutex_lock(&surf_lock);
    __atomic_store_n(&surf_ack, r, __ATOMIC_RELEASE);
    pthread_cond_broadcast(&surf_cond);
    pthread_mutex_unlock(&surf_lock);
}
/* the app is in the background: the EE thread waits here, at a vblank. Presents go on
 * only to take surface changes. Sound is paused by the app (spu2_android_pause). */
volatile int g_android_paused;
void plat_android_frame(void);   /* android/adpf.c: performance hints */
void gsgl_pump(void) {
    plat_android_frame();
    if (!g_android_paused) return;
    void pad_rumble_stop(void); void gs_present_again(void); extern int g_pace_restart;
    pad_rumble_stop();
    LOG("app: paused at frame %llu\n", (unsigned long long)g_frame);
    while (g_android_paused) {
        if (__atomic_load_n(&surf_req, __ATOMIC_ACQUIRE) != __atomic_load_n(&surf_ack, __ATOMIC_ACQUIRE)) gs_present_again();
        Sleep(20);
    }
    if (__atomic_load_n(&surf_req, __ATOMIC_ACQUIRE) != __atomic_load_n(&surf_ack, __ATOMIC_ACQUIRE)) gs_present_again();
    g_pace_restart = 1;   /* the pause is not a slow frame */
    LOG("app: resumed\n");
}
int gsgl_monitor_count(void) { return 0; }             /* Android: the phone's screen only */
const char *gsgl_monitor_name(int i) { (void)i; return ""; }
int gsgl_clipboard_set(const char *utf8) { (void)utf8; return 0; }   /* Android: the menu does not offer it */
int gsgl_window_shown(void) { return shown; }
int gsgl_is_fullscreen(void) { return is_full; }
void gsgl_set_fullscreen(int on) { (void)on; }
void gsgl_recheck_vsync(void) { __atomic_store_n(&vsync_recheck, 1, __ATOMIC_RELEASE); }   /* menu thread: taken by an exchange at the present */
int gsgl_has_focus(void) { return shown; }
static void client_size(int *w, int *h) { EGLint a = 0, b = 0; eglQuerySurface(egl_dpy, egl_surf, EGL_WIDTH, &a); eglQuerySurface(egl_dpy, egl_surf, EGL_HEIGHT, &b); *w = a; *h = b; }
static void picture_rows(int ch, int *y0, int *n) { *y0 = 0; *n = ch; }   /* the whole surface */
void gsgl_client_size(int *w, int *h) { client_size(w, h); }   /* menu.c, MENU_TEST */
static void swap_now(void) { if (egl_surf != egl_pbuf) eglSwapBuffers(egl_dpy, egl_surf); }
static BOOL egl_interval(int i) { return i <= 1 && eglSwapInterval(egl_dpy, i); }   /* EGL here quietly turns 2 into 1 */
static int has_ext(const char *name) {
    GLint n = 0; glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n; i++) if (!strcmp((const char *)glGetStringi(GL_EXTENSIONS, (GLuint)i), name)) return 1;
    return 0;
}
/* the app's surface, or (no window) a small off-screen one */
static int egl_start(void) {
    egl_dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!eglInitialize(egl_dpy, NULL, NULL)) { LOG("gs: no EGL (%x)\n", eglGetError()); return 0; }
    const EGLint ca[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, shown ? EGL_WINDOW_BIT | EGL_PBUFFER_BIT : EGL_PBUFFER_BIT,
                          EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE };
    const EGLint xa[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE };
    const EGLint pa[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE };
    EGLint n = 0;
    if (!eglChooseConfig(egl_dpy, ca, &egl_cfg, 1, &n) || n < 1) { LOG("gs: no EGL config (%x)\n", eglGetError()); return 0; }
    egl_pbuf = eglCreatePbufferSurface(egl_dpy, egl_cfg, pa);   /* also where it draws while the app has no surface */
    pthread_mutex_lock(&surf_lock);
    if (surf_req != surf_ack) {       /* the surface changed before the start: the newest one */
        if (g_android_window) ANativeWindow_release(g_android_window);
        g_android_window = surf_want; surf_want = NULL;
    }
    egl_surf = shown && g_android_window ? eglCreateWindowSurface(egl_dpy, egl_cfg, g_android_window, NULL) : egl_pbuf;
    surf_ack = surf_req; egl_up = 1;  /* a change after this is taken at a present */
    pthread_mutex_unlock(&surf_lock);
    egl_ctx = eglCreateContext(egl_dpy, egl_cfg, EGL_NO_CONTEXT, xa);
    if (!egl_pbuf || !egl_surf || !egl_ctx || !eglMakeCurrent(egl_dpy, egl_surf, egl_surf, egl_ctx)) { LOG("gs: no OpenGL ES 3.2 (EGL error %x)\n", eglGetError()); return 0; }
    const char *e = getenv("GS_FBFETCH");   /* debug: 0 dual-source blending, 1 EXT, 2 ARM */
    int ext = has_ext("GL_EXT_shader_framebuffer_fetch"), arm = has_ext("GL_ARM_shader_framebuffer_fetch");
    g_fbfetch = e && *e >= '0' && *e <= '2' ? *e - '0' : ext ? 1 : arm ? 2 : 0;
    /* dual-source blending also needs the float target wrap_begin blends into. Not tested on any phone. */
    if (!g_fbfetch && !(has_ext("GL_EXT_blend_func_extended") && has_ext("GL_EXT_float_blend") && has_ext("GL_EXT_color_buffer_float"))) {
        LOG("gs: this GPU has neither framebuffer fetch nor dual-source blending\n"); return 0;
    }
    glGetQueryObjectui64v_ = has_ext("GL_EXT_disjoint_timer_query") ? (PFNGLGETQUERYOBJECTUI64VEXTPROC)eglGetProcAddress("glGetQueryObjectui64vEXT") : NULL;
    LOG("gs: blending by %s\n", g_fbfetch == 1 ? "EXT framebuffer fetch" : g_fbfetch == 2 ? "ARM framebuffer fetch" : "dual-source blending");
    return 1;
}
#else
/* ---- window on Linux: SDL2 ------------------------------------------------------- */
static SDL_Window *win;
static SDL_GLContext glctx;
/* no_exclusive: exclusive fullscreen failed once; Fullscreen means Borderless until the next start */
static int is_full, last_full = FULL_ON, no_exclusive;
/* FULL_ON: SDL's exclusive fullscreen at the desktop's own mode; FULL_BORDERLESS: SDL's desktop fullscreen */
static void set_fullscreen(int on) {
    if (on == FULL_ON && no_exclusive) on = FULL_BORDERLESS;
    if (on < FULL_OFF || on >= FULL_N || on == is_full) return;
    SDL_DisplayMode desk;   /* without the desktop's mode SDL changes the monitor's mode to the window's size */
    if (on == FULL_ON) {
        SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "1");
        if (SDL_GetDesktopDisplayMode(SDL_GetWindowDisplayIndex(win), &desk) || SDL_SetWindowDisplayMode(win, &desk) ||
            SDL_SetWindowFullscreen(win, SDL_WINDOW_FULLSCREEN)) {   /* then Borderless, shown and saved as that */
            LOG("gs: no exclusive fullscreen (%s): borderless instead\n", SDL_GetError());
            on = FULL_BORDERLESS; no_exclusive = 1;
            if (on == is_full) { SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0"); return; }
        }
    }
    if (on != FULL_ON) {
        SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
        if (SDL_SetWindowFullscreen(win, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0)) { LOG("gs: could not change the window mode: %s\n", SDL_GetError()); return; }
    }
    is_full = on; if (on) last_full = on;
    LOG("gs: window mode: %s\n", ((const char *[]){ "windowed", "fullscreen", "borderless" })[on]);
}
int menu_on_key(WPARAM vk, LPARAM l); int menu_save_pending(void);
void menu_on_mouse(int click, int x, int y, int w, int h);
void plat_sdl_event(const SDL_Event *e); void plat_sdl_button(const SDL_Event *e);
int gsgl_screenshot_key_free(void); void gsgl_request_screenshot(void);   /* F12 screenshots, below */
#ifndef VK_F12
#define VK_F12 0x7B   /* plat_sdl.c maps F1..F12 from scancodes */
#endif
static int had_focus;           /* the window had the keyboard focus at the end of the last pump */
static Uint32 moves_from;       /* SDL_GetTicks, 0 = none: mouse moves before this come from the window moving, not the player */
void gsgl_pump(void) {
    SDL_Event e;
    /* a click in the pump where the focus comes or goes brings the window forward and chooses nothing */
    int focused = had_focus;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_QUIT: LOG("gs: window closed\n"); menu_save_pending(); exit(0);   /* settings changed in an open menu are kept */
        case SDL_KEYDOWN: {
            int vk = plat_vk_from_scancode(e.key.keysym.scancode);
            if (vk == VK_F11 || (vk == VK_RETURN && (e.key.keysym.mod & KMOD_ALT))) {   /* F11 or Alt+Enter */
                if (!e.key.repeat) set_fullscreen(is_full ? FULL_OFF : last_full);
                break;
            }
            if (vk == VK_F12 && gsgl_screenshot_key_free()) {   /* screenshot; a held key does not repeat it */
                if (!e.key.repeat) gsgl_request_screenshot();
                break;
            }
            if (vk) menu_on_key((WPARAM)vk, e.key.repeat ? (LPARAM)1 << 30 : 0);   /* Esc opens the in-game menu */
            break; }
        case SDL_MOUSEMOTION: case SDL_MOUSEBUTTONDOWN: {   /* the in-game menu */
            int down = e.type == SDL_MOUSEBUTTONDOWN, w, h; SDL_GetWindowSize(win, &w, &h);
            if (down && e.button.button != SDL_BUTTON_LEFT && e.button.button != SDL_BUTTON_RIGHT) break;
            if (down && !focused) break;
            if (!down && moves_from) { if ((Sint32)(SDL_GetTicks() - moves_from) < 0) break; moves_from = 0; }
            menu_on_mouse(!down ? 0 : e.button.button == SDL_BUTTON_LEFT ? 1 : 2, down ? e.button.x : e.motion.x, down ? e.button.y : e.motion.y, w, h);
            break; }
        case SDL_WINDOWEVENT:
            if (e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED || e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) focused = 0;
            /* the window moved or changed size (a mode switch): the cursor seems to move under a still mouse */
            if (e.window.event == SDL_WINDOWEVENT_MOVED || e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) moves_from = (SDL_GetTicks() + 200) | 1;
            break;
        case SDL_CONTROLLERDEVICEADDED: case SDL_CONTROLLERDEVICEREMOVED: plat_sdl_event(&e); break;
        case SDL_CONTROLLERBUTTONDOWN: case SDL_CONTROLLERBUTTONUP: plat_sdl_button(&e); break;   /* Steam's keys (menu.c) */
        }
    }
    had_focus = win && (SDL_GetWindowFlags(win) & SDL_WINDOW_INPUT_FOCUS);
}
/* Which monitor the window opens on: bmx2.ini monitor (auto, primary, or part of a monitor's name as SDL
 * reports it), chosen by config.c monitor_choose; SDL's display 0 is the primary one. One monitor:
 * gsgl_init still fits the window into its usable area. */
static SDL_Rect mon_rect; static int mon_found; static char mon_name[64];
typedef struct { char name[64], key[72]; SDL_Rect usable; int primary, w, h; } mon_t;
static mon_t mons[16]; static int nmons;
static void find_monitor(void) {
    int n = SDL_GetNumVideoDisplays();
    nmons = 0;
    for (int i = 0; i < n && nmons < 16; i++) {
        SDL_Rect b, u;
        if (SDL_GetDisplayBounds(i, &b) || SDL_GetDisplayUsableBounds(i, &u)) continue;
        mon_t *o = &mons[nmons++];
        snprintf(o->name, sizeof o->name, "%s", SDL_GetDisplayName(i) ? SDL_GetDisplayName(i) : "a display");
        { void monitor_cut_name(char *); monitor_cut_name(o->name); }
        o->usable = u; o->primary = i == 0; o->w = b.w; o->h = b.h;
    }
    const char *names[16]; int prim[16], wide[16], how = 0;
    for (int i = 0; i < nmons; i++) {
        names[i] = mons[i].name; prim[i] = mons[i].primary; wide[i] = mons[i].w == 3440 && mons[i].h == 1440; { void monitor_key(int, const char *const *, int, char *, size_t); monitor_key(i + 1, names, i, mons[i].key, sizeof mons[i].key); }
        LOG("gs: monitor %d: %s (%dx%d%s)\n", i + 1, mons[i].name, mons[i].w, mons[i].h, mons[i].primary ? ", primary" : "");
    }
    int monitor_choose(int, const char *const *, const int *, const int *, int, const char *, int *);
    int k = monitor_choose(nmons, names, prim, wide, 0, getenv("GS_PRIMARY_MONITOR") ? "primary" : g_cfg.monitor, &how);
    if (k >= 0) {
        mon_rect = mons[k].usable; mon_found = 1 + (how == 0 && wide[k]);
        snprintf(mon_name, sizeof mon_name, "%s", mons[k].name);
        if (how == 3) LOG("gs: monitor \"%s\" is not connected: the primary one is used\n", g_cfg.monitor);
    }
}
/* menu.c's Monitor row: the monitors found at start-up, by key (name, or "Name#k" for a repeated name) */
int gsgl_monitor_count(void) { return nmons; }
const char *gsgl_monitor_name(int i) { return i >= 0 && i < nmons ? mons[i].key : ""; }
/* menu.c's Copy log row: UTF-8 text onto the clipboard (SDL, the window's thread); 1 = done */
int gsgl_clipboard_set(const char *utf8) { return SDL_SetClipboardText(utf8) == 0; }
int gsgl_window_shown(void) { return win && shown; }
int gsgl_is_fullscreen(void) { return is_full; }
void gsgl_set_fullscreen(int on) { if (win && shown) set_fullscreen(on); }
static volatile int vsync_recheck;
void gsgl_recheck_vsync(void) { __atomic_store_n(&vsync_recheck, 1, __ATOMIC_RELEASE); }   /* menu thread: taken by an exchange at the present */
int gsgl_has_focus(void) { return win && shown && (SDL_GetWindowFlags(win) & SDL_WINDOW_INPUT_FOCUS); }
static void client_size(int *w, int *h) { SDL_GL_GetDrawableSize(win, w, h); }
static void picture_rows(int ch, int *y0, int *n) { *y0 = 0; *n = ch; }   /* the whole window */
void gsgl_client_size(int *w, int *h) { client_size(w, h); }   /* menu.c, MENU_TEST */
static void swap_now(void) { SDL_GL_SwapWindow(win); }
static BOOL sdl_swap_interval(int i) { return SDL_GL_SetSwapInterval(i) == 0; }

/* No display and no window: EGL straight on the GPU (Mesa's surfaceless platform,
 * else the default display), no surface; presents end before the swap (!shown). */
static EGLDisplay egl_dpy; static EGLContext egl_ctx;
static int egl_headless_init(void) {
    PFNEGLGETPLATFORMDISPLAYEXTPROC get_platform = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    if (get_platform) egl_dpy = get_platform(0x31DD /* EGL_PLATFORM_SURFACELESS_MESA */, EGL_DEFAULT_DISPLAY, NULL);
    if (!egl_dpy || !eglInitialize(egl_dpy, NULL, NULL)) {
        egl_dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (!egl_dpy || !eglInitialize(egl_dpy, NULL, NULL)) { LOG("gs: no display and no EGL device for a window-less run\n"); return 0; }
    }
    /* surface type 0: any config (the default asks for window configs, which surfaceless has none of) */
    static const EGLint cfg_attrs[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_SURFACE_TYPE, 0, EGL_NONE };
    static const EGLint ctx_attrs[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3,
                                        EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
    EGLConfig cfg = (EGLConfig)0; EGLint n = 0;   /* no config at all: EGL_KHR_no_config_context */
    if (!eglChooseConfig(egl_dpy, cfg_attrs, &cfg, 1, &n) || n < 1) cfg = (EGLConfig)0;
    if (!eglBindAPI(EGL_OPENGL_API) ||
        !(egl_ctx = eglCreateContext(egl_dpy, cfg, EGL_NO_CONTEXT, ctx_attrs)) ||
        !eglMakeCurrent(egl_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, egl_ctx)) {
        LOG("gs: no EGL OpenGL 3.3 context without a surface (EGL error %x)\n", eglGetError()); return 0;
    }
    return 1;
}
static void *gl_proc(const char *n) { return egl_ctx ? (void *)eglGetProcAddress(n) : SDL_GL_GetProcAddress(n); }
#define GL_PROC(n) gl_proc(n)
#endif

/* ---- GL objects -------------------------------------------------------------- */
static GLuint prog, cprog, vao, vbo;
static GLuint uvr_vbo;   /* attribute 4: each triangle's texel range (sprite_edges), same vertex index as vbo */
static struct {
    GLint rtsize, half, yoff, tex, tme, fst, tfx, tcc, linear, rt24, aem, tsize, tmap, wrap, region, ta0;
    GLint atst, aref, afail_pass, fge, fogcol, abe, csel, pabe, fba, abd, sgn, fix;
    GLint mip[7], mxl, mmin, lcm, mipl, mipk, mipmin;
    GLint beq, cwrap, fbmask;   /* framebuffer fetch only */
    GLint film, filmon, filmsz, filmth;   /* a movie picture drawn sharp (film.c): its texture on unit 7, size, thresholds */
} U;
static GLint cu_dst, cu_src, cu_tex, cu_alpha1;

static const char *vs_src =
    "#version 330 core\n"
    "layout(location=0) in vec3 a_pos;\n"
    "layout(location=1) in vec4 a_col;\n"
    "layout(location=2) in vec3 a_tex;\n"
    "layout(location=3) in float a_fog;\n"
    "layout(location=4) in vec4 a_uvr;\n"
    "uniform vec2 u_rtsize; uniform float u_half; uniform float u_yoff;\n"
    "noperspective out vec4 v_col; noperspective out vec3 v_tex; noperspective out float v_fog; noperspective out float v_z;\n"
    "flat out vec4 v_uvr;\n"
    "void main() {\n"
    "  vec2 p = vec2(a_pos.x + u_half, a_pos.y + u_yoff + u_half) / u_rtsize * 2.0 - 1.0;\n"
    "  gl_Position = vec4(p, 0.0, 1.0);\n"
    "  v_col = a_col; v_tex = a_tex; v_fog = a_fog; v_z = a_pos.z; v_uvr = a_uvr;\n"
    "}\n";

static const char *fs_src =
    "#version 330 core\n"
    "noperspective in vec4 v_col; noperspective in vec3 v_tex; noperspective in float v_fog; noperspective in float v_z;\n"
    "flat in vec4 v_uvr;\n"
    "#if FBFETCH == 1\n"
    "layout(location=0) inout vec4 o_col; vec4 o_fac;\n"
    "#elif FBFETCH == 2\n"
    "layout(location=0) out vec4 o_col; vec4 o_fac;\n"
    "#else\n"
    "layout(location=0, index=0) out vec4 o_col;\n"
    "layout(location=0, index=1) out vec4 o_fac;\n"
    "#endif\n"
    "#if FBFETCH\n"
    "uniform int u_beq, u_cwrap; uniform ivec4 u_fbmask;\n"
    "#endif\n"
    "uniform sampler2D u_tex, u_mip1, u_mip2, u_mip3, u_mip4, u_mip5, u_mip6, u_film; uniform int u_filmon; uniform vec2 u_filmsz, u_filmth;\n"
    "uniform int u_mxl, u_mmin, u_lcm, u_mipl; uniform float u_mipk, u_mipmin;\n"
    "uniform int u_tme, u_fst, u_tfx, u_tcc, u_linear, u_rt24, u_aem;\n"
    "uniform vec2 u_tsize; uniform vec4 u_tmap; uniform ivec2 u_wrap; uniform ivec4 u_region; uniform float u_ta0;\n"
    "uniform int u_atst, u_aref, u_afail_pass, u_fge; uniform vec3 u_fogcol;\n"
    "uniform int u_abe, u_csel, u_pabe, u_fba; uniform ivec4 u_abd; uniform ivec2 u_sgn; uniform float u_fix;\n"
    "int wrapc(int c, int m, int mn, int mx, int sz) {\n"
    "  if (m == 0) return c & (sz - 1);\n"
    "  if (m == 1) return clamp(c, 0, sz - 1);\n"
    "  if (m == 2) return clamp(c, mn, mx);\n"
    "  return (c & mn) | mx;\n"
    "}\n"
    "vec4 fetchl(int l, ivec2 c) {\n"
    "  ivec2 sz = max(ivec2(u_tsize) >> l, ivec2(1));\n"
    "  ivec4 rg = u_region >> l;\n"   /* level l: the region (clamp bounds, or REGION_REPEAT mask/fix) scales with
                                         the level; an unscaled mask (e.g. 127 on a 64-texel level) read past the level: black far carts */
    "  c.x = wrapc(c.x, u_wrap.x, rg.x, rg.y, sz.x);\n"
    "  c.y = wrapc(c.y, u_wrap.y, rg.z, rg.w, sz.y);\n"
    "  vec4 t;\n"
    "  if (l == 0) t = texelFetch(u_tex, ivec2(vec2(c) * u_tmap.xy + u_tmap.zw), 0);\n"
    "  else if (l == 1) t = texelFetch(u_mip1, c, 0); else if (l == 2) t = texelFetch(u_mip2, c, 0);\n"
    "  else if (l == 3) t = texelFetch(u_mip3, c, 0); else if (l == 4) t = texelFetch(u_mip4, c, 0);\n"
    "  else if (l == 5) t = texelFetch(u_mip5, c, 0); else t = texelFetch(u_mip6, c, 0);\n"
    "  t = floor(t * 255.0 + 0.5);\n"
    "  if (u_rt24 == 1 && l == 0) t.a = (u_aem == 1 && t.r + t.g + t.b == 0.0) ? 0.0 : u_ta0;\n"
    "  return t;\n"
    "}\n"
    "vec4 fetch(ivec2 c) { return fetchl(0, c); }\n"
    "vec4 samplel(int l, vec2 uv0, bool lin) {\n"
    "  vec2 uv = uv0 / float(1 << l);\n"
    "  if (!lin) return fetchl(l, ivec2(floor(uv)));\n"
    "  vec2 p = uv - 0.5; ivec2 i = ivec2(floor(p)); vec2 f = p - floor(p);\n"
    "  return floor(mix(mix(fetchl(l, i), fetchl(l, i + ivec2(1, 0)), f.x), mix(fetchl(l, i + ivec2(0, 1)), fetchl(l, i + ivec2(1, 1)), f.x), f.y));\n"
    "}\n"
    /* film.c: the movie picture (Y, Cb, Cr) enlarged by Catmull-Rom at this pixel, then the IPU's colours and alpha */
    "vec4 cr4(float f) { float f2 = f * f, f3 = f2 * f;\n"
    "  return vec4(-0.5 * f3 + f2 - 0.5 * f, 1.5 * f3 - 2.5 * f2 + 1.0, -1.5 * f3 + 2.0 * f2 + 0.5 * f, 0.5 * f3 - 0.5 * f2); }\n"
    "vec4 film(vec2 uv) {\n"
    "  vec2 p = uv - 0.5; vec2 b = floor(p); vec4 wx = cr4(p.x - b.x), wy = cr4(p.y - b.y);\n"
    "  ivec2 mx = ivec2(u_filmsz) - 1; vec3 s = vec3(0.0);\n"
    "  for (int j = 0; j < 4; j++) { vec3 r = vec3(0.0);\n"
    "    for (int i = 0; i < 4; i++) { ivec2 c = ivec2(b) + ivec2(i - 1, j - 1);\n"   /* REPEAT: the taps wrap too */
    "      c = ivec2(u_wrap.x == 0 ? (c.x + 4 * (mx.x + 1)) % (mx.x + 1) : clamp(c.x, 0, mx.x),\n"   /* c >= -2: % of a positive */
    "                u_wrap.y == 0 ? (c.y + 4 * (mx.y + 1)) % (mx.y + 1) : clamp(c.y, 0, mx.y));\n"
    "      r += wx[i] * texelFetch(u_film, c, 0).rgb; }\n"
    "    s += wy[j] * r; }\n"
    "  s = s * 255.0 - vec3(16.0, 128.0, 128.0);\n"
    "  vec3 c = clamp(floor((vec3(298.0 * s.x + 409.0 * s.z, 298.0 * s.x - 100.0 * s.y - 208.0 * s.z, 298.0 * s.x + 516.0 * s.y) + 128.0) / 256.0 + 1e-4), 0.0, 255.0);\n"   /* + 1e-4: a whole number stays whole */
    "  if (all(lessThan(c, vec3(u_filmth.x)))) return vec4(0.0);\n"
    "  return vec4(c, all(lessThan(c, vec3(u_filmth.y))) ? 64.0 : 128.0);\n"
    "}\n"
    "bool atest(float a) {\n"
    "  int ia = int(a);\n"
    "  if (u_atst == 0) return false; if (u_atst == 1) return true;\n"
    "  if (u_atst == 2) return ia < u_aref; if (u_atst == 3) return ia <= u_aref;\n"
    "  if (u_atst == 4) return ia == u_aref; if (u_atst == 5) return ia >= u_aref;\n"
    "  if (u_atst == 6) return ia > u_aref; return ia != u_aref;\n"
    "}\n"
    "void main() {\n"
    "#if FBFETCH == 1\n"
    "  vec4 dst = o_col;\n"
    "#elif FBFETCH == 2\n"
    "  vec4 dst = gl_LastFragColorARM;\n"
    "#endif\n"
    "  vec4 col = floor(v_col);\n"
    "  if (u_tme == 1) {\n"
    "    vec2 uv = u_fst == 1 ? v_tex.xy : v_tex.xy / v_tex.z * u_tsize;\n"
    /* above 1x, a flat sprite's edge pixels fall between texels: keep the sample inside its own texels
       (at 1x they land on texel centres and the filter never reaches the wrapped neighbour) */
    "    if (v_uvr.x <= v_uvr.z) uv = clamp(uv, v_uvr.xy, v_uvr.zw);\n"
    "    vec4 t;\n"
    "    float lod = u_lcm == 1 ? u_mipk : log2(1.0 / max(abs(u_fst == 1 ? 1.0 : v_tex.z), 1e-30)) * float(1 << u_mipl) + u_mipk;\n"
    "    if (u_mxl > 0) lod = max(lod, u_mipmin);\n"
    "    vec2 fuv = vec2(u_wrap.x == 0 ? mod(uv.x, u_tsize.x) : uv.x, u_wrap.y == 0 ? mod(uv.y, u_tsize.y) : uv.y);\n"   /* REPEAT */
    "    if (u_filmon == 1 && fuv.x < u_filmsz.x && fuv.y < u_filmsz.y) t = film(fuv);\n"   /* film.c: the movie, enlarged sharp */
    "    else if (u_mxl == 0 || lod <= 0.0) t = samplel(0, uv, u_linear == 1);\n"
    "    else {\n"
    "      bool inlin = u_mmin == 4 || u_mmin == 5, between = u_mmin == 3 || u_mmin == 5;\n"
    "      lod = min(lod, float(u_mxl));\n"
    "      if (between) {\n"
    "        int l0 = int(floor(lod)); int l1 = min(l0 + 1, u_mxl); float f = lod - floor(lod);\n"
    "        t = floor(mix(samplel(l0, uv, inlin), samplel(l1, uv, inlin), f));\n"
    "      } else t = samplel(min(int(floor(lod + 0.5)), u_mxl), uv, inlin);\n"
    "    }\n"
    "    vec4 r;\n"
    "    if (u_tfx == 0) { r.rgb = floor(t.rgb * col.rgb / 128.0); r.a = u_tcc == 1 ? floor(t.a * col.a / 128.0) : col.a; }\n"
    "    else if (u_tfx == 1) { r.rgb = t.rgb; r.a = u_tcc == 1 ? t.a : col.a; }\n"
    "    else { r.rgb = floor(t.rgb * col.rgb / 128.0) + col.a; r.a = u_tcc == 1 ? (u_tfx == 2 ? t.a + col.a : t.a) : col.a; }\n"
    "    col = min(r, vec4(255.0));\n"
    "  }\n"
    "  if (u_fge == 1) { float f = floor(v_fog * 255.0 + 0.5); col.rgb = floor((col.rgb * f + u_fogcol * (255.0 - f)) / 256.0); }\n"
    "  bool pass = atest(col.a);\n"
    "  if (u_afail_pass == 0 && !pass) discard;\n"
    "  if (u_afail_pass == 1 && pass) discard;\n"
    "  float aout = (u_fba == 1 && col.a < 128.0) ? col.a + 128.0 : col.a;\n"
    "  if (u_abe == 1 && !(u_pabe == 1 && col.a < 128.0)) {\n"
    "    float f = u_csel == 0 ? col.a / 128.0 : (u_csel == 2 ? u_fix / 128.0 : 1.0);\n"
    "    float ks = float(u_abd.x) * f + float(u_abd.y);\n"
    "    float kd = float(u_abd.z) * f + float(u_abd.w);\n"
    "    if (u_sgn.x == 1) ks = -ks;\n"
    "    if (u_sgn.y == 1) kd = -kd;\n"
    "    o_col = vec4(col.rgb * max(ks, 0.0) / 255.0, aout / 255.0);\n"
    "    o_fac = vec4(vec3(max(kd, 0.0)), 0.0);\n"
    "  } else { o_col = vec4(col.rgb / 255.0, aout / 255.0); o_fac = vec4(0.0); }\n"
    "#if FBFETCH\n"     /* what fixed-function blending, the wrap pass and FBMSK do elsewhere */
    "  vec4 res = o_col;\n"
    "  if (u_abe == 1) {\n"
    "    vec3 sc = u_cwrap == 1 ? res.rgb : min(res.rgb, vec3(1.0)), dc = dst.rgb * min(o_fac.rgb, vec3(1.0));\n"
    "    res.rgb = u_beq == 0 ? sc + dc : u_beq == 1 ? dc - sc : sc - dc;\n"
    "  }\n"
    "  vec4 px = floor(res * 255.0 + 0.5);\n"
    "  if (u_cwrap == 1) px.rgb = mod(px.rgb, 256.0);\n"
    "  px = clamp(px, 0.0, 255.0);\n"
    "  if (u_fbmask != ivec4(0)) px = vec4((ivec4(px) & ~u_fbmask) | (ivec4(dst * 255.0 + 0.5) & u_fbmask));\n"
    "  o_col = px / 255.0;\n"
    "#endif\n"
    "  gl_FragDepth = v_z;\n"
    "}\n";

static const char *cvs_src =
    "#version 330 core\n"
    "uniform vec4 u_dst; uniform vec4 u_src; out vec2 v_uv;\n"
    "void main() {\n"
    "  vec2 c = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));\n"
    "  gl_Position = vec4(mix(u_dst.xy, u_dst.zw, c), 0.0, 1.0);\n"
    "  v_uv = mix(u_src.xy, u_src.zw, c);\n"
    "}\n";
static const char *cfs_src =
    "#version 330 core\n"
    "uniform sampler2D u_tex; uniform int u_alpha1; in vec2 v_uv; out vec4 o;\n"
    "void main() { o = texture(u_tex, v_uv); if (u_alpha1 == 1) o.a = 1.0; }\n";

static GLuint compile(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
#ifdef __ANDROID__
    /* the desktop source after its #version line, under an ES one. noperspective: every vertex has w = 1 */
    static const char *const pre[3] = {
        "#version 320 es\n#extension GL_EXT_blend_func_extended : enable\n",
        "#version 320 es\n#extension GL_EXT_shader_framebuffer_fetch : require\n",
        "#version 320 es\n#extension GL_ARM_shader_framebuffer_fetch : require\n" };
    char def[160];
    snprintf(def, sizeof def, "precision highp float; precision highp int; precision highp sampler2D;\n#define noperspective\n#define FBFETCH %d\n", g_fbfetch);
    const char *part[3] = { type == GL_FRAGMENT_SHADER ? pre[g_fbfetch] : "#version 320 es\n", def, strchr(src, '\n') + 1 };
    glShaderSource(s, 3, part, NULL);
#else
    const char *part[2] = { "#version 330 core\n#define FBFETCH 0\n", strchr(src, '\n') + 1 };
    glShaderSource(s, 2, part, NULL);
#endif
    glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[2048]; glGetShaderInfoLog(s, sizeof log, NULL, log); LOG("gs: shader error:\n%s\n", log); return 0; }
    return s;
}
static GLuint link_prog(const char *vs, const char *fs) {
    GLuint v = compile(GL_VERTEX_SHADER, vs), f = compile(GL_FRAGMENT_SHADER, fs);
    if (!v || !f) return 0;
    GLuint p = glCreateProgram();
    glAttachShader(p, v); glAttachShader(p, f); glLinkProgram(p);
    GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { char log[2048]; glGetProgramInfoLog(p, sizeof log, NULL, log); LOG("gs: link error:\n%s\n", log); return 0; }
    return p;
}

static GLuint new_tex(int w, int h, GLenum ifmt, GLenum fmt, GLenum type) {
    GLuint t; glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, ifmt, w, h, 0, fmt, type, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

static void scale_fallback(void);   /* below: a GPU allocation failed, the next present drops to a lower scale */
static int oom_test;                /* GS_OOM_TEST=<scale> (read at start): making or growing a target fails at that scale or above */
/* new_tex, or 0 when the GPU could not make it (out of graphics memory) */
static GLuint new_tex_try(int w, int h, GLenum ifmt, GLenum fmt, GLenum type, int hook) {
    for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; i++) {}   /* earlier errors are not this one's */
    GLuint t = new_tex(w, h, ifmt, fmt, type);
    if (glGetError() == GL_NO_ERROR && !(hook && oom_test && S >= oom_test)) return t;
    glDeleteTextures(1, &t);
    return 0;
}
/* render targets (GS_OOM_TEST makes these fail) */
static GLuint new_tex_checked(int w, int h, GLenum ifmt, GLenum fmt, GLenum type) { return new_tex_try(w, h, ifmt, fmt, type, 1); }

/* a scratch RGBA texture at least w x h, for uploads and the display fallback */
static GLuint stage_tex; static int stage_w, stage_h;
static void stage_ensure(int w, int h) {
    if (w <= stage_w && h <= stage_h) return;
    if (stage_tex) glDeleteTextures(1, &stage_tex);
    stage_w = w > stage_w ? w : stage_w; stage_h = h > stage_h ? h : stage_h;
    stage_tex = new_tex(stage_w, stage_h, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);
}
/* a 1x FBO for reading targets back */
static GLuint rd_tex, rd_fbo; static int rd_w, rd_h;
/* 0 when the GPU could not make it (out of graphics memory): no size is kept then, so the next call tries again */
static int rd_ensure(int w, int h) {
    if (rd_tex && w <= rd_w && h <= rd_h) return 1;
    if (rd_tex) glDeleteTextures(1, &rd_tex);
    if (!rd_fbo) glGenFramebuffers(1, &rd_fbo);
    if (!rd_fbo) { rd_w = rd_h = 0; return 0; }   /* never framebuffer 0: that is the window */
    int nw = w > rd_w ? w : rd_w, nh = h > rd_h ? h : rd_h;
    rd_tex = new_tex_try(nw, nh, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 0);
    if (rd_tex) {
        glBindFramebuffer(GL_FRAMEBUFFER, rd_fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rd_tex, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
            glDeleteTextures(1, &rd_tex); rd_tex = 0;
        }
    }
    if (!rd_tex) { rd_w = rd_h = 0; return 0; }
    rd_w = nw; rd_h = nh;
    return 1;
}

/* ---- page generations (texture cache invalidation) ------------------------ */
static u32 page_gen[512];
static void bump_blocks(u32 b0, u32 b1) {
    for (u32 p = b0 >> 5; p <= (b1 >> 5) && p < (b0 >> 5) + 512; p++) page_gen[p & 511]++;
}
static u32 gen_of(u32 b0, u32 b1) {
    u32 g = 0;
    for (u32 p = b0 >> 5; p <= (b1 >> 5) && p < (b0 >> 5) + 512; p++) g += page_gen[p & 511] * (p + 1);
    return g;
}

u32 gsgl_vram_gen(u32 b0, u32 b1) { return gen_of(b0, b1); }   /* gs.c CLUT cache */

/* ---- render targets ---------------------------------------------------------- */
#define TH 1024          /* the most GS rows a target can hold */
#define NT 32
#define SMAX 8           /* the highest internal resolution (also capped by the GPU's texture size) */
typedef struct {
    int used;
    u32 fbp, fbw, psm, w, hmax;
    u32 ah;                  /* GS rows the texture holds (>= hmax; grows by doubling up to TH) */
    GLuint tex, fbo;
    int dirty;
    u32 clean;               /* page rows already written back since the last draw */
    u64 synced_frame; u32 synced_rows;   /* rows written back for textures this frame (sync_for_texture) */
    u32 want_rows;                       /* page rows textures read this frame: captured at present */
    struct { GLuint pbo; u32 rows, y0, h, bytes; int pending; u64 frame; } cap[2];   /* async captures (sync_for_texture) */
    GLuint ztex; u32 zbp;    /* depth attached now */
} target;
static target tg[NT];
typedef struct { int used; u32 zbp, w, h; GLuint tex; } ztarget;   /* h: GS rows held */
static ztarget zt[16];
/* Textures hold only the rows in use: at 8x a full 1024-row target was 8192 pixels tall
   (168 MB for a 640-wide one, and the float wrap copy four times that) */
static u32 alloc_rows(u32 rows) { u32 a = 256; while (a < rows && a < TH) a <<= 1; return a; }

static int compat(u32 a, u32 b) {
    if ((a == PSMCT32 || a == PSMCT24) && (b == PSMCT32 || b == PSMCT24)) return 1;
    return a == b;
}
static int is_color_psm(u32 p) { return p == PSMCT32 || p == PSMCT24 || p == PSMCT16 || p == PSMCT16S; }
static u32 ppr_of(u32 fbw) { return fbw ? fbw : 1; }
static u32 page_h(u32 psm) { u32 pw, ph; gs_page_dims(psm, &pw, &ph); return ph; }
static void t_range(const target *t, u32 *b0, u32 *b1) {
    gs_rect_blocks(t->psm, t->fbp, t->fbw, 0, 0, t->w, t->hmax ? t->hmax : 1, b0, b1);
}
static int overlaps(const target *t, u32 b0, u32 b1) {
    if (!t->hmax) return 0;
    u32 t0, t1; t_range(t, &t0, &t1);
    return !(b1 < t0 || b0 > t1);
}

/* Find a target of the same layout that contains base bp at a page-row offset. */
static target *find_target(u32 bp, u32 bw, u32 psm, u32 *yoff) {
    for (int i = 0; i < NT; i++) {
        target *t = &tg[i];
        if (!t->used || t->fbw != bw || !compat(t->psm, psm)) continue;
        if (bp == t->fbp) { *yoff = 0; return t; }
        u32 row = 32 * ppr_of(bw);
        if (bp > t->fbp && (bp - t->fbp) % row == 0) {
            u32 y = (bp - t->fbp) / row * page_h(psm);
            if (y < t->hmax) { *yoff = y; return t; }
        }
    }
    return 0;
}

static void use_fbo(GLuint fbo, int w, int h) {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, w, h);
}

/* draw rgba pixels (w x h, rows top-down = GS order) into target rows at x, y */
static void blit_rgba(target *t, u32 x, u32 y, u32 w, u32 h, const u32 *pix) {
    stage_ensure(w, h);
    glBindTexture(GL_TEXTURE_2D, stage_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pix);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    use_fbo(t->fbo, t->w * S, t->ah * S);
    glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_SCISSOR_TEST);
    glColorMask(1, 1, 1, 1);
    glUseProgram(cprog);
    glUniform4f(cu_dst, (float)x / t->w * 2 - 1, (float)y / t->ah * 2 - 1, (float)(x + w) / t->w * 2 - 1, (float)(y + h) / t->ah * 2 - 1);
    glUniform4f(cu_src, 0, 0, (float)w / stage_w, (float)h / stage_h);
    glUniform1i(cu_alpha1, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

/* local memory (target layout) -> RGBA8 for the rows [y0, y1) */
static void target_upload(target *t, u32 x0, u32 y0, u32 w, u32 h) {
    if (y0 >= t->ah) return;
    if (y0 + h > t->ah) h = t->ah - y0;
    if (x0 + w > t->w) w = t->w - x0;
    if (!w || !h) return;
    u32 *pix = malloc((size_t)w * h * 4);
    for (u32 y = 0; y < h; y++)
        for (u32 x = 0; x < w; x++) {
            u32 v = gs_read_pixel(t->psm, t->fbp, t->fbw, x0 + x, y0 + y), c;
            if (t->psm == PSMCT16 || t->psm == PSMCT16S)
                c = ((v & 31) << 3) | (((v >> 5) & 31) << 11) | (((v >> 10) & 31) << 19) | ((v & 0x8000) ? 0x80000000u : 0);
            else c = v;
            pix[y * w + x] = c;
        }
    blit_rgba(t, x0, y0, w, h, pix);
    free(pix);
}

/* read target rows [y0, y0+h) at 1x into rgba (w = t->w); 0 when it could not (no graphics memory for the
   1x copy): out (if any) is then zeros, and nothing may treat them as the drawing */
static int target_read(target *t, u32 x0, u32 y0, u32 w, u32 h, u32 *out) {
    if (S == 1) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, t->fbo);
    } else {
        if (!rd_ensure(w, h)) {
            static int n; if (n++ < 4) LOG("gs: no graphics memory to read target %x back at %dx\n", t->fbp, S);
            if (out) memset(out, 0, (size_t)w * h * 4);
            return 0;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, t->fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, rd_fbo);
        glDisable(GL_SCISSOR_TEST);
        glBlitFramebuffer(x0 * S, y0 * S, (x0 + w) * S, (y0 + h) * S, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, rd_fbo);
        x0 = 0; y0 = 0;
    }
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(x0, y0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, out);
    return 1;
}

static u64 n_downloads, n_dl_rows, n_targets_made;
/* write target rows back to local memory. Only the page rows [pr0, pr1) that
 * were drawn since the last write-back are read from the GPU. */
static void target_download_rows(target *t, u32 pr0, u32 pr1) {
    if (!t->dirty || !t->hmax) { t->dirty = 0; return; }
    u32 ph = page_h(t->psm), nrows = (t->hmax + ph - 1) / ph;
    if (pr1 > nrows) pr1 = nrows;
    int s16 = t->psm == PSMCT16 || t->psm == PSMCT16S;
    for (u32 r = pr0; r < pr1; ) {
        if (t->clean & (1u << r)) { r++; continue; }
        u32 r2 = r;
        while (r2 < pr1 && !(t->clean & (1u << r2))) r2++;
        u32 w = t->w, y0 = r * ph, y1 = r2 * ph;
        if (y1 > t->hmax) y1 = t->hmax;
        u32 h = y1 - y0;
        u32 *pix = malloc((size_t)w * h * 4);
        if (!pix || !target_read(t, 0, y0, w, h, pix)) { free(pix); r = r2; continue; }   /* not read: the rows stay drawn-on (dirty), memory keeps its old pixels */
        for (u32 y = 0; y < h; y++) {
            const u32 *row = pix + (size_t)y * w;
            if (!s16) gs_write_row32(t->psm, t->fbp, t->fbw, y0 + y, w, row);
            else for (u32 x = 0; x < w; x++) {
                u32 c = row[x];
                gs_write_pixel(t->psm, t->fbp, t->fbw, x, y0 + y,
                               ((c >> 3) & 31) | (((c >> 11) & 31) << 5) | (((c >> 19) & 31) << 10) | ((c >> 31) << 15));
            }
        }
        free(pix);
        u32 b0, b1; gs_rect_blocks(t->psm, t->fbp, t->fbw, 0, y0, w, h, &b0, &b1); bump_blocks(b0, b1);
        for (u32 k = r; k < r2; k++) t->clean |= 1u << k;
        n_dl_rows += r2 - r;
        if (g_log_gs > 1) LOG("gs: download target %x rows %u-%u\n", t->fbp, y0, y1);
        r = r2;
    }
    n_downloads++;
#ifdef __ANDROID__
    { extern int g_log_frames; if (g_log_frames) LOG("gs: read-back of target %x at frame %llu\n", t->fbp, (unsigned long long)g_frame); }
#endif
    if (nrows >= 32 ? t->clean == 0xffffffffu : t->clean == (1u << nrows) - 1) t->dirty = 0;
}
static void target_download(target *t) { target_download_rows(t, 0, 32); }

/* page rows of t that memory blocks [b0, b1] can touch */
static void rows_for_blocks(const target *t, u32 b0, u32 b1, u32 *pr0, u32 *pr1) {
    u32 row = 32 * ppr_of(t->fbw);
    *pr0 = b0 > t->fbp ? (b0 - t->fbp) / row : 0;
    *pr1 = b1 >= t->fbp ? (b1 - t->fbp) / row + 1 : 0;
}

static void target_free(target *t) {
    for (int j = 0; j < 2; j++) if (t->cap[j].pbo) glDeleteBuffers(1, &t->cap[j].pbo);
    glDeleteTextures(1, &t->tex);
    glDeleteFramebuffers(1, &t->fbo);
    if (g_log_gs) LOG("gs: drop target %x fbw %u psm %x\n", t->fbp, t->fbw, t->psm);
    memset(t, 0, sizeof *t);
}

/* targets other than keep that overlap [b0, b1] give their drawing back to memory and go */
static void evict_overlapping(target *keep, u32 b0, u32 b1) {
    for (int i = 0; i < NT; i++)
        if (tg[i].used && &tg[i] != keep && overlaps(&tg[i], b0, b1)) { target_download(&tg[i]); target_free(&tg[i]); }
}

static u32 round_rows(u32 psm, u32 y) {
    u32 ph = page_h(psm);
    y = (y + ph - 1) / ph * ph;
    return y > TH ? TH : y;
}

static u64 n_lost_oom;   /* draws lost for want of graphics memory (target_create returned 0) */
/* a new target, or 0 when the GPU could not make it (out of graphics memory) */
static target *target_create(u32 fbp, u32 fbw, u32 psm, u32 rows) {
    target *t = 0;
    for (int i = 0; i < NT; i++) if (!tg[i].used) { t = &tg[i]; break; }
    if (!t) { t = &tg[0]; target_download(t); target_free(t); }
    t->used = 1; t->fbp = fbp; t->fbw = fbw; t->psm = psm;
    t->w = (fbw ? fbw : 1) * 64; t->hmax = round_rows(psm, rows); t->ah = alloc_rows(t->hmax);
    if (t->w > 2048) {   /* FBW over 32 is past the GS's 2048-pixel limit (and past the texture size scale_limits allows) */
        static int once; if (!once++) LOG("gs: frame width %u over 2048 (FBW %u): drawn 2048 wide\n", t->w, fbw);
        t->w = 2048;
    }
    u32 b0, b1; t_range(t, &b0, &b1);
    evict_overlapping(t, b0, b1);
    t->tex = new_tex_checked(t->w * S, t->ah * S, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);
    glGenFramebuffers(1, &t->fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    if (t->tex) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->tex, 0);
    if (!t->tex || !t->fbo || glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {   /* fbo 0 = the window */
        /* out of graphics memory (after a scale change too: apply_scale freed the old targets first): the target
           is never published (freed at once, nothing downloaded: it holds no drawing); this draw is lost and
           the next present drops to a lower scale, where the next draw makes it again.
           shortcut: at 1x nothing is lower, so draws there keep being lost; nothing can be done without memory */
        static int n; if (n++ < 4) LOG("gs: target %x incomplete at %dx (no graphics memory?)\n", fbp, S);
        target_free(t);
        scale_fallback();
        return 0;
    }
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT);
    target_upload(t, 0, 0, t->w, t->hmax);
    n_targets_made++;
    if (g_log_gs) LOG("gs: new target %x fbw %u psm %x rows %u\n", fbp, fbw, psm, t->hmax);
    return t;
}

/* copy the pixels of one texture into another at the origin: w x h, colour or depth */
static void copy_tex(GLuint from, GLuint to, int w, int h, int depth) {
    static GLuint fb[4];   /* colour read / draw, depth read / draw (no colour buffer: complete with depth alone) */
    if (!fb[0]) {
        glGenFramebuffers(4, fb);
        GLenum none = GL_NONE;
        for (int i = 2; i < 4; i++) {   /* both, as either binding: some drivers check both buffers */
            glBindFramebuffer(GL_FRAMEBUFFER, fb[i]); glReadBuffer(GL_NONE); glDrawBuffers(1, &none);
        }
    }
    GLuint rfbo = fb[depth ? 2 : 0], dfbo = fb[depth ? 3 : 1];
    GLenum at = depth ? GL_DEPTH_ATTACHMENT : GL_COLOR_ATTACHMENT0;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, rfbo);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, at, GL_TEXTURE_2D, from, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dfbo);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, at, GL_TEXTURE_2D, to, 0);
    glDisable(GL_SCISSOR_TEST);
    if (depth) { glDepthMask(1); glClearDepth(0.0); glClear(GL_DEPTH_BUFFER_BIT); }
    else { glColorMask(1, 1, 1, 1); glClearColor(0, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT); }
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, depth ? GL_DEPTH_BUFFER_BIT : GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, at, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, at, GL_TEXTURE_2D, 0, 0);
}

/* a taller texture for t (rows up to `rows`), its drawing kept. The depth buffer
   attached is taken off: a shorter attachment would cut the drawing area, and
   depth_for grows it and puts it back when a draw needs it.
   Returns 0 when the GPU could not make the taller texture: t keeps its old one (its drawing is not
   lost) and the next present drops to a lower scale (scale_fallback). */
static int target_realloc(target *t, u32 rows) {
    u32 ah = alloc_rows(rows);
    if (ah <= t->ah) return 1;
    GLuint nt = new_tex_checked(t->w * S, ah * S, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);
    if (nt) {
        copy_tex(t->tex, nt, t->w * S, t->ah * S, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, nt, 0);
        if (glGetError() != GL_NO_ERROR || glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->tex, 0);   /* the old one back */
            glDeleteTextures(1, &nt);
            nt = 0;
        }
    }
    if (!nt) {
        /* shortcut: this frame's draws past the old rows are clipped and the present shows the old rows
           only, until the next present lowers the scale; at 1x nothing is lower, so it stays so. Out of
           graphics memory at 1x cannot be helped here; replay the batch if a lower-scale retry is ever needed. */
        static int n; if (n++ < 4) LOG("gs: no graphics memory to grow target %x to %u rows at %dx\n", t->fbp, ah, S);
        scale_fallback();
        return 0;
    }
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    t->ztex = 0; t->zbp = 0;
    glDeleteTextures(1, &t->tex);
    if (g_log_gs) LOG("gs: target %x grows to %u rows\n", t->fbp, ah);
    t->tex = nt; t->ah = ah;
    return 1;
}

static void target_grow(target *t, u32 rows) {
    rows = round_rows(t->psm, rows);
    if (rows <= t->hmax) return;
    if (!target_realloc(t, rows)) return;   /* kept as it was; the next present lowers the scale */
    u32 b0, b1; gs_rect_blocks(t->psm, t->fbp, t->fbw, 0, t->hmax, t->w, rows - t->hmax, &b0, &b1);
    evict_overlapping(t, b0, b1);
    target_upload(t, 0, t->hmax, t->w, rows - t->hmax);
    t->hmax = rows;
}

static GLuint depth_for(target *t, u32 zbp) {
    for (int i = 0; i < 16; i++)
        if (zt[i].used && zt[i].zbp == zbp && zt[i].w == t->w) {
            if (zt[i].h < t->ah) {   /* shorter than the target: a taller copy (other targets reattach it, see draw) */
                GLuint nz = new_tex(t->w * S, t->ah * S, GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT);
                copy_tex(zt[i].tex, nz, t->w * S, zt[i].h * S, 1);
                for (int j = 0; j < NT; j++)
                    if (tg[j].used && tg[j].ztex == zt[i].tex) {
                        glBindFramebuffer(GL_FRAMEBUFFER, tg[j].fbo);
                        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
                        tg[j].ztex = 0; tg[j].zbp = 0;
                    }
                glDeleteTextures(1, &zt[i].tex);
                zt[i].tex = nz; zt[i].h = t->ah;
            }
            return zt[i].tex;
        }
    int k = 0;
    for (int i = 0; i < 16; i++) if (!zt[i].used) { k = i; break; }
    if (zt[k].used) {
        for (int j = 0; j < NT; j++)
            if (tg[j].used && tg[j].ztex == zt[k].tex) {
                glBindFramebuffer(GL_FRAMEBUFFER, tg[j].fbo);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
                tg[j].ztex = 0; tg[j].zbp = 0;
            }
        glDeleteTextures(1, &zt[k].tex);
    }
    zt[k].used = 1; zt[k].zbp = zbp; zt[k].w = t->w; zt[k].h = t->ah;
    zt[k].tex = new_tex(t->w * S, t->ah * S, GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT);
    /* clear it */
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, zt[k].tex, 0);
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(1); glClearDepth(0.0); glClear(GL_DEPTH_BUFFER_BIT);
    t->ztex = zt[k].tex; t->zbp = zbp;
    if (g_log_gs) LOG("gs: new z buffer %x for target %x\n", zbp, t->fbp);
    return zt[k].tex;
}

/* ---- texture cache --------------------------------------------------------- */
/* Airport Garage's start view uses ~1600 (mip levels count): with 512 every one was evicted before
 * its next use, ~500 decodes a frame, 72% of the graphics thread's time on a phone (2026-12-11) */
#ifdef __ANDROID__   /* the PC keeps its 512 until it is measured there (texture memory, frame times) */
#define NTC 2048
#define NTC_HINT 8192
#else
#define NTC 512
#define NTC_HINT 1024
#endif
typedef struct {
    int used;
    u32 tbp, tbw, tpsm, tw, th, cbp, cpsm, csa, clut_hash, ta0, ta1, aem;
    u32 gen; u64 stamp;
    GLuint tex;
    GLuint film;                     /* film.c: the movie picture these texels are, cleaned (Y, Cb, Cr); 0 none */
    int film_w, film_h; u32 film_th0, film_th1;   /* its size (texels from the top left) and alpha thresholds */
    u32 amax;                        /* highest decoded texel alpha (GS_FEATURES) */
} tcache;
static const tcache *tex_film;       /* the entry texture_from_memory returned last, when it has a film */
static u64 n_film_draws;             /* batches drawn from a film (the exit log) */
static tcache tc[NTC];
static u64 tc_clock, n_decodes, tc_texels, n_dec_texels;   /* tc_texels: all cached textures; n_dec_texels: texels decoded (GS_FRAME_TIMES lines) */

static void sync_for_texture(u32 b0, u32 b1);
#define TC_KEY_EQ(e, s) ((e)->tbp == (s)->tbp && (e)->tbw == (s)->tbw && (e)->tpsm == (s)->tpsm && (e)->tw == (s)->tw && \
    (e)->th == (s)->th && (e)->cbp == (s)->cbp && (e)->cpsm == (s)->cpsm && (e)->csa == (s)->csa && \
    (e)->clut_hash == (s)->clut_hash && (e)->ta0 == (s)->ta0 && (e)->ta1 == (s)->ta1 && (e)->aem == (s)->aem)
/* hint: the entry a key's hash found last time. A key has at most one entry
 * (a match is decoded in place), so a matching hint is what the scan finds. */
static u16 tc_hint[NTC_HINT];
/* GS_FEATURES: blends that take As from a texture whose alpha reaches above 0x80, where the
   factor (Cs-Cd)*As+Cd and the like leaves [0,1] and is clamped (see fu_count in gs.c) */
static int fu_tex_on; static u32 tex_amax;
static u64 n_as_texhi, n_as_tex, n_as_target, n_as_mipskip;
/* REGION_REPEAT reach for level k: grow d's TW/TH until (MSK | FIX) >> k fits (10 bits: 1024 at most) */
static void region_grow(gs_draw_state *d, const gs_draw_state *st, u32 k) {
    if (st->wms == 3) { u32 m = (st->minu | st->maxu) >> k; while (d->tw < 10 && (1u << d->tw) <= m) d->tw++; }
    if (st->wmt == 3) { u32 m = (st->minv | st->maxv) >> k; while (d->th < 10 && (1u << d->th) <= m) d->th++; }
}
extern volatile int g_dump_presents;
static int g_dump_seq;
static const char *shot_dir;
static GLuint texture_from_memory_(const gs_draw_state *s);
/* F9 dump: the cached texture against a fresh decode (a stale cache entry shows as texels that differ) */
static GLuint texture_from_memory(const gs_draw_state *s) {
    GLuint t = texture_from_memory_(s);
    if (g_dump_presents == 2) {
        u32 w = 1u << s->tw, h = 1u << s->th, *a = malloc((size_t)w * h * 4), *b = malloc((size_t)w * h * 4);
        u32 diff = 0;
        if (a && b) {
            glBindTexture(GL_TEXTURE_2D, t);
            glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, a);
            gs_decode_texture(s, b);
            for (u32 i = 0; i < w * h; i++) if (a[i] != b[i]) diff++;
        }
        if (diff) LOG("gs:   STALE texture %x/%u/%x %ux%u cbp %x: %u of %u texels differ from memory\n", s->tbp, s->tbw, s->tpsm, w, h, s->cbp, diff, w * h);
        free(a); free(b);
    }
    return t;
}
static GLuint texture_from_memory_(const gs_draw_state *s) {
    u32 b0, b1; gs_rect_blocks(s->tpsm, s->tbp, s->tbw, 0, 0, 1u << s->tw, 1u << s->th, &b0, &b1);
    sync_for_texture(b0, b1);
    if (g_dump_presents == 2) {   /* F9 dump (gs.c GS_DUMP_KEY): every texture of the frame as decoded, once each */
        static u64 seen[512]; static int nseen, seq = -1;
        if (seq != g_dump_seq) { seq = g_dump_seq; nseen = 0; }
        u64 key = s->tbp | (u64)s->tbw << 14 | (u64)s->tpsm << 20 | (u64)s->tw << 26 | (u64)s->th << 30 | (u64)s->cbp << 34 | (u64)s->csa << 48;
        int k = 0; while (k < nseen && seen[k] != key) k++;
        u32 w = 1u << s->tw, h = 1u << s->th, *pix = k == nseen && nseen < 512 ? malloc((size_t)w * h * 4) : NULL;
        if (pix) {
            seen[nseen++] = key;
            gs_decode_texture(s, pix);
            char name[600]; snprintf(name, sizeof name, "%s/tex_%04x_%u_%02x_%ux%u_c%04x_s%02x.ppm", shot_dir ? shot_dir : ".", s->tbp, s->tbw, s->tpsm, w, h, s->cbp, s->csa);
            FILE *f = fopen(name, "wb");
            u32 amax = 0, nz = 0;
            if (f) { fprintf(f, "P6\n%u %u\n255\n", w, h);
                for (u32 i = 0; i < w * h; i++) { u8 c[3] = { (u8)pix[i], (u8)(pix[i] >> 8), (u8)(pix[i] >> 16) }; fwrite(c, 1, 3, f);
                    if ((pix[i] >> 24) > amax) amax = pix[i] >> 24; if (pix[i] & 0xffffff) nz++; }
                fclose(f); }
            LOG("gs:   texdump %s: %u of %u texels not black, alpha max %02x\n", name, nz, w * h, amax);
            free(pix);
        }
    }
    static int nocache = -1; if (nocache < 0) nocache = getenv("GS_NO_TEXCACHE") != 0;   /* debug: always decode (read once) */
    u32 g = nocache ? ~0u : gen_of(b0, b1);
    u32 hk = s->tbp * 2654435761u ^ s->tbw * 40503u ^ s->tpsm * 97u ^ s->tw * 13u ^ s->th * 7u ^ s->cbp * 2246822519u ^
             s->cpsm * 31u ^ s->csa * 101u ^ s->clut_hash ^ s->ta0 * 3u ^ s->ta1 * 5u ^ s->aem * 11u;
    hk = (hk ^ (hk >> 15)) & (NTC_HINT - 1);
    tcache *free_e = 0, *old = &tc[0];
    {
        tcache *e = &tc[tc_hint[hk]];
        if (e->used && TC_KEY_EQ(e, s)) {
            e->stamp = ++tc_clock;
            if (e->gen == g) { tex_amax = e->amax; tex_film = e->film ? e : NULL; return e->tex; }
            old = e;
            goto decode;
        }
    }
    for (int i = 0; i < NTC; i++) {
        tcache *e = &tc[i];
        if (!e->used) { if (!free_e) free_e = e; continue; }
        if (TC_KEY_EQ(e, s)) {
            e->stamp = ++tc_clock;
            tc_hint[hk] = (u16)i;
            if (e->gen == g) { tex_amax = e->amax; tex_film = e->film ? e : NULL; return e->tex; }
            old = e; free_e = 0;   /* same texture, stale: decode into it */
            goto decode;
        }
        if (e->stamp < old->stamp) old = e;
    }
    if (free_e) old = free_e;
    tc_hint[hk] = (u16)(old - tc);
decode:;
    tcache *e = old;
    u32 w = 1u << s->tw, h = 1u << s->th;
    if (!e->used || e->tw != s->tw || e->th != s->th) {
        if (e->used) { glDeleteTextures(1, &e->tex); tc_texels -= 1ull << (e->tw + e->th); }
        tc_texels += (u64)w * h;
        e->tex = new_tex(w, h, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);
    }
    e->used = 1; e->tbp = s->tbp; e->tbw = s->tbw; e->tpsm = s->tpsm; e->tw = s->tw; e->th = s->th;
    e->cbp = s->cbp; e->cpsm = s->cpsm; e->csa = s->csa; e->clut_hash = s->clut_hash;
    e->ta0 = s->ta0; e->ta1 = s->ta1; e->aem = s->aem; e->gen = nocache ? 0 : g; e->stamp = ++tc_clock;
    u32 *pix = malloc((size_t)w * h * 4);
    gs_decode_texture(s, pix);
    e->amax = 0;
    if (fu_tex_on) for (size_t i = 0, n = (size_t)w * h; i < n; i++) { u32 a = pix[i] >> 24; if (a > e->amax) e->amax = a; }
    tex_amax = e->amax;
    glBindTexture(GL_TEXTURE_2D, e->tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pix);
    {   /* film.c: a movie picture keeps a cleaned copy, enlarged by the shader (only 32-bit texels can be one) */
        u32 *film_planes(const u32 *pix, int tw, int th, int *w, int *h, u32 *th0, u32 *th1);
        int fw = 0, fh = 0; u32 t0 = 0, t1 = 0;
        u32 *yc = s->tpsm == PSMCT32 && w >= 64 && h >= 64 ? film_planes(pix, (int)w, (int)h, &fw, &fh, &t0, &t1) : NULL;
        if (yc && (!e->film || e->film_w != fw || e->film_h != fh)) {
            if (e->film) glDeleteTextures(1, &e->film);
            e->film = new_tex_try(fw, fh, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 0);   /* 0: no memory, drawn as before */
            if (!e->film) { free(yc); yc = NULL; }
        } else if (!yc && e->film) { glDeleteTextures(1, &e->film); e->film = 0; }
        if (yc) {
            glBindTexture(GL_TEXTURE_2D, e->film);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, fw, fh, GL_RGBA, GL_UNSIGNED_BYTE, yc);
            e->film_w = fw; e->film_h = fh; e->film_th0 = t0; e->film_th1 = t1;
            free(yc);
        }
    }
    free(pix);
    n_decodes++; n_dec_texels += (u64)w * h;
    tex_film = e->film ? e : NULL;
    return e->tex;
}

/* ---- batching ------------------------------------------------------------------ */
#define MAXV 65536
static gs_vertex vb[MAXV];
static u32 nv;
static gs_draw_state cur;
static int have;
static GLuint fb_tex; static int fb_w, fb_h;   /* copy of a target that is drawn and sampled at once */
static u64 n_batches, n_draw_verts, n_culled, n_mip_batches, n_mip_skip0, n_mip_no0, n_edge_batches;
/* 1x1 black: level 0 of a mipmapped batch that never samples it */
static GLuint dummy_tex(void) {
    static GLuint t;
    if (!t) { u32 z = 0; t = new_tex(1, 1, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE); glBindTexture(GL_TEXTURE_2D, t); glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &z); }
    return t;
}

/* Uniforms of the draw program: set only when the value changes (the GL
 * driver was most of the frame time with ~25 glUniform calls per batch). */
static u32 ucache[128][4]; static u8 uvalid[128];
static int uchg(GLint loc, u32 a, u32 b, u32 c, u32 d) {
    if (loc < 0) return 0;
    if (loc >= 128) return 1;
    u32 *e = ucache[loc];
    if (uvalid[loc] && e[0] == a && e[1] == b && e[2] == c && e[3] == d) return 0;
    e[0] = a; e[1] = b; e[2] = c; e[3] = d; uvalid[loc] = 1;
    return 1;
}
static inline u32 fb(float f) { u32 u; memcpy(&u, &f, 4); return u; }
static void U1i(GLint l, GLint a) { if (uchg(l, (u32)a, 0, 0, 0)) glUniform1i(l, a); }
static void U2i(GLint l, GLint a, GLint b) { if (uchg(l, (u32)a, (u32)b, 0, 0)) glUniform2i(l, a, b); }
static void U4i(GLint l, GLint a, GLint b, GLint c, GLint d) { if (uchg(l, (u32)a, (u32)b, (u32)c, (u32)d)) glUniform4i(l, a, b, c, d); }
static void U1f(GLint l, float a) { if (uchg(l, fb(a), 0, 0, 0)) glUniform1f(l, a); }
static void U2f(GLint l, float a, float b) { if (uchg(l, fb(a), fb(b), 0, 0)) glUniform2f(l, a, b); }
static void U3f(GLint l, float a, float b, float c) { if (uchg(l, fb(a), fb(b), fb(c), 0)) glUniform3f(l, a, b, c); }
static void U4f(GLint l, float a, float b, float c, float d) { if (uchg(l, fb(a), fb(b), fb(c), fb(d))) glUniform4f(l, a, b, c, d); }

/* Vertex ring: batches are appended to one big buffer, orphaned when full,
 * instead of a glBufferData per batch. Returns the first vertex index. */
#define VBO_BYTES (16u << 20)
static u32 vbo_off = VBO_BYTES;   /* first put allocates */
static int ring_wrapped = 1;      /* vbo got new storage: sprite_edges orphans uvr_vbo on its next upload */
/* put bytes into the bound ring where the GPU reads nothing yet (the ring only moves forward
 * and gets new storage when full). On phones glBufferSubData waits for, or copies, a busy buffer. */
static void ring_write(ptrdiff_t off, u32 bytes, const void *v) {
#ifdef __ANDROID__
    void *p = glMapBufferRange(GL_ARRAY_BUFFER, off, bytes, GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT | GL_MAP_INVALIDATE_RANGE_BIT);
    if (p) { memcpy(p, v, bytes); if (glUnmapBuffer(GL_ARRAY_BUFFER)) return; }   /* false: the store was lost, write it again */
#endif
    glBufferSubData(GL_ARRAY_BUFFER, off, bytes, v);
}
static GLint vbo_put(const gs_vertex *v, u32 n) {
    u32 bytes = n * (u32)sizeof(gs_vertex);
    if (bytes > VBO_BYTES) bytes = VBO_BYTES / sizeof(gs_vertex) * sizeof(gs_vertex);
    if (vbo_off + bytes > VBO_BYTES) { glBufferData(GL_ARRAY_BUFFER, VBO_BYTES, NULL, GL_STREAM_DRAW); vbo_off = 0; ring_wrapped = 1; }
    ring_write(vbo_off, bytes, v);
    GLint first = (GLint)(vbo_off / sizeof(gs_vertex));
    vbo_off += bytes;
    return first;
}

/* Above 1x, a flat (2D) textured triangle's edge pixels sample between texels, and the
 * filter then mixes in the texel across the edge: for a REPEAT texture that is the
 * opposite side of the texture, which drew thin lines where menu and HUD sprites meet.
 * At 1x those pixels land on texel centres (the game offsets its sprites by half a pixel).
 * For each sprite-shaped triangle (flat, screen-aligned, texture aligned), attribute 4
 * carries the texel range its 1x pixel centres sample (half a pixel in from each edge),
 * and the shader keeps the sample inside it. Exact at level 0; a mipmapped 2D sprite's
 * level 1+ samples are clamped by the same level-0 range. Other triangles and 1x are
 * left as they were.
 * Returns 1 if attribute 4 is on. */
static float uvr[MAXV][4];
static u64 n_edge_tris, n_edge_axis_subtexel;
/* attribute 4 off, with the constant "no range" (x > z; the shader tests v_uvr.x <= v_uvr.z).
   The current value is undefined after a draw with the array enabled, so it is set again each time. */
static void uvr_off(void) { glDisableVertexAttribArray(4); glVertexAttrib4f(4, 1, 1, 0, 0); }
static int sprite_edges(const gs_draw_state *st, u32 n, GLint first) {
    if (S <= 1 || !st->tme || st->prim == 1 || n < 3) return 0;
    if (!st->fst && !(vb[0].q == vb[1].q && vb[1].q == vb[2].q)) return 0;   /* a 3D batch: no per-triangle work */
    float tw = (float)(1u << st->tw), th = (float)(1u << st->th);
    int any = 0;
    for (u32 i = 0; i + 2 < n; i += 3) {
        float r[4] = { 1, 1, 0, 0 };   /* no range */
        int flat = st->fst || (vb[i].q != 0 && vb[i + 1].q == vb[i].q && vb[i + 2].q == vb[i].q);
        if (flat) {
            float mnu = 1e30f, mnv = 1e30f, mxu = -1e30f, mxv = -1e30f, uu[3], vv[3];
            for (int k = 0; k < 3; k++) {
                const gs_vertex *p = &vb[i + k];
                float u = st->fst ? p->s : p->s / p->q * tw, v = st->fst ? p->t : p->t / p->q * th;
                uu[k] = u; vv[k] = v;
                if (u < mnu) mnu = u; if (u > mxu) mxu = u; if (v < mnv) mnv = v; if (v > mxv) mxv = v;
            }
            /* sprite-shaped: half of a screen-aligned rectangle with its texture aligned the same way
               (corners sharing x share u, corners sharing y share v); a model's triangles (the rider
               has a constant Q too) are not, and clamping them per triangle would break their texture */
            int sx = 0, sy = 0, ok = 1;
            for (int a = 0; a < 3; a++) for (int b = a + 1; b < 3; b++) {
                if (vb[i + a].x == vb[i + b].x) { sx = 1; if (uu[a] != uu[b]) ok = 0; }
                if (vb[i + a].y == vb[i + b].y) { sy = 1; if (vv[a] != vv[b]) ok = 0; }
            }
            /* tiled sprites too (a menu box repeats its texture 8.6 times): the clamp works on the
               unwrapped texel range, so the repeat inside the sprite stays and only the filter's reach
               past its first and last texel goes, as at 1x */
            /* The range is the texels 1x pixel centres reach: half a screen pixel in from each edge,
               in texels (half a texel for a 1:1 sprite, less for a magnified one, more for a minified one, none for a textured
               point or a sprite stretched from one texel column or row, which keep their one texel). */
            if (ok && sx && sy) {
                float xmn = vb[i].x, xmx = vb[i].x, ymn = vb[i].y, ymx = vb[i].y;
                for (int k = 1; k < 3; k++) {
                    if (vb[i + k].x < xmn) xmn = vb[i + k].x; if (vb[i + k].x > xmx) xmx = vb[i + k].x;
                    if (vb[i + k].y < ymn) ymn = vb[i + k].y; if (vb[i + k].y > ymx) ymx = vb[i + k].y;
                }
                float iu = xmx > xmn ? 0.5f * (mxu - mnu) / (xmx - xmn) : 0, iv = ymx > ymn ? 0.5f * (mxv - mnv) / (ymx - ymn) : 0;
                if (mxu - mnu < 1.0f) n_edge_axis_subtexel++;   /* ranges under one texel: points, sub-texel stretches */
                if (mxv - mnv < 1.0f) n_edge_axis_subtexel++;
                r[0] = mnu + iu; r[1] = mnv + iv; r[2] = mxu - iu; r[3] = mxv - iv;
                /* under one screen pixel wide or tall (a box opening from zero height) the inset passes the
                   middle: hold that axis at its middle texel (GLSL clamp with min > max is undefined) */
                if (r[0] > r[2]) r[0] = r[2] = 0.5f * (mnu + mxu);
                if (r[1] > r[3]) r[1] = r[3] = 0.5f * (mnv + mxv);
                any = 1; n_edge_tris++;
            }
        }
        for (int k = 0; k < 3; k++) memcpy(uvr[i + k], r, sizeof r);
    }
    if (!any) return 0;
    glBindBuffer(GL_ARRAY_BUFFER, uvr_vbo);
    if (ring_wrapped) {   /* the vertex ring got new storage since the last upload here: so does this one */
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(VBO_BYTES / sizeof(gs_vertex)) * 16, NULL, GL_STREAM_DRAW);
        ring_wrapped = 0;
    }
    ring_write((ptrdiff_t)first * 16, n * 16, uvr);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glEnableVertexAttribArray(4);
    n_edge_batches++;
    return 1;
}

void gsgl_draw(const gs_draw_state *st, const gs_vertex *v, u32 n, int same) {
    /* same: cur already holds st (only gsgl_draw sets cur, from the state passed) */
    if (have && (nv + n > MAXV || (!same && memcmp(st, &cur, sizeof cur)))) gsgl_flush();
    if (!have) { cur = *st; have = 1; }
    memcpy(vb + nv, v, n * sizeof *v);
    nv += n;
}

/* COLCLAMP = 0 (colour wrap): the blend result is kept mod 256 instead of being
 * clamped. The game's shadow volumes need it: into a 16-bit buffer filled with
 * 0x78 it adds 0x08 for front faces and 0xf8 (-8 mod 256) for back faces, then
 * keeps bit 7 by writing 0 with FBMSK 0x80808080. Partial FBMSK bits (not a
 * whole channel) need the same treatment: such a batch is drawn into a float
 * copy of the target (no clamp), then a resolve pass writes back
 * (new mod 256 or clamped) & ~FBMSK | old & FBMSK. */
static GLuint wrap_tex, wrap_fbo, old_tex, wprog; static int wrap_w, wrap_h, old_w, old_h;
static GLint wu_dst, wu_src, wu_tex, wu_old, wu_wrap, wu_mask; static u64 n_wrap, n_bitmask;
/* Present with an area filter: each window pixel averages the source texels it
 * covers (up to 4x4 bilinear taps = 8x8 texels), so a picture rendered at
 * scale 2-4 is properly supersampled instead of reduced by one bilinear tap.
 * When the picture is enlarged it is one bilinear tap, as before. */
static GLuint pprog; static GLint pu_dst, pu_src, pu_tex;
/* Sharp bilinear: each source pixel is enlarged by the whole-number factor u_pre with
 * nearest sampling, and only the band where two enlarged pixels meet is blended
 * (bilinear over the fractional rest). Crisp pixels without uneven widths while the
 * window is at least twice the source; once the source is as big, it is plain bilinear. */
static GLuint sprog; static GLint su_dst, su_src, su_tex, su_pre;
static const char *sfs_src =
    "#version 330 core\n"
    "uniform sampler2D u_tex; uniform vec2 u_pre; in vec2 v_uv; out vec4 o;\n"
    "void main() {\n"
    "  vec2 ts = vec2(textureSize(u_tex, 0));\n"
    "  vec2 t = v_uv * ts;\n"
    "  vec2 f = fract(t) - 0.5;\n"
    "  vec2 keep = 0.5 - 0.5 / u_pre;\n"   /* the inner part of a pixel that stays one colour */
    "  f = (f - clamp(f, -keep, keep)) * u_pre + 0.5;\n"
    "  o = vec4(texture(u_tex, (floor(t) + f) / ts).rgb, 1.0);\n"
    "}\n";
static const char *pfs_src =
    "#version 330 core\n"
    "uniform sampler2D u_tex; in vec2 v_uv; out vec4 o;\n"
    "void main() {\n"
    "  vec2 ts = vec2(textureSize(u_tex, 0));\n"
    "  vec2 fp = max(abs(vec2(dFdx(v_uv.x), dFdy(v_uv.y))), abs(vec2(dFdy(v_uv.x), dFdx(v_uv.y)))) * ts;\n"
    "  ivec2 n = ivec2(clamp(ceil(fp / 2.0), vec2(1.0), vec2(4.0)));\n"
    "  vec2 st = fp / ts / vec2(n);\n"
    "  vec2 base = v_uv - 0.5 * fp / ts + 0.5 * st;\n"
    "  if (n == ivec2(1)) base = v_uv;\n"
    "  vec3 acc = vec3(0.0);\n"
    "  for (int y = 0; y < n.y; y++) for (int x = 0; x < n.x; x++) acc += texture(u_tex, base + st * vec2(x, y)).rgb;\n"
    "  o = vec4(acc / float(n.x * n.y), 1.0);\n"
    "}\n";
static const char *wfs_src =
    "#version 330 core\n"
    "uniform sampler2D u_tex, u_old; uniform int u_wrap; uniform uvec4 u_mask; in vec2 v_uv; out vec4 o;\n"
    "void main() {\n"
    "  ivec2 p = ivec2(gl_FragCoord.xy);\n"
    "  vec4 v = floor(texelFetch(u_tex, p, 0) * 255.0 + 0.5);\n"
    "  v = u_wrap == 1 ? mod(v, 256.0) : clamp(v, 0.0, 255.0);\n"
    "  uvec4 n = uvec4(v), d = uvec4(floor(texelFetch(u_old, p, 0) * 255.0 + 0.5));\n"
    "  o = vec4((n & ~u_mask) | (d & u_mask)) / 255.0;\n"
    "}\n";
/* rect = scissor in target pixels (scaled): x, y, w, h */
/* The scratch textures only grow: a larger attachment than the target is fine
 * (same origin, the viewport and scissor stay the target's). */
static void wrap_begin(target *t, GLuint ztex, const GLboolean *cm, int need_old, const int *rect, GLuint batch_tex) {
    int w = t->w * S, h = t->ah * S;
    if (!wrap_fbo) glGenFramebuffers(1, &wrap_fbo);
    if (!wrap_tex || w > wrap_w || h > wrap_h) {
        if (wrap_tex) glDeleteTextures(1, &wrap_tex);
        if (w < wrap_w) w = wrap_w;
        if (h < wrap_h) h = wrap_h;
        wrap_tex = new_tex(w, h, GL_RGBA32F, GL_RGBA, GL_FLOAT); wrap_w = w; wrap_h = h;
        glBindFramebuffer(GL_FRAMEBUFFER, wrap_fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, wrap_tex, 0);
    }
    if (need_old) {
        if (!old_tex || w > old_w || h > old_h) {
            int ow = w > old_w ? w : old_w, oh = h > old_h ? h : old_h;
            if (old_tex) glDeleteTextures(1, &old_tex);
            old_tex = new_tex(ow, oh, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE); old_w = ow; old_h = oh;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, t->fbo);
        glBindTexture(GL_TEXTURE_2D, old_tex);
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, rect[0], rect[1], rect[0], rect[1], rect[2], rect[3]);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, wrap_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, ztex, 0);
    glColorMask(1, 1, 1, 1);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, t->fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, wrap_fbo);
    glBlitFramebuffer(rect[0], rect[1], rect[0] + rect[2], rect[1] + rect[3], rect[0], rect[1], rect[0] + rect[2], rect[1] + rect[3],
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, wrap_fbo);
    glColorMask(cm[0], cm[1], cm[2], cm[3]);
    /* new_tex and the old copy rebound unit 0: give the batch its texture back */
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, batch_tex);
}
static void wrap_end(target *t, const GLboolean *cm, int wrap, u32 mask, int need_old) {
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST);
    glColorMask(cm[0], cm[1], cm[2], cm[3]);
    glUseProgram(wprog);
    glUniform4f(wu_dst, -1, -1, 1, 1); glUniform4f(wu_src, 0, 0, 1, 1);
    glUniform1i(wu_wrap, wrap);
    glUniform4ui(wu_mask, need_old ? mask & 0xff : 0, need_old ? (mask >> 8) & 0xff : 0, need_old ? (mask >> 16) & 0xff : 0, need_old ? mask >> 24 : 0);
    glActiveTexture(GL_TEXTURE0 + 1); glBindTexture(GL_TEXTURE_2D, need_old ? old_tex : wrap_tex);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, wrap_tex);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static GLenum zfunc(u32 t) { static const GLenum f[4] = { GL_NEVER, GL_ALWAYS, GL_GEQUAL, GL_GREATER }; return f[t & 3]; }

static u64 ft_tex, ft_state, ft_draw, n_selfcopy, ft_present, ft_from_cyc; static u64 ft_from = ~0ull;
void gsgl_flush(void) {
    if (!have) return;
    have = 0;
    u32 n = nv; nv = 0;
    if (!n) return;
    gs_draw_state st = cur;
    int srect[4] = { 0, 0, 0, 0 };
    if (g_log_gs > 1)
        LOG("gs: batch %u verts prim %u fb %x/%u/%x msk %x tme %u tex %x/%u/%x %ux%u fst %u tfx %u abe %u(%u%u%u%u) z %u/%u/%u sc %u,%u-%u,%u v0 %.1f,%.1f c %02x%02x%02x%02x st %.3f,%.3f,%.3f\n",
            n, st.prim, st.fbp, st.fbw, st.fpsm, st.fbmsk, st.tme, st.tbp, st.tbw, st.tpsm, 1u << st.tw, 1u << st.th, st.fst, st.tfx,
            st.abe, st.alpha_a, st.alpha_b, st.alpha_c, st.alpha_d, st.zbp, st.ztst, st.zmsk, st.scx0, st.scy0, st.scx1, st.scy1,
            vb[0].x, vb[0].y, vb[0].r, vb[0].g, vb[0].b, vb[0].a, vb[0].s, vb[0].t, vb[0].q);
    if (g_log_gs > 1 && st.tme && st.mxl)
        LOG("gs:   mip mxl %u mmin %u mmag %u lcm %u l %u k %03x  levels %x/%u %x/%u %x/%u %x/%u\n", st.mxl, st.mmin, st.mmag, st.lcm, st.mipl, st.mipk,
            st.miptbp[0], st.miptbw[0], st.miptbp[1], st.miptbw[1], st.miptbp[2], st.miptbw[2], st.miptbp[3], st.miptbw[3]);
    if (g_log_gs > 1) {   /* the batch's screen box and the per-pixel tests (F9 dumps: which draw made a pixel) */
        float x0 = vb[0].x, x1 = vb[0].x, y0 = vb[0].y, y1 = vb[0].y;
        for (u32 i = 1; i < n; i++) { if (vb[i].x < x0) x0 = vb[i].x; if (vb[i].x > x1) x1 = vb[i].x; if (vb[i].y < y0) y0 = vb[i].y; if (vb[i].y > y1) y1 = vb[i].y; }
        LOG("gs:   box %.0f,%.0f-%.0f,%.0f atst %u aref %02x afail %u tcc %u fge %u cbp %x cpsm %x csa %u\n",
            x0, y0, x1, y1, st.atst, st.aref, st.afail, st.tcc, st.fge, st.cbp, st.cpsm, st.csa);
    }
    if (g_log_gs > 2) for (u32 i = 0; i < n; i++)
        LOG("   v%u %.2f,%.2f z %.6g c %02x%02x%02x%02x stq %g,%g,%g\n", i, vb[i].x, vb[i].y, vb[i].z, vb[i].r, vb[i].g, vb[i].b, vb[i].a, vb[i].s, vb[i].t, vb[i].q);
    if (!is_color_psm(st.fpsm)) {
        static int once; if (!once++) LOG("gs: draw to frame psm %x not supported\n", st.fpsm);
        return;
    }
    /* bounding box: a batch wholly outside the scissor draws nothing, so it is
     * dropped before its texture is looked up (no decode, no write-back) */
    float xmin = vb[0].x, xmax = vb[0].x, ymin = vb[0].y, ymax = vb[0].y;
    for (u32 i = 1; i < n; i++) {
        float x = vb[i].x, y = vb[i].y;
        if (x < xmin) xmin = x; if (x > xmax) xmax = x;
        if (y < ymin) ymin = y; if (y > ymax) ymax = y;
    }
    if (xmax < (float)st.scx0 - 1 || xmin > (float)st.scx1 + 1 || ymax < (float)st.scy0 - 1 || ymin > (float)st.scy1 + 1) {
        n_culled++;
        return;
    }
    if (ymax < 0) ymax = 0;
    u32 rows = (u32)ymax + 1;
    if (rows > st.scy1 + 1) rows = st.scy1 + 1;
    if (rows > TH) rows = TH;

    u32 yoff = 0;
    target *t = find_target(st.fbp, st.fbw, st.fpsm, &yoff);
    if (!t) t = target_create(st.fbp, st.fbw, st.fpsm, rows);
    else if (yoff + rows > t->hmax) target_grow(t, yoff + rows);
    if (!t) { n_lost_oom++; return; }   /* no graphics memory for its target (target_create): the draw is lost */

    u64 tc0 = __rdtsc();
    /* texture */
    GLuint tex = 0; const tcache *film = NULL; float tmx = 1, tmy = 1, tox = 0, toy = 0; int rt24 = 0;
    /* Mipmapping (TEX1 MXL > 0, MMIN 2..5). The game uploads only the levels
     * from the needed level of detail down (vif1_intc_handler 0x107668), so a
     * distant object's TEX0 base (level 0) is often TBP 0. If no vertex can
     * reach level 0 (LOD >= 1 everywhere: Q is linear in screen space, so the
     * largest |Q| is at a vertex), level 0 is not decoded at all. */
    GLuint miptex[7] = { 0 };
    u32 mxl_use = st.tme && st.mxl && st.mmin >= 2 ? st.mxl : 0;
    float mipk = (float)((st.mipk & 0x800) ? (int)st.mipk - 0x1000 : (int)st.mipk) / 16.0f;
    int skip0 = 0, no0 = 0;
    if (mxl_use) {
        float lodmin;
        if (st.lcm || st.fst) lodmin = mipk;
        else {
            float qmax = 0;
            for (u32 i = 0; i < n; i++) { float a = fabsf(vb[i].q); if (a > qmax) qmax = a; }
            lodmin = qmax > 0 ? log2f(1.0f / qmax) * (float)(1u << st.mipl) + mipk : 1e9f;
        }
        skip0 = lodmin >= 1.0f;
        /* level 0 not uploaded (TEX0 TBP 0, the frame buffer): the game picked the level of
           detail per object, so a corner of a far road piece can still compute LOD < 1. Those
           pixels would read the frame buffer as texture: they take level 1 instead (the shader's
           u_mipmin), the finest level the game uploaded. A guard only: Woodward's black far carts
           were the REGION_REPEAT mask on mip levels (NOTES "Black far carts"). */
        no0 = st.tbp == 0 && !skip0;
        if (skip0) n_mip_skip0++;
        else if (no0) { n_mip_no0++; skip0 = 1; }
        n_mip_batches++;
    }
    if (st.tme) {
        u32 tyoff = 0;
        target *src = is_color_psm(st.tpsm) ? find_target(st.tbp, st.tbw, st.tpsm, &tyoff) : 0;
        /* rows the texture can reach: held, as the full 1024 rows were. No memory for them: the drawing goes
           back to GS memory and the texture is read from there (the path for textures that are no target) */
        if (src && !target_realloc(src, tyoff + (1u << st.th))) { target_download(src); src = 0; }
        if (src) {
            tex = src->tex; tmx = tmy = (float)S; toy = (float)(tyoff * S);
            rt24 = st.tpsm == PSMCT24;
            if (src == t) {   /* sampling the target being drawn: work from a copy */
                int w = t->w * S, h = t->ah * S;
                if (!fb_tex || fb_w < w || fb_h < h) {   /* only grows: sampled by texel, a larger copy is fine */
                    if (fb_tex) glDeleteTextures(1, &fb_tex);
                    if (w < fb_w) w = fb_w;
                    if (h < fb_h) h = fb_h;
                    fb_tex = new_tex(w, h, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE); fb_w = w; fb_h = h;
                    w = t->w * S;
                }
                glBindFramebuffer(GL_READ_FRAMEBUFFER, t->fbo);
                glBindTexture(GL_TEXTURE_2D, fb_tex);
                glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, w, t->hmax * S); n_selfcopy++;
                tex = fb_tex;
            }
        } else if (skip0) tex = dummy_tex();
        else {
            /* REGION_REPEAT (CLAMP mode 3): texel = (c & UMSK) | UFIX, which can reach past TW/TH
               into the memory beside the texture. Decode that far, so the shader's texelFetch never
               leaves the texture (out of range it reads 0, pure black). Not seen in the levels so
               far (the black far carts were the unscaled mask on mip levels); kept as the GS rule.
               tsize stays TW/TH: it only scales the coordinates. */
            gs_draw_state d = st;
            region_grow(&d, &st, 0);
            tex_film = NULL;
            tex = texture_from_memory(&d);
            /* film.c: a movie picture, drawn plainly (no mipmaps, plain or clamped edges): sampled from its sharper copy */
            /* REPEAT only where the picture fills the texture that way: its taps wrap at the picture's edge */
            if (tex_film && !mxl_use && d.tw == st.tw && d.th == st.th && st.wms < 2 && st.wmt < 2 &&
                (st.wms == 1 || tex_film->film_w == 1 << st.tw) && (st.wmt == 1 || tex_film->film_h == 1 << st.th) &&
                __atomic_load_n(&g_cfg.videos_sharp, __ATOMIC_ACQUIRE)) film = tex_film;   /* Original: at once, also cached */
        }
        if (fu_tex_on && st.abe && st.alpha_c == 0 && st.tcc &&
            ((st.alpha_a == 1) != (st.alpha_b == 1) || (st.alpha_a == 0) != (st.alpha_b == 0))) {
            if (src) n_as_target++; else if (skip0) n_as_mipskip++;
            else { n_as_tex++;
                if (tex_amax > 0x80) { n_as_texhi++;
                    static u8 seen[256 * 4]; u32 k = (st.alpha_a | st.alpha_b << 2 | st.alpha_c << 4 | st.alpha_d << 6) * 4 + (st.tfx & 3);
                    if (!seen[k]) { seen[k] = 1; LOG("gs: As blend A%u B%u C%u D%u with texel alpha up to %02x: tfx %u tpsm %x tbp %x cpsm %x\n",
                        st.alpha_a, st.alpha_b, st.alpha_c, st.alpha_d, tex_amax, st.tfx, st.tpsm, st.tbp, st.cpsm); } } }
        }
        /* GS mipmapping: levels 1..MXL from MIPTBP1/2, halving in size */
        for (u32 k = 1; k <= mxl_use; k++) {
            gs_draw_state m = st;
            m.tbp = st.miptbp[k - 1]; m.tbw = st.miptbw[k - 1];
            m.tw = st.tw > k ? st.tw - k : 0; m.th = st.th > k ? st.th - k : 0;
            region_grow(&m, &st, k);   /* REGION_REPEAT: the level's mask/fix (shifted by k, as in the shader) */
            miptex[k] = texture_from_memory(&m);
        }
    }

    ft_tex += __rdtsc() - tc0; tc0 = __rdtsc();
    /* target + depth */
    use_fbo(t->fbo, t->w * S, t->ah * S);
    int need_z = (st.ztst != 1) || !st.zmsk;
    if (need_z) {
        GLuint z = depth_for(t, st.zbp);
        glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);   /* depth_for may leave another framebuffer bound */
        if (t->ztex != z || t->zbp != st.zbp) {
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, z, 0);
            t->ztex = z; t->zbp = st.zbp;
        }
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(zfunc(st.ztst));
        glDepthMask(!st.zmsk);
    } else glDisable(GL_DEPTH_TEST);

    glEnable(GL_SCISSOR_TEST);
    {
        int x0 = (int)st.scx0, x1 = (int)st.scx1 + 1, y0 = (int)st.scy0 + (int)yoff, y1 = (int)st.scy1 + 1 + (int)yoff;
        if (x1 > (int)t->w) x1 = t->w;
        if (y1 > (int)t->ah) y1 = t->ah;
        if (x1 < x0) x1 = x0;
        if (y1 < y0) y1 = y0;
        glScissor(x0 * S, y0 * S, (x1 - x0) * S, (y1 - y0) * S);
        srect[0] = x0 * S; srect[1] = y0 * S; srect[2] = (x1 - x0) * S; srect[3] = (y1 - y0) * S;
    }
    u32 m = st.fbmsk;
    int is16 = st.fpsm == PSMCT16 || st.fpsm == PSMCT16S;
    u32 full = is16 ? 0xf8 : 0xff;        /* a 16-bit pixel keeps bits 3-7 of each channel */
    int ma = (m >> 24) != 0xff;
    if (st.fpsm == PSMCT24) ma = 0;
    if (is16) ma = !(m & 0x80000000u);
    GLboolean cm[4] = { (m & full) != full, ((m >> 8) & full) != full, ((m >> 16) & full) != full, (GLboolean)ma };
    glColorMask(cm[0], cm[1], cm[2], cm[3]);
    /* FBMSK bits inside a written channel: merge with the old pixel in the resolve pass */
    u32 bitmask = 0;
    for (int c = 0; c < 3; c++) { u32 b = (m >> (8 * c)) & full; if (cm[c] && b) bitmask |= b << (8 * c); }
    if (!is16 && st.fpsm != PSMCT24 && cm[3] && (m >> 24)) bitmask |= m & 0xff000000u;

    glUseProgram(prog);
    U2f(U.rtsize, (float)t->w, (float)t->ah);
    U1f(U.half, 0.5f / S);
    U1f(U.yoff, (float)yoff);
    U1i(U.tme, st.tme);
    U1i(U.mxl, (int)mxl_use);
    if (mxl_use) {
        U1i(U.mmin, (int)st.mmin); U1i(U.lcm, (int)st.lcm); U1i(U.mipl, (int)st.mipl); U1f(U.mipk, mipk);
        U1f(U.mipmin, skip0 ? 1.0f : 0.0f);   /* level 0 not decoded (not reached, or not uploaded): never sample its placeholder */
        for (u32 k = 1; k <= mxl_use; k++) { glActiveTexture(GL_TEXTURE0 + k); glBindTexture(GL_TEXTURE_2D, miptex[k]); }
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    if (st.tme) {
        U1i(U.fst, st.fst); U1i(U.tfx, st.tfx); U1i(U.tcc, st.tcc);
        int lin = st.mmag;   /* magnification filter stands in for both */
        U1i(U.linear, lin);
        U1i(U.rt24, rt24); U1i(U.aem, st.aem); U1f(U.ta0, (float)st.ta0);
        U2f(U.tsize, (float)(1u << st.tw), (float)(1u << st.th));
        U4f(U.tmap, tmx, tmy, tox, toy);
        U2i(U.wrap, st.wms, st.wmt);
        U4i(U.region, st.minu, st.maxu, st.minv, st.maxv);
    }
    U1i(U.filmon, film != NULL);
    if (film) {
        U2f(U.filmsz, (float)film->film_w, (float)film->film_h); U2f(U.filmth, (float)film->film_th0, (float)film->film_th1);
        glActiveTexture(GL_TEXTURE0 + 7); glBindTexture(GL_TEXTURE_2D, film->film); glActiveTexture(GL_TEXTURE0); n_film_draws++;
    }
    U1i(U.atst, st.atst); U1i(U.aref, st.aref);
    U1i(U.fge, st.fge);
    U3f(U.fogcol, (float)(st.fogcol & 0xff), (float)((st.fogcol >> 8) & 0xff), (float)((st.fogcol >> 16) & 0xff));
    U1i(U.fba, st.fba);
    if (st.abe) {
        int as = st.alpha_a == 0, bs = st.alpha_b == 0, ds = st.alpha_d == 0;
        int ad = st.alpha_a == 1, bd = st.alpha_b == 1, dd = st.alpha_d == 1;
        int neg_s = (as - bs) < 0 && !ds, neg_d = (ad - bd) < 0 && !dd;
        U1i(U.abe, 1);
        U1i(U.csel, st.alpha_c);
        U1i(U.pabe, st.pabe);
        U4i(U.abd, as - bs, ds, ad - bd, dd);
        U2i(U.sgn, neg_s, neg_d);
        U1f(U.fix, (float)st.alpha_fix);
        if (g_fbfetch) { glDisable(GL_BLEND); U1i(U.beq, neg_s ? 1 : neg_d ? 2 : 0); }
        else glEnable(GL_BLEND);
        if (!g_fbfetch) glBlendEquationSeparate(neg_s ? GL_FUNC_REVERSE_SUBTRACT : neg_d ? GL_FUNC_SUBTRACT : GL_FUNC_ADD, GL_FUNC_ADD);
        if (!g_fbfetch) glBlendFuncSeparate(GL_ONE, GL_SRC1_COLOR, GL_ONE, GL_ZERO);
        if (st.alpha_c == 1) { static int once; if (!once++) LOG("gs: blend with destination alpha (approximated as 0x80)\n"); }
    } else {
        U1i(U.abe, 0);
        glDisable(GL_BLEND);
    }
    if (st.date) { static int once; if (!once++) LOG("gs: destination alpha test not supported\n"); }

    static int no_wrap = -1; if (no_wrap < 0) no_wrap = getenv("GS_NO_WRAP") != 0;   /* GS_NO_WRAP=1: clamp as before (comparison) */
    int wrap = st.abe && !st.colclamp && !no_wrap;
    int merge = !g_fbfetch && wprog && (wrap || bitmask);
    if (g_fbfetch) {
        U1i(U.cwrap, wrap);
        U4i(U.fbmask, bitmask & 0xff, (bitmask >> 8) & 0xff, (bitmask >> 16) & 0xff, bitmask >> 24);
        if (wrap) n_wrap++;
        if (bitmask) n_bitmask++;
    }
    if (merge) {
        wrap_begin(t, need_z ? t->ztex : 0, cm, bitmask != 0, srect, tex);
        if (wrap && !n_wrap++) LOG("gs: colour wrap (COLCLAMP 0) drawing at frame %llu\n", (unsigned long long)g_frame);
        if (bitmask && !n_bitmask++) LOG("gs: FBMSK %08x (bits inside channels) at frame %llu\n", st.fbmsk, (unsigned long long)g_frame);
    }

    ft_state += __rdtsc() - tc0; tc0 = __rdtsc();
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    GLint first = vbo_put(vb, n);
    GLenum mode = st.prim == 1 ? GL_LINES : GL_TRIANGLES;
    int edges = sprite_edges(&st, n, first);

    /* alpha test: pass 1 draws what passes; pass 2 what fails, with AFAIL's masks */
    int two = st.atst != 1 && st.afail != 0;
    if (st.atst != 0 || !two) {
        U1i(U.afail_pass, 0);
        glDrawArrays(mode, first, n);
    }
    if (two) {
        U1i(U.afail_pass, 1);
        switch (st.afail) {
        case 1: glColorMask(cm[0], cm[1], cm[2], cm[3]); glDepthMask(0); break;   /* FB_ONLY */
        case 2: glColorMask(0, 0, 0, 0); break;                                   /* ZB_ONLY */
        case 3: glColorMask(cm[0], cm[1], cm[2], 0); glDepthMask(0); break;       /* RGB_ONLY */
        }
        glDrawArrays(mode, first, n);
    }
    if (edges) uvr_off();
    if (merge) wrap_end(t, cm, wrap, bitmask, bitmask != 0);
    t->dirty = 1; t->clean = 0;
    if (g_dump_presents == 2 && (st.fbp == 0 || st.fbp == 0x700)) {   /* F9 dump: which draw makes pure black pixels */
        static u32 was[2]; static int seq = -1;
        if (seq != g_dump_seq) { seq = g_dump_seq; was[0] = was[1] = ~0u; }
        /* this batch's buffer: yoff rows into the target find_target gave (FBP 0x700 can sit inside FBP 0's) */
        u32 w = t->w < 512 ? t->w : 512, h = t->hmax > yoff ? t->hmax - yoff : 0;
        if (h > 224) h = 224;
        u32 *px = w && h ? malloc((size_t)w * h * 4) : NULL, blk = 0;
        if (px) target_read(t, 0, yoff, w, h, px);
        for (u32 i = 0; px && i < w * h; i++) blk += (px[i] & 0xffffff) == 0;
        int k = st.fbp != 0;
        if (px && was[k] != ~0u && blk > was[k] + 8) {
            LOG("gs:   BLACK +%u (now %u) in fb %x after batch %llu: tex %x/%x mxl %u skip0 %d abe %u(%u%u%u%u) fix %u clamp %u/%u merge %d\n",
                blk - was[k], blk, st.fbp, (unsigned long long)n_batches, st.tbp, st.tpsm, mxl_use, skip0,
                st.abe, st.alpha_a, st.alpha_b, st.alpha_c, st.alpha_d, st.alpha_fix, st.wms, st.wmt, merge);
            char name[600]; snprintf(name, sizeof name, "%s/black_%x_%llu.ppm", shot_dir ? shot_dir : ".", st.fbp, (unsigned long long)n_batches);
            FILE *f = fopen(name, "wb");
            if (f) { fprintf(f, "P6\n%u %u\n255\n", w, h);
                for (u32 i = 0; i < w * h; i++) { u8 c[3] = { (u8)px[i], (u8)(px[i] >> 8), (u8)(px[i] >> 16) }; fwrite(c, 1, 3, f); }
                fclose(f); }
        }
        if (px) was[k] = blk;
        free(px);
    }
    ft_draw += __rdtsc() - tc0;
    n_batches++; n_draw_verts += n;
}

/* ---- coherence with local memory -------------------------------------------- */
void gsgl_sync_vram(u32 b0, u32 b1) {
    gsgl_flush();   /* always: skipping it when no target overlaps changed the picture (2026-11-22) */
    for (int i = 0; i < NT; i++)
        if (tg[i].used && tg[i].dirty && overlaps(&tg[i], b0, b1)) {
            u32 r0, r1; rows_for_blocks(&tg[i], b0, b1, &r0, &r1);
            target_download_rows(&tg[i], r0, r1);
        }
}

/* Texture decode from memory a target covers. Exact would be a write-back
 * every time the target was drawn to since. Woodward Camp textures meshes
 * from TBP 0 (inside frame buffer 0) while drawing into that same buffer, ~20
 * times a frame, each a GPU stall. Those texels are whatever is being drawn,
 * so a write-back once per frame per target is used instead; GS_EXACT_SYNC=1
 * restores the exact behaviour. Not checked against hardware. */
static u64 n_sync_skipped, n_async_reads;
/* Asynchronous variant of the above (default): when present() ends a frame,
 * the page rows textures read from dirty targets during that frame are read
 * back into a pixel buffer object without waiting; the next frame's first
 * texture read from that target copies them into local memory. A synchronous
 * glReadPixels here made the CPU wait for the GPU about once a frame, which
 * was the in-game stutter (490 of 8340 frames over 17 ms -> 16). */
#define CAP_EVERY 2   /* capture every 2nd frame into one of two buffers, use it 2 frames later */
static void async_issue(target *t) {
    if (!t->want_rows || !t->dirty || !t->hmax) { t->want_rows = 0; return; }
    if (g_frame % CAP_EVERY) return;                 /* keep collecting rows until the next capture frame */
    int k = (int)((g_frame / CAP_EVERY) & 1);
    if (t->cap[k].pending) return;                   /* not consumed yet: skip this capture */
    u32 ph = page_h(t->psm), lo = 31, hi = 0;
    for (u32 r = 0; r < 32; r++) if (t->want_rows & (1u << r)) { if (r < lo) lo = r; if (r > hi) hi = r; }
    u32 y0 = lo * ph, y1 = (hi + 1) * ph;
    if (y1 > t->hmax) y1 = t->hmax;
    if (y1 <= y0) { t->want_rows = 0; return; }
    u32 bytes = t->w * (y1 - y0) * 4;
    if (!t->cap[k].pbo) glGenBuffers(1, &t->cap[k].pbo);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, t->cap[k].pbo);
    if (t->cap[k].bytes < bytes) { glBufferData(GL_PIXEL_PACK_BUFFER, bytes, NULL, GL_STREAM_READ); t->cap[k].bytes = bytes; }
    if (!target_read(t, 0, y0, t->w, y1 - y0, (u32 *)0)) { glBindBuffer(GL_PIXEL_PACK_BUFFER, 0); return; }   /* not read: no capture (rows stay wanted) */
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    t->cap[k].rows = t->want_rows; t->cap[k].y0 = y0; t->cap[k].h = y1 - y0; t->cap[k].pending = 1; t->cap[k].frame = g_frame;
    t->want_rows = 0;
    n_async_reads++;
}
/* copy the newest capture that is at least CAP_EVERY frames old into local memory */
static void async_consume(target *t) {
    int k = -1;
    for (int j = 0; j < 2; j++)
        if (t->cap[j].pending && g_frame >= t->cap[j].frame + CAP_EVERY && (k < 0 || t->cap[j].frame > t->cap[k].frame)) k = j;
    if (k < 0) return;
    for (int j = 0; j < 2; j++) if (t->cap[j].pending && t->cap[j].frame <= t->cap[k].frame) t->cap[j].pending = 0;   /* older ones are superseded */
    glBindBuffer(GL_PIXEL_PACK_BUFFER, t->cap[k].pbo);
#ifdef __ANDROID__
    pack_bytes = t->cap[k].bytes;
#endif
    const u32 *pix = glMapBuffer(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY);
    if (pix) {
        u32 ph = page_h(t->psm);
        int s16 = t->psm == PSMCT16 || t->psm == PSMCT16S;
        for (u32 y = 0; y < t->cap[k].h; y++) {
            u32 gy = t->cap[k].y0 + y, r = gy / ph;
            if (!(t->cap[k].rows & (1u << r)) || (t->clean & (1u << r))) continue;   /* not asked for, or memory already exact */
            const u32 *row = pix + (size_t)y * t->w;
            if (!s16) gs_write_row32(t->psm, t->fbp, t->fbw, gy, t->w, row);
            else for (u32 x = 0; x < t->w; x++) {
                u32 c = row[x];
                gs_write_pixel(t->psm, t->fbp, t->fbw, x, gy,
                               ((c >> 3) & 31) | (((c >> 11) & 31) << 5) | (((c >> 19) & 31) << 10) | ((c >> 31) << 15));
            }
        }
        glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        u32 b0, b1; gs_rect_blocks(t->psm, t->fbp, t->fbw, 0, t->cap[k].y0, t->w, t->cap[k].h, &b0, &b1); bump_blocks(b0, b1);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
}
static void async_issue_all(void) {
    for (int i = 0; i < NT; i++) if (tg[i].used) async_issue(&tg[i]);
}

static void sync_for_texture(u32 b0, u32 b1) {
    /* 1 exact (default since mipmapping: the TBP 0 reads were level 0 of
     * mipmapped textures that are never sampled, now not decoded at all);
     * 0 GS_ASYNC_TEX_SYNC=1: write-back 2-4 frames late via PBO;
     * 2 GS_SYNC_PER_FRAME=1: once per frame, synchronous */
    static int mode = -1;
    if (mode < 0) mode = getenv("GS_ASYNC_TEX_SYNC") ? 0 : getenv("GS_SYNC_PER_FRAME") ? 2 : 1;
    gsgl_flush();
    for (int i = 0; i < NT; i++) {
        target *t = &tg[i];
        if (!t->used || !t->dirty || !overlaps(t, b0, b1)) continue;
        u32 r0, r1; rows_for_blocks(t, b0, b1, &r0, &r1);
        if (mode == 1) { target_download_rows(t, r0, r1); continue; }
        if (t->synced_frame != g_frame + 1) { t->synced_frame = g_frame + 1; t->synced_rows = 0; if (mode == 0) async_consume(t); }
        if (mode == 0) {
            for (u32 r = r0; r < r1 && r < 32; r++) t->want_rows |= 1u << r;
            n_sync_skipped++;
            continue;
        }
        for (u32 r = r0; r < r1 && r < 32; r++) {
            if (t->synced_rows & (1u << r)) { if (!(t->clean & (1u << r))) n_sync_skipped++; continue; }
            target_download_rows(t, r, r + 1);
            if ((t->clean & (1u << r)) || !t->dirty) t->synced_rows |= 1u << r;   /* not read back (no memory): tried again */
        }
    }
}

void gsgl_vram_written(u32 psm, u32 bp, u32 bw, u32 x, u32 y, u32 w, u32 h) {
    gsgl_flush();
    u32 b0, b1; gs_rect_blocks(psm, bp, bw, x, y, w, h, &b0, &b1);
    bump_blocks(b0, b1);
    for (int i = 0; i < NT; i++) {
        target *t = &tg[i];
        if (!t->used || !overlaps(t, b0, b1)) continue;
        if (t->fbw == bw && compat(t->psm, psm)) {
            if (bp == t->fbp) {
                /* no memory to grow: upload the rows the target holds; the rest stay in GS memory */
                if (!target_realloc(t, y + h)) h = y < t->ah ? t->ah - y : 0;
                if (h) target_upload(t, x, y, w, h);
            }
            else {
                u32 row = 32 * ppr_of(bw), ph = page_h(t->psm);
                u32 r0 = b0 > t->fbp ? (b0 - t->fbp) / row * ph : 0, r1 = (b1 - t->fbp) / row * ph + ph;
                if (r1 > t->hmax) r1 = t->hmax;
                if (r1 > r0) target_upload(t, 0, r0, t->w, r1 - r0);
            }
        } else {
            /* rows under the write were synced before it (clean); write back the rest */
            target_download(t);
            target_free(t);
        }
    }
}

/* ---- presentation ------------------------------------------------------------- */
volatile int g_dump_presents;   /* gs.c GS_DUMP_KEY: presents left in an F9 dump (see present_rect_) */
int g_dump_log_was;             /* gs.c: g_log_gs when F9 was pressed, restored after the dump */
static int dump_log_set;        /* the level the dump set (a LOG_GS_FROM switch during it is kept) */
static int shot_every = 30; static u64 shot_frame, shot_from, shot_to = ~0ull;
static void write_shot(const u32 *pix, u32 w, u32 h) {
    char name[512];
    snprintf(name, sizeof name, "%s/gs_%05llu_%ux%u.ppm", shot_dir ? shot_dir : ".", (unsigned long long)shot_frame, w, h);
    FILE *f = fopen(name, "wb");
    if (!f) return;
    fprintf(f, "P6\n%u %u\n255\n", w, h);
    for (u32 i = 0; i < w * h; i++) { u8 c[3] = { (u8)pix[i], (u8)(pix[i] >> 8), (u8)(pix[i] >> 16) }; fwrite(c, 1, 3, f); }
    fclose(f);
}

/* GS_FRAME_TIMES=1 (debug): per presented frame, the GPU time (timer queries,
 * read 4 frames later), the graphics thread's busy time between swaps (minus
 * its idle sleeps) and the swap wait; counts and worst values at exit, frames
 * over 16 ms logged with --log-frames. */
#define GL_TIME_ELAPSED 0x88BF
#define GL_QUERY_RESULT 0x8866
static int ftimes;
static GLuint fq_ids[4]; static int fq_n, fq_open;
static u64 ft_last_swap_end, ft_idle_at_swap;
static u64 ft_n, ft_nb, ft_gpu12, ft_gpu16, ft_busy12, ft_busy16, ft_swap8;
static double ft_gpu_max, ft_busy_max, ft_swap_max, ft_gpu_sum, ft_busy_sum;
static double qpc_ms(u64 t) { static double f; if (!f) { LARGE_INTEGER q; QueryPerformanceFrequency(&q); f = (double)q.QuadPart; } return (double)t * 1000.0 / f; }
static void ftimes_before_swap(u64 now) {
    extern u64 g_gst_idle_ticks; extern int g_log_frames;
    if (fq_open) { glEndQuery(GL_TIME_ELAPSED); fq_open = 0; }
    if (!ft_last_swap_end || g_frame < 600) return;
    double busy = qpc_ms(now - ft_last_swap_end - (g_gst_idle_ticks - ft_idle_at_swap));
    ft_nb++; ft_busy_sum += busy;
    if (busy > 12) ft_busy12++; if (busy > 16) ft_busy16++; if (busy > ft_busy_max) ft_busy_max = busy;
    static u64 d0, t0, b0, r0;   /* what the frame did: texture decodes (texels), batches, read-backs; the clock, for perf */
    if (g_log_frames && busy > 16) LOG("frames: graphics thread busy %.1f ms at frame %llu (%llu decodes, %llu k texels, %llu batches, %llu downloads, ends %.4f s)\n", busy, (unsigned long long)g_frame,
        (unsigned long long)(n_decodes - d0), (unsigned long long)((n_dec_texels - t0) >> 10), (unsigned long long)(n_batches - b0), (unsigned long long)(n_downloads - r0), qpc_ms(now) / 1000.0);
    d0 = n_decodes; t0 = n_dec_texels; b0 = n_batches; r0 = n_downloads;
}
static u64 ft_cyc0, ft_cyc1, ft_cyc_frames, ft_vcyc0, ft_vcyc1, ft_wall0, ft_wall1;   /* graphics thread CPU cycles (QueryThreadCycleTime) from frame 6500 */
static void ftimes_after_swap(u64 t0, u64 t1) {
    if (g_frame >= 6500) {
        extern HANDLE g_gst_vu_thread;   /* split graphics threads: the VU stage's cycles too */
        ULONG64 c, cv = 0; QueryThreadCycleTime(GetCurrentThread(), &c);
        if (g_gst_vu_thread) QueryThreadCycleTime(g_gst_vu_thread, &cv);
        if (!ft_cyc0) { ft_cyc0 = c; ft_vcyc0 = cv; ft_wall0 = t1; } else { ft_cyc1 = c; ft_vcyc1 = cv; ft_wall1 = t1; ft_cyc_frames++; }
    }
    extern u64 g_gst_idle_ticks; extern int g_log_frames;
    if (!fq_ids[0]) glGenQueries(4, fq_ids);
    double sw = qpc_ms(t1 - t0);
    if (g_frame >= 600) { if (sw > 8) ft_swap8++; if (sw > ft_swap_max) ft_swap_max = sw; }
    if (fq_n >= 4) {   /* the query issued 4 frames ago */
        unsigned long long ns = 0; glGetQueryObjectui64v(fq_ids[fq_n & 3], GL_QUERY_RESULT, &ns);
        double g = (double)ns / 1e6;
        if (g_frame >= 600) {
            ft_n++; ft_gpu_sum += g;
            if (g > 12) ft_gpu12++; if (g > 16) ft_gpu16++; if (g > ft_gpu_max) ft_gpu_max = g;
            if (g_log_frames && g > 16) LOG("frames: GPU %.1f ms for a frame before %llu\n", g, (unsigned long long)g_frame);
        }
    }
    glBeginQuery(GL_TIME_ELAPSED, fq_ids[fq_n & 3]); fq_open = 1; fq_n++;
    ft_last_swap_end = t1; ft_idle_at_swap = g_gst_idle_ticks;
}
static void ftimes_report(void) {
    if (!ft_n || !ft_nb) return;
    {   extern u64 g_ft_kind[8]; static const char *nm[6] = { "vif1+vu1", "gif", "vu1 start", "present", "flush", "other" };
        if (ft_cyc_frames) LOG("gs: graphics thread %.2f Mcycles per frame from frame 6500\n", (double)(ft_cyc1 - ft_cyc0) / ft_cyc_frames / 1e6);
        if (ft_cyc_frames) LOG("gs: %.3f ms wall time per presented frame from frame 6500 (with --turbo: the pipeline's speed)\n", qpc_ms(ft_wall1 - ft_wall0) / ft_cyc_frames);
        if (ft_cyc_frames && ft_vcyc1) LOG("gs: VU stage %.2f Mcycles per frame from frame 6500 (the line above is the GS stage)\n", (double)(ft_vcyc1 - ft_vcyc0) / ft_cyc_frames / 1e6);
        LOG("gs: graphics thread ms per frame (whole run):");
        for (int k = 0; k < 6; k++) LOG(" %s %.2f", nm[k], qpc_ms(g_ft_kind[k]) / (double)fq_n);
        LOG("\n"); }
    LOG("gs: frame times (from frame 600): GPU avg %.1f ms, %llu over 12, %llu over 16, worst %.1f; "
        "graphics thread busy avg %.1f ms, %llu over 12, %llu over 16, worst %.1f; swap waits %llu over 8 ms, worst %.1f\n",
        ft_gpu_sum / ft_n, (unsigned long long)ft_gpu12, (unsigned long long)ft_gpu16, ft_gpu_max,
        ft_busy_sum / ft_nb, (unsigned long long)ft_busy12, (unsigned long long)ft_busy16, ft_busy_max,
        (unsigned long long)ft_swap8, ft_swap_max);
}

#ifndef _WIN32
int gsgl_presents_over_1s(void) { return -1; }   /* the present watchdog is Windows-only */
#endif
static void present_rect_(u32 fbp, u32 fbw, u32 psm, u32 dbx, u32 dby, u32 w, u32 h);
void gsgl_present_rect(u32 fbp, u32 fbw, u32 psm, u32 dbx, u32 dby, u32 w, u32 h) {
    if (ft_from == ~0ull) ft_from = getenv("FT_FROM") ? strtoull(getenv("FT_FROM"), 0, 10) : 0;
    if (g_frame == ft_from) { ft_tex = ft_state = ft_draw = ft_present = n_selfcopy = 0; ft_from_cyc = __rdtsc(); }
#ifdef __ANDROID__
    surf_service();
#endif
    u64 c = __rdtsc(); present_rect_(fbp, fbw, psm, dbx, dby, w, h); ft_present += __rdtsc() - c;
}
/* The highest scale this GPU's textures allow (read once in gsgl_init): a target is up to
 * 2048 GS pixels wide (FBW 32) and 1024 tall. */
static int scale_max = SMAX;   /* atomic: lowered by this thread (GPU limit, scale_fallback), read by the menu (EE thread) */
int gsgl_scale_max(void) { return __atomic_load_n(&scale_max, __ATOMIC_ACQUIRE); }
static void scale_limits(void) {
    GLint mt = 0, vp[2] = { 0, 0 };
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &mt); glGetIntegerv(GL_MAX_VIEWPORT_DIMS, vp);
    if (vp[0] && vp[0] < mt) mt = vp[0];
    if (vp[1] && vp[1] < mt) mt = vp[1];
    int m = mt / 2048;
    __atomic_store_n(&scale_max, m < 1 ? 1 : m > SMAX ? SMAX : m, __ATOMIC_RELEASE);
    LOG("gs: GPU texture limit %d, so at most %dx\n", mt, gsgl_scale_max());
}
static int scale_cap(int s) { int m = gsgl_scale_max(); return s < 1 ? 1 : s > m ? m : s; }
/* out of graphics memory at this scale: the highest scale becomes one lower (presenting thread = this thread) */
static void scale_fallback(void) {
    if (S > 1 && gsgl_scale_max() > S - 1) {
        __atomic_store_n(&scale_max, S - 1, __ATOMIC_RELEASE);
        LOG("gs: out of graphics memory at %dx: %dx from the next frame, and at most %dx in this run\n", S, S - 1, S - 1);
    }
}
/* The chosen internal resolution: 1..8, or 0 = match the window. Written by the menu (EE
 * thread), read by the presenting thread, which alone changes S; one int, so no torn value. */
static int scale_set = -1;   /* -1: not set yet (gsgl_init); atomic: menu thread writes, presenting thread reads */
static int scale_now = 1;    /* S as published to the menu */
void gsgl_request_scale(int s) { __atomic_store_n(&scale_set, s, __ATOMIC_RELEASE); }
int gsgl_scale(void) { return __atomic_load_n(&scale_now, __ATOMIC_ACQUIRE); }   /* in use now */
int gsgl_scale_setting(void) { int s = __atomic_load_n(&scale_set, __ATOMIC_ACQUIRE); return s < 0 ? gsgl_scale() : s; }   /* chosen (0 = match) */
static int match_lvh, match_lh, match_same, match_want;   /* match: picture height and game rows, unchanged for match_same presents */
/* a new internal resolution (in-game menu, match): every target gives its drawing back
 * to GS memory and goes, depth buffers too; they come back at the new scale
 * from memory as the game draws (one frame at PS2 detail) */
static void apply_scale(int s) {
    s = scale_cap(s);
    if (s == S) return;
    gsgl_flush();
    for (int i = 0; i < NT; i++) if (tg[i].used) { target_download(&tg[i]); target_free(&tg[i]); }
    for (int i = 0; i < 16; i++) if (zt[i].used) { glDeleteTextures(1, &zt[i].tex); memset(&zt[i], 0, sizeof zt[i]); }
    /* the scratch textures only grow: drop them so a lower scale does not keep 8x sizes (re-made on demand) */
    if (fb_tex) glDeleteTextures(1, &fb_tex);
    if (wrap_tex) glDeleteTextures(1, &wrap_tex);
    if (wrap_fbo) glDeleteFramebuffers(1, &wrap_fbo);   /* an unbound FBO keeps a deleted attachment alive */
    if (old_tex) glDeleteTextures(1, &old_tex);
    fb_tex = wrap_tex = wrap_fbo = old_tex = 0; fb_w = fb_h = wrap_w = wrap_h = old_w = old_h = 0;
    LOG("gs: 3D resolution %dx -> %dx\n", S, s);
    S = s;
    __atomic_store_n(&scale_now, s, __ATOMIC_RELEASE);
}

/* ---- screenshots: F12 (unless a bmx2.ini key binding uses it) saves the window's picture at output
 * resolution, without the pause menu, as screenshots\bmx2_<date>_<time>.png in the game folder. The
 * graphics thread reads the pixels at the next present; a thread of its own writes the PNG (stored
 * deflate blocks: no compression library; 3440x1440 is about 15 MB) under a new name only (exclusive
 * create). One writer at a time: a request meanwhile is skipped and logged. Exit waits for it. */
#include <errno.h>
#include <time.h>
#ifndef VK_F12
#define VK_F12 0x7B   /* the Windows code; plat_sdl.c maps F1..F12 from scancodes */
#endif
#ifndef PATH_SEP
#ifdef _WIN32
#define PATH_SEP "\\"
#else
#define PATH_SEP "/"
#endif
#endif
#ifdef _WIN32
#include <direct.h>   /* _mkdir (plat.h maps it on POSIX) */
#else
#include <pthread.h>
#endif
static volatile int shot_request, shot_writers;
int gsgl_screenshot_key_free(void) {       /* F12 is not one of the player's key bindings */
    for (int k = 0; k < CFG_NKEYS; k++) if (g_cfg.keys[k][0] == VK_F12 || g_cfg.keys[k][1] == VK_F12) return 0;
    return 1;
}
void gsgl_request_screenshot(void) { __atomic_fetch_add(&shot_request, 1, __ATOMIC_ACQ_REL); }   /* presses, counted */
static u32 png_crc_tab[256];
static u32 png_crc(u32 c, const u8 *p, size_t n) {
    if (!png_crc_tab[1]) for (u32 i = 0; i < 256; i++) { u32 v = i; for (int k = 0; k < 8; k++) v = v & 1 ? 0xedb88320u ^ (v >> 1) : v >> 1; png_crc_tab[i] = v; }
    c = ~c; while (n--) c = png_crc_tab[(c ^ *p++) & 0xff] ^ (c >> 8);
    return ~c;
}
static void be32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
static int png_chunk(FILE *f, const char *type, const u8 *data, size_t n) {   /* 1 = written */
    u8 hd[8]; be32(hd, (u32)n); memcpy(hd + 4, type, 4);
    u32 c = png_crc(0, hd + 4, 4); c = png_crc(c, data, n);
    u8 tl[4]; be32(tl, c);
    return fwrite(hd, 1, 8, f) == 8 && (!n || fwrite(data, 1, n, f) == n) && fwrite(tl, 1, 4, f) == 4;
}
typedef struct { u32 *pix; int w, h; } shot_job;
#ifdef _WIN32
static DWORD WINAPI shot_thread(void *arg) {
#else
static void *shot_thread(void *arg) {
#endif
    shot_job *j = arg; int w = j->w, h = j->h, ok = 0;
    size_t row = 1 + (size_t)w * 3, raw = row * (size_t)h, nb = (raw + 65534) / 65535;
    size_t idat = 2 + raw + 5 * nb + 4;      /* zlib header, stored blocks (5-byte headers), Adler-32 */
    u8 *z = idat <= 0x7fffffffu ? malloc(idat) : NULL;   /* one IDAT chunk: PNG chunks hold 2^31-1 bytes at most */
    char name[160];
    if (z) {
        size_t o = 0; z[o++] = 0x78; z[o++] = 0x01;
        u32 a = 1, b = 0; size_t left = raw, y = 0, x = 0;   /* stream position: row y, byte x within it */
        while (left) {
            u32 n = left > 65535 ? 65535 : (u32)left; left -= n;
            z[o++] = left ? 0 : 1; z[o++] = (u8)n; z[o++] = (u8)(n >> 8); z[o++] = (u8)~n; z[o++] = (u8)(~n >> 8);
            for (u32 i = 0; i < n; i++) {
                u8 v;
                if (x == 0) v = 0;              /* filter: none */
                else {                          /* GL rows are bottom-up; PNG rows top-down; RGBA -> RGB */
                    size_t px = (x - 1) / 3; int ch = (int)((x - 1) % 3);
                    v = (u8)(j->pix[(size_t)(h - 1 - (int)y) * w + px] >> (8 * ch));
                }
                z[o++] = v; a = (a + v) % 65521; b = (b + a) % 65521;
                if (++x == row) { x = 0; y++; }
            }
        }
        be32(z + o, (b << 16) | a); o += 4;
        time_t t = time(NULL); struct tm lt; char stamp[32];
#ifdef _WIN32
        localtime_s(&lt, &t);
#else
        localtime_r(&t, &lt);                    /* not localtime's shared buffer: other threads use it too */
#endif
        strftime(stamp, sizeof stamp, "%Y%m%d_%H%M%S", &lt);
        _mkdir("screenshots");
        /* written as screenshots/bmx2_<stamp>.<pid>.part (exclusive create: never shared with another
           writer or another copy of the game), then published under the first free bmx2_<stamp>[_n].png
           without replacing anything; a write cut short (exit) leaves only the .part file */
        char part[176];
#ifdef _WIN32
        unsigned pid = (unsigned)GetCurrentProcessId();
#else
        unsigned pid = (unsigned)getpid();
#endif
        snprintf(part, sizeof part, "screenshots" PATH_SEP "bmx2_%s.%u.part", stamp, pid);
        FILE *f = fopen(part, "wbx");
        if (f) {
            static const u8 sig[8] = { 137, 'P', 'N', 'G', 13, 10, 26, 10 };
            u8 ihdr[13]; be32(ihdr, (u32)w); be32(ihdr + 4, (u32)h);
            ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = ihdr[11] = ihdr[12] = 0;   /* 8-bit RGB, no interlace */
            ok = fwrite(sig, 1, 8, f) == 8 && png_chunk(f, "IHDR", ihdr, 13) && png_chunk(f, "IDAT", z, o)
                 && png_chunk(f, "IEND", NULL, 0);
            ok = fclose(f) == 0 && ok;
            int published = 0;
            for (int k = 1; ok && k < 100 && !published; k++) {   /* the same second: _2, _3 ... */
                if (k == 1) snprintf(name, sizeof name, "screenshots" PATH_SEP "bmx2_%s.png", stamp);
                else snprintf(name, sizeof name, "screenshots" PATH_SEP "bmx2_%s_%d.png", stamp, k);
#ifdef _WIN32
                if (MoveFileExA(part, name, 0)) published = 1;   /* no MOVEFILE_REPLACE_EXISTING */
                else if (GetLastError() != ERROR_ALREADY_EXISTS && GetLastError() != ERROR_FILE_EXISTS) break;
#else
                if (link(part, name) == 0) { unlink(part); published = 1; }   /* link never replaces */
                else if (errno == EEXIST) continue;
                else if (errno == EPERM || errno == EOPNOTSUPP || errno == ENOSYS || errno == EMLINK) {
                    /* no hard links here (FAT32, exFAT): rename onto a name that is free just before */
                    if (access(name, F_OK) != 0 && errno == ENOENT) { if (rename(part, name) == 0) published = 1; else break; }
                } else break;
#endif
            }
            ok = ok && published;
            if (!ok) remove(part);
        }
    }
    if (ok) LOG("screenshot: %s (%dx%d)\n", name, w, h);
    else LOG("screenshot: could not be saved (disk full, or the game folder is read only?)\n");
    free(z); free(j->pix); free(j);
    __atomic_fetch_sub(&shot_writers, 1, __ATOMIC_ACQ_REL);
    return 0;
}
static int start_shot_thread(shot_job *j) {   /* 1 = started; the thread frees j */
#ifdef _WIN32
    HANDLE t = CreateThread(NULL, 0, shot_thread, j, 0, NULL);
    if (t) CloseHandle(t);
    return t != NULL;
#else
    pthread_t t; pthread_attr_t a;   /* detached: nothing joins it, and its stack goes when it ends */
    if (pthread_attr_init(&a)) return 0;
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    int r = pthread_create(&t, &a, shot_thread, j);
    pthread_attr_destroy(&a);
    return r == 0;
#endif
}
/* exit (menu Exit, window close, Alt+F4, end of game): a screenshot being written is finished first, 5 s at most */
static void shot_wait_at_exit(void) {
    for (int i = 0; i < 500 && __atomic_load_n(&shot_writers, __ATOMIC_ACQUIRE) > 0; i++) Sleep(10);
}
/* graphics thread, before the menu overlay and the swap. glReadPixels waits for the frame and copies it
   (a hitch of that one frame: a screenshot is a rare, deliberate act); one writer at a time keeps the
   memory to one picture and its PNG (about 220 MB at 7680x4320) */
static void take_screenshot(int py, int cw, int ch) {   /* the picture's rows: ch of them, py above the bottom */
    static int hooked;
    if (!hooked) { hooked = 1; atexit(shot_wait_at_exit); }
    if (__atomic_fetch_add(&shot_writers, 1, __ATOMIC_ACQ_REL) >= 1) {
        __atomic_fetch_sub(&shot_writers, 1, __ATOMIC_ACQ_REL);
        LOG("screenshot: skipped (the last one is still being saved)\n");
        return;
    }
    shot_job *j = malloc(sizeof *j);
    u32 *pix = malloc((size_t)cw * ch * 4);
    if (j && pix) {
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, py, cw, ch, GL_RGBA, GL_UNSIGNED_BYTE, pix);
        j->pix = pix; j->w = cw; j->h = ch;
        if (start_shot_thread(j)) return;
    }
    LOG("screenshot: could not be taken (out of memory)\n");
    free(j); free(pix);
    __atomic_fetch_sub(&shot_writers, 1, __ATOMIC_ACQ_REL);
}

/* the in-game menu over the whole window (menu.c draws the picture, at the window's size) */
void menu_size(int cw, int ch, int *w, int *h); void menu_render(u32 *pix, int w, int h); int menu_version(void);
extern volatile int g_menu_tex_max;   /* menu.c: GL_MAX_TEXTURE_SIZE for menu_size, set here */
static void menu_overlay(int py, int cw, int ch) {   /* over the picture's rows: ch of them, py above the bottom */
    static GLuint mt; static int mver = -1, mw, mh;
    if (cw <= 0 || ch <= 0) return;
    if (!g_menu_tex_max) {   /* a very wide window on a GPU with a small limit: menu_size makes a smaller picture, stretched */
        GLint m = 0; glGetIntegerv(GL_MAX_TEXTURE_SIZE, &m);
        __atomic_store_n(&g_menu_tex_max, m > 0 ? m : 4096, __ATOMIC_RELEASE);
    }
    int w, h; menu_size(cw, ch, &w, &h);
    if (!mt || w != mw || h != mh) {
        if (mt) glDeleteTextures(1, &mt);
        mt = new_tex_try(w, h, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 0); mver = -1;
        if (!mt) { mw = mh = 0; static int said; if (!said++) LOG("menu: the GPU could not make the menu picture (%dx%d)\n", w, h); return; }
        mw = w; mh = h;
    }
    if (menu_version() != mver) {
        u32 *pix = malloc((size_t)mw * mh * 4);
        if (!pix && mver < 0) return;   /* nothing to show yet */
        if (pix) {
            int v = menu_version();
            menu_render(pix, mw, mh);
            for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; i++) {}   /* earlier errors are not this one's */
            glBindTexture(GL_TEXTURE_2D, mt);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, mw, mh, GL_RGBA, GL_UNSIGNED_BYTE, pix);
            free(pix);
            if (glGetError() == GL_NO_ERROR) mver = v;   /* else uploaded again next present */
            else if (mver < 0) return;                    /* nothing good to show yet */
        }
    }
    glViewport(0, py, cw, ch);
    glEnable(GL_BLEND);   /* batches leave their own equation (subtract, dual-source): set all of it */
    glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);   /* window alpha stays opaque */
    glUseProgram(cprog);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, mt);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glUniform4f(cu_dst, -1, 1, 1, -1);
    glUniform4f(cu_src, 0, 0, 1, 1);
    glUniform1i(cu_alpha1, 0);
    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisable(GL_BLEND);
}

static void present_rect_(u32 fbp, u32 fbw, u32 psm, u32 dbx, u32 dby, u32 w, u32 h) {
    { int set = __atomic_load_n(&scale_set, __ATOMIC_ACQUIRE); if (set > 0) apply_scale(set); else if (S > gsgl_scale_max()) apply_scale(S); }   /* returns at once if unchanged; Match: at the end; over scale_max: scale_fallback lowered it */
    int match_seen = 0;                       /* match: the picture was measured this present */
    gsgl_flush();
    async_issue_all();   /* this frame's texture-read rows: read back without waiting, used next frame */
    shot_frame++;
    int shot = shot_dir && shot_frame % shot_every == 0 && g_frame >= shot_from && g_frame <= shot_to;
    if (g_dump_presents) {   /* gs.c GS_DUMP_KEY (F9): 3 = logging from mid-frame, 2 = a whole frame logged next, 1 = shoot it */
        int left = --g_dump_presents;
        if (left == 2) { g_dump_seq++; dump_log_set = g_log_gs; LOG("gs: F9 dump frame start\n"); }   /* new dump: the texture and black-pixel lists start over */
        if (left == 1) { shot = 1; LOG("gs: F9 dump frame end (shot %llu)\n", (unsigned long long)shot_frame); }   /* write_shot: GS_SHOT, else "." */
        if (left == 0 && g_log_gs == dump_log_set) g_log_gs = g_dump_log_was;   /* the level from before F9 (--log-gs, LOG_GS_FROM) */
    }
    GLuint src = 0; float u0 = 0, v0 = 0, u1 = 0, v1 = 0; int sscale = 1;   /* sscale: source pixels per GS pixel */
    if (fbw && w && h && w <= 2048 && h <= 2048) {
        u32 yoff = 0;
        target *t = is_color_psm(psm) ? find_target(fbp, fbw, psm, &yoff) : 0;
        /* the display rows (beyond them the old full-height target read zeros). No memory for them: the
           drawing goes back to GS memory and this frame is shown from there (the path below for no target) */
        if (t && !target_realloc(t, dby + yoff + h)) { target_download(t); t = 0; }
        if (t) {
            src = t->tex; sscale = S;
            u0 = (float)dbx / t->w; u1 = (float)(dbx + w) / t->w;
            v0 = (float)(dby + yoff) / t->ah; v1 = (float)(dby + yoff + h) / t->ah;
            if (shot) {
                u32 *pix = malloc((size_t)w * h * 4);
                target_read(t, dbx, dby + yoff, w, h, pix);
                write_shot(pix, w, h); free(pix);
                /* GS_SHOT_TARGET=<fbp hex>: also shoot that target, taken as a 512x224 PSMCT16S buffer of FBW 8 (the shadow mask) */
                const char *e = getenv("GS_SHOT_TARGET");
                u32 oy = 0; target *o = e ? find_target((u32)strtoul(e, 0, 16), 8, PSMCT16S, &oy) : 0;
                if (o) { pix = malloc((size_t)512 * 224 * 4); target_read(o, 0, oy, 512, 224, pix); shot_frame++; write_shot(pix, 512, 224); shot_frame--; free(pix); }
            }
        } else {
            u32 *pix = malloc((size_t)w * h * 4);
            for (u32 y = 0; y < h; y++)
                for (u32 x = 0; x < w; x++) {
                    u32 v = gs_read_pixel(psm, fbp, fbw, dbx + x, dby + y);
                    if (psm == PSMCT16 || psm == PSMCT16S)
                        v = ((v & 31) << 3) | (((v >> 5) & 31) << 11) | (((v >> 10) & 31) << 19);
                    pix[y * w + x] = v | 0xff000000u;
                }
            stage_ensure(w, h);
            glBindTexture(GL_TEXTURE_2D, stage_tex);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pix);
            if (shot) write_shot(pix, w, h);
            free(pix);
            src = stage_tex; u1 = (float)w / stage_w; v1 = (float)h / stage_h;
        }
    }
    if (!shown) return;
    int cw, wh; client_size(&cw, &wh);
    int py, ch; picture_rows(wh, &py, &ch);   /* from here on ch: the picture's rows, py rows above the bottom */
    GLuint win = 0;   /* the window picture: DXGI's FBO (FreeSync) or the default one */
#ifdef _WIN32
    if (gl_dead) return;   /* the game is ending (gsgl_pump) */
    if (dxp_on() && cw > 0 && wh > 0 && !IsIconic(wnd)) {   /* minimised: drawn to the hidden helper, not presented */
        win = dxp_begin(cw, wh);
        if (!dxp_on()) { wgl_or_dead(); if (gl_dead) return; }   /* DXGI failed: SwapBuffers on the game window */
    }
    int no_win = dxp_on() && !win;   /* drawing to the 1x1 helper: no screenshot now (F12 stays pending) */
#else
    const int no_win = 0;
#endif
    glBindFramebuffer(GL_FRAMEBUFFER, win);
    glViewport(0, 0, cw, wh);
    glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST);
    glColorMask(1, 1, 1, 1);
    glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    if (src) {
        extern int ws_active(void);
        int ws = ws_active();                     /* once: the EE thread may change it meanwhile */
        int an = ws ? 16 : 4, ad = ws ? 9 : 3;   /* 4:3, or 16:9 with widescreen (as the cameras were made) */
        int vw = cw, vh = cw * ad / an;
        if (vh > ch) { vh = ch; vw = ch * an / ad; }
        if (g_cfg.stretch) { vw = cw; vh = ch; }
        if (__atomic_load_n(&scale_set, __ATOMIC_ACQUIRE) == 0 && h && vh >= 64) {   /* scale = match: enough rows for the
                                                  picture's height on screen (not a lost surface's 16x16 stand-in) */
            match_seen = 1;                    /* window and game picture unchanged for 30 presents (a resize, a movie) */
            if (vh != match_lvh || (int)h != match_lh) { match_lvh = vh; match_lh = (int)h; match_same = 0; }
            else if (match_same < 30) match_same++;
            else match_want = scale_cap((vh + (int)h - 1) / (int)h);   /* applied after this present's swap */
        }
        glViewport((cw - vw) / 2, py + (ch - vh) / 2, vw, vh);
        glUseProgram(cprog);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, src);
        int filt = __atomic_load_n(&g_cfg.filter, __ATOMIC_ACQUIRE);   /* once: the menu may change it meanwhile */
        static int bil = -1; if (bil < 0) bil = getenv("GS_PRESENT_BILINEAR") != 0;   /* old debug switch: smooth = bilinear */
        if (bil && filt == FILTER_SMOOTH) filt = FILTER_BILINEAR;
        if (filt == FILTER_SMOOTH && !pprog) filt = FILTER_BILINEAR;
        if (filt == FILTER_SHARP && !sprog) filt = FILTER_BILINEAR;
        GLint lin = filt == FILTER_NEAREST ? GL_NEAREST : GL_LINEAR;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, lin);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, lin);
        if (filt == FILTER_SMOOTH) {                  /* area filter (supersampling above 1x) */
            glUseProgram(pprog);
            glUniform4f(pu_dst, -1, 1, 1, -1);
            glUniform4f(pu_src, u0, v0, u1, v1);
        } else if (filt == FILTER_SHARP) {            /* whole-number nearest enlargement, bilinear for the rest */
            float sw = (float)(w * sscale), sh = (float)(h * sscale);
            float px = floorf((float)vw / sw), py = floorf((float)vh / sh);
            glUseProgram(sprog);
            glUniform4f(su_dst, -1, 1, 1, -1);
            glUniform4f(su_src, u0, v0, u1, v1);
            glUniform2f(su_pre, px < 1 ? 1 : px, py < 1 ? 1 : py);
        } else {
            glUniform4f(cu_dst, -1, 1, 1, -1);       /* GS row 0 at the top */
            glUniform4f(cu_src, u0, v0, u1, v1);
            glUniform1i(cu_alpha1, 1);
        }
        glBindVertexArray(vao);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    if (!match_seen) match_lvh = match_lh = match_same = match_want = 0;   /* match off, or no picture: start over */
    if (!no_win && __atomic_load_n(&shot_request, __ATOMIC_ACQUIRE)) {   /* F12: the picture as shown, before the menu overlay */
        int presses = __atomic_exchange_n(&shot_request, 0, __ATOMIC_ACQ_REL);
        if (presses > 1) LOG("screenshot: %d more presses before this frame skipped\n", presses - 1);
        if (presses > 0 && cw > 0 && ch > 0) take_screenshot(py, cw, ch);
    }
    { extern volatile int g_menu_visible; if (g_menu_visible) menu_overlay(py, cw, ch); }   /* in-game menu (menu.c) */
    {   /* GS_SHOT_WINDOW=1: with GS_SHOT, also save the presented window (debugging the present filter) */
        static int ww = -1; if (ww < 0) ww = getenv("GS_SHOT_WINDOW") != 0;
        if (ww && shot && !no_win && cw > 0 && ch > 0) {
            u32 *pix = malloc((size_t)cw * ch * 4), *flip = malloc((size_t)cw * ch * 4);
            glReadPixels(0, py, cw, ch, GL_RGBA, GL_UNSIGNED_BYTE, pix);
            for (int y = 0; y < ch; y++) memcpy(flip + (size_t)y * cw, pix + (size_t)(ch - 1 - y) * cw, (size_t)cw * 4);
            shot_frame += 2; write_shot(flip, (u32)cw, (u32)ch); shot_frame -= 2;
            free(pix); free(flip);
        }
    }
    {   /* fast-forward started or ended: choose the swap interval again now, from this one read */
        extern volatile int g_fast_forward;
        int ff = __atomic_load_n(&g_fast_forward, __ATOMIC_ACQUIRE);
        if (ff != ff_now) { ff_now = ff; __atomic_store_n(&vsync_recheck, 1, __ATOMIC_RELEASE); }
    }
    /* the request is taken with one exchange: a menu request after it is kept for the next present, not cleared */
    if (__atomic_exchange_n(&vsync_recheck, 0, __ATOMIC_ACQ_REL) | (frames_since_check++ % 120 == 0)) choose_vsync();
    LARGE_INTEGER t0, t1, fq; QueryPerformanceCounter(&t0);
    if (ftimes) ftimes_before_swap((u64)t0.QuadPart);
#ifdef _WIN32
    LONGLONG pw_t0 = present_watch_begin();
    int swapped = 1;   /* 0: no picture reached the screen (minimised, occluded) */
    if (dxp_on()) {
        swapped = dxp_present(vsync_interval);
        if (!dxp_on()) wgl_or_dead();   /* the DXGI present failed and turned off: SwapBuffers from the next frame */
    } else swap_now();
#else
    int swapped = 1;
    swap_now();
#endif
    QueryPerformanceCounter(&t1); QueryPerformanceFrequency(&fq);
#ifdef _WIN32
    present_watch_end(pw_t0);
#endif
    if (ftimes) ftimes_after_swap((u64)t0.QuadPart, (u64)t1.QuadPart);
    swap_wait_ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / fq.QuadPart;
    /* Match: after the picture shown, only when this present measured a real picture that has
       stayed the same for 30 presents (the targets come back at the new scale next frame) */
    if (match_seen && match_same >= 30 && match_want && __atomic_load_n(&scale_set, __ATOMIC_ACQUIRE) == 0) apply_scale(match_want);
    {   /* time between presents as the screen gets them: a gap over 20 ms is a frame shown twice */
        static LARGE_INTEGER last; static int have;
        extern volatile int g_menu_open;
        int menu = g_menu_open || !swapped;       /* once: it may close meanwhile; no picture presented counts as menu */
        if (menu) have = -1;             /* the in-game menu's presents are not frames, nor the gap after it */
        else if (have > 0 && g_frame > 60) {
            double gap = (double)(t1.QuadPart - last.QuadPart) * 1000.0 / fq.QuadPart;
            n_presents++;
            if (gap > 20) {
                n_present_gaps++; if (g_frame > 6600) n_present_gaps_late++;
                extern int g_log_frames;
                if (g_log_frames) LOG("frames: present gap %.1f ms at frame %llu\n", gap, (unsigned long long)g_frame);
            }
            if (gap > present_gap_max && g_frame > 6600) present_gap_max = gap;
        }
        if (!menu) have = 1;
        last = t1;
    }
}

/* Frame pacing by the display. With vsync off the game paced itself to the
 * PS2's 59.94 Hz while a 60 Hz monitor scans out at 60.00: the two drift, and
 * every ~16 s a frame is shown twice or skipped, plus uneven frame timing.
 * If the window's monitor runs at 60 Hz (or a multiple up to 480 Hz), swap with
 * interval refresh/60 and let SwapBuffers line frames up with the scan-out
 * (pace() in kernel.c then times 60.00 Hz instead of 59.94). A refresh between
 * the multiples (75, 100, 144, 165 Hz...) swaps with interval 1: the timer
 * still paces 60.00 Hz (one rule with the multiples, kernel.c pace()) and each frame waits for
 * the next scan-out (no tearing; a frame shows for 1-2 refreshes at 100 Hz,
 * 2-3 at 144). Under 59 Hz, a
 * hidden window, turbo, NO_VSYNC=1, or a monitor driven by another graphics
 * chip than the renderer (display_on_other_chip, unless vsync_two_chip = 1)
 * keep the timer pacing with vsync off. Checked again every 120 presents, so
 * moving the window to another monitor switches mode. */
static int gpu_vendor(const char *s);
static int gl_vendor;   /* of the context's renderer, set at start-up */
#ifdef __ANDROID__
static int display_hz(void) { return g_android_hz; }
static int display_on_other_chip(void) { return 0; }
#elif !defined(_WIN32)
static int display_hz(void) {
    SDL_DisplayMode m; int i = SDL_GetWindowDisplayIndex(win);
    return i >= 0 && !SDL_GetCurrentDisplayMode(i, &m) ? m.refresh_rate : 0;
}
static int display_on_other_chip(void) { return 0; }   /* Linux: PRIME offload is the system's choice (DRI_PRIME, __NV_PRIME_RENDER_OFFLOAD) */
#else
static int display_hz(void) {
    HMONITOR m = MonitorFromWindow(wnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXA mi; mi.cbSize = sizeof mi;
    if (!GetMonitorInfoA(m, (MONITORINFO *)&mi)) return 0;
    DEVMODEA dm; memset(&dm, 0, sizeof dm); dm.dmSize = sizeof dm;
    if (!EnumDisplaySettingsA(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm)) return 0;
    return (int)dm.dmDisplayFrequency;
}
#endif
/* 1 NVIDIA, 2 Intel, 3 AMD, 0 unknown */
static int gpu_vendor(const char *s) {
    if (!s) return 0;
    if (strstr(s, "NVIDIA")) return 1;
    if (strstr(s, "Intel")) return 2;
    if (strstr(s, "AMD") || strstr(s, "Radeon")) return 3;
    return 0;
}
#ifdef _WIN32
/* 1 when the window's monitor hangs on a different graphics chip than the one
 * rendering (a two-chip laptop: NVIDIA draws, the Intel chip drives the panel).
 * The picture is then copied between the chips, and the driver's vsync on that
 * path returned unevenly: on a GTX 1050 Ti + UHD 630 laptop, 52 of 940 riding
 * frames reached the screen over 20 ms apart with vsync and 3 without.
 * Without vsync the picture tears, most visibly in fullscreen; the setting
 * vsync_two_chip = 1 keeps vsync for players who prefer the stutter. */
static int display_on_other_chip(void) {
    HMONITOR m = MonitorFromWindow(wnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXA mi; mi.cbSize = sizeof mi;
    if (!gl_vendor || !GetMonitorInfoA(m, (MONITORINFO *)&mi)) return 0;
    DISPLAY_DEVICEA dd;
    for (DWORD i = 0; dd.cb = sizeof dd, EnumDisplayDevicesA(NULL, i, &dd, 0); i++)
        if (!strcmp(dd.DeviceName, mi.szDevice)) { int v = gpu_vendor(dd.DeviceString); return v && v != gl_vendor; }
    return 0;
}
#endif
static void choose_vsync(void) {
    static int env_off = -1;
    if (env_off < 0) env_off = getenv("NO_VSYNC") != 0;
    /* ff_now: fast-forward as the present last read it (one read, below); a vsync wait would hold
       frames to the display rate */
    int no_vsync = env_off || !__atomic_load_n(&g_cfg.vsync, __ATOMIC_ACQUIRE) || ff_now;   /* g_cfg.vsync: the in-game menu may change it */
    int want = 0, hz = shown ? display_hz() : 0, other = 0;
    int dx = dxp_on();   /* DXGI: the interval goes to each Present (dxpresent.c), 0 to 4 */
    if (shown && !g_turbo && !no_vsync && (dx || swap_interval_fn) &&
        (!(other = display_on_other_chip()) || g_cfg.vsync_two_chip))
    {
        for (int k = 1; k <= 8; k++) if (hz >= 59 * k && hz <= 61 * k) { want = k; break; }
        /* a refresh between the multiples (75, 100, 144, 165 Hz...): swap every refresh, and
           each frame waits for the next scan-out, so it shows for 1-2 refreshes at 100 Hz, 2-3
           at 144 (no tearing; a variable-refresh screen can show it at 60 Hz). The timer
           paces 60.00 Hz as at the multiples (one rule, kernel.c pace()). Under 59 Hz
           (a 50 Hz TV) waiting would slow the game: timer pacing
           as before. */
        if (!want && hz > 61) want = 1;
        /* DXGI: one refresh, the timer paces 60.00 Hz. With variable refresh (FreeSync) an interval of 4 at
           240 Hz made every 30 fps movie picture's frame take ~20 ms (Samsung LC49G95T, 2026-12-30). */
        if (dx && want > 1) want = 1;
    }
    /* a driver may refuse an interval (2 at 120 Hz): use the interval it took, 1 or else 0
       (timer pacing), and do not ask for the refused one again */
    static int last_other, last_hz, refused_want = -1, refused_got;
    if (!dx && !swap_interval_fn) want = vsync_interval;   /* no setter: the drawable keeps what apply_interval read back */
    if (want && want == refused_want && !dx) want = refused_got;
    if (want != vsync_interval && !dx && (!swap_interval_fn || !swap_interval_fn(want))) {   /* none: after DXGI, apply_interval kept the drawable's */
        int got = want > 1 && swap_interval_fn && swap_interval_fn(1) ? 1 : 0;
        if (!got && swap_interval_fn && !swap_interval_fn(0)) {
#ifdef _WIN32
            got = get_interval_fn ? get_interval_fn() : 0;   /* 0 refused too: the drawable keeps its interval */
            if (got < 0 || got > 8) got = 0;
#endif
        }
        LOG("gs: the driver refused swap interval %d: using %d\n", want, got);
        refused_want = want; refused_got = got; want = got;
    }
    int locked = want && hz >= 59 * want && hz <= 61 * want;
    if (want != vsync_interval || other != last_other || (want && hz != last_hz)) {
        __atomic_store_n(&vsync_interval, want, __ATOMIC_RELEASE); last_other = other; last_hz = hz;
        LOG("gs: %s (display %d Hz%s)\n", !want ? "vsync off, timer pacing" : locked ? "frames paced by vsync"
            : "vsync on, each frame held to the next refresh", hz,
            !other ? "" : g_cfg.vsync_two_chip ? ", driven by another graphics chip; vsync_two_chip = 1"
                                               : ", driven by another graphics chip");
    }
}
int gsgl_vsync_paced(void) { return __atomic_load_n(&vsync_interval, __ATOMIC_ACQUIRE) > 0; }   /* kernel.c: pace 60.00 Hz, and the frame stats leave out swap waits */
/* the graphics thread (gsthread.c) takes the context over from the EE thread */
#ifdef _WIN32
void gsgl_unbind_context(void) { wglMakeCurrent(NULL, NULL); }
void gsgl_bind_context(void) { if (!wglMakeCurrent(dc, glrc)) LOG("gs: cannot make the GL context current on the graphics thread\n"); }
#elif defined(__ANDROID__)
void gsgl_unbind_context(void) { eglMakeCurrent(egl_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT); }
void gsgl_bind_context(void) {
    if (!eglMakeCurrent(egl_dpy, egl_surf, egl_surf, egl_ctx)) LOG("gs: cannot make the GL context current on the graphics thread (%x)\n", eglGetError());
}
#else
void gsgl_unbind_context(void) {
    if (egl_ctx) eglMakeCurrent(egl_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    else SDL_GL_MakeCurrent(win, NULL);
}
void gsgl_bind_context(void) {
    if (egl_ctx ? !eglMakeCurrent(egl_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, egl_ctx) : SDL_GL_MakeCurrent(win, glctx) != 0)
        LOG("gs: cannot make the GL context current on the graphics thread\n");
}
#endif
double gsgl_swap_wait_ms(void) { return swap_wait_ms; }

void gsgl_stats(void) {
    LOG("gs: %llu batches, %llu vertices, %llu targets made, %llu downloads (%llu page rows), %llu texture decodes (%.0f MB cached), %llu batches off screen\n",
        (unsigned long long)n_batches, (unsigned long long)n_draw_verts, (unsigned long long)n_targets_made,
        (unsigned long long)n_downloads, (unsigned long long)n_dl_rows, (unsigned long long)n_decodes, (double)tc_texels * 4 / 1048576, (unsigned long long)n_culled);
    LOG("gs: %llu texture reads used an earlier write-back, %llu async read-backs\n", (unsigned long long)n_sync_skipped, (unsigned long long)n_async_reads);
    { extern volatile int g_film_drawn, g_film_seen;
      LOG("gs: movies: %d pictures, %d made sharp, %llu batches drawn from them\n", g_film_seen, g_film_drawn, (unsigned long long)n_film_draws); }
    if (n_lost_oom) LOG("gs: %llu draws lost: no graphics memory for their target\n", (unsigned long long)n_lost_oom);
    LOG("gs: %llu mipmapped batches, %llu of them never reach level 0 (not decoded), %llu more without a level 0 (TBP 0: held at level 1)\n",
        (unsigned long long)n_mip_batches, (unsigned long long)n_mip_skip0, (unsigned long long)n_mip_no0);
    LOG("gs: %llu flat batches sampled inside their sprites' texels (above 1x): %llu triangles, %llu axes under one texel\n",
        (unsigned long long)n_edge_batches, (unsigned long long)n_edge_tris, (unsigned long long)n_edge_axis_subtexel);
    if (fu_tex_on > 0) LOG("gs: As blends from textures: %llu, texel alpha > 0x80 in %llu, sampling a render target %llu, mip levels only %llu (both not checked; mip levels 1+ never checked)\n",
        (unsigned long long)n_as_tex, (unsigned long long)n_as_texhi, (unsigned long long)n_as_target, (unsigned long long)n_as_mipskip);
    if (n_presents) LOG("gs: %llu presents, %llu gaps over 20 ms (%llu after frame 6600, longest %.1f ms there)\n",
        (unsigned long long)n_presents, (unsigned long long)n_present_gaps, (unsigned long long)n_present_gaps_late, present_gap_max);
    if (ft_from_cyc) {
        double all = (double)(__rdtsc() - ft_from_cyc);
        LOG("gs: since FT_FROM: texture %.1f%%, state %.1f%%, draw %.1f%%, present %.1f%% of wall cycles; %llu self-copies\n",
            100 * ft_tex / all, 100 * ft_state / all, 100 * ft_draw / all, 100 * ft_present / all, (unsigned long long)n_selfcopy);
    }
}

/* ---- start-up ------------------------------------------------------------------- */
#ifdef _WIN32
static int set_pixel_format(HDC d) {
    PIXELFORMATDESCRIPTOR pfd = { sizeof pfd, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32 };
    int pf = ChoosePixelFormat(d, &pfd);
    return pf && SetPixelFormat(d, pf, &pfd);
}
/* the current drawable's vsync interval: k, or if that cannot be set, what the drawable has (choose_vsync retries) */
static void apply_interval(int k) {
    if (swap_interval_fn && swap_interval_fn(k)) { __atomic_store_n(&vsync_interval, k, __ATOMIC_RELEASE); return; }
    int got = get_interval_fn ? get_interval_fn() : 0;
    if (got < 0 || got > 8) got = 0;
    LOG("gs: vsync interval %d not set: it is %d\n", k, got);
    __atomic_store_n(&vsync_interval, got, __ATOMIC_RELEASE);
}
/* After DXGI turned off: OpenGL moves from the hidden helper window to the game window. The game window gets the
   helper's exact pixel format, so the same context fits it; the vsync interval goes to the new drawable; the helper
   window is destroyed by its own thread (gsgl_pump). 0: the context stays on the helper. */
static int use_window_dc(void) {
    HDC wdc = GetDC(wnd);
    PIXELFORMATDESCRIPTOR pfd; int pf = GetPixelFormat(dc);
    if (!wdc || !pf || !DescribePixelFormat(dc, pf, sizeof pfd, &pfd) || !SetPixelFormat(wdc, pf, &pfd) || !wglMakeCurrent(wdc, glrc)) {
        DWORD e = GetLastError();
        if (wdc) ReleaseDC(wnd, wdc);
        if (!wglMakeCurrent(dc, glrc)) no_ctx = 1;   /* a failed wglMakeCurrent leaves no context current */
        LOG("gs: OpenGL cannot draw to the game window (pixel format %d, error %lu)\n", pf, e);
        return 0;
    }
    dc = wdc;
    apply_interval(vsync_interval);
    __atomic_store_n(&vsync_recheck, 1, __ATOMIC_RELEASE);   /* DXGI capped the interval at 4: choose again */
    InterlockedExchange(&helper_drop, 1);
    return 1;
}
/* graphics thread, DXGI just turned off during play: on to SwapBuffers, or stop drawing and let the EE thread end
   the game as a closed window (code 5) */
static void wgl_or_dead(void) {
    if (use_window_dc()) { InterlockedExchange(&refit, 1); return; }
    LOG("gs: no way left to show the picture: the game ends (BMX2_PRESENT=gl starts with SwapBuffers)\n");
    InterlockedExchange(&gl_dead, 1);
    if (no_ctx) {
        /* no context at all: no more OpenGL may run on this thread, and the GS work cannot be skipped (SIGNAL and
           FINISH reach the EE through it). The EE thread ends the game at its next pump; if it waits on this
           thread instead, the game ends here */
        Sleep(6000);
        LOG("gs: the game thread did not end the game: ending it from the graphics thread\n");
        exit(5);
    }
}
static int start_again(int show_window, int scale, HGLRC legacy);
#endif
int gsgl_init(int show_window, int scale) {
    S = scale < 1 ? 1 : scale > SMAX ? SMAX : scale;   /* the GPU's limit is applied once the context is made */
    shown = show_window;
    fu_tex_on = getenv("GS_FEATURES") != 0 || g_log_gs;
    if (getenv("GS_OOM_TEST")) oom_test = atoi(getenv("GS_OOM_TEST"));
    shot_dir = getenv("GS_SHOT");
    if (getenv("GS_SHOT_EVERY")) shot_every = atoi(getenv("GS_SHOT_EVERY"));
    if (shot_every < 1) shot_every = 1;
    if (getenv("GS_FRAME_TIMES") && !ftimes) { extern int g_ft_on; ftimes = 1; g_ft_on = 1; atexit(ftimes_report); }
    /* GS_SHOT_FROM / GS_SHOT_TO=<frame>: only shoot inside that frame range */
    if (getenv("GS_SHOT_FROM")) shot_from = strtoull(getenv("GS_SHOT_FROM"), 0, 10);
    if (getenv("GS_SHOT_TO")) shot_to = strtoull(getenv("GS_SHOT_TO"), 0, 10);

#ifdef __ANDROID__
    if (shown && !g_android_window) { LOG("gs: no surface: no picture on the screen\n"); shown = 0; }
    if (!egl_start()) return 0;
    if (ftimes && !glGetQueryObjectui64v_) { LOG("gs: no GPU timer on this phone\n"); ftimes = 0; }
    swap_interval_fn = egl_interval;
    swap_interval_fn(0);   /* choose_vsync() decides at the first present */
#elif !defined(_WIN32)
    /* a run without a window (--no-window) and without a display (ssh, CI): an EGL context with no surface */
    if (!shown && !getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY")) {
        if (SDL_Init(SDL_INIT_EVENTS)) LOG("gs: SDL events: %s\n", SDL_GetError());
        if (!egl_headless_init()) return 0;
    } else {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) { LOG("gs: SDL video: %s\n", SDL_GetError()); return 0; }
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER)) LOG("gs: no gamepads (%s)\n", SDL_GetError());
    int ww = g_cfg.window_w ? g_cfg.window_w : 1280, wh = g_cfg.window_h ? g_cfg.window_h : (g_cfg.widescreen ? 720 : 960);
    int x = SDL_WINDOWPOS_CENTERED, y = SDL_WINDOWPOS_CENTERED;
    find_monitor();
    if (mon_found) {   /* fit into the usable area (the frame is the window manager's); keep the shape */
        if (wh > mon_rect.h) { ww = ww * mon_rect.h / wh; wh = mon_rect.h; }
        if (ww > mon_rect.w) { wh = wh * mon_rect.w / ww; ww = mon_rect.w; }
        x = mon_rect.x + (mon_rect.w - ww) / 2; y = mon_rect.y + (mon_rect.h - wh) / 2;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8); SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8); SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    char title[128]; { extern char g_version[64]; snprintf(title, sizeof title, "Dave Mirra Freestyle BMX 2 (%s)", g_version); }
    win = SDL_CreateWindow(title, x, y, ww, wh,
                           SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | (shown ? SDL_WINDOW_SHOWN : SDL_WINDOW_HIDDEN));
    if (!win) { LOG("gs: SDL window: %s\n", SDL_GetError()); return 0; }
    if (shown && g_cfg.fullscreen) set_fullscreen(g_cfg.fullscreen);
    glctx = SDL_GL_CreateContext(win);
    if (!glctx) { LOG("gs: no OpenGL 3.3 core context (%s)\n", SDL_GetError()); return 0; }
    SDL_GL_MakeCurrent(win, glctx);
    swap_interval_fn = sdl_swap_interval;
    swap_interval_fn(0);   /* choose_vsync() decides at the first present */
    SDL_StopTextInput();   /* keys only: no input method on the game window */
    }
#else
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = wndproc; wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "bmx2recomp"; wc.hCursor = LoadCursor(NULL, IDC_ARROW); wc.style = CS_OWNDC;
    wc.hIcon = LoadIconA(wc.hInstance, MAKEINTRESOURCEA(1));   /* runtime/bmx2.rc; NULL in a build without it */
    RegisterClassA(&wc);
    int cw = g_cfg.window_w ? g_cfg.window_w : 1280, ch = g_cfg.window_h ? g_cfg.window_h : (g_cfg.widescreen ? 720 : 960);
    RECT r = { 0, 0, cw, ch };
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    int fw = (r.right - r.left) - cw, fh = (r.bottom - r.top) - ch;   /* the frame: borders and title bar */
    int ww = cw + fw, wh = ch + fh, x = CW_USEDEFAULT, y = CW_USEDEFAULT;
    EnumDisplayMonitors(NULL, NULL, mon_cb, 0);
    {
        const char *names[16]; int prim[16], wide[16], how = 0;
        for (int i = 0; i < nmons; i++) {
            names[i] = mons[i].name; prim[i] = mons[i].primary; wide[i] = mons[i].w == 3440 && mons[i].h == 1440; { void monitor_key(int, const char *const *, int, char *, size_t); monitor_key(i + 1, names, i, mons[i].key, sizeof mons[i].key); }
            LOG("gs: monitor %d: %s (%s, %dx%d%s)\n", i + 1, mons[i].name, mons[i].dev, mons[i].w, mons[i].h, mons[i].primary ? ", primary" : "");
        }
        int monitor_choose(int, const char *const *, const int *, const int *, int, const char *, int *);
        int k = monitor_choose(nmons, names, prim, wide, 1, getenv("GS_PRIMARY_MONITOR") ? "primary" : g_cfg.monitor, &how);
        int listed_primary = 0;
        for (int i = 0; i < nmons; i++) listed_primary |= prim[i];
        if ((how == 1 || how == 3) && !listed_primary && prim_found) {   /* the primary one is past the 16 listed */
            mon_rect = prim_rect; mon_found = 1; memcpy(mon_name, prim_name, sizeof mon_name);
        } else if (k >= 0) {
            mon_rect = mons[k].work; mon_found = 1 + (how == 0 && wide[k]);
            snprintf(mon_name, sizeof mon_name, "%s", mons[k].name);
        }
        if (how == 3) LOG("gs: monitor \"%s\" is not connected: the primary one is used\n", g_cfg.monitor);
    }
    if (!mon_found && prim_found) { mon_rect = prim_rect; mon_found = 1; memcpy(mon_name, prim_name, sizeof mon_name); }
    if (mon_found) {   /* fit the whole window, frame included, into the work area; the picture keeps its shape */
        int mw = mon_rect.right - mon_rect.left, mh = mon_rect.bottom - mon_rect.top;
        int aw = mw - fw, ah = mh - fh;   /* room for the client area */
        if (aw > 0 && ah > 0) {
            if (ch > ah) { cw = cw * ah / ch; ch = ah; }
            if (cw > aw) { ch = ch * aw / cw; cw = aw; }
            ww = cw + fw; wh = ch + fh;
        }
        x = mon_rect.left + (mw - ww) / 2; y = mon_rect.top + (mh - wh) / 2;
    }
    char title[128]; { extern char g_version[64]; snprintf(title, sizeof title, "Dave Mirra Freestyle BMX 2 (%s)", g_version); }
    wnd = CreateWindowA("bmx2recomp", title, WS_OVERLAPPEDWINDOW | (shown ? WS_VISIBLE : 0),
                        x, y, ww, wh, NULL, NULL, wc.hInstance, NULL);
    if (!wnd) return 0;
    /* a window with a pixel format cannot get a DXGI swap chain (E_ACCESSDENIED): the context is made on a
       hidden window; the game window gets the pixel format only if the DXGI present is not available */
    const char *pe = getenv("BMX2_PRESENT");
    int try_dx = shown && !force_gl && !(pe && !strcmp(pe, "gl"));
    if (shown && !try_dx && !force_gl) LOG("gs: BMX2_PRESENT=gl: SwapBuffers\n");
    helper = try_dx ? CreateWindowA("bmx2recomp", "", WS_POPUP, 0, 0, 1, 1, NULL, NULL, wc.hInstance, NULL) : NULL;
    dc = GetDC(helper ? helper : wnd);
    HGLRC legacy = NULL;
#define START_FAIL(...) do { LOG(__VA_ARGS__); return helper ? start_again(show_window, scale, legacy) : 0; } while (0)
    if (!set_pixel_format(dc)) START_FAIL("gs: no pixel format (error %lu)\n", GetLastError());
    legacy = wglCreateContext(dc);
    if (!legacy || !wglMakeCurrent(dc, legacy)) START_FAIL("gs: no OpenGL context (error %lu)\n", GetLastError());
    typedef HGLRC (WINAPI *create_fn)(HDC, HGLRC, const int *);
    create_fn create = (create_fn)(void *)wglGetProcAddress("wglCreateContextAttribsARB");
    if (!create) START_FAIL("gs: wglCreateContextAttribsARB missing\n");
    const int attrs[] = { 0x2091, 3, 0x2092, 3, 0x9126, 1, 0 };   /* 3.3 core */
    HGLRC core = create(dc, NULL, attrs);
    glrc = core;
    if (!core) START_FAIL("gs: no OpenGL 3.3 core context\n");
    if (!wglMakeCurrent(dc, core)) START_FAIL("gs: the OpenGL 3.3 context cannot be made current (error %lu)\n", GetLastError());
#undef START_FAIL
    wglDeleteContext(legacy);
    swap_interval_fn = (BOOL (WINAPI *)(int))(void *)wglGetProcAddress("wglSwapIntervalEXT");
    get_interval_fn = (int (WINAPI *)(void))(void *)wglGetProcAddress("wglGetSwapIntervalEXT");
    if ((uintptr_t)get_interval_fn <= 3 || (intptr_t)get_interval_fn == -1) get_interval_fn = NULL;   /* some drivers' "missing" */
    if ((uintptr_t)swap_interval_fn <= 3 || (intptr_t)swap_interval_fn == -1) swap_interval_fn = NULL;
    apply_interval(0);   /* choose_vsync() decides at the first present */
    { static int watching; if (!watching) { watching = 1; present_watch_start(); } }   /* once: start_again comes back here */
#endif
#define X(r, n, a) n = (r (APIENTRY *) a)(void *)GL_PROC(#n); if (!n) { LOG("gs: missing %s\n", #n); return 0; }
    GLF(X)
#undef X
#ifdef __ANDROID__
    LOG("gs: %s (%s), scale %dx\n", (const char *)glGetString(GL_VERSION), (const char *)glGetString(GL_RENDERER), S);
#else
    LOG("gs: OpenGL %s (%s), scale %dx, window on %s%s\n", (const char *)glGetString(GL_VERSION), (const char *)glGetString(GL_RENDERER),
        S, mon_found ? mon_name : "the default monitor", mon_found == 2 ? " (3440x1440)" : "");
#endif
    gl_vendor = gpu_vendor((const char *)glGetString(GL_RENDERER));

    prog = link_prog(vs_src, fs_src);
    cprog = link_prog(cvs_src, cfs_src);
    if (!prog || !cprog) return 0;
#define UL(f) U.f = glGetUniformLocation(prog, "u_" #f)
    UL(rtsize); UL(half); UL(yoff); UL(tex); UL(tme); UL(fst); UL(tfx); UL(tcc); UL(linear); UL(rt24); UL(aem);
    UL(tsize); UL(tmap); UL(wrap); UL(region); UL(ta0); UL(atst); UL(aref); UL(afail_pass); UL(fge); UL(fogcol);
    UL(abe); UL(csel); UL(pabe); UL(fba); UL(abd); UL(sgn); UL(fix);
    UL(mxl); UL(mmin); UL(lcm); UL(mipl); UL(mipk); UL(mipmin);
    UL(beq); UL(cwrap); UL(fbmask); UL(film); UL(filmon); UL(filmsz); UL(filmth);
#undef UL
    for (int k = 1; k <= 6; k++) { char nm[16]; snprintf(nm, sizeof nm, "u_mip%d", k); U.mip[k] = glGetUniformLocation(prog, nm); }
    cu_dst = glGetUniformLocation(cprog, "u_dst"); cu_src = glGetUniformLocation(cprog, "u_src");
    cu_tex = glGetUniformLocation(cprog, "u_tex"); cu_alpha1 = glGetUniformLocation(cprog, "u_alpha1");
    glUseProgram(prog); glUniform1i(U.tex, 0);
    for (int k = 1; k <= 6; k++) glUniform1i(U.mip[k], k);   /* mip levels 1..6 on texture units 1..6 */
    glUniform1i(U.film, 7);
    glUseProgram(cprog); glUniform1i(cu_tex, 0);
    if ((pprog = link_prog(cvs_src, pfs_src))) {
        pu_dst = glGetUniformLocation(pprog, "u_dst"); pu_src = glGetUniformLocation(pprog, "u_src");
        pu_tex = glGetUniformLocation(pprog, "u_tex");
        glUseProgram(pprog); glUniform1i(pu_tex, 0);
    } else LOG("gs: area-filter present shader failed; presenting with one bilinear tap\n");
    if ((sprog = link_prog(cvs_src, sfs_src))) {
        su_dst = glGetUniformLocation(sprog, "u_dst"); su_src = glGetUniformLocation(sprog, "u_src");
        su_tex = glGetUniformLocation(sprog, "u_tex"); su_pre = glGetUniformLocation(sprog, "u_pre");
        glUseProgram(sprog); glUniform1i(su_tex, 0);
    } else LOG("gs: sharp-bilinear present shader failed; presenting with plain bilinear\n");
    if ((wprog = link_prog(cvs_src, wfs_src))) {
        wu_dst = glGetUniformLocation(wprog, "u_dst"); wu_src = glGetUniformLocation(wprog, "u_src");
        wu_tex = glGetUniformLocation(wprog, "u_tex");
        wu_old = glGetUniformLocation(wprog, "u_old"); wu_wrap = glGetUniformLocation(wprog, "u_wrap"); wu_mask = glGetUniformLocation(wprog, "u_mask");
        glUseProgram(wprog); glUniform1i(wu_tex, 0); glUniform1i(wu_old, 1);
    } else LOG("gs: colour wrap shader failed; COLCLAMP 0 clamps\n");
    scale_limits();                    /* before any target is made */
    S = scale_cap(S);
    __atomic_store_n(&scale_now, S, __ATOMIC_RELEASE);
    __atomic_store_n(&scale_set, g_cfg.scale_match ? 0 : S, __ATOMIC_RELEASE);

    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
#ifdef __ANDROID__
    glBufferData(GL_ARRAY_BUFFER, VBO_BYTES, NULL, GL_STREAM_DRAW);   /* the first quads are drawn before the first vbo_put: ES wants storage behind enabled arrays */
#endif
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(gs_vertex), (void *)offsetof(gs_vertex, x));
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(gs_vertex), (void *)offsetof(gs_vertex, r));
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(gs_vertex), (void *)offsetof(gs_vertex, s));
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(gs_vertex), (void *)offsetof(gs_vertex, fog));
    for (int i = 0; i < 4; i++) glEnableVertexAttribArray(i);
    /* attribute 4 (sprite_edges): its own buffer, indexed like vbo; off (a constant "no range") by default */
    glGenBuffers(1, &uvr_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, uvr_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(VBO_BYTES / sizeof(gs_vertex)) * 16, NULL, GL_STREAM_DRAW);
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, 16, (void *)0);
    uvr_off();
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
#ifdef _WIN32
    if (helper && !dxp_init(wnd) && !use_window_dc())   /* FreeSync: DXGI flip model, else SwapBuffers */
        return start_again(show_window, scale, NULL);
    /* after the present path is known: Borderless needs its extra row only with SwapBuffers */
    if (shown && g_cfg.fullscreen) {
        set_fullscreen(wnd, g_cfg.fullscreen);
        if (dxp_on()) {   /* the full-screen size now, while a failure can still start again on a new window */
            RECT r; GetClientRect(wnd, &r);
            dxp_begin(r.right, r.bottom);
            if (!dxp_on()) {
                if (!use_window_dc()) return start_again(show_window, scale, NULL);
                refit_borderless(wnd);
            }
        }
    }
#endif
    if (shown && !dxp_on()) { glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT); swap_now(); }
    gsgl_pump();
    return 1;
}
#ifdef _WIN32
/* start-up on the hidden helper failed: once more, all from the start, with SwapBuffers on a new game window that
   picks its own pixel format (the helper's may not fit it, or the window kept DXGI's claim) */
static int start_again(int show_window, int scale, HGLRC legacy) {
    LOG("gs: starting OpenGL again on a new game window (SwapBuffers)\n");
    wglMakeCurrent(NULL, NULL);
    if (legacy) wglDeleteContext(legacy);
    if (glrc) { wglDeleteContext(glrc); glrc = NULL; }
    DestroyWindow(helper); helper = NULL; helper_drop = 0;
    DestroyWindow(wnd); wnd = NULL; is_full = 0; row_now = 0; __atomic_store_n(&extra_row, 0, __ATOMIC_RELEASE);
    nmons = 0; mon_found = prim_found = 0; no_ctx = 0; force_gl = 1;
    return gsgl_init(show_window, scale);
}
#endif
