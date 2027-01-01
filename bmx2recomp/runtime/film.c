/* Sharper movies (bmx2.ini videos = sharp, the default; original = the PS2's picture).
 *
 * The movies are small (ACCLAIM.PSS 256x128, the intro 512x256) and the game stretches them over the whole screen,
 * so their 8x8 compression blocks and 2x2 colour blocks show. The decoder (mpeg.c) hands each picture it puts out
 * to film_put: its brightness and colour planes go into a ring of the last FILM_RING pictures, with the RGBA picture
 * as the game uploads it to the GS. When the renderer (gs_gl.c) decodes a texture whose texels match one of them
 * (all but 1 in 256: the game may draw a few texels of something else into it), film_planes hands back that picture
 * cleaned: block edges smoothed where the step across them is small (a real edge is left alone), brightness detail
 * lifted a little, colour planes brought to full size smoothly. The renderer's shader enlarges it by Catmull-Rom at
 * each screen pixel and converts the colours with the IPU's formula and alpha thresholds, in place of the GS texels.
 * A texture not found in the ring is drawn as before. Only the native decoder fills the ring (MOVIE_DECODER=ipu: as
 * before).
 *
 * Threads: film_put on the EE thread, film_hires on the graphics thread: the ring is under one lock. */
#include "rt.h"
#include "config.h"
#include "plat.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define FILM_RING 8
typedef struct { u32 hash; int w, h, used; u8 *y, *cb, *cr; u32 *rgba; u32 th0, th1; u64 seq; } film_pic;
static film_pic ring[FILM_RING];
static u64 ring_seq;
static SRWLOCK ring_lock = SRWLOCK_INIT;
volatile int g_film_drawn, g_film_seen;   /* counts for the log: pictures drawn sharp, movie pictures put */

static u8 clamp8(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* the IPU's colour conversion (ipu.c csc_px), one pixel */
static u32 csc(int y, int cb, int cr, u32 th0, u32 th1) {
    int Y = y - 16, U = cb - 128, V = cr - 128;
    int r = (298 * Y + 409 * V + 128) >> 8, g = (298 * Y - 100 * U - 208 * V + 128) >> 8, b = (298 * Y + 516 * U + 128) >> 8;
    u8 R = clamp8(r), G = clamp8(g), B = clamp8(b), A = 0x80;
    if (R < th0 && G < th0 && B < th0) R = G = B = A = 0;
    else if (R < th1 && G < th1 && B < th1) A = 0x40;
    return R | G << 8 | B << 16 | (u32)A << 24;
}

static u32 fnv(u32 h, u32 v) { for (int k = 0; k < 4; k++) { h ^= (v >> (8 * k)) & 0xff; h *= 16777619u; } return h; }

/* mpeg.c output, EE thread: one picture w x h (whole macroblocks), planes with strides w and w / 2 */
void film_put(const u8 *y, const u8 *cb, const u8 *cr, int w, int h, u32 th0, u32 th1) {
    if (!__atomic_load_n(&g_cfg.videos_sharp, __ATOMIC_ACQUIRE) || w <= 0 || h <= 0 || w > 1024 || h > 1024) return;
    u32 *rgba = malloc((size_t)w * h * 4), hs = 2166136261u;   /* the picture as the game uploads it, and its hash */
    if (!rgba) return;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) hs = fnv(hs, rgba[j * w + i] = csc(y[j * w + i], cb[(j >> 1) * (w / 2) + (i >> 1)], cr[(j >> 1) * (w / 2) + (i >> 1)], th0, th1));
    AcquireSRWLockExclusive(&ring_lock);
    film_pic *p = &ring[0];
    for (int k = 0; k < FILM_RING; k++) {
        film_pic *r = &ring[k];
        size_t ys = (size_t)w * h;   /* the planes themselves: two pictures can give the same RGBA */
        if (r->used && r->hash == hs && r->w == w && r->h == h && r->th0 == th0 && r->th1 == th1 && !memcmp(r->y, y, ys) && !memcmp(r->cb, cb, ys / 4) && !memcmp(r->cr, cr, ys / 4)) {
            r->seq = ++ring_seq; p = 0; break;   /* a repeat: kept as the newest */
        }
        if (!r->used || r->seq < p->seq) p = r;
    }
    if (p) {
        size_t ys = (size_t)w * h;
        if (!p->used || p->w != w || p->h != h) { free(p->y); p->y = malloc(ys + ys / 2); }
        if (p->y) {
            p->cb = p->y + ys; p->cr = p->cb + ys / 4;
            memcpy(p->y, y, ys); memcpy(p->cb, cb, ys / 4); memcpy(p->cr, cr, ys / 4);
            free(p->rgba); p->rgba = rgba; rgba = NULL;
            p->hash = hs; p->w = w; p->h = h; p->th0 = th0; p->th1 = th1; p->seq = ++ring_seq; p->used = 1;
        } else p->used = 0;
    }
    free(rgba);   /* a repeat's */
    ReleaseSRWLockExclusive(&ring_lock);
    g_film_seen++;
}

