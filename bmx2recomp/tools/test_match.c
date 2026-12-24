/* scale = match (runtime/gs_gl.c, pic_scale.h) without the game: draws scenes through the real GS renderer and checks every
   window pixel against the same scenes computed here at that pixel's own place, so a picture that was drawn smaller or larger
   and then resized fails. Needs a display (Xvfb with Mesa's software driver is enough). From bmx2recomp/, on Linux:
     cc -O2 -fwrapv -fno-strict-aliasing -w -Iruntime $(sdl2-config --cflags) tools/test_match.c runtime/gs_gl.c \
        runtime/gs_mem.c runtime/plat_posix.c -o build/test_match $(sdl2-config --libs) -lGL -lEGL -lm -lpthread
     build/test_match <folder for shots> WxH [WxH ...]     match at each window size, resized live from one to the next
     build/test_match <folder for shots> <1..8> WxH        one fixed scale: only writes the shots (to compare two builds)
   STRETCH=1, WIDE=1: the picture shapes of the settings. GS_OOM_TEST=<n>: no graphics memory from <n>x up. */
#include "plat.h"
#include "rt.h"
#include "gs.h"
#include "config.h"
#include <SDL.h>
#include <math.h>
#include <stdarg.h>

/* what the renderer uses of the rest of the program */
bmx2_cfg g_cfg; u64 g_frame; int g_log_gs, g_log_frames, g_turbo = 1, g_ft_on; char g_version[64] = "test";
volatile int g_fast_forward, g_menu_open, g_menu_visible; u64 g_gst_idle_ticks, g_ft_kind[8]; HANDLE g_gst_vu_thread;
int ws_active(void) { return g_cfg.widescreen; }
int menu_on_key(WPARAM v, LPARAM l) { return 0; } int menu_save_pending(void) { return 0; } int menu_version(void) { return 0; }
void menu_render(u32 *p) {} void menu_size(int *w, int *h) { *w = *h = 1; } void plat_sdl_event(const SDL_Event *e) {}
void gs_decode_texture(const gs_draw_state *s, u32 *out) {   /* textures from memory: a pattern */
    for (u32 i = 0; i < 1u << (s->tw + s->th); i++) out[i] = (i * 2654435761u >> 8) | 0x80000000u; }
int plat_vk_from_scancode(int s) { return 0; }
int monitor_choose(int n, const char *const *a, const int *b, const int *c, int d, const char *e, int *h) { *h = 0; return -1; }
void monitor_cut_name(char *s) {} void monitor_key(int n, const char *const *a, int i, char *o, size_t z) { snprintf(o, z, "%s", a[i]); }
void rt_log(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); }
#ifndef FIXED_ONLY   /* a build of the renderer from before the exact fit */
int gsgl_picture(int *w, int *h);
#else
int gsgl_picture(int *w, int *h) { *w = *h = 0; return 0; }
#endif

typedef struct { float x[3], y[3], z; u32 c; } tri;
#define NTRI 40
static tri T[NTRI], V[6]; static u32 GW, GH = 224, FBW; static u32 bg[640 * 224]; static int presents, fails;
static const char *dir;
static u32 rnd(void) { static u32 s = 12345; s = s * 1664525u + 1013904223u; return s >> 8; }

