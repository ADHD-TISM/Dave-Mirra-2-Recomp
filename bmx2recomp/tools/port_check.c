/* Checks this project's own code on a new host (the Mac port's first step), with no game data and no game code:
 *   cpu        the thread switch (fibers), the events and the VU's vector arithmetic
 *   gl N       gs_gl.c's shaders, blending, depth, colour wrap, textures and read-back at scale N, no window shown
 *   window [noresize]  presents from a second thread while the first one pumps the events (and resizes the window)
 * Built by tools/port_check.sh. Exit code 0: all passed. gs_gl.c is included, not linked, to reach its statics. */
#include "../runtime/gs_gl.c"
#if defined(__x86_64__)
#include <emmintrin.h>
#else
#include "../runtime/sse_neon.h"
#endif
#include "../runtime/iop.h"

/* ---- what the generated code supplies in the real game ---- */
static void no_code(void) {}
const ee_func_entry ee_table[] = { { 0x00100008u, no_code } };
const unsigned ee_table_count = 1;
const u32 ee_entry = 0x00100008u;
static const u8 no_image[16];
static const iop_func_entry no_iop[1];
const iop_module iop_mod_zcddvd = { "ZCDDVD.IRX", 0x80000u, 0, no_image, 0x80000u, no_iop, 0, 0x80000u };
const iop_module iop_mod_zaudio = { "ZAUDIO.IRX", 0x90000u, 0, no_image, 0x90000u, no_iop, 0, 0x90000u };