/* block edges: every 8th column or row of a plane (w x h, stride w), smoothed where the step across it is small
   and both sides are flat near it; a real edge (a big step or detail beside it) is kept */
static void deblock(u8 *p, int w, int h, int step) {
    for (int dir = 0; dir < 2; dir++) {
        int n = dir ? h : w, m = dir ? w : h, along = dir ? 1 : w, across = dir ? w : 1;
        for (int e = step; e < n; e += step)
            for (int t = 0; t < m; t++) {
                u8 *q = p + (size_t)e * across + (size_t)t * along;   /* q[0] first pixel after the edge */
                int a1 = q[-2 * across], a0 = q[-across], b0 = q[0], b1 = e + 1 < n ? q[across] : b0;
                int d = b0 - a0;
                if (abs(d) >= 20 || abs(a1 - a0) >= 6 || abs(b1 - b0) >= 6) continue;
                int c = (4 * d + (a1 - b1) + 4) >> 3;   /* half the step, eased by the slope on each side */
                if (c > 8) c = 8; else if (c < -8) c = -8;
                q[-across] = clamp8(a0 + c); q[0] = clamp8(b0 - c);
                if (abs(a1 - a0) < 3 && abs(b1 - b0) < 3) { q[-2 * across] = clamp8(a1 + c / 2); if (e + 1 < n) q[across] = clamp8(b1 - c / 2); }
            }
    }
}

/* brightness detail lifted (unsharp mask, 3x3): y + FILM_SHARP * (y - its blur), not for tiny differences (grain) */
#define FILM_SHARP 0.8f
static void sharpen(u8 *p, int w, int h) {
    u8 *o = malloc((size_t)w * h);
    if (!o) return;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            int s = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int x = i + dx < 0 ? 0 : i + dx >= w ? w - 1 : i + dx, y = j + dy < 0 ? 0 : j + dy >= h ? h - 1 : j + dy;
                    s += p[y * w + x] * (dx && dy ? 1 : dx || dy ? 2 : 4);   /* 1 2 1 / 2 4 2 / 1 2 1 */
                }
            int v = p[j * w + i], d = v * 16 - s;   /* 16 x (v - blur) */
            o[j * w + i] = abs(d) < 16 ? v : clamp8(v + (int)lrintf(FILM_SHARP * d / 16.0f));
        }
    memcpy(p, o, (size_t)w * h); free(o);
}

/* colour plane value at luma pixel (i, j) of a w x h picture: the half-size plane (cw x ch) sampled between its
   samples (4:2:0, centred), so colour edges are smooth instead of 2x2 blocks */
