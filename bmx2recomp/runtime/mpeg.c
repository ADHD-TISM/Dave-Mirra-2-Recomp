/* Movies: a native MPEG-2 video decoder in place of the game's libmpeg + IPU.
 *
 * The game plays its .PSS movies through Sony's libmpeg: sceMpegGetPicture (fn 1cf4b8) decodes one picture
 * with the IPU (BDEC/VDEC/FDEC, motion compensation on the EE) and converts it with CSC into an RGB32
 * buffer. Here that function is replaced (main.c ee_hook): the video elementary stream is read from the
 * same place the IPU read it, DMA channel 4 (a source chain over the game's ring, ipu.c's own reader), and
 * decoded in C. The game's demux thread, ring, audio and pacing are untouched; libmpeg's callbacks are
 * called through its own dispatcher (fn 1cf6c0), with the data libmpeg gives them:
 * - no data (type 1, through libmpeg's fn 1cf710) when ch4 has nothing: the game's callback (10f7e8) lets
 *   its demux thread run and starts ch4 on the ring. If still nothing came, time passes to the next event,
 *   as in libmpeg's poll loop on the IPU.
 * - time stamp (type 5) once per picture, with the stream at the first slice as libmpeg has it then: the
 *   game's callback (10f898, fn 110878) reads D4_MADR and IPU_BP, so they show the native position for it.
 * - background (type 4), error (type 0): see get_picture / decode_error.
 * Taken from the Mat Hoffman 2 recomp (same decoder core, same ipu.c), fitted to this game's libmpeg.
 *
 * Scope: frame pictures, 4:2:0, frame or field prediction and frame or field DCT per macroblock (INTRO.PSS
 * uses field DCT/prediction; the logos and rider movies frame_pred_frame_dct). Field pictures, dual prime
 * and concealment vectors are logged and the picture is skipped. Block decoding, IDCT and colour conversion
 * are ipu.c's, so the output matches the IPU path. MOVIE_DECODER=ipu runs the old path; MOVIE_LOG=1 logs a CRC-32 and the
 * mp fields of every picture, and every libmpeg callback, on either path. */
#include "rt.h"
#include <stdlib.h>

u32 *hw_dma_regs(int ch);
u32 ipu_read32(u32 off);
extern int g_ipu_in_off, g_ipu_view_thread, g_ipu_bp_view;
extern u32 g_ipu_madr_view;
int kernel_current_thread(void);
int ipu_view_active(void);
extern u64 g_ipu_last_frame, g_ipu_decodes;   /* ipu.c: pad.c's intro skip reads them */
int ipu_ch4_read(u8 *dst, u32 *src, int max);
void ipu_csc_rgba(const u8 *y, const u8 *cb, const u8 *cr, u32 *rgba);
void ipu_idct(const s32 *in, s16 *out, int stride, int lo, int hi);
const u32 *ipu_lut(int k);
const u8 *ipu_zigzag(void);
const u8 *ipu_default_intra(void);

enum { MB_INTRA = 1, MB_PATTERN = 2, MB_BACK = 4, MB_FWD = 8, MB_QUANT = 16 };
enum { PT_I = 1, PT_P = 2, PT_B = 3 };
enum { CB_ERROR = 0, CB_NODATA = 1, CB_BACKGROUND = 4, CB_TIMESTAMP = 5 };

#define FN_CALLBACK 0x001cf6c0u   /* libmpeg: mp->sys callback table [type] (a0 mp, a1 cbdata) */
#define FN_NODATA   0x001cf710u   /* libmpeg: the no-data callback (a0 mp) */

static int native = -1;           /* MOVIE_DECODER=ipu: 0 */
static int log_pics = -1;         /* MOVIE_LOG=1 */
void mpeg_stats(void);

/* ---- calling guest code ---------------------------------------------------------------------------- */
static u32 guest_call(u32 fn, u32 a0, u32 a1) {
    u64 ra = GD(31), sp = GD(29);
    GD(4) = (u64)(s64)(s32)a0; GD(5) = (u64)(s64)(s32)a1;
    ee_call(fn);
    GD(31) = ra; GD(29) = sp;
    return GW(2);
}
/* libmpeg's callback data {type, word, pts, dts} on the guest stack, through its dispatcher; pts/dts in/out */
static void callback(u32 mp, int type, u32 word, u64 *pts, u64 *dts) {
    u64 sp = GD(29);
    u32 d = ((u32)sp - 64) & ~15u;
    mw32(d, (u32)type); mw32(d + 4, word); mw64(d + 8, pts ? *pts : ~0ull); mw64(d + 16, dts ? *dts : ~0ull);
    GD(29) = (u64)(s64)(s32)d;
    guest_call(FN_CALLBACK, mp, d);
    GD(29) = sp;
    if (pts) *pts = mr64(d + 8);
    if (dts) *dts = mr64(d + 16);
}

/* ---- bit stream: ch4 quadwords appended to a byte buffer, each with its EE address ------------------- */
static struct { u8 *b; u32 *src; size_t len, cap, pos, pulled; int eof; u64 wait_from; } bs;   /* len bytes, pos bits; pulled: bytes this GetPicture */
static u32 cur_mp;
static u64 n_nodata, n_waits;