static int bad, done_n;
#define CHECK(ok, ...) do { done_n++; if (!(ok)) { bad++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- cpu ---- */
#define ROUNDS 100000
static void *f_main, *f_two[2];
#if defined(__x86_64__)
#define FREG "x"
#else
#define FREG "w"
#endif
#define KEEP(x, reg) __asm__ volatile("" : "+" reg(x))   /* the compiler may not fold the loop away */
static double fib_d[2][8]; static u64 fib_i[2][8];
static __attribute__((noinline)) void fib_body(int k) {
    /* more live values than a switch may lose: every callee-saved register of both kinds is in use */
    double a = 1 + k, b = 2 + k, c = 3 + k, d = 4 + k, e = 5 + k, f = 6 + k, g = 7 + k, h = 8 + k;
    u64 i = 1 + k, j = 2 + k, l = 3 + k, m = 4 + k, n = 5 + k, o = 6 + k, p = 7 + k, q = 8 + k;
    for (int r = 0; r < ROUNDS; r++) {
        KEEP(a, FREG); KEEP(b, FREG); KEEP(c, FREG); KEEP(d, FREG); KEEP(e, FREG); KEEP(f, FREG); KEEP(g, FREG); KEEP(h, FREG);
        KEEP(i, "r"); KEEP(j, "r"); KEEP(l, "r"); KEEP(m, "r"); KEEP(n, "r"); KEEP(o, "r"); KEEP(p, "r"); KEEP(q, "r");
        a += 1; b += 2; c += 3; d += 4; e += 5; f += 6; g += 7; h += 8;
        i += 1; j += 2; l += 3; m += 4; n += 5; o += 6; p += 7; q += 8;
        SwitchToFiber(k ? f_two[0] : f_two[1]);
    }
    double dd[8] = { a, b, c, d, e, f, g, h }; u64 ii[8] = { i, j, l, m, n, o, p, q };
    memcpy(fib_d[k], dd, sizeof dd); memcpy(fib_i[k], ii, sizeof ii);
}
static void fib_fn(void *arg) {
    int k = (int)(intptr_t)arg;
    fib_body(k);
    SwitchToFiber(k ? f_main : f_two[1]);
    abort();
}
static void check_fibers(void) {
    f_main = ConvertThreadToFiberEx(NULL, FIBER_FLAG_FLOAT_SWITCH);
    for (int k = 0; k < 2; k++) f_two[k] = CreateFiberEx(64 << 10, 32 << 20, FIBER_FLAG_FLOAT_SWITCH, fib_fn, (void *)(intptr_t)k);
    CHECK(f_main && f_two[0] && f_two[1], "fibers: not created");
    SwitchToFiber(f_two[0]);
    for (int k = 0; k < 2; k++) {
        for (u64 n = 1; n <= 8; n++) {
            u64 want = n + (u64)k + n * ROUNDS;
            CHECK(fib_i[k][n - 1] == want && fib_d[k][n - 1] == (double)want, "fiber %d, value %llu: %llu %.0f, not %llu", k, n, fib_i[k][n - 1], fib_d[k][n - 1], want);
        }
        DeleteFiber(f_two[k]);
    }
}
static DWORD WINAPI set_later(void *e) { Sleep(30); SetEvent(e); return 0; }
static void check_events(void) {
    HANDLE e = CreateEventA(NULL, FALSE, FALSE, NULL);
    DWORD t = GetTickCount(), r = WaitForSingleObject(e, 50), took = GetTickCount() - t;
    CHECK(r == WAIT_TIMEOUT && took >= 45 && took < 2000, "event: a 50 ms wait gave %u after %u ms", r, took);
    SetEvent(e);
    CHECK(WaitForSingleObject(e, 0) == WAIT_OBJECT_0, "event: a set event is not seen");
    CHECK(WaitForSingleObject(e, 0) == WAIT_TIMEOUT, "event: it did not reset");
    for (int k = 0; k < 2; k++) {
        t = GetTickCount();
        if (!CreateThread(NULL, 0, set_later, e, 0, NULL)) { CHECK(0, "event: no thread"); return; }
        r = WaitForSingleObject(e, k ? INFINITE : 10000); took = GetTickCount() - t;
        CHECK(r == WAIT_OBJECT_0 && took < 5000, "event: set after 30 ms by another thread, seen (%u) after %u ms", r, took);
    }
}
/* The vector operations vu.c uses, on the same numbers everywhere: the hash is the x86-64 one. */
static u32 rnd_s = 1;
static u32 rnd(void) { rnd_s ^= rnd_s << 13; rnd_s ^= rnd_s >> 17; rnd_s ^= rnd_s << 5; return rnd_s; }
static u64 hash = 14695981039346656037ull;
static void hash_in(const void *p) { const u8 *b = p; for (int i = 0; i < 16; i++) hash = (hash ^ b[i]) * 1099511628211ull; }
static void hash_ps(__m128 x) { float f[4]; _mm_storeu_ps(f, x); hash_in(f); }
static __m128 rnd_ps(void) {   /* normal numbers (exponents 2^-31 .. 2^32) and signed zeros */
    u32 u[4]; float f[4];
    for (int i = 0; i < 4; i++) { u32 r = rnd(); u[i] = r % 17 == 0 ? r & 0x80000000u : (r & 0x807fffffu) | (96 + (rnd() & 63)) << 23; }
    memcpy(f, u, 16);
    return _mm_loadu_ps(f);
}
#define VU_HASH 0x99edcb47a8b5961dull
static void check_vector(void) {
    for (int i = 0; i < 20000; i++) {
        __m128 a = rnd_ps(), b = rnd_ps();
        hash_ps(_mm_add_ps(a, b)); hash_ps(_mm_sub_ps(a, b)); hash_ps(_mm_mul_ps(a, b));
        hash_ps(_mm_max_ps(a, b)); hash_ps(_mm_min_ps(a, b));
        hash_ps(_mm_sub_ps(a, _mm_mul_ps(a, b)));   /* a fused multiply-add would differ */
        hash_ps(_mm_and_ps(a, b)); hash_ps(_mm_or_ps(a, b)); hash_ps(_mm_andnot_ps(a, b));
        hash_ps(_mm_cmpeq_ps(a, _mm_setzero_ps()));
        hash_ps(_mm_shuffle_ps(a, b, _MM_SHUFFLE(3, 0, 2, 1))); hash_ps(_mm_shuffle_ps(a, b, 0xff));
        hash_ps(_mm_set1_ps((float)_mm_movemask_ps(a)));
        /* as vu.c's FTOI: lanes from 2^31 up are replaced */
        __m128i r = _mm_cvttps_epi32(a), big = _mm_castps_si128(_mm_cmpge_ps(a, _mm_set1_ps(2147483648.0f)));
        hash_ps(_mm_castsi128_ps(_mm_or_si128(_mm_andnot_si128(big, r), _mm_and_si128(big, _mm_set1_epi32(0x7fffffff)))));
        hash_ps(_mm_cvtepi32_ps(_mm_castps_si128(b)));
    }
    CHECK(hash == VU_HASH, "vector arithmetic: hash %016llx, not %016llx", hash, VU_HASH);
}

