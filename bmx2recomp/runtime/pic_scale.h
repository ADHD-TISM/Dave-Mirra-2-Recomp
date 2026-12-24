/* The size of the render targets against the GS's, kept as two fractions, one per axis: with scale = match the picture is
   drawn at exactly the size it has in the window, which is rarely a whole multiple of the game's (224 rows in 2160 is 9.64)
   and not the same one across and down.
   GS pixel c starts at target pixel ceil(c * n / d). Every scissor edge, upload, read-back and display box goes through that;
   it is also where a triangle whose edge is at c starts (gs_gl.c u_half). With d = 1 it is plain multiplication. */
#ifndef PIC_SCALE_H
#define PIC_SCALE_H
typedef struct { int xn, xd, yn, yd; } PicScale;

static inline PicScale pic_whole(int s) { PicScale p = { s, 1, s, 1 }; return p; }
static inline int pic_is_whole(PicScale p) { return p.xd == 1 && p.yd == 1 && p.xn == p.yn; }
static inline int pic_same(PicScale a, PicScale b) { return a.xn == b.xn && a.xd == b.xd && a.yn == b.yn && a.yd == b.yd; }
static inline int pic_at(int c, int n, int d) { return (int)(((long long)c * n + d - 1) / d); }   /* c >= 0 */
/* n / d in lowest terms: at least 1, and at most max / size (size GS pixels fit in max target pixels) */
static inline void pic_ratio(int n, int d, int size, int max, int *on, int *od) {
    if ((long long)size * n > (long long)max * d) { n = max; d = size; }
    if (n < d) n = d = 1;
    int a = n, b = d;
    while (b) { int t = a % b; a = b; b = t; }
    *on = n / a; *od = d / a;
}
/* The scale that shows a gw x gh GS picture at w x h window pixels, with targets of 1024 x 1024 GS pixels
   (the most rows a target holds; wider ones are not seen in the game) within max texture pixels. */
static inline PicScale pic_fit(int w, int h, int gw, int gh, int max) {
    PicScale p;
    pic_ratio(w, gw, 1024, max, &p.xn, &p.xd);
    pic_ratio(h, gh, 1024, max, &p.yn, &p.yd);
    return p;
}
static inline int pic_larger(PicScale p, int up) {   /* the larger axis as a whole number, rounded up or down */
    int x = (p.xn + (up ? p.xd - 1 : 0)) / p.xd, y = (p.yn + (up ? p.yd - 1 : 0)) / p.yd;
    return x > y ? x : y;
}
#endif