static int take(void) {   /* all ch4 has now: 1 if any */
    size_t got = 0;
    for (;;) {
        if (bs.pos >= 8 * 65536) {   /* drop what is read (all but 64 bytes, whole quadwords) */
            size_t k = ((bs.pos >> 3) - 64) & ~(size_t)15;
            memmove(bs.b, bs.b + k, bs.len - k); memmove(bs.src, bs.src + k / 16, (bs.len - k) / 4);
            bs.len -= k; bs.pos -= 8 * k;
        }
        if (bs.len + 16 * 1024 + 16 > bs.cap) {
            bs.cap = (bs.len + 16 * 1024 + 16) * 2;
            bs.b = realloc(bs.b, bs.cap); bs.src = realloc(bs.src, bs.cap / 4);
            if (!bs.b || !bs.src) { LOG("mpeg: out of memory\n"); exit(1); }
        }
        int n = ipu_ch4_read(bs.b + bs.len, bs.src + bs.len / 16, 1024);
        bs.len += 16 * (size_t)n; got += (size_t)n;
        if (n < 1024 || got >= 65536) break;   /* at most 1 MB per refill: a chain that loops on itself cannot grow the buffer forever */
    }
    /* one picture never needs 32 MB of stream: past that (a chain looping on junk) the stream ends, so no
       scan or VLC loop can run forever; the bits after the end read as 0 */
    bs.pulled += 16 * got;
    if (bs.pulled > (32u << 20) && !bs.eof) { LOG("mpeg: 32 MB of stream for one picture, movie ended\n"); bs.eof = 1; }
    return got != 0;
}
static void bs_pull(void) {
    if (take() || (n_nodata++, guest_call(FN_NODATA, cur_mp, 0), take())) { bs.wait_from = 0; return; }
    /* nothing yet (the demux thread waits for the disc): let time pass to the next event, then ask again.
       libmpeg would poll forever; a stream that stays dry for 10 s of game time ends. */
    if (!bs.wait_from) bs.wait_from = g_frame + 1;
    if (g_frame + 1 - bs.wait_from > 600) { LOG("mpeg: no video data for 600 frames, movie ended\n"); bs.eof = 1; return; }
    n_waits++;
    /* about the time libmpeg's IPU poll loop spends between two no-data callbacks (5000 polls) */
    ee.cycles += 50000;
    if (ee.cycles >= ee.next_event) ee_event();
}
static void need(int n) { while (bs.len * 8 - bs.pos < (size_t)n && !bs.eof) bs_pull(); }
/* at the end, bits read as 0: every loop on the stream stops (no start code, no valid VLC) */
static u32 peek(int n) {   /* n <= 32; bits past the end read as 0 */
    if (!n) return 0;
    need(n);
    size_t byte = bs.pos >> 3; u64 v = 0;
    for (int k = 0; k < 8; k++) v = v << 8 | (byte + k < bs.len ? bs.b[byte + k] : 0);
    return (u32)((v << (bs.pos & 7)) >> (64 - n));
}
static void skip(int n) { need(n); bs.pos += n; if (bs.pos > bs.len * 8) bs.pos = bs.len * 8; }
static u32 bits(int n) { u32 v = peek(n); skip(n); return v; }
static int vlc(const u32 *lut, int *len) {
    u32 e = lut[peek(16)];
    *len = e >> 16;
    if (e) skip(*len);
    return e ? (s16)(e & 0xffff) : 0;
}
/* byte align and stop at the next start code without reading it; 0 at the end of the data */
static int seek_start(void) {
    bs.pos = (bs.pos + 7) & ~(size_t)7;
    for (;;) {
        need(32);
        if (bs.len * 8 - bs.pos < 32) return 0;
        if (peek(24) == 1) return 1;
        bs.pos += 8;
    }
}
/* the next start code's byte, read; -1 at the end of the data */
static int next_start(void) { return seek_start() ? (int)(bits(32) & 0xff) : -1; }

/* ---- decoder state ------------------------------------------------------------------------------------- */
typedef struct { u8 *y, *cb, *cr; } pic_t;
static pic_t pics[3];
static int w, h, mbw, mbh, have_seq;   /* have_seq: a sequence header of this stream was read */
static int fwd = -1, bwd = -1, ref_pending;   /* reference pictures; bwd not shown yet */
static u8 iqm[2][64];                          /* raster order: [0] intra, [1] non-intra */
static int ptype, fcode[2][2], idp, ivf, qst, alt, fpfd, pstruct, cmv, tff, rff, pframe, pseq = 1;
static int pmv[2][2][2], dc_pred[3], is_end;   /* PMV[r][s][t] */
static u32 frame_count, n_bad;
/* libmpeg's mp->flags of each buffer's picture (fn 1d5258): type | structure << 3 | repeat_first_field << 5
 * | top_field_first << 6 | progressive_frame << 7 | progressive_sequence << 8 */
static u32 ref_flags[3], out_flags;
static u64 ref_pts[3], ref_dts[3], out_pts, out_dts;   /* time stamps of each buffer's picture, of the one shown */
static u64 n_pics;