static gs_draw_state state(u32 fbp) {
    gs_draw_state s; memset(&s, 0, sizeof s);
    s.prim = 2; s.fbp = fbp; s.fbw = FBW; s.fpsm = PSMCT32; s.ztst = 1; s.zmsk = 1; s.zbp = 0x1a00; s.atst = 1; s.colclamp = 1;
    s.scx1 = GW - 1; s.scy1 = GH - 1; return s;
}
static void draw(const gs_draw_state *s, const tri *t) {
    gs_vertex v[3]; memset(v, 0, sizeof v);
    for (int i = 0; i < 3; i++) { v[i].x = t->x[i]; v[i].y = t->y[i]; v[i].z = t->z; v[i].r = t->c; v[i].g = t->c >> 8; v[i].b = t->c >> 16; v[i].a = 128; v[i].q = 1; }
    gsgl_draw(s, v, 3, 0);
}
static void quad(const gs_draw_state *s, u32 c, float z) {
    float w = GW, h = GH; gs_vertex v[6]; memset(v, 0, sizeof v);
    static const int k[6][2] = { {0,0}, {1,0}, {0,1}, {1,0}, {1,1}, {0,1} };
    for (int i = 0; i < 6; i++) { v[i].x = k[i][0] * w; v[i].y = k[i][1] * h; v[i].s = v[i].x; v[i].t = v[i].y; v[i].z = z; v[i].q = 1;
        v[i].r = c; v[i].g = c >> 8; v[i].b = c >> 16; v[i].a = 128; }
    gsgl_draw(s, v, 6, 0);
}
/* inside at GS place x, y: 1 yes, 0 no, -1 too near an edge to say (the GPU's 1/256 pixel steps) */
static int inside(const tri *t, double x, double y, double tol) {
    int neg = 0, pos = 0;
    for (int i = 0; i < 3; i++) { int j = (i + 1) % 3; double ex = t->x[j] - t->x[i], ey = t->y[j] - t->y[i];
        double d = (ex * (y - t->y[i]) - ey * (x - t->x[i])) / hypot(ex, ey);
        if (fabs(d) < tol) return -1; if (d < 0) neg = 1; else pos = 1; }
    return !(neg && pos);
}
static void scene_make(void) {
    for (int i = 0; i < NTRI; i++) { T[i].z = 0.1f + 0.8f * (rnd() % 1000) / 1000; T[i].c = 0x828282 | (rnd() & 0x7f7f7f);
        for (int k = 0; k < 3; k++) { T[i].x[k] = (rnd() % (GW * 16)) / 16.f; T[i].y[k] = (rnd() % (GH * 16)) / 16.f; } }
    for (int i = 0; i < 6; i++) for (int k = 0; k < 3; k++) { V[i].x[k] = (rnd() % (GW * 16)) / 16.f; V[i].y[k] = (rnd() % (GH * 16)) / 16.f; V[i].z = 0; V[i].c = i & 1 ? 0xf8f8f8 : 0x080808; }
    for (u32 i = 0; i < GW * GH; i++) bg[i] = (rnd() & 0xffffff) | 0x80000000u;
}
/* one frame into fbp: an uploaded picture, triangles with a depth test, and the game's shadow volumes: layers counted by colour
   wrap in a 16-bit buffer, cut to bit 7 by FBMSK, subtracted from the frame through a texture of that buffer */
static int sprites;   /* fixed scales: filtered sprites too (compared between builds, not computed here) */
static void scene(u32 fbp) {
    for (u32 y = 0; y < GH; y++) gs_write_row32(PSMCT32, fbp, FBW, y, GW, bg + y * GW);
    gsgl_vram_written(PSMCT32, fbp, FBW, 0, 0, GW, GH);
    gs_draw_state s = state(fbp);
    s.zmsk = 0; s.fbmsk = 0xffffffffu; quad(&s, 0, 0);      /* depth to 0, colours kept */
    s.fbmsk = 0; s.ztst = 2;
    for (int i = 0; i < NTRI; i++) draw(&s, &T[i]);
    gs_draw_state m = state(0x1200); m.fpsm = PSMCT16S; quad(&m, 0x787878, 0);
    m.abe = 1; m.colclamp = 0; m.alpha_a = 0; m.alpha_b = 2; m.alpha_c = 2; m.alpha_d = 1; m.alpha_fix = 128;
    for (int i = 0; i < 6; i++) draw(&m, &V[i]);
    m.abe = 0; m.colclamp = 1; m.fbmsk = 0x80808080u; quad(&m, 0, 0);
    s = state(fbp); s.tme = 1; s.fst = 1; s.tbp = 0x1200; s.tbw = FBW; s.tpsm = PSMCT16S; s.tw = 10; s.th = 8; s.tfx = 1; s.wms = s.wmt = 1;
    s.abe = 1; s.alpha_a = 1; s.alpha_b = 0; s.alpha_c = 2; s.alpha_d = 2; s.alpha_fix = 128; quad(&s, 0, 0);
    if (sprites) { s = state(fbp); s.tme = s.fst = s.mmag = 1; s.tbp = 0x3000; s.tbw = 1; s.tw = s.th = 6; s.tfx = 1;
        for (int i = 0; i < 4; i++) { gs_vertex v[3]; memset(v, 0, sizeof v); float w = 37 + 20 * i, x = 20 + 100 * i;
            for (int k = 0; k < 3; k++) { v[k].x = x + (k == 1) * w; v[k].y = 50 + (k == 2) * w; v[k].s = (k == 1) * 64; v[k].t = (k == 2) * 64; v[k].q = 1; } gsgl_draw(&s, v, 3, 0); } }
}
static void show(u32 fbp, int shot) { g_frame = shot ? 100000 : 1; gsgl_present_rect(fbp, FBW, PSMCT32, 0, 0, GW, GH); presents++; }

