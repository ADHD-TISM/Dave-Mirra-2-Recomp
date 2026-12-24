/* A GS back end that draws nothing: step 1's headless run. It counts what gs_gl.c
 * would draw, so a PC build with it (android/build_pc.sh) can be compared. */
#include "rt.h"
#include "gs.h"
#include <stdlib.h>
static u64 n_batches, n_verts, n_presents;
static u64 vhash = 0xcbf29ce484222325ull; static int hashing;   /* GS_HASH=1: every vertex VU1 and the GS front end made, in order */
static u32 gen = 1; static int have; static gs_draw_state cur;
int gsgl_init(int show_window, int scale) { (void)show_window; (void)scale; hashing = getenv("GS_HASH") != 0; LOG("gs: no picture (null back end)\n"); return 1; }
void gsgl_draw(const gs_draw_state *st, const gs_vertex *v, u32 n, int same) {
    if (hashing) {
        const u32 *p = (const u32 *)v;
        for (u32 k = 0; k < n * (u32)(sizeof *v / 4); k++) { vhash ^= p[k]; vhash *= 0x100000001b3ull; }
        const u32 *q = (const u32 *)st;
        for (u32 k = 0; k < sizeof *st / 4; k++) { vhash ^= q[k]; vhash *= 0x100000001b3ull; }
    }
    if (!have || (!same && memcmp(st, &cur, sizeof cur))) { n_batches++; cur = *st; have = 1; }
    n_verts += n;
}
void gsgl_flush(void) { have = 0; }
void gsgl_vram_written(u32 psm, u32 bp, u32 bw, u32 x, u32 y, u32 w, u32 h) { (void)psm; (void)bp; (void)bw; (void)x; (void)y; (void)w; (void)h; gen++; }
u32 gsgl_vram_gen(u32 b0, u32 b1) { (void)b0; (void)b1; return gen; }
void gsgl_sync_vram(u32 b0, u32 b1) { (void)b0; (void)b1; }
void gsgl_present_rect(u32 fbp, u32 fbw, u32 psm, u32 dbx, u32 dby, u32 w, u32 h) { (void)fbp; (void)fbw; (void)psm; (void)dbx; (void)dby; (void)w; (void)h; n_presents++; }
void gsgl_pump(void) {}
void gsgl_bind_context(void) {}
void gsgl_unbind_context(void) {}
int gsgl_vsync_paced(void) { return 0; }
double gsgl_swap_wait_ms(void) { return 0; }
int gsgl_presents_over_1s(void) { return -1; }
int gsgl_window_shown(void) { return 0; }
int gsgl_monitor_count(void) { return 0; }
const char *gsgl_monitor_name(int i) { (void)i; return ""; }
int gsgl_clipboard_set(const char *utf8) { (void)utf8; return 0; }
void gsgl_request_screenshot(void) {}
int gsgl_is_fullscreen(void) { return 0; }
void gsgl_set_fullscreen(int on) { (void)on; }
void gsgl_recheck_vsync(void) {}
void gsgl_request_scale(int s) { (void)s; }
int gsgl_scale(void) { return 1; }
int gsgl_scale_max(void) { return 1; }
int gsgl_picture(int *w, int *h) { *w = *h = 0; return 0; }
int gsgl_scale_setting(void) { return 1; }
int gsgl_has_focus(void) { return 0; }
void gsgl_watch_program(void) {}
volatile int g_dump_presents; int g_dump_log_was;
void gsgl_stats(void) { LOG("gs: null back end: %llu batches, %llu vertices, %llu presents\n", (unsigned long long)n_batches, (unsigned long long)n_verts, (unsigned long long)n_presents);
    if (hashing) LOG("gs: vertex hash %016llx\n", (unsigned long long)vhash); }