static void set_size(int nw, int nh) {   /* coded rows: an interlaced sequence codes a whole number of field pairs */
    int nmbh = pseq ? (nh + 15) >> 4 : 2 * ((nh + 31) >> 5);
    if (nw == w && nh == h && nmbh == mbh && pics[0].y) return;
    w = nw; h = nh; mbw = (w + 15) >> 4; mbh = nmbh;
    for (int k = 0; k < 3; k++) {
        free(pics[k].y);
        size_t ys = (size_t)mbw * 16 * mbh * 16;
        pics[k].y = calloc(ys + 2 * (ys / 4), 1);
        if (!pics[k].y) { LOG("mpeg: out of memory\n"); exit(1); }
        pics[k].cb = pics[k].y + ys; pics[k].cr = pics[k].cb + ys / 4;
    }
    fwd = bwd = -1; ref_pending = 0;
}

static void reset_stream(void) {
    bs.len = bs.pos = 0; bs.eof = 0; bs.wait_from = 0;
    fwd = bwd = -1; ref_pending = 0; is_end = 0; frame_count = 0; have_seq = 0;
    pstruct = 0;   /* each picture needs its own picture coding extension */
    for (int i = 0; i < 64; i++) { iqm[0][ipu_zigzag()[i]] = ipu_default_intra()[i]; iqm[1][i] = 16; }
}

/* ---- headers ------------------------------------------------------------------------------------------- */
static void seq_header(void) {
    int nw = bits(12), nh = bits(12);
    skip(4 + 4 + 18 + 1 + 10 + 1);
    if (bits(1)) for (int i = 0; i < 64; i++) iqm[0][ipu_zigzag()[i]] = (u8)bits(8);
    else for (int i = 0; i < 64; i++) iqm[0][ipu_zigzag()[i]] = ipu_default_intra()[i];
    if (bits(1)) for (int i = 0; i < 64; i++) iqm[1][ipu_zigzag()[i]] = (u8)bits(8);
    else memset(iqm[1], 16, 64);
    if (nw < 16 || nh < 16 || nw > 1024 || nh > 1024) { LOG("mpeg: picture size %dx%d not supported\n", nw, nh); have_seq = 0; return; }
    set_size(nw, nh); have_seq = 1;
}
static void extension(void) {
    int id = bits(4);
    if (id == 8) {   /* picture coding extension */
        fcode[0][0] = bits(4); fcode[0][1] = bits(4); fcode[1][0] = bits(4); fcode[1][1] = bits(4);
        idp = bits(2); pstruct = bits(2); tff = bits(1); fpfd = bits(1); cmv = bits(1); qst = bits(1); ivf = bits(1); alt = bits(1);
        rff = bits(1); skip(1); pframe = bits(1);
    } else if (id == 1) {   /* sequence extension: profile/level, progressive_sequence */
        skip(8); pseq = bits(1);
        if (have_seq) set_size(w, h);   /* it follows the sequence header: the coded height may change */
    } else if (id == 3) {   /* quant matrix extension */
        if (bits(1)) for (int i = 0; i < 64; i++) iqm[0][ipu_zigzag()[i]] = (u8)bits(8);
        if (bits(1)) for (int i = 0; i < 64; i++) iqm[1][ipu_zigzag()[i]] = (u8)bits(8);
    }
}

/* ---- blocks: ISO 13818-2 7.2-7.4, the same rules as ipu.c read_block ---------------------------------- */
static int read_block(s32 *blk, int intra, int cc, int qs) {
    static const u8 altscan[64] = {
         0, 8,16,24, 1, 9, 2,10,17,25,32,40,48,56,57,49,41,33,26,18, 3,11, 4,12,19,27,34,42,50,58,35,43,
        51,59,20,28, 5,13, 6,14,21,29,36,44,52,60,37,45,53,61,22,30, 7,15,23,31,38,46,54,62,39,47,55,63 };
    memset(blk, 0, 64 * sizeof *blk);
    const u8 *scan = alt ? altscan : ipu_zigzag(), *wm = iqm[intra ? 0 : 1];
    const u32 *lut = ipu_lut(intra && ivf ? 10 : 9);
    int i = 0, len, sum = 0;
    if (intra) {
        int sz = vlc(ipu_lut(cc ? 8 : 7), &len);
        if (!len) return 0;
        int diff = 0;
        if (sz) { diff = bits(sz); if (!(diff >> (sz - 1))) diff -= (1 << sz) - 1; }
        dc_pred[cc] += diff;
        blk[0] = dc_pred[cc] * (1 << (3 - idp));   /* the predictor can go negative on a bad stream: no signed shift */
        sum = blk[0]; i = 1;
    } else if (peek(1)) {   /* first coefficient: "1s" is (0,1) */
        skip(1);
        int s = bits(1), v = (3 * wm[scan[0]] * qs) / 32;
        blk[scan[0]] = s ? -v : v; sum = blk[scan[0]]; i = 1;
    }
    for (;;) {
        int e = vlc(lut, &len);
        if (!len) return 0;
        if ((u16)e == 0xffff) break;   /* EOB */
        int run, level, neg;
        if ((u16)e == 0xfffe) { run = bits(6); level = (s32)(bits(12) << 20) >> 20; neg = level < 0; if (neg) level = -level; }
        else { run = (e >> 8) & 0xff; level = e & 0xff; neg = bits(1); }
        i += run;
        if (i > 63) return 0;
        int p = scan[i], v = intra ? (level * wm[p] * qs) / 16 : ((2 * level + 1) * wm[p] * qs) / 32;
        if (v > 2047 + neg) v = 2047 + neg;
        blk[p] = neg ? -v : v; sum += blk[p]; i++;
    }
    if (!(sum & 1)) blk[63] ^= 1;   /* mismatch control */
    return 1;
}