/* ---- gl ---- */
static gs_draw_state base(void) {
    gs_draw_state s; memset(&s, 0, sizeof s);
    s.prim = 2; s.fbw = 8; s.zmsk = 1; s.ztst = 1; s.atst = 1; s.colclamp = 1;
    s.zbp = 0x1000; s.zpsm = PSMZ32;
    s.scx1 = 511; s.scy1 = 255;
    return s;
}
static void rect_z(const gs_draw_state *s, int x, int y, u32 rgba, float z, float u0, float v0, float u1, float v1) {
    gs_vertex v[6];
    static const u8 cx[6] = { 0, 1, 0, 1, 1, 0 }, cy[6] = { 0, 0, 1, 0, 1, 1 };
    for (int i = 0; i < 6; i++) {
        gs_vertex *p = &v[i]; memset(p, 0, sizeof *p);
        p->x = (float)(x + 16 * cx[i]) - 0.5f; p->y = (float)(y + 16 * cy[i]) - 0.5f; p->z = z;
        p->r = (u8)rgba; p->g = (u8)(rgba >> 8); p->b = (u8)(rgba >> 16); p->a = (u8)(rgba >> 24);
        p->s = cx[i] ? u1 : u0; p->t = cy[i] ? v1 : v0; p->q = 1;
    }
    gsgl_draw(s, v, 6, 0);
}
static void rect(const gs_draw_state *s, int x, int y, u32 rgba) { rect_z(s, x, y, rgba, 0, 0, 0, 0, 0); }
static u32 pixel(int x, int y) { gsgl_sync_vram(0, 0x3fff); return gs_read_pixel(PSMCT32, 0, 8, (u32)x, (u32)y); }
static int near_rgb(u32 a, u32 b, int tol) {
    for (int s = 0; s < 24; s += 8) if (abs((int)(a >> s & 255) - (int)(b >> s & 255)) > tol) return 0;
    return 1;
}
static void check_blend(void) {
    /* A, B, C, D of the GS ALPHA register: (A - B) * C >> 7 + D; 0 source, 1 destination, 2 zero (C: 2 = FIX) */
    static const u8 eq[][4] = { { 0, 1, 0, 1 }, { 0, 2, 0, 1 }, { 2, 0, 0, 1 }, { 0, 1, 2, 1 }, { 0, 2, 2, 1 }, { 1, 2, 2, 2 },
                                { 1, 0, 2, 2 }, { 0, 1, 2, 2 }, { 0, 2, 2, 2 }, { 1, 2, 0, 0 }, { 1, 0, 0, 0 } };
    static const u32 src[] = { 0x80ff8040u, 0x4010c0f0u, 0x00ffffffu, 0x207f7f7fu }, dst[] = { 0x80000000u, 0x80ffffffu, 0x80306090u };
    static const u32 fix[] = { 0x80, 0x30 };
    for (unsigned e = 0; e < sizeof eq / sizeof *eq; e++)
        for (unsigned f = 0; f < 2; f++) {
            gs_draw_state s0 = base(), s = base();
            s.abe = 1; s.alpha_a = eq[e][0]; s.alpha_b = eq[e][1]; s.alpha_c = eq[e][2]; s.alpha_d = eq[e][3]; s.alpha_fix = fix[f];
            for (unsigned i = 0; i < 12; i++) rect(&s0, 16 * (i % 4), 16 * (i / 4), dst[i / 4]);
            for (unsigned i = 0; i < 12; i++) rect(&s, 16 * (i % 4), 16 * (i / 4), src[i % 4]);
            for (unsigned i = 0; i < 12; i++) {
                u32 cs = src[i % 4], cd = dst[i / 4], want = 0;
                int c = s.alpha_c == 0 ? (int)(cs >> 24) : (int)s.alpha_fix;
                for (int k = 0; k < 24; k += 8) {
                    int in[3] = { (int)(cs >> k & 255), (int)(cd >> k & 255), 0 };
                    int v = ((in[s.alpha_a] - in[s.alpha_b]) * c >> 7) + in[s.alpha_d];
                    want |= (u32)(v < 0 ? 0 : v > 255 ? 255 : v) << k;
                }
                u32 got = pixel(16 * (i % 4) + 8, 16 * (i / 4) + 8);
                CHECK(near_rgb(got, want, 1), "blend A%u B%u C%u D%u fix %02x: %08x over %08x gave %06x, not %06x", s.alpha_a, s.alpha_b,
                      s.alpha_c, s.alpha_d, s.alpha_fix, cs, cd, got & 0xffffff, want);
                CHECK((got >> 24) == (cs >> 24), "blend: alpha %02x, not %02x", got >> 24, cs >> 24);
            }
        }
}
static void check_depth(void) {
    gs_draw_state s = base(); s.zte = 1; s.ztst = 2; s.zmsk = 0;
    rect_z(&s, 0, 64, 0x800000ffu, 0.5f, 0, 0, 0, 0);
    rect_z(&s, 0, 64, 0x8000ff00u, 0.25f, 0, 0, 0, 0);
    CHECK(near_rgb(pixel(8, 72), 0x0000ff, 0), "depth: a farther pixel was drawn (%08x)", pixel(8, 72));
    rect_z(&s, 0, 64, 0x80ff0000u, 0.75f, 0, 0, 0, 0);
    CHECK(near_rgb(pixel(8, 72), 0xff0000, 0), "depth: a nearer pixel was not drawn (%08x)", pixel(8, 72));
    /* two values 2^-24 apart: the depth buffer keeps 24 bits of Z */
    rect_z(&s, 16, 64, 0x800000ffu, 0.5f + 1.0f / 16777216.0f, 0, 0, 0, 0);
    rect_z(&s, 16, 64, 0x8000ff00u, 0.5f, 0, 0, 0, 0);
    CHECK(near_rgb(pixel(24, 72), 0x0000ff, 0), "depth: values 2^-24 apart are not told apart (%08x)", pixel(24, 72));
}
static void check_masks(void) {
    gs_draw_state s0 = base(), s = base();
    s.abe = 1; s.alpha_a = 0; s.alpha_b = 2; s.alpha_c = 2; s.alpha_d = 1; s.alpha_fix = 0x80; s.colclamp = 0;
    rect(&s0, 0, 96, 0x80646464u); rect(&s, 0, 96, 0x80c83208u);
    CHECK(near_rgb(pixel(8, 104), 0x2c966c, 1), "colour wrap: %06x, not 2c966c", pixel(8, 104) & 0xffffff);   /* (c8 32 08 + 64 64 64) & ff */
    s = base(); s.fbmsk = 0x80808080u;
    rect(&s0, 16, 96, 0x80ff00ffu); rect(&s, 16, 96, 0x00001234u);
    CHECK(pixel(24, 104) == 0x808012b4u, "FBMSK bits: %08x, not 808012b4", pixel(24, 104));
    s = base(); s.fbmsk = 0x0000ff00u;
    rect(&s0, 32, 96, 0x80112233u); rect(&s, 32, 96, 0x80445566u);
    CHECK(near_rgb(pixel(40, 104), 0x442266, 0), "FBMSK channel: %06x, not 442266", pixel(40, 104) & 0xffffff);
    s = base(); s.ate = 1; s.atst = 6; s.aref = 0x40; s.afail = 0;
    rect(&s0, 48, 96, 0x80111111u); rect(&s, 48, 96, 0x40ffffffu);
    CHECK(near_rgb(pixel(56, 104), 0x111111, 0), "alpha test: a failing pixel was drawn");
    rect(&s, 48, 96, 0x41eeeeeeu);
    CHECK(near_rgb(pixel(56, 104), 0xeeeeee, 0), "alpha test: a passing pixel was not drawn");
}
static u32 texel(u32 x, u32 y) { return 0x80000000u | (x * 16) | (y * 16) << 8 | 0x330000u; }
static void check_textures(void) {
    for (u32 y = 0; y < 16; y++) for (u32 x = 0; x < 16; x++) gs_write_pixel(PSMCT32, 0x2000, 1, x, y, texel(x, y));
    for (u32 y = 0; y < 8; y++) for (u32 x = 0; x < 8; x++) gs_write_pixel(PSMCT32, 0x2800, 1, x, y, 0x80123456u);
    gsgl_vram_written(PSMCT32, 0x2000, 1, 0, 0, 16, 16); gsgl_vram_written(PSMCT32, 0x2800, 1, 0, 0, 8, 8);
    gs_draw_state s = base();
    s.tme = 1; s.fst = 1; s.tbp = 0x2000; s.tbw = 1; s.tw = 4; s.th = 4; s.tcc = 1; s.tfx = 1;
    rect_z(&s, 0, 128, 0x80808080u, 0, 0, 0, 16, 16);
    int tol = S == 1 ? 0 : 16;   /* above 1x the pixel read back may be the next texel's */
    for (u32 k = S > 1; k < 16 - (S > 1); k++) CHECK(near_rgb(pixel((int)k, 128 + 15 - (int)k), texel(k, 15 - k), tol), "texture: texel %u,%u is %08x, not %08x", k, 15 - k, pixel((int)k, 143 - (int)k), texel(k, 15 - k));
    s.tfx = 0;
    rect_z(&s, 16, 128, 0x80404040u, 0, 0, 0, 16, 16);
    CHECK(near_rgb(pixel(20, 136), 0x194020, S == 1 ? 1 : 8), "texture times colour: %06x, not 194020", pixel(20, 136) & 0xffffff);
    s.tfx = 1; s.mmag = 1;   /* half a texel to the right, filtered: the mean of two texels */
    rect_z(&s, 32, 128, 0x80808080u, 0, 0.5f, 0.5f, 16.5f, 16.5f);
    u32 want = 0x338848u;   /* texels 4 and 5 across, 8 and 9 down */
    if (S == 1) CHECK(near_rgb(pixel(36, 136), want, 1), "filtered texture: %06x, not near %06x", pixel(36, 136) & 0xffffff, want);
    s.mmag = 0; s.mxl = 1; s.mmin = 2; s.lcm = 1; s.mipk = 16; s.miptbp[0] = 0x2800; s.miptbw[0] = 1;
    rect_z(&s, 48, 128, 0x80808080u, 0, 0, 0, 16, 16);
    CHECK(near_rgb(pixel(56, 136), 0x123456, 0), "mip level 1: %06x, not 123456", pixel(56, 136) & 0xffffff);
    /* a texture that is the frame being drawn (copied first) */
    gs_draw_state f = base(); f.tme = 1; f.fst = 1; f.tbw = 8; f.tw = 9; f.th = 8; f.tcc = 1; f.tfx = 1;
    rect_z(&f, 64, 128, 0x80808080u, 0, 0, 128, 16, 144);
    CHECK(near_rgb(pixel(64 + 5, 128 + 9), texel(5, 9), tol), "frame as texture: %08x, not %08x", pixel(69, 137), texel(5, 9));
}
static void check_perspective(void) {   /* STQ, Q not constant: the shader divides for itself (noperspective) */
    gs_draw_state s = base(); s.tme = 1; s.tbp = 0x2000; s.tbw = 1; s.tw = 4; s.th = 4; s.tcc = 1; s.tfx = 1;
    gs_vertex v[3]; memset(v, 0, sizeof v);
    static const float px[3] = { 96, 160, 96 }, py[3] = { 128, 128, 192 }, q[3] = { 1, 0.25f, 0.5f };
    for (int i = 0; i < 3; i++) { v[i].x = px[i] - 0.5f; v[i].y = py[i] - 0.5f; v[i].q = q[i]; v[i].s = (i == 1) * q[i]; v[i].t = (i == 2) * q[i]; v[i].a = 128; }
    gsgl_draw(&s, v, 3, 0);
    int n = 0;
    for (int y = 4; y < 28; y += 8) for (int x = 4; x < 28; x += 8) {
        double b1 = x / 64.0, b2 = y / 64.0, qq = 1 + b1 * (0.25 - 1) + b2 * (0.5 - 1), u = b1 * 0.25 / qq * 16, t = b2 * 0.5 / qq * 16;
        u32 a = pixel(96 + x, 128 + y);
        n += abs((int)(a & 255) - (int)u * 16) <= 16 && abs((int)(a >> 8 & 255) - (int)t * 16) <= 16;
    }
    CHECK(n == 9, "perspective: %d of 9 texels right", n);
}
static void check_gl(int scale) {
    if (!gsgl_init(0, scale)) { CHECK(0, "OpenGL did not start"); return; }
    CHECK(prog && cprog && pprog && wprog, "a shader did not compile or link");
    if (!bad) { check_blend(); check_depth(); check_masks(); check_textures(); check_perspective(); }
    GLenum e = glGetError();
    CHECK(e == 0, "OpenGL error %x", e);
}

