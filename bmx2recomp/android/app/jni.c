/* The test app's native side: load libgame.so, run the game, log its speed. */
#include <jni.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <dirent.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "game_host.h"

extern unsigned long long g_frame;

static char *dup_str(JNIEnv *e, jstring s) {
    const char *c = (*e)->GetStringUTFChars(e, s, NULL);
    char *r = strdup(c);
    (*e)->ReleaseStringUTFChars(e, s, c);
    return r;
}
JNIEXPORT jstring JNICALL Java_bmx2_test_Native_load(JNIEnv *e, jclass c, jstring path) {
    (void)c;
    char *p = dup_str(e, path);
    const char *err = bmx2_game_load(p);
    free(p);
    return err ? (*e)->NewStringUTF(e, err) : NULL;
}
JNIEXPORT jstring JNICALL Java_bmx2_test_Native_probe(JNIEnv *e, jclass c, jstring path) {
    (void)c;
    char *p = dup_str(e, path);
    void *h = dlopen(p, RTLD_NOW | RTLD_LOCAL);
    const char *err = h ? NULL : dlerror();
    jstring r = h ? NULL : (*e)->NewStringUTF(e, err ? err : "dlopen failed");
    if (h) dlclose(h);
    free(p);
    return r;
}

/* the surface to draw on, before run(); weak: the no-picture build (gs_null.c) has none */
extern struct ANativeWindow *g_android_window __attribute__((weak));
extern int g_android_hz __attribute__((weak));
JNIEXPORT void JNICALL Java_bmx2_test_Native_surface(JNIEnv *e, jclass c, jobject surface, jint hz) {
    (void)c;
    if (&g_android_window) { g_android_window = ANativeWindow_fromSurface(e, surface); g_android_hz = hz; }
}
/* ends the game's process at once */
JNIEXPORT void JNICALL Java_bmx2_test_Native_quit(JNIEnv *e, jclass c) { (void)e; (void)c; fflush(NULL); _exit(0); }

/* ---- step 3: the surface coming and going, pause, pads (weak: not in the no-picture build) ---- */
void gsgl_android_surface(struct ANativeWindow *w) __attribute__((weak));
extern volatile int g_android_paused __attribute__((weak));
void spu2_android_pause(int on);
/* a new surface (or null: it is going; returns once the game has let it go) */
JNIEXPORT void JNICALL Java_bmx2_test_Native_surfaceChanged(JNIEnv *e, jclass c, jobject surface) {
    (void)c;
    if (gsgl_android_surface) gsgl_android_surface(surface ? ANativeWindow_fromSurface(e, surface) : NULL);
}
JNIEXPORT void JNICALL Java_bmx2_test_Native_pause(JNIEnv *e, jclass c, jboolean on) {
    (void)e; (void)c;
    if (&g_android_paused) g_android_paused = on;
    spu2_android_pause(on);
}
void gsgl_recheck_vsync(void) __attribute__((weak));
JNIEXPORT void JNICALL Java_bmx2_test_Native_refresh(JNIEnv *e, jclass c, jint hz) {
    (void)e; (void)c;
    if (&g_android_hz && hz > 0 && hz != g_android_hz) { g_android_hz = hz; if (gsgl_recheck_vsync) gsgl_recheck_vsync(); }
}
void menu_android_back(void);
JNIEXPORT void JNICALL Java_bmx2_test_Native_back(JNIEnv *e, jclass c) { (void)e; (void)c; menu_android_back(); }
extern volatile int g_menu_open;
/* the in-game menu shows: the touch buttons hide Select and Start (they cover its hint line) */
JNIEXPORT jboolean JNICALL Java_bmx2_test_Native_menuOpen(JNIEnv *e, jclass c) { (void)e; (void)c; return g_menu_open ? JNI_TRUE : JNI_FALSE; }
/* the version of game file this app needs (pack.txt's abi) */
JNIEXPORT jint JNICALL Java_bmx2_test_Native_abi(JNIEnv *e, jclass c) { (void)e; (void)c; return (jint)BMX2_GAME_ABI; }
#include "plat.h"
void plat_android_pad(int slot, int on, const plat_xi_gamepad *g);
void plat_android_rumble(int slot, int *left, int *right);
JNIEXPORT void JNICALL Java_bmx2_test_Native_pad(JNIEnv *e, jclass c, jint slot, jboolean on, jint buttons, jint lt, jint rt, jint lx, jint ly, jint rx, jint ry) {
    (void)e; (void)c;
    plat_xi_gamepad g = { (WORD)buttons, (BYTE)lt, (BYTE)rt, (SHORT)lx, (SHORT)ly, (SHORT)rx, (SHORT)ry };
    plat_android_pad(slot, on, &g);
}
/* the slot's motors: left << 16 | right, 0..65535 each */
JNIEXPORT jint JNICALL Java_bmx2_test_Native_rumble(JNIEnv *e, jclass c, jint slot) {
    (void)e; (void)c;
    int l, r; plat_android_rumble(slot, &l, &r);
    return (jint)(((unsigned)l << 16) | (unsigned)r);
}