static u8 clamp8(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* one prediction block from ref at (x, y) + half-pel vector (vx, vy), as sums of 1, 2 or 4 samples; returns
 * the shift that averages them (0, 1, 2) */
static int pred_sum(const u8 *ref, int stride, int pw, int ph, int x, int y, int vx, int vy, int bw, int bh, u16 *out) {
    int ix = x + (vx >> 1), iy = y + (vy >> 1), hx = vx & 1, hy = vy & 1;
    for (int j = 0; j < bh; j++)
        for (int i = 0; i < bw; i++) {
            #define PX(a, b) ref[(iy + (b) < 0 ? 0 : iy + (b) >= ph ? ph - 1 : iy + (b)) * stride + (ix + (a) < 0 ? 0 : ix + (a) >= pw ? pw - 1 : ix + (a))]
            int v = PX(i, j);
            if (hx) v += PX(i + 1, j);
            if (hy) v += PX(i, j + 1);
            if (hx && hy) v += PX(i + 1, j + 1);
            #undef PX
            out[j * bw + i] = (u16)v;
        }
    return hx + hy;
}

/* One direction: the rounded average (ISO 13818-2 7.6.7). Both: the average of the two, as the standard
 * says. Mat Hoffman 2's libmpeg rounds some bidirectional luma predictions differently; this game's does
 * not (its MC routines, fn 1d1970-1d2608, round as the standard; all 1664 boot pictures match the IPU path
 * without that quirk, and with it 60 of ZINTRO's and 700 of INTRO's did not). */
static void combine(const u16 *sf, int kf, const u16 *sb, int kb, int n, u8 *out) {
    for (int k = 0; k < n; k++) {
        int f = (sf[k] + ((1 << kf) >> 1)) >> kf;
        if (!sb) { out[k] = (u8)f; continue; }
        int b = (sb[k] + ((1 << kb) >> 1)) >> kb;
        out[k] = (u8)((f + b + 1) >> 1);
    }
}
/* One part of a macroblock's prediction into mb (Y 16x16, Cb 8x8, Cr 8x8, raw8 layout): field < 0 the
 * whole macroblock from frames (frame prediction); field 0/1 its top/bottom field lines (16x8 luma, 8x4
 * chroma) from the reference field fsel[s] (field prediction in a frame picture, ISO 13818-2 7.6.4) */
static void predict_part(u8 *mb, int mx, int my, int dirs, int mv[2][2], int field, const int *fsel) {
    u16 sum[2][384]; int ky[2] = { 0, 0 }, kc[2] = { 0, 0 }, nd = 0, pw = mbw * 16, ph = mbh * 16;
    int lh = field < 0 ? 16 : 8, ch = lh / 2, cw = pw / 2;   /* luma rows, chroma rows of this part */
    for (int s = 0; s < 2; s++) {
        if (!(dirs & (s ? MB_BACK : MB_FWD))) continue;
        int r = s ? bwd : (ptype == PT_P ? bwd : fwd);
        if (r < 0) r = bwd >= 0 ? bwd : fwd;
        if (r < 0) { for (int k = 0; k < 384; k++) sum[nd][k] = 128; ky[nd] = kc[nd] = 0; nd++; continue; }
        const pic_t *p = &pics[r];
        int vx = mv[s][0], vy = mv[s][1], cx = vx / 2, cy = vy / 2;   /* 4:2:0 chroma: division toward zero */
        int f = field < 0 ? 0 : fsel[s], fs = field < 0 ? 1 : 2, fh = field < 0 ? 1 : 2;   /* field: every other row */
        ky[nd] = pred_sum(p->y + f * pw, fs * pw, pw, ph / fh, mx * 16, my * lh, vx, vy, 16, lh, sum[nd]);
        kc[nd] = pred_sum(p->cb + f * cw, fs * cw, cw, ph / 2 / fh, mx * 8, my * ch, cx, cy, 8, ch, sum[nd] + 256);
        pred_sum(p->cr + f * cw, fs * cw, cw, ph / 2 / fh, mx * 8, my * ch, cx, cy, 8, ch, sum[nd] + 256 + 8 * ch);
        nd++;
    }
    u8 t[384];
    if (!nd) memset(t, 128, sizeof t);
    else {
        combine(sum[0], ky[0], nd > 1 ? sum[1] : 0, ky[1], 16 * lh, t);
        combine(sum[0] + 256, kc[0], nd > 1 ? sum[1] + 256 : 0, kc[1], 16 * ch, t + 256);
    }
    int r0 = field < 0 ? 0 : field, rs = field < 0 ? 1 : 2;
    for (int j = 0; j < lh; j++) memcpy(mb + (r0 + rs * j) * 16, t + j * 16, 16);
    for (int j = 0; j < ch; j++) {
        memcpy(mb + 256 + (r0 + rs * j) * 8, t + 256 + j * 8, 8);
        memcpy(mb + 320 + (r0 + rs * j) * 8, t + 256 + 8 * ch + j * 8, 8);
    }
}
enum { MT_FIELD = 1, MT_FRAME = 2, MT_DUAL = 3 };   /* frame_motion_type */
static void predict(u8 *mb, int mx, int my, int dirs, int mv[2][2][2], int mtype, int fsel[2][2]) {
    if (mtype != MT_FIELD) { predict_part(mb, mx, my, dirs, mv[0], -1, 0); return; }
    for (int r = 0; r < 2; r++) predict_part(mb, mx, my, dirs, mv[r], r, fsel[r]);
}
static int stored;
static void store_mb(pic_t *p, int mx, int my, const u8 *mb) {
    int pw = mbw * 16;
    stored++;
    for (int j = 0; j < 16; j++) memcpy(p->y + (my * 16 + j) * pw + mx * 16, mb + j * 16, 16);
    for (int j = 0; j < 8; j++) {
        memcpy(p->cb + (my * 8 + j) * (pw / 2) + mx * 8, mb + 256 + j * 8, 8);
        memcpy(p->cr + (my * 8 + j) * (pw / 2) + mx * 8, mb + 320 + j * 8, 8);
    }
}

/* motion_vector(r, s), ISO 13818-2 7.6.3.1. A field vector in a frame picture (fieldv): its vertical part is
 * predicted from PMV / 2 and stored back doubled. */
static int read_mv(int r, int s, int fieldv, int mv[2][2][2]) {
    for (int t = 0; t < 2; t++) {
        int rs = fcode[s][t] - 1, len;
        if (rs < 0 || rs > 8) return 0;
        int code = vlc(ipu_lut(6), &len);
        if (!len) return 0;
        if (code && bits(1)) code = -code;
        int f = 1 << rs, res = (rs && code) ? (int)bits(rs) : 0, delta = 0;
        if (code) { delta = (abs(code) - 1) * f + res + 1; if (code < 0) delta = -delta; }
        int half = fieldv && t == 1;
        int v = (half ? pmv[r][s][t] >> 1 : pmv[r][s][t]) + delta;
        if (v < -16 * f) v += 32 * f; else if (v > 16 * f - 1) v -= 32 * f;
        mv[r][s][t] = v; pmv[r][s][t] = half ? v * 2 : v;
    }
    return 1;
}

static void dc_reset(void) { dc_pred[0] = dc_pred[1] = dc_pred[2] = 128 << idp; }

/* where block b goes in a raw8 macroblock; field DCT (dct_type 1): luma blocks 0/1 are the top field's
 * lines, 2/3 the bottom field's (stride 32), as ipu.c decode_mb */
static u8 *blk_dst(u8 *mb, int b, int dct_field) {
    if (b >= 4) return mb + 256 + (b - 4) * 64;
    return dct_field ? mb + (b >> 1) * 16 + (b & 1) * 8 : mb + (b >> 1) * 128 + (b & 1) * 8;
}

/* the slices of one picture into pics[cur]; stops at the first start code that is not a slice. 0 = a
 * decoding error or a picture with no macroblocks. A picture with a slice missing is kept, as libmpeg does. */
static int decode_slices_(int cur);
static int decode_slices(int cur) {
    stored = 0;
    int ok = decode_slices_(cur);
    if (ok && !stored) ok = 0;
    return ok;
}
static int decode_slices_(int cur) {
    pic_t *p = &pics[cur];
    int last_dirs = 0, mv[2][2][2] = { { { 0 } } }, fsel[2][2] = { { 0 } }, mtype = MT_FRAME;   /* kept for skipped B macroblocks */
    for (;;) {
        if (!seek_start()) return 1;
        u32 code = peek(32);
        if (code < 0x101 || code > 0x1af) return 1;
        skip(32);
        int row = (int)(code & 0xff) - 1, qcode = bits(5), len;
        if (peek(1)) { skip(1 + 1 + 7); while (bits(1)) skip(8); } else skip(1);
        int addr = row * mbw - 1;
        dc_reset(); memset(pmv, 0, sizeof pmv); last_dirs = 0;
        for (int first = 1;; first = 0) {
            int inc = 0;
            for (;;) {
                int v = vlc(ipu_lut(0), &len);
                if (!len) { n_bad++; return 0; }
                if (v == 0x23) { inc += 33; continue; }
                if (v == 0x22) continue;
                inc += v; break;
            }
            /* skipped macroblocks */
            for (int k = 0; !first && k < inc - 1; k++) {
                int a = addr + 1 + k, mx = a % mbw, my = a / mbw;
                if (my >= mbh) { n_bad++; return 0; }
                u8 mb[384];
                if (ptype == PT_P) { memset(pmv, 0, sizeof pmv); int z[2][2][2] = { { { 0 } } }; predict(mb, mx, my, MB_FWD, z, MT_FRAME, fsel); }
                else predict(mb, mx, my, last_dirs, mv, mtype, fsel);
                store_mb(p, mx, my, mb);
                dc_reset();
            }
            addr += inc;
            int mx = addr % mbw, my = addr / mbw;
            if (my >= mbh) { n_bad++; return 0; }
            int mbt = vlc(ipu_lut(ptype), &len);
            if (!len) { n_bad++; return 0; }
            /* macroblock_modes: frame_motion_type and dct_type are sent only when frame_pred_frame_dct is 0 */
            int dct_field = 0;
            if (mbt & (MB_FWD | MB_BACK)) {
                mtype = fpfd ? MT_FRAME : (int)bits(2);
                if (mtype != MT_FIELD && mtype != MT_FRAME) {
                    static int said; if (!said++) LOG("mpeg: frame_motion_type %d (dual prime) not supported\n", mtype);
                    n_bad++; return 0;
                }
            }
            if (!fpfd && (mbt & (MB_INTRA | MB_PATTERN))) dct_field = (int)bits(1);
            if (mbt & MB_QUANT) qcode = bits(5);
            static const u8 nl[32] = { 0,1,2,3,4,5,6,7,8,10,12,14,16,18,20,22,24,28,32,36,40,44,48,52,56,64,72,80,88,96,104,112 };
            int qs = qst ? nl[qcode] : qcode * 2;
            for (int s = 0; s < 2; s++) {   /* motion_vectors(s) */
                if (!(mbt & (s ? MB_BACK : MB_FWD))) continue;
                if (mtype == MT_FIELD) {
                    for (int r = 0; r < 2; r++) { fsel[r][s] = (int)bits(1); if (!read_mv(r, s, 1, mv)) { n_bad++; return 0; } }
                } else {
                    if (!read_mv(0, s, 0, mv)) { n_bad++; return 0; }
                    pmv[1][s][0] = pmv[0][s][0]; pmv[1][s][1] = pmv[0][s][1];
                }
            }
            int cbp = 0;
            if (mbt & MB_INTRA) cbp = 63;
            else if (mbt & MB_PATTERN) { cbp = vlc(ipu_lut(5), &len); if (!len) { n_bad++; return 0; } }
            u8 mb[384]; s32 blk[64]; s16 res[64];
            if (mbt & MB_INTRA) {
                memset(pmv, 0, sizeof pmv);
                for (int b = 0; b < 6; b++) {
                    int cc = b < 4 ? 0 : b - 3;
                    if (!read_block(blk, 1, cc, qs)) { n_bad++; return 0; }
                    ipu_idct(blk, res, 8, 0, 255);
                    u8 *dst = blk_dst(mb, b, dct_field);
                    int stride = b < 4 ? (dct_field ? 32 : 16) : 8;
                    for (int j = 0; j < 8; j++) for (int i = 0; i < 8; i++) dst[j * stride + i] = (u8)res[j * 8 + i];
                }
                last_dirs = 0;
            } else {
                dc_reset();
                int dirs = mbt & (MB_FWD | MB_BACK);
                if (ptype == PT_P && !(mbt & MB_FWD)) { memset(pmv, 0, sizeof pmv); memset(mv, 0, sizeof mv); mtype = MT_FRAME; dirs = MB_FWD; }
                predict(mb, mx, my, dirs, mv, mtype, fsel);
                last_dirs = dirs;
                for (int b = 0; b < 6; b++) {
                    if (!(cbp & (32 >> b))) continue;
                    if (!read_block(blk, 0, b < 4 ? 0 : b - 3, qs)) { n_bad++; return 0; }
                    ipu_idct(blk, res, 8, -256, 255);
                    u8 *dst = blk_dst(mb, b, dct_field);
                    int stride = b < 4 ? (dct_field ? 32 : 16) : 8;
                    for (int j = 0; j < 8; j++) for (int i = 0; i < 8; i++) dst[j * stride + i] = clamp8(dst[j * stride + i] + res[j * 8 + i]);
                }
            }
            store_mb(p, mx, my, mb);
            if (peek(23) == 0) break;   /* start code follows: end of slice */
        }
    }
}

/* ---- output: libmpeg's RGB32 layout, macroblocks column by column, 1024 bytes each --------------------- */
static int output(int k, u32 buf, u32 nmb) {
    const pic_t *p = &pics[k];
    int pw = mbw * 16, n = mbw * mbh;
    if (nmb < (u32)n) n = (int)nmb;
    u32 o0 = buf & 0x01ffffffu;
    if ((u64)o0 + (u64)n * 1024 > sizeof ee_ram) { static int said; if (!said++) LOG("mpeg: output buffer %08x out of range\n", buf); return 0; }
    for (int m = 0; m < n; m++) {
        int mx = m / mbh, my = m % mbh;
        u8 y[256], cb[64], cr[64]; u32 rgba[256];
        for (int j = 0; j < 16; j++) memcpy(y + j * 16, p->y + (my * 16 + j) * pw + mx * 16, 16);
        for (int j = 0; j < 8; j++) {
            memcpy(cb + j * 8, p->cb + (my * 8 + j) * (pw / 2) + mx * 8, 8);
            memcpy(cr + j * 8, p->cr + (my * 8 + j) * (pw / 2) + mx * 8, 8);
        }
        ipu_csc_rgba(y, cb, cr, rgba);
        memcpy(ee_ram + o0 + (u32)m * 1024, rgba, 1024);
    }
    if (n == mbw * mbh) {   /* film.c: a sharper copy for the renderer */
        void ipu_thresholds(u32 *, u32 *); void film_put(const u8 *, const u8 *, const u8 *, int, int, u32, u32);
        u32 t0, t1; ipu_thresholds(&t0, &t1);
        film_put(p->y, p->cb, p->cr, pw, mbh * 16, t0, t1);
    }
    frame_count++; out_flags = ref_flags[k]; out_pts = ref_pts[k]; out_dts = ref_dts[k];
    n_pics++; g_ipu_decodes += (u64)n * 64;   /* quadwords of picture, as the IPU's CSC put out */
    return 1;
}

/* A picture that did not decode: the game's error callback with a message (its callback prints it) and -1;
 * the references stay as they were, the broken picture is neither shown nor used. */
static int decode_error(u32 mp) {
    static int said; if (said++ < 5) LOG("mpeg: picture %llu did not decode (bad bit stream)\n", (unsigned long long)n_pics);
    if (bs.eof) is_end = 1;   /* the stream ended inside the picture: the game sees the end too */
    static const char msg[] = "native decoder: bad bit stream";
    u64 sp = GD(29); u32 s = ((u32)sp - 128) & ~15u;
    for (u32 k = 0; k < sizeof msg; k++) { u8 *q = ee_ptr(s + k); if (q) *q = (u8)msg[k]; }
    GD(29) = (u64)(s64)(s32)s;
    callback(mp, CB_ERROR, s, 0, 0);
    GD(29) = sp;
    return -1;
}

/* the game's time stamp callback, seeing the stream where libmpeg calls it: at the first slice start code of
 * this picture (byte aligned; IFC = FP = 0, so MADR + BP/8 is that byte). Only this thread's register reads
 * show it (ipu.c view); the demux thread, which also reads D4_MADR (fn 10fea0), sees the real channel. */
static void time_stamp(u32 mp, int cur) {
    ref_pts[cur] = ref_dts[cur] = ~0ull;
    size_t byte = bs.pos >> 3;
    if (byte >= bs.len) return;
    u32 a = bs.src[byte >> 4] + (u32)(byte & 15);
    g_ipu_madr_view = a & ~15u; g_ipu_bp_view = (int)((a & 15) * 8); g_ipu_view_thread = kernel_current_thread();
    callback(mp, CB_TIMESTAMP, 0, &ref_pts[cur], &ref_dts[cur]);
    g_ipu_view_thread = -1;
}

static u32 pic_flags(void) { return (u32)ptype | (u32)pstruct << 3 | (u32)rff << 5 | (u32)tff << 6 | (u32)pframe << 7 | (u32)pseq << 8; }

/* sceMpegGetPicture(mp, rgb32 buffer, macroblock count): 1 = a picture (or the end), -1 = error */
static int get_picture(u32 mp, u32 buf, u32 nmb) {
    for (;;) {
        int c = next_start();
        if (c < 0 || c == 0xb7) {   /* end of the sequence (or of the data): show the last reference */
            if (ref_pending && bwd >= 0) { if (!output(bwd, buf, nmb)) return decode_error(mp); ref_pending = 0; }
            is_end = 1;
            return 1;
        }
        if (c == 0xb3) { seq_header(); continue; }
        if (c == 0xb5) { extension(); continue; }
        if (c != 0x00) continue;   /* GOP, user data */
        skip(10); ptype = bits(3); skip(16); pstruct = 0;   /* each picture needs its own coding extension */
        if (ptype == PT_P || ptype == PT_B) { skip(1); fcode[0][0] = fcode[0][1] = bits(3); }
        if (ptype == PT_B) { skip(1); fcode[1][0] = fcode[1][1] = bits(3); }
        while (bits(1)) skip(8);
        /* the picture coding extension and user data before the first slice */
        for (;;) {
            if (!seek_start()) break;
            u32 code = peek(32);
            if (code == 0x1b5) { skip(32); extension(); continue; }
            if (code == 0x1b2) { skip(32); continue; }
            break;
        }
        if (!have_seq || ptype < PT_I || ptype > PT_B) { n_bad++; continue; }
        if (pstruct != 3 || cmv) {
            static int said; if (!said++) LOG("mpeg: picture structure %d, concealment vectors %d not supported\n", pstruct, cmv);
            n_bad++; continue;
        }
        if (ptype == PT_B) {
            time_stamp(mp, 2);
            if (!decode_slices(2)) return decode_error(mp);
            ref_flags[2] = pic_flags();
            return output(2, buf, nmb) ? 1 : decode_error(mp);
        }
        int cur = 0; while (cur == fwd || cur == bwd || cur == 2) cur++;   /* the buffer no one predicts from */
        if (cur > 2) cur = fwd;
        time_stamp(mp, cur);
        if (!decode_slices(cur)) { if (cur == fwd) fwd = -1; return decode_error(mp); }   /* partly overwritten */
        ref_flags[cur] = pic_flags();
        int shown = ref_pending && bwd >= 0;   /* the previous reference is shown now, before the queue moves */
        if (shown && !output(bwd, buf, nmb)) { if (cur == fwd) fwd = -1; return decode_error(mp); }
        fwd = bwd; bwd = cur; ref_pending = 1;
        if (shown) return 1;
    }
}

/* ---- hooks (main.c ee_hook) ----------------------------------------------------------------------------- */
static u32 crc32b(const u8 *p, size_t n) {
    u32 c = 0xffffffffu;
    while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & -(c & 1)); }
    return ~c;
}
static u32 crc_pic(u32 buf, u32 nmb) {
    u64 o = buf & 0x01ffffc0u, n = (u64)nmb * 1024;
    if (o + n > sizeof ee_ram) n = sizeof ee_ram - o;
    return crc32b(ee_ram + o, (size_t)n);
}

