/* Android's performance hints (ADPF, Android 13+): the game tells the system how long each
 * frame's work took on its threads, so the phone keeps its clocks up for the game instead
 * of lowering them when a frame is light (movies on the Pixel 9 Pro showed late frames).
 *
 * The session holds the game's own threads: the EE thread (the one at the vblank) and the
 * ones CreateThread starts (plat_posix.c: VU and GS stages). Each vblank reports the busiest
 * thread's CPU time for that frame against a target of ADPF_TARGET_MS (default 8 ms, half a
 * 60 Hz frame: the stages run one after the other, so each needs room). Read once.
 * Older phones: the library has no such functions, nothing happens. */
#include "rt.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#define MAXT 8
static int tids[MAXT], ntids, nsess;   /* nsess: the threads in the hint session (fixed at its start) */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

void plat_android_thread_started(void) {
    pthread_mutex_lock(&lock);
    if (ntids < MAXT) tids[ntids++] = gettid();
    pthread_mutex_unlock(&lock);
}

typedef void *(*get_manager_fn)(void);
typedef void *(*create_fn)(void *, const int32_t *, size_t, int64_t);
typedef int (*report_fn)(void *, int64_t);
static report_fn report;
static void *session;
static int state;   /* 0 not tried, 1 on, -1 off */
static long long last[MAXT];

static long long cpu_ns(int tid) {
    struct timespec t;
    clockid_t c = (clockid_t)((~(unsigned)tid << 3) | 6);   /* the kernel's per-thread CPU clock (CPUCLOCK_SCHED) */
    if (clock_gettime(c, &t)) return -1;
    return (long long)t.tv_sec * 1000000000ll + t.tv_nsec;
}

static void start(void) {
    state = -1;
    void *lib = dlopen("libandroid.so", RTLD_NOW);
    get_manager_fn gm = lib ? (get_manager_fn)dlsym(lib, "APerformanceHint_getManager") : NULL;
    create_fn cs = lib ? (create_fn)dlsym(lib, "APerformanceHint_createSession") : NULL;
    report = lib ? (report_fn)dlsym(lib, "APerformanceHint_reportActualWorkDuration") : NULL;
    if (!gm || !cs || !report) { LOG("adpf: no performance hints on this phone\n"); return; }
    const char *e = getenv("ADPF_TARGET_MS");
    double ms = e ? atof(e) : 8.0;
    if (ms <= 0) { LOG("adpf: off (ADPF_TARGET_MS)\n"); return; }
    pthread_mutex_lock(&lock);
    if (ntids < MAXT) tids[ntids++] = gettid();   /* this one: the EE thread */
    int32_t t32[MAXT];
    for (int i = 0; i < ntids; i++) { t32[i] = tids[i]; last[i] = cpu_ns(tids[i]); }
    void *m = gm();
    session = m ? cs(m, t32, (size_t)ntids, (int64_t)(ms * 1e6)) : NULL;
    nsess = ntids;   /* a thread started later is not in the session: it is not reported */
    pthread_mutex_unlock(&lock);
    if (!session) { LOG("adpf: the phone refused a hint session\n"); return; }
    state = 1;
    LOG("adpf: performance hints on: %d threads, target %.1f ms per frame\n", nsess, ms);
}

/* every vblank, on the EE thread (gs_gl.c gsgl_pump) */
void plat_android_frame(void) {
    if (state < 0) return;
    if (state == 0) { if (g_frame >= 30) start(); return; }   /* the graphics threads are up by then */
    long long busiest = 0;
    for (int i = 0; i < nsess; i++) {
        long long n = cpu_ns(tids[i]);
        if (n < 0) continue;
        if (n - last[i] > busiest) busiest = n - last[i];
        last[i] = n;
    }
    if (busiest > 0) report(session, (int64_t)busiest);
}