/* ---- speed log: once a second, ms per game frame and each busy thread's CPU ms per frame ------ */
static char *speed_path;
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
typedef struct { int tid; unsigned long long ticks; int cpu; } thr;
static int threads_cpu(thr *o, int max) {
    int n = 0; DIR *d = opendir("/proc/self/task"); struct dirent *x;
    while (d && n < max && (x = readdir(d))) {
        if (x->d_name[0] == '.') continue;
        char p[64], b[512]; snprintf(p, sizeof p, "/proc/self/task/%s/stat", x->d_name);
        FILE *f = fopen(p, "r"); if (!f) continue;
        size_t k = fread(b, 1, sizeof b - 1, f); fclose(f); b[k] = 0;
        char *q = strrchr(b, ')'); unsigned long long u, s; int cpu = -1;
        /* fields after the name: 3 state ... 14 utime 15 stime ... 39 processor */
        if (!q || sscanf(q + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &u, &s) != 2) continue;
        int fld = 3; for (char *w = strtok_r(q + 2, " ", &q); w; w = strtok_r(NULL, " ", &q), fld++) if (fld == 39) { cpu = atoi(w); break; }
        o[n++] = (thr){ atoi(x->d_name), u + s, cpu };
    }
    if (d) closedir(d);
    return n;
}
static void *speed_thread(void *arg) {
    (void)arg;
    FILE *f = fopen(speed_path, "w"); if (!f) return NULL;
    fprintf(f, "second frame ms/frame | busiest threads: CPU ms per frame@core\n");
    double t0 = now_s(), tl = t0, ride_t = 0; unsigned long long fl = 0, ride_f = 0; double hz = (double)sysconf(_SC_CLK_TCK);
    static thr a[128], b[128]; int na = threads_cpu(a, 128);
    for (;;) {
        sleep(1);
        double t = now_s(); unsigned long long fr = g_frame; int nb = threads_cpu(b, 128);
        double df = (double)(fr - fl);
        if (df > 0) {
            fprintf(f, "%4.0f %6llu %6.2f |", t - t0, fr, (t - tl) * 1000 / df);
            int used[128] = { 0 };
            for (int k = 0; k < 4; k++) {
                int best = -1; double bv = 0;
                for (int i = 0; i < nb; i++) if (!used[i]) {
                    unsigned long long was = 0; for (int j = 0; j < na; j++) if (a[j].tid == b[i].tid) was = a[j].ticks;
                    double v = (double)(b[i].ticks - was); if (v > bv) { bv = v; best = i; }
                }
                if (best < 0) break;
                used[best] = 1; fprintf(f, " %.2f@%d", bv * 1000 / hz / df, b[best].cpu);
            }
            fprintf(f, "\n");
            if (fr >= 8000) { if (!ride_f) { ride_f = fr; ride_t = t; } else fprintf(f, "riding so far: %.2f ms per frame\n", (t - ride_t) * 1000 / (double)(fr - ride_f)); }
            fflush(f);
        }
        memcpy(a, b, sizeof a); na = nb; fl = fr; tl = t;
    }
}
static void leave(void) { fflush(NULL); _exit(0); }   /* not through the Android runtime's own clean-up */

JNIEXPORT jint JNICALL Java_bmx2_test_Native_run(JNIEnv *e, jclass c, jstring log, jstring speed, jobjectArray env, jobjectArray args) {
    (void)c;
    atexit(leave);
    char *l = dup_str(e, log);
    if (!freopen(l, "w", stderr)) return -1;
    speed_path = speed ? dup_str(e, speed) : NULL;   /* NULL: the release build, no speed log */
    jsize n = (*e)->GetArrayLength(e, env);
    for (jsize i = 0; i < n; i++) putenv(dup_str(e, (jstring)(*e)->GetObjectArrayElement(e, env, i)));
    n = (*e)->GetArrayLength(e, args);
    char **v = calloc((size_t)n + 1, sizeof *v);
    for (jsize i = 0; i < n; i++) v[i] = dup_str(e, (jstring)(*e)->GetObjectArrayElement(e, args, i));
    if (speed_path) { pthread_t t; pthread_create(&t, NULL, speed_thread, NULL); }
    int r = bmx2_main((int)n, v);
    leave();
    return r;
}