/* ---- window ---- */
static int presented, present_ended;
static DWORD WINAPI present_thread(void *p) {
    (void)p;
    gsgl_bind_context();
    CHECK(SDL_GL_GetCurrentContext() == glctx, "window: the second thread did not get the OpenGL context");
    gs_draw_state s = base();
    for (int i = 0; i < 60; i++) {
        for (int x = 0; x < 512; x += 16) rect(&s, x, 16 * (i % 14), 0x80ff8000u);
        gsgl_present_rect(0, 8, PSMCT32, 0, 0, 512, 224);
        __atomic_store_n(&presented, i + 1, __ATOMIC_RELEASE);
        if (i % 10 == 9) LOG("window: %d frames presented\n", i + 1);   /* where a crash happened */
    }
    GLenum e = glGetError();
    CHECK(e == 0, "window: OpenGL error %x", e);
    CHECK(near_rgb(pixel(8, 8), 0xff8000, 0), "window: the target holds %08x", pixel(8, 8));
    gsgl_unbind_context();
    __atomic_store_n(&present_ended, 1, __ATOMIC_RELEASE);
    return 0;
}
static void closed_early(void) { printf("FAIL the window was closed\n"); _Exit(1); }   /* gsgl_pump: exit(0) */
static void check_window(int resize) {
    atexit(closed_early);
    if (!gsgl_init(1, 2)) { CHECK(0, "OpenGL did not start"); return; }
    gsgl_unbind_context();
    CHECK(SDL_GL_GetCurrentContext() == NULL, "window: the first thread kept the OpenGL context");
    CreateThread(NULL, 64 << 20, present_thread, NULL, 0, NULL);
    DWORD t = GetTickCount();
    int n = 0, sized = 0;
    while (!__atomic_load_n(&present_ended, __ATOMIC_ACQUIRE) && GetTickCount() - t < 30000) {
        n = __atomic_load_n(&presented, __ATOMIC_ACQUIRE);
#ifdef __APPLE__
        if (n >= 30 && n < 45) {   /* as the game waits for the graphics thread: no events, only its requests (gsgl_serve_main) */
            if (resize && sized == 1) { sized = 2; LOG("window: resizing while waiting\n"); SDL_SetWindowSize(win, 800, 600); }
            gsgl_serve_main(); Sleep(1);
            continue;
        }
#endif
        gsgl_pump(); Sleep(2);
        if (resize && n > 20 && !sized) {   /* a resize while the other thread presents */
            sized = 1; LOG("window: resizing\n"); SDL_SetWindowSize(win, 900, 700); LOG("window: resized\n");
        }
    }
    n = __atomic_load_n(&presented, __ATOMIC_ACQUIRE);
    CHECK(__atomic_load_n(&present_ended, __ATOMIC_ACQUIRE) && n == 60, "window: %d of 60 frames presented in 30 s", n);
    int w, h; client_size(&w, &h);
    printf("window: %d frames in %u ms, %d Hz, drawable %dx%d\n", n, GetTickCount() - t, display_hz(), w, h);
}

int main(int argc, char **argv) {
    const char *what = argc > 1 ? argv[1] : "cpu";
    setvbuf(stdout, NULL, _IONBF, 0);
    if (!strcmp(what, "gl")) check_gl(argc > 2 ? atoi(argv[2]) : 1);
    else if (!strcmp(what, "window")) check_window(!(argc > 2 && !strcmp(argv[2], "noresize")));
    else {
#ifdef __APPLE__   /* the game runs on the first thread there, linked with Windows' 64 MB stack (port_check.sh) */
        CHECK(pthread_get_stacksize_np(pthread_self()) >= (size_t)64 << 20, "first thread stack %zu bytes, not 64 MB",
              (size_t)pthread_get_stacksize_np(pthread_self()));
#endif
        check_fibers(); check_events(); check_vector();
    }
    printf("%s: %d checks, %d failed\n", what, done_n, bad);
    _Exit(bad != 0);   /* no exit reports: there is no game here */
}