static u8 *shot(int *w, int *h, int cw, int ch) {
    char n[600]; snprintf(n, sizeof n, "%s/gs_%05d_%dx%d.ppm", dir, presents + 2, cw, ch);
    FILE *f = fopen(n, "rb"); if (!f) { printf("no shot %s\n", n); return 0; }
    if (fscanf(f, "P6 %d %d 255", w, h) != 2) return 0; fgetc(f);
    u8 *p = malloc((size_t)*w * *h * 3); if (fread(p, 3, (size_t)*w * *h, f) != (size_t)*w * *h) return 0; fclose(f); remove(n); return p;
}
/* the shadow buffer at GS pixel cx, cy; -1 too near an edge to say (kept per GS pixel: many target pixels ask) */
static int shadow(int cx, int cy, int vw, int vh) {
    static short memo[224][640]; static int for_w, for_h, for_seq;
    if (for_w != vw || for_h != vh || for_seq != presents) { memset(memo, 0, sizeof memo); for_w = vw; for_h = vh; for_seq = presents; }
    if (memo[cy][cx]) return memo[cy][cx] - 2;
    double x = ceil((double)cx * vw / GW - 1e-9) * GW / vw, y = ceil((double)cy * vh / GH - 1e-9) * GH / vh; int n = 0x78;
    for (int i = 0; i < 6; i++) { int in = inside(&V[i], x, y, 0.004); if (in < 0) { n = -1; break; } if (in) n = (n + (i & 1 ? 0xf8 : 8)) & 0xff; }
    memo[cy][cx] = (short)(n + 2); return n;
}
static void check(int cw, int ch) {
    int an = g_cfg.widescreen ? 16 : 4, ad = g_cfg.widescreen ? 9 : 3, vw = cw, vh = cw * ad / an, w, h, pw, ph;
    if (vh > ch) { vh = ch; vw = ch * an / ad; } if (g_cfg.stretch) { vw = cw; vh = ch; }
    int got = gsgl_picture(&pw, &ph), small = vw < (int)GW || vh < (int)GH, top = 1024 * 16;   /* Mesa's largest texture */
    int ew = small && vw < (int)GW ? GW : vw, eh = small && vh < (int)GH ? GH : vh;            /* never under the PS2's own size */
    if (eh > (int)GH * (top / 1024)) { eh = GH * (top / 1024); small = 1; }
    if (getenv("GS_OOM_TEST")) { printf("%s %dx%d: %s after running out of memory\n", got ? "FAIL" : "ok", cw, ch, got ? "still the exact size" : "whole scale"); fails += got; return; }
    if (got && small && pw == ew && ph == eh) { printf("ok %dx%d: game %ux%u drawn at %dx%d and resized to %dx%d\n", cw, ch, GW, GH, pw, ph, vw, vh); return; }
    if (!got || pw != vw || ph != vh) { printf("FAIL %dx%d: picture %dx%d, drawn %dx%d\n", cw, ch, vw, vh, pw, ph); fails++; }
    u8 *p = shot(&w, &h, cw, ch); if (!p) { fails++; return; }
    double sx = (double)vw / GW, sy = (double)vh / GH; long bad = 0, skip = 0, edge = 0; int ox = (cw - vw) / 2, oy = ch - vh - (ch - vh) / 2;
    for (int y = 0; y < ch; y++) for (int x = 0; x < cw; x++) {
        const u8 *q = p + ((size_t)y * cw + x) * 3; int c[3] = { 0, 0, 0 }, px = x - ox, py = y - oy, unsure = 0;
        if (px >= 0 && py >= 0 && px < vw && py < vh) {
            double gx = px / sx, gy = py / sy, z = 0; int cx = (long long)px * GW / vw, cy = (long long)py * GH / vh; u32 col = bg[cy * GW + cx];
            for (int i = 0; i < NTRI; i++) { int in = inside(&T[i], gx, gy, 0.004); if (in < 0) unsure = 1; else if (in && T[i].z >= z) { z = T[i].z; col = T[i].c; } }
            /* the shadow buffer is read per GS pixel, at the first target pixel of that one; a place exactly between two of
               them (at any scale, whole ones too) may be read from either */
            int tx = gx - cx < 1e-4 && cx > 0, ty = gy - cy < 1e-4 && cy > 0;
            for (int alt = 0; alt < 4; alt++) {
                if ((alt & 1 && !tx) || (alt & 2 && !ty)) continue;
                int c2[3], n = shadow(cx - (alt & 1), cy - (alt >> 1), vw, vh), ok = 1;
                if (n < 0) { unsure = 1; break; }
                for (int k = 0; k < 3; k++) { c2[k] = (int)(col >> (8 * k) & 0xff) - (n & 0x80); if (c2[k] < 0) c2[k] = 0; ok &= abs(q[k] - c2[k]) <= 1; }
                if (!alt || ok) memcpy(c, c2, sizeof c);
                if (ok) break;
            }
        }
        if (unsure) { skip++; continue; }
        for (int k = 0; k < 3; k++) if (abs(q[k] - c[k]) > 1) { bad++; if (edge++ < 3) printf("  at %d,%d channel %d: %d, not %d\n", px, py, k, q[k], c[k]); break; }
    }
    printf("%s %dx%d: game %ux%u drawn and shown at %dx%d, %ld wrong pixels (%ld on edges not judged)\n", bad ? "FAIL" : "ok", cw, ch, GW, GH, pw, ph, bad, skip);
    if (bad) fails++;
    free(p);
}
/* a picture drawn over in one corner, read back to GS memory: every other pixel comes back as it was, through a new scale too */
static void roundtrip(const char *what) {
    long bad = 0;
    for (u32 y = 0; y < GH; y++) for (u32 x = 0; x < GW; x++) if (x > 1 || y > 1) bad += (gs_read_pixel(PSMCT32, 0, FBW, x, y) ^ bg[y * GW + x]) != 0;
    if (bad) { printf("FAIL %s: %ld pixels changed\n", what, bad); fails++; }
}
static void upload_and_touch(void) {
    for (u32 y = 0; y < GH; y++) gs_write_row32(PSMCT32, 0, FBW, y, GW, bg + y * GW);
    gsgl_vram_written(PSMCT32, 0, FBW, 0, 0, GW, GH);
    gs_draw_state s = state(0); tri t = { { 0, 1, 0 }, { 0, 0, 1 }, 0, 0 }; draw(&s, &t); gsgl_flush();
}
int main(int argc, char **argv) {
    if (argc < 3) return 2;
    dir = argv[1]; setenv("GS_SHOT", dir, 1); setenv("GS_SHOT_WINDOW", "1", 1); setenv("GS_SHOT_EVERY", "1", 1); setenv("GS_SHOT_FROM", "100000", 1);
    int fixed = !strchr(argv[2], 'x') ? atoi(argv[2]) : 0, first = fixed ? 3 : 2;
    g_cfg.stretch = getenv("STRETCH") != 0; g_cfg.widescreen = getenv("WIDE") != 0; g_cfg.filter = getenv("FILTER") ? atoi(getenv("FILTER")) : FILTER_SMOOTH;
    g_cfg.scale_match = !fixed; sprites = fixed; sscanf(argv[first], "%dx%d", &g_cfg.window_w, &g_cfg.window_h);
    if (!gsgl_init(1, fixed ? fixed : 2)) return 2;
    SDL_Window *win = SDL_GetWindowFromID(1);
    for (int a = first; a < argc; a++) for (int mode = 0; mode < 2; mode++) {   /* riding 512 wide, menus 640 */
        int cw = 0, ch = 0; sscanf(argv[a], "%dx%d", &cw, &ch);
        SDL_SetWindowSize(win, cw, ch); for (int i = 0; i < 5; i++) { gsgl_pump(); SDL_Delay(10); }
        SDL_GL_GetDrawableSize(win, &cw, &ch);
        GW = mode ? 640 : 512; FBW = GW / 64; scene_make();
        u32 second = FBW * 7 * 32;                      /* the other frame buffer: 224 rows on */
        if (!fixed) for (int i = 0; i < 33; i++) {      /* the new size counts once it has stayed; the last write-back crosses it */
            upload_and_touch(); show(0, 0); }
        if (!fixed) { gsgl_sync_vram(0, second - 1); roundtrip("a new size"); upload_and_touch(); gsgl_sync_vram(0, second - 1); roundtrip("read-back"); }
        scene(0); show(0, !mode); if (!mode && !fixed) check(cw, ch);
        scene(second); show(second, mode); if (mode && !fixed) check(cw, ch);
    }
    if (!fixed) printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    fflush(stdout); _exit(fails != 0);
}