static int chroma_at(const u8 *c, int cw, int ch, int i, int j) {
    int x = 2 * i - 1, y = 2 * j - 1;                       /* in quarter pixels of the plane, from its first sample */
    int x0 = x < 0 ? 0 : x >> 2, y0 = y < 0 ? 0 : y >> 2, fx = x < 0 ? 0 : x & 3, fy = y < 0 ? 0 : y & 3;
    int x1 = x0 + 1 < cw ? x0 + 1 : x0, y1 = y0 + 1 < ch ? y0 + 1 : y0;
    int a = c[y0 * cw + x0] * (4 - fx) + c[y0 * cw + x1] * fx, b = c[y1 * cw + x0] * (4 - fx) + c[y1 * cw + x1] * fx;
    return (a * (4 - fy) + b * fy + 8) >> 4;
}

/* graphics thread: pix = a decoded texture tw x th. If its top-left w x h is a movie picture of the ring, return that
   picture cleaned, at its own size, as Y, Cb, Cr, 255 per pixel, malloc'd (the caller frees it), with its size and
   the IPU's alpha thresholds; else NULL. The renderer enlarges it on the GPU (gs_gl.c u_filmon), sharp, at the
   screen's size, and converts the colours as csc above does */
u32 *film_planes(const u32 *pix, int tw, int th, int *wout, int *hout, u32 *th0, u32 *th1) {
    if (!__atomic_load_n(&g_cfg.videos_sharp, __ATOMIC_ACQUIRE)) return NULL;   /* the menu's Videos row (EE thread) */
    film_pic got = { 0 }; u8 *planes = NULL;
    AcquireSRWLockShared(&ring_lock);
    /* the picture whose texels nearly all match (the game may draw a few texels of something else into the same
       memory; the one shown can be a picture or two older than the newest): at most 1 in 256 may differ */
    const film_pic *best = NULL; int best_diff = 0;
    for (int k = 0; k < FILM_RING; k++) {
        const film_pic *p = &ring[k];
        /* the texture must be the picture's own size rounded up to powers of two, as the game uploads it */
        if (!p->used || !p->rgba || p->w > tw || p->h > th || 2 * p->w <= tw || 2 * p->h <= th || p->w * p->h < 4096) continue;
        /* counted until it is surely worse: past its own limit, or past the best so far (a tie is counted in full) */
        int own = p->w * p->h / 256 + 1, lim = best && best_diff + 1 < own ? best_diff + 1 : own, diff = 0;
        for (int j = 0; j < p->h && diff < lim; j++) {
            const u32 *a = p->rgba + (size_t)j * p->w, *b = pix + (size_t)j * tw;
            for (int i = 0; i < p->w; i++) diff += a[i] != b[i];
        }
        if (diff < own && (!best || diff < best_diff || (diff == best_diff && p->seq > best->seq))) { best = p; best_diff = diff; }   /* a tie: the newer */
    }
    if (best) {
        got = *best; size_t ys = (size_t)best->w * best->h;
        planes = malloc(ys + ys / 2);
        if (planes) memcpy(planes, best->y, ys + ys / 2);
    }
    ReleaseSRWLockShared(&ring_lock);
    if (!planes) return NULL;
    int w = got.w, h = got.h, cw = w / 2, ch = h / 2;
    u8 *y = planes, *cb = planes + (size_t)w * h, *cr = cb + (size_t)cw * ch;
    deblock(y, w, h, 8); deblock(cb, cw, ch, 8); deblock(cr, cw, ch, 8);
    sharpen(y, w, h);
    u32 *out = malloc((size_t)w * h * 4);
    if (!out) { free(planes); return NULL; }
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            out[(size_t)j * w + i] = y[(size_t)j * w + i] | (u32)chroma_at(cb, cw, ch, i, j) << 8 | (u32)chroma_at(cr, cw, ch, i, j) << 16 | 0xffu << 24;
    free(planes);
    *wout = w; *hout = h; *th0 = got.th0; *th1 = got.th1; g_film_drawn++;
    return out;
}