int mpeg_hook(u32 a) {
    if (native < 0) {
        const char *e = getenv("MOVIE_DECODER"); native = !(e && !strcmp(e, "ipu"));
        e = getenv("MOVIE_LOG"); log_pics = e && *e == '1';
        LOG("mpeg: movies decoded by %s\n", native ? "the native decoder" : "the IPU model (MOVIE_DECODER=ipu)");
    }
    static u32 pic_no; static u32 last_buf, last_nmb;
    switch (a) {
    case FN_CALLBACK:   /* libmpeg calls a callback (a1 = cbdata, type first): logged only */
        if (log_pics) {
            u32 type = mr32(GW(5));
            if (type == CB_TIMESTAMP) {   /* the stream position the game's callback will compute (fn 110878) */
                u32 madr = ipu_view_active() ? g_ipu_madr_view : hw_dma_regs(4)[1], bp = ipu_read32(0x2020);
                LOG("mpeg: callback 5 frame %llu pos %08x\n", (unsigned long long)g_frame, madr - 16 * (((bp >> 8) & 15) + ((bp >> 16) & 3)) + ((bp & 0x7f) >> 3));
            } else LOG("mpeg: callback %u frame %llu\n", type, (unsigned long long)g_frame);
        }
        return 0;
    case 0x001cf5f0u:   /* sceMpegReset */
    case 0x001cf238u:   /* sceMpegCreate */
    case 0x001cf478u:   /* sceMpegDelete */
        if (log_pics && last_buf) LOG("mpeg: pic %u crc %08x (before %s)\n", pic_no - 1, crc_pic(last_buf, last_nmb), a == 0x001cf5f0u ? "reset" : "create/delete");
        last_buf = 0; pic_no = 0;
        /* the native decoder owns ch4 from Create/Reset on, before the game starts the channel: the IPU must
           not take the stream's first quadwords into its FIFO. Delete gives it back. */
        reset_stream(); g_ipu_in_off = native && a != 0x001cf478u;
        return 0;
    case 0x001cf4b8u: {   /* sceMpegGetPicture(mp, buf, nmb) */
        u32 mp = GW(4), buf = (GW(5) & 0x0fffffffu), nmb = GW(6);
        if (log_pics) {
            if (last_buf) LOG("mpeg: pic %u crc %08x\n", pic_no - 1, crc_pic(last_buf, last_nmb));
            LOG("mpeg: get %u frame %llu mp w %d h %d count %d pts %llx dts %llx flags %llx end %d\n", pic_no, (unsigned long long)g_frame,
                (int)mr32(mp), (int)mr32(mp + 4), (int)mr32(mp + 8), (unsigned long long)mr64(mp + 16),
                (unsigned long long)mr64(mp + 24), (unsigned long long)mr64(mp + 32), (int)mr32(mr32(mp + 64)));
            last_buf = buf; last_nmb = nmb;
        }
        pic_no++;
        if (!native) return 0;
        g_ipu_in_off = 1; g_ipu_last_frame = g_frame;   /* (already set at Create; also covers a GetPicture without one) */
        cur_mp = mp; bs.pulled = 0;
        int r = get_picture(mp, buf, nmb);
        callback(mp, CB_BACKGROUND, 0, 0, 0);
        /* as libmpeg leaves them: count = pictures shown - 1, the shown picture's stamps and flags */
        if (frame_count) {
            mw32(mp + 0, (u32)w); mw32(mp + 4, (u32)h); mw32(mp + 8, (u32)(frame_count - 1));
            mw64(mp + 16, out_pts); mw64(mp + 24, out_dts); mw64(mp + 32, out_flags);
        }
        mw32(mr32(mp + 64), (u32)is_end);       /* sceMpegIsEnd reads the first word of the decoder's state */
        GD(2) = (u64)(s64)r;
        return 1;
    }
    }
    return 0;
}

void mpeg_stats(void) {
    if (native > 0 && (n_pics || n_bad))
        LOG("mpeg: %llu pictures decoded natively, %u bad pictures or slices, %llu no-data callbacks, %llu waits for data\n",
            (unsigned long long)n_pics, n_bad, (unsigned long long)n_nodata, (unsigned long long)n_waits);
}
