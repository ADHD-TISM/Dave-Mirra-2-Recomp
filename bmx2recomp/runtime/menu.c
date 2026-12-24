/* In-game menu: Esc (keyboard) or Select+Start (gamepad; Back+Start on an Xbox pad) pauses the game and
 * shows settings and Exit over the picture.
 *
 * The menu runs on the EE thread at a vblank (menu_vsync, from kernel.c): the
 * game does not run while it is open. Each pass presents the last frame again
 * with the overlay (gs_present_again); the GS stage (or the EE thread without
 * the graphics thread) draws it from menu_render(), a bitmap drawn with GDI.
 * Settings apply at once; the ones changed here are written to bmx2.ini when
 * the menu closes (config_save). Keys come from the window (menu_on_key, in
 * the window procedure on this thread), pad buttons are polled. */
#include "rt.h"
#include "config.h"
#include "plat.h"
#include <stdlib.h>

/* other files */
void gsgl_pump(void);
int gsgl_has_focus(void);
int gsgl_window_shown(void);
int gsgl_is_fullscreen(void);
void gsgl_set_fullscreen(int on);
void gsgl_recheck_vsync(void);
void gsgl_request_scale(int s);
int gsgl_scale(void);
int gsgl_scale_max(void);
int gsgl_picture(int *w, int *h);   /* match: the size drawn now; 0 = at a whole scale */
int gsgl_scale_setting(void);   /* 1..8, or 0 = match the window */
void gs_present_again(void);
int pad_menu_buttons(void);
void pad_rumble_stop(void);
int config_save(const char *const *keys, const char *const *vals, int n);
int ws_active(void);
extern int g_pace_restart;
extern int g_spu_volume;
int g_turbo_cli;                   /* --turbo (scripted runs): no menu; frame_limit = 0 keeps it */

volatile int g_menu_open;          /* spu2.c: no underrun counting while paused */
volatile int g_menu_visible;       /* gs_gl.c: draw the overlay */
static volatile int open_request;

/* ---- items ---------------------------------------------------------------------- */
enum { IT_RESUME, IT_HDR_DISPLAY, IT_WIDE, IT_ASPECT, IT_FILTER, IT_FULL, IT_VSYNC, IT_SCALE, IT_MONITOR,
       IT_HDR_SOUND, IT_VOLUME, IT_HDR_CONTROLS, IT_PAD1, IT_PAD2, IT_RUMBLE, IT_DEADZONE, IT_VERSION, IT_LICENCES,
       IT_LOGS, IT_COPYLOG, IT_RESET, IT_EXIT, IT_N };
static const char *const label[IT_N] = {
    "Resume", "Display", "Widescreen", "Picture shape", "Filter", "Fullscreen", "Vsync", "3D resolution", "Monitor",
    "Sound", "Volume", "Controls", "Player 1", "Player 2", "Vibration", "Stick deadzone", "Version", "Licences",
    "Log folder", "Copy log", "Reset settings", "Exit game",
};
/* the Licences page (the Licences row): what this program is built from, and under which licences.
   The full texts are in the source's third_party folder and THIRD_PARTY_NOTICES.txt. */
static const char *const lic_text[] = {
    /* at most 52 characters a line: DejaVu Sans (Linux) is wider than Segoe UI */
    "Dave Mirra Freestyle BMX 2 recomp",
    "  MIT License. Copyright (c) 2026 ADHD-TISM.",
    "  The game itself (its code, pictures and sound)",
    "  comes from your own disc and stays its owners'",
    "  property. This project is not affiliated with or",
    "  endorsed by them.",
    "",
    "Built in from others:",
    "libchdr (CHD disc images): BSD 3-Clause License,",
    "  Copyright Romain Tisserand; its MAME code:",
    "  BSD 3-Clause, Copyright Aaron Giles. With it:",
    "  LZMA SDK: public domain",
    "  Zstandard: BSD License,",
    "    Copyright (c) Meta Platforms, Inc.",
    "  miniz: MIT License, Copyright Rich Geldreich,",
    "    Tenacious Software, RAD Game Tools and",
    "    Valve Software",
    "  dr_flac: public domain or MIT No Attribution,",
    "    David Reid",
    "rl_achievements: Recomp Achievements License 1.0,",
    "  Copyright (c) 2026 Ripalda. With it:",
    "  rcheevos: MIT License,",
    "    Copyright (c) 2018 RetroAchievements.org;",
    "    its md5.c: zlib-style licence,",
    "    Copyright (C) 1999-2002 Aladdin Enterprises",
    "  cJSON: MIT License, Copyright (c) 2009-2017",
    "    Dave Gamble and cJSON contributors",
#ifdef _WIN32
    "",
    "Used with (not built in):",
    "SDL3 (gamepads; the setup step downloads it):",
    "  zlib License, Copyright Sam Lantinga",
    "",
    "Full licence texts: this project's LICENSE and",
    "THIRD_PARTY_NOTICES.txt next to Dave Mirra",
    "Freestyle BMX 2.exe (the notices also list that",
    "program's parts); the parts above in",
    "bmx2recomp\\third_party and SDL3's in tools\\sdl3,",
    "both next to that program (installed by",
    "RecompLauncher: in its recompdata folder).",
#elif defined(__ANDROID__)
    "stb_truetype (menu text): public domain",
    "  or MIT License, Sean Barrett",
    "",
    "Full licence texts, this project's too: the",
    "app's Licences button.",
#else
    "stb_truetype (menu text): public domain",
    "  or MIT License, Sean Barrett",
    "",
    "Used with (not built in):",
    "SDL2 (window, sound, gamepads; your system's):",
    "  zlib License, Copyright Sam Lantinga",
    "",
    "Full licence texts: this project's LICENSE next to",
    "the \"Dave Mirra Freestyle BMX 2\" launcher; the",
    "parts above in bmx2recomp/third_party beside it;",
    "SDL2's with your system's SDL2 package.",
#endif
};
#define N_LIC (int)(sizeof lic_text / sizeof lic_text[0])
#define LIC_LINE 30                       /* the page's line height (px) */
static int page_top = -1;                 /* the Licences page: its first line shown; -1 = the settings rows */
/* Stick deadzone row: Default (XInput's), then these percents */
static const int deadzone_steps[] = { -1, 0, 5, 10, 15, 20, 25, 30, 35, 40 };
#define N_DEADZONE (int)(sizeof deadzone_steps / sizeof deadzone_steps[0])
static int copylog_state;   /* Copy log row: 0 not used yet, 1 copied, -1 no log file, -2 could not copy */
int gsgl_clipboard_set(const char *utf8);
/* Copy log: the end of this run's log, 1 MB at most from a line start, onto the clipboard for a bug
   report. The log is the file this process's stderr writes to (RecompLauncher sends it to
   game\bmx2.log; another copy of the game started later rotates that name, not this file), else
   bmx2.log in the working folder. Not on Android (the row only says so). */
#ifndef __ANDROID__
#ifndef _WIN32
#include <sys/stat.h>   /* fstat */
#endif
static FILE *open_own_log(void) {
#ifdef _WIN32
    HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
    if (h && h != INVALID_HANDLE_VALUE && GetFileType(h) == FILE_TYPE_DISK) {
        wchar_t p[1024];
        DWORD n = GetFinalPathNameByHandleW(h, p, 1024, 0);
        if (n > 0 && n < 1024) { FILE *f = _wfopen(p, L"rb"); if (f) return f; }
    }
#else
    struct stat st;   /* Linux: stderr a regular file: open that very file, even if rotation took its name */
    if (fstat(2, &st) == 0 && S_ISREG(st.st_mode)) { FILE *f = fopen("/proc/self/fd/2", "rb"); if (f) return f; }
#endif
    return fopen("bmx2.log", "rb");
}
static int copy_log(void) {
    FILE *f = open_own_log();
    if (!f) return -1;
    const long long cap = 1LL << 20;
    long long size = _fseeki64(f, 0, SEEK_END) == 0 ? (long long)_ftelli64(f) : -1;   /* 64-bit: a log over 2 GB too */
    if (size < 0) { fclose(f); return -2; }
    int cut = size > cap;
    long long from = cut ? size - cap - 1 : 0;   /* one byte more: is the cut at a line start? */
    size_t want = (size_t)(size - from);
    char *buf = malloc(want + 1);
    size_t got = 0;
    int ok = buf && _fseeki64(f, from, SEEK_SET) == 0 && (got = fread(buf, 1, want, f)) == want;
    fclose(f);
    if (!ok) { free(buf); return -2; }   /* nothing put on the clipboard */
    for (size_t k = 0; k < got; k++) if (!buf[k]) buf[k] = ' ';   /* a NUL would end the text early */
    buf[got] = 0;
    char *s = buf;
    if (cut) {   /* start at a whole line: right after the cut if it is a line start, else after the next newline */
        s = buf + 1;
        if (buf[0] != '\n') {
            char *nl = strchr(s, '\n');
            if (nl) s = nl + 1;
            else while (*s && ((unsigned char)*s & 0xc0) == 0x80) s++;   /* one long line: not mid-character */
        }
    }
    /* the profile folder out (logpriv.c), also in lines written before this version or by others */
    size_t ccap = strlen(s) * 4 + 64;   /* the tag may be longer than a short folder name */
    char *clean = malloc(ccap);
    if (!clean) { free(buf); return -2; }
    size_t cl = log_redact(s, clean, ccap);
    free(buf);
    char *c = clean;
    if (cl > (size_t)cap) {   /* the tag can be longer than a short folder: still 1 MB at most, from a line start */
        c = clean + (cl - (size_t)cap);
        if (c[-1] != '\n') {   /* already at a line start: keep that line */
            char *nl = strchr(c, '\n');
            if (nl && nl[1]) c = nl + 1;
            else while (*c && ((unsigned char)*c & 0xc0) == 0x80) c++;   /* the last line, or one long line: not mid-character */
        }
    }
    ok = gsgl_clipboard_set(c);
    LOG("menu: log %s (%u bytes)\n", ok ? "copied to the clipboard" : "could not be copied", (unsigned)strlen(c));
    free(clean);
    return ok ? 1 : -2;
}
#endif
/* Monitor row (gs_gl.c: the monitors found at start-up; config.c monitor_choose): Auto, Primary, then
   each monitor by its own name; the window moves there at the next start */
int gsgl_monitor_count(void); const char *gsgl_monitor_name(int i);
static char monitor_start[64]; static int monitor_start_set;   /* bmx2.ini monitor when the game started */
static const char *row_label(int i) {
    if (i == IT_MONITOR && monitor_start_set && strcmp(monitor_start, g_cfg.monitor)) return "Monitor (next start)";
    return label[i];
}
static int monitor_index(void) {   /* 0 Auto, 1 Primary, 2 + n a monitor by its full name; -1 other text */
    if (!g_cfg.monitor[0]) return 0;
    if (!_stricmp(g_cfg.monitor, "primary")) return 1;
    for (int k = 0; k < gsgl_monitor_count(); k++) if (!strcmp(g_cfg.monitor, gsgl_monitor_name(k))) return 2 + k;
    return -1;
}
extern char g_version[64];   /* main.c: BMX2_VERSION, or "development build" */
static int logs_state;   /* Log folder row: 0 not used yet, 1 opened, -1 could not open */
static int is_header(int i) { return i == IT_HDR_DISPLAY || i == IT_HDR_SOUND || i == IT_HDR_CONTROLS; }
static const char *const ini_key[IT_N] = {
    [IT_WIDE] = "widescreen", [IT_ASPECT] = "aspect", [IT_FILTER] = "filter", [IT_FULL] = "fullscreen",
    [IT_VSYNC] = "vsync", [IT_SCALE] = "scale", [IT_VOLUME] = "volume", [IT_PAD1] = "pad1",
    [IT_RUMBLE] = "rumble", [IT_PAD2] = "pad2", [IT_MONITOR] = "monitor", [IT_DEADZONE] = "deadzone",
};

static int sel = IT_RESUME, exit_armed, dirty[IT_N];
static int reset_state;   /* Reset settings row: 0 idle, 1 armed (press again), 2 done and saved, 3 done, save failed */
int menu_save_pending(void);
/* Reset settings: every setting in this menu back to its default (the launcher's), except
   Fullscreen (switching the window while paused would surprise; F11 changes it). Saved on close. */
static void reset_defaults(void) {
    g_cfg.widescreen = 0; g_cfg.stretch = 0; __atomic_store_n(&g_cfg.filter, FILTER_SMOOTH, __ATOMIC_RELEASE);   /* the presenting thread reads it */
    if (!g_cfg.vsync) { __atomic_store_n(&g_cfg.vsync, 1, __ATOMIC_RELEASE); gsgl_recheck_vsync(); }   /* the presenting thread reads it */
    if (gsgl_scale_setting() != 2) gsgl_request_scale(2);
    g_cfg.monitor[0] = 0; g_spu_volume = 100;
    g_cfg.pad1 = 1; g_cfg.pad2 = 1; g_cfg.rumble = 1; g_cfg.deadzone = -1;
    static const int items[] = { IT_WIDE, IT_ASPECT, IT_FILTER, IT_VSYNC, IT_SCALE, IT_MONITOR, IT_VOLUME,
                                 IT_PAD1, IT_PAD2, IT_RUMBLE, IT_DEADZONE };
    for (unsigned k = 0; k < sizeof items / sizeof items[0]; k++) dirty[items[k]] = 1;
    LOG("menu: settings reset to their defaults (fullscreen kept)\n");
}
static const char *const filter_label[FILTER_N] = {   /* in FILTER_* order (config.h) */
    [FILTER_NEAREST] = "Sharp pixels", [FILTER_SMOOTH] = "Smooth", [FILTER_BILINEAR] = "Bilinear", [FILTER_SHARP] = "Sharp bilinear" };
static const char *const filter_ini[FILTER_N] = {
    [FILTER_NEAREST] = "nearest", [FILTER_SMOOTH] = "smooth", [FILTER_BILINEAR] = "bilinear", [FILTER_SHARP] = "sharp" };

static void value_text(int i, char *out, size_t n) {
    out[0] = 0;
    switch (i) {
    case IT_WIDE: snprintf(out, n, "%s%s", g_cfg.widescreen ? "On (16:9)" : "Off (4:3)",
                           g_cfg.widescreen != ws_active() ? ", next race" : ""); break;
    case IT_ASPECT: snprintf(out, n, "%s", g_cfg.stretch ? "Stretch to window" : "Keep shape"); break;
    case IT_FILTER: snprintf(out, n, "%s", filter_label[g_cfg.filter]); break;
    case IT_FULL: snprintf(out, n, "%s", gsgl_is_fullscreen() ? "On" : "Off"); break;
    case IT_VSYNC: snprintf(out, n, "%s", g_cfg.vsync ? "On" : "Off"); break;
    case IT_SCALE: { int s = gsgl_scale_setting(), pw, ph;
                     if (!s && gsgl_picture(&pw, &ph)) snprintf(out, n, "Match (%dx%d)", pw, ph);
                     else if (!s) snprintf(out, n, "Match window (now %dx)", gsgl_scale());
                     else snprintf(out, n, "%dx%s", s, s == 1 ? " (PS2)" : ""); break; }
#ifdef __ANDROID__
    case IT_MONITOR: snprintf(out, n, "%s", "Not on Android"); break;
#else
    case IT_MONITOR: { int m = monitor_index();
        const char *s = m == 0 ? "Auto" : m == 1 ? "Primary" : g_cfg.monitor;   /* -1: the text in bmx2.ini */
        size_t len = strlen(s);
        if (len <= 17) { snprintf(out, n, "%s", s); break; }               /* the value column holds about 17 */
        const char *hash = m >= 2 ? strrchr(s, '#') : NULL;                /* "Name#2": the #2 stays visible */
        size_t keep = hash && strlen(hash) <= 3 ? 14 - strlen(hash) : 14;
        while (keep > 0 && ((unsigned char)s[keep] & 0xc0) == 0x80) keep--;   /* not inside a UTF-8 character */
        snprintf(out, n, "%.*s...%s", (int)keep, s, hash && strlen(hash) <= 3 ? hash : ""); break; }
#endif
    case IT_VOLUME: snprintf(out, n, "%d%%", g_spu_volume); break;
    case IT_PAD1: snprintf(out, n, "%s", g_cfg.pad1 ? "Gamepad 1" : "Keyboard"); break;
    case IT_RUMBLE: snprintf(out, n, "%s", g_cfg.rumble ? "On" : "Off"); break;
    case IT_DEADZONE: if (g_cfg.deadzone < 0) snprintf(out, n, "%s", "Default (24%)"); else snprintf(out, n, "%d%%", g_cfg.deadzone); break;
    case IT_LICENCES: snprintf(out, n, "%s", "View"); break;
    case IT_PAD2: snprintf(out, n, "%s", !g_cfg.pad2 ? "Off" : g_cfg.pad1 ? "Gamepad 2" : "Gamepad 1"); break;
#ifdef __ANDROID__   /* the app names its own version (Android's app info) unless it passes BMX2_VERSION */
    case IT_VERSION: if (!strcmp(g_version, "development build")) snprintf(out, n, "%s", "See the app's info");
                     else snprintf(out, n, strlen(g_version) > 17 ? "%.14s..." : "%s", g_version); break;
    case IT_LOGS: snprintf(out, n, "%s", "Not on Android"); break;
    case IT_COPYLOG: snprintf(out, n, "%s", "Not on Android"); break;
#else
    case IT_VERSION:   /* the value column is about 330 px at 26 px: a long tag is shortened (the title has it all) */
        snprintf(out, n, strlen(g_version) > 17 ? "%.14s..." : "%s", g_version); break;
    case IT_LOGS: snprintf(out, n, "%s", logs_state > 0 ? "Opened" : logs_state == -2 ? "Busy, try again" : logs_state < 0 ? "Could not open" : "Open"); break;
    case IT_COPYLOG: snprintf(out, n, "%s", copylog_state > 0 ? "Copied" : copylog_state == -1 ? "No log file" : copylog_state < 0 ? "Could not copy" : "Copy"); break;
#endif
    case IT_EXIT: snprintf(out, n, "%s", exit_armed ? "Press again to exit" : ""); break;
    case IT_RESET: snprintf(out, n, "%s", reset_state == 1 ? "Press again to reset" : reset_state == 2 ? "Done, saved" :
                            reset_state == 3 ? "Done, not saved yet" : ""); break;   /* 3: bmx2.ini busy: tried again on close */
    }
}

/* Log folder: show the game's working folder, where RecompLauncher's bmx2.log and the 9 before it
   are (the game folder). Windows: explorer.exe from the Windows folder by full path (no COM, no
   shell32, no link change; never an explorer.exe in the game folder); Linux: xdg-open (a failing
   exit status turns the row to "Could not open" when it comes). Returns the new logs_state:
   1 opened (handed over), -1 could not open, -2 busy (Linux). All on the EE thread. */
#ifdef _WIN32
static HANDLE log_proc;   /* the last explorer.exe started, or NULL */
static int open_log_folder(void) {
    wchar_t win[MAX_PATH];
    UINT wl = GetSystemWindowsDirectoryW(win, MAX_PATH);
    DWORD n = GetCurrentDirectoryW(0, NULL);          /* the length with the NUL, any path length */
    if (!wl || wl >= MAX_PATH || !n) return -1;
    size_t cap = (size_t)wl + n + 32;
    wchar_t *dir = malloc(n * sizeof *dir), *cmd = malloc(cap * sizeof *cmd);
    DWORD got = dir ? GetCurrentDirectoryW(n, dir) : 0;   /* the length without the NUL, or 0 / n+ on a failure or a change */
    int ok = 0;
    if (dir && cmd && got > 0 && got < n) {
        if (got > 3 && dir[got - 1] == L'\\') dir[--got] = 0;   /* a trailing \ would escape the closing quote */
        _snwprintf(cmd, cap, L"\"%ls\\explorer.exe\" \"%ls\"", win, dir); cmd[cap - 1] = 0;
        wchar_t exe[MAX_PATH + 16]; _snwprintf(exe, MAX_PATH + 16, L"%ls\\explorer.exe", win); exe[MAX_PATH + 15] = 0;
        STARTUPINFOW si = { sizeof si }; PROCESS_INFORMATION pi;
        /* no handles inherited; out of the launcher's kill-on-close job where the job allows it (else
           explorer.exe hands the folder to the running shell and exits within about a second anyway) */
        ok = CreateProcessW(exe, cmd, NULL, NULL, FALSE, CREATE_BREAKAWAY_FROM_JOB, NULL, NULL, &si, &pi) != 0
             || CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi) != 0;
        if (ok) {
            static int hooked;
            void log_opener_wait_atexit(void);
            if (!hooked) { hooked = 1; atexit(log_opener_wait_atexit); }   /* every exit(): menu Exit, window close, Alt+F4 */
            CloseHandle(pi.hThread);
            if (log_proc) CloseHandle(log_proc);
            log_proc = pi.hProcess;
        }
    }
    free(dir); free(cmd);
    return ok ? 1 : -1;
}
static void reap_log_opener(void) {}
/* Exit right after Log folder: give explorer.exe up to 2 s to hand the folder to the shell, so the
   launcher's kill-on-close job (when the game is in one) does not end it first */
static void log_opener_wait(void) { if (log_proc) { WaitForSingleObject(log_proc, 2000); CloseHandle(log_proc); log_proc = NULL; } }
void log_opener_wait_atexit(void) { log_opener_wait(); }
#elif defined(__ANDROID__)
static void reap_log_opener(void) {}
static void log_opener_wait(void) {}
#else
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
static pid_t log_pid[4];   /* running xdg-opens (one may run as long as the file manager it started) */
static pid_t log_latest;   /* the one the row stands for: the last press in the open menu, else 0 */
/* without waiting: an xdg-open that ended is reaped (menu passes and every vblank, so none is left
   as a zombie after Resume); a failure is logged, and turns the row to "Could not open" only for
   the latest press in the menu that is open */
static void reap_log_opener(void) {
    for (int i = 0; i < 4; i++) {
        if (log_pid[i] <= 0) continue;
        int st; pid_t r = waitpid(log_pid[i], &st, WNOHANG);
        if (r == 0 || (r < 0 && errno == EINTR)) continue;   /* still running, or interrupted: try again later */
        if (!(r == log_pid[i] && WIFEXITED(st) && WEXITSTATUS(st) == 0)) {
            LOG("menu: xdg-open could not open the log folder\n");
            if (log_pid[i] == log_latest && g_menu_open) logs_state = -1;
        }
        if (log_pid[i] == log_latest) log_latest = 0;
        log_pid[i] = 0;
    }
}
static int open_log_folder(void) {
    char *argv[] = { "xdg-open", ".", NULL };
    reap_log_opener();
    int i = 0; while (i < 4 && log_pid[i] > 0) i++;
    log_latest = 0;            /* this press is the latest: an earlier opener no longer changes the row */
    if (i == 4) return -2;     /* 4 still running: busy, try again */
    /* everything the child needs is found before the fork: after a fork in a threaded process the
       child may call only async-signal-safe functions (open, dup2, close, execve, _exit) */
    static char path[4096];
    const char *pe = getenv("PATH");   /* once per press, not a hot path */
    path[0] = 0;
    for (const char *s = pe && *pe ? pe : "/usr/local/bin:/usr/bin:/bin"; *s; ) {
        const char *e = strchr(s, ':'); size_t l = e ? (size_t)(e - s) : strlen(s);
        if (l && l + 10 < sizeof path) {
            memcpy(path, s, l); memcpy(path + l, "/xdg-open", 10);
            struct stat fst;   /* a regular executable file, not a folder named xdg-open */
            if (stat(path, &fst) == 0 && S_ISREG(fst.st_mode) && access(path, X_OK) == 0) break;
        }
        path[0] = 0;
        s += l + (e != NULL);
    }
    if (!path[0]) { LOG("menu: xdg-open is not on PATH\n"); return -1; }
    struct rlimit rl; long mx = getrlimit(RLIMIT_NOFILE, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY ? (long)rl.rlim_cur : 1L << 20;
    if (mx > (1L << 20)) mx = 1L << 20;
    pid_t p = fork();
    if (p == 0) {   /* the child: no game files (disc image, log) held open by a long-lived file manager */
        int nul = open("/dev/null", O_RDWR);
        if (nul < 0 || dup2(nul, 0) < 0 || dup2(nul, 1) < 0 || dup2(nul, 2) < 0) _exit(126);
        for (long fd = 3; fd < mx; fd++) close((int)fd);
        execve(path, argv, environ);
        _exit(127);   /* could not start: the reaper logs it and shows "Could not open" */
    }
    if (p < 0) return -1;
    log_pid[i] = log_latest = p;
    return 1;                  /* handed over; a failing exit status changes the row later */
}
static void log_opener_wait(void) {}   /* xdg-open is not in a job: it outlives the game */
#endif

/* the ini value of a setting, as the launcher writes it */
static void ini_value(int i, char *out, size_t n) {
    switch (i) {
    case IT_ASPECT: snprintf(out, n, "%s", g_cfg.stretch ? "stretch" : "4:3"); break;
    case IT_FILTER: snprintf(out, n, "%s", filter_ini[g_cfg.filter]); break;
    case IT_FULL: snprintf(out, n, "%d", gsgl_is_fullscreen()); break;
    case IT_SCALE: { int s = gsgl_scale_setting(); if (!s) snprintf(out, n, "match"); else snprintf(out, n, "%d", s); break; }
    case IT_VOLUME: snprintf(out, n, "%d", g_spu_volume); break;
    case IT_PAD1: snprintf(out, n, "%s", g_cfg.pad1 ? "gamepad1" : "keyboard"); break;
    case IT_PAD2: snprintf(out, n, "%s", g_cfg.pad2 ? "gamepad" : "off"); break;
    case IT_MONITOR: snprintf(out, n, "%s", g_cfg.monitor[0] ? g_cfg.monitor : "auto"); break;
    case IT_DEADZONE: if (g_cfg.deadzone < 0) snprintf(out, n, "default"); else snprintf(out, n, "%d", g_cfg.deadzone); break;
    default: snprintf(out, n, "%d", i == IT_WIDE ? g_cfg.widescreen : i == IT_VSYNC ? g_cfg.vsync :
                      g_cfg.rumble); break;
    }
}

/* left / right on item i (dir -1 / +1) */
static void change(int i, int dir) {
    switch (i) {
    case IT_WIDE: g_cfg.widescreen = !g_cfg.widescreen; break;
    case IT_ASPECT: g_cfg.stretch = !g_cfg.stretch; break;
    case IT_FILTER: __atomic_store_n(&g_cfg.filter, (g_cfg.filter + dir + FILTER_N) % FILTER_N, __ATOMIC_RELEASE); break;
    case IT_FULL: gsgl_set_fullscreen(!gsgl_is_fullscreen()); break;
    case IT_VSYNC: __atomic_store_n(&g_cfg.vsync, !g_cfg.vsync, __ATOMIC_RELEASE); gsgl_recheck_vsync(); break;
    case IT_SCALE: {   /* 1x .. 8x, then Match window (position 9) */
        int top = gsgl_scale_max() + 1;      /* Match window comes after the GPU's highest scale */
        int s = gsgl_scale_setting();
        if (s > top - 1) s = top - 1;        /* a setting above this GPU's highest counts as the highest */
        int p = (s ? s : top) + dir;
        if (p < 1) p = top;
        if (p > top) p = 1;
        gsgl_request_scale(p == top ? 0 : p);   /* 0: gs_gl.c present picks the scale for the window */
        break; }
    case IT_VOLUME: { int v = g_spu_volume + dir * 10; if (v < 0) v = 0; if (v > 100) v = 100;
                      if (v == g_spu_volume) return; g_spu_volume = v; break; }
    case IT_PAD1: g_cfg.pad1 = !g_cfg.pad1; break;
    case IT_RUMBLE: g_cfg.rumble = !g_cfg.rumble; break;
    case IT_DEADZONE: {   /* a value from bmx2.ini that is not a step: the next step up or down from it */
        int k = 0;
        if (dir > 0) { while (k < N_DEADZONE && deadzone_steps[k] <= g_cfg.deadzone) k++; if (k == N_DEADZONE) k = 0; }
        else { k = N_DEADZONE - 1; while (k >= 0 && deadzone_steps[k] >= g_cfg.deadzone) k--; if (k < 0) k = N_DEADZONE - 1; }
        g_cfg.deadzone = deadzone_steps[k]; break; }
    case IT_PAD2: g_cfg.pad2 = !g_cfg.pad2; break;
    case IT_MONITOR: {   /* Auto, Primary, each monitor; text bmx2.ini had that names none of them starts at Auto */
#ifdef __ANDROID__
        return;
#else
        int count = 2 + gsgl_monitor_count(), m = monitor_index();
        m = m < 0 ? (dir > 0 ? 0 : count - 1) : (m + dir + count) % count;
        if (m == 0) g_cfg.monitor[0] = 0;
        else if (m == 1) snprintf(g_cfg.monitor, sizeof g_cfg.monitor, "primary");
        else snprintf(g_cfg.monitor, sizeof g_cfg.monitor, "%s", gsgl_monitor_name(m - 2));
        break;
#endif
    }
    default: return;
    }
    dirty[i] = 1;
}

/* ---- the picture: GDI into a 32-bit bitmap ------------------------------------------- */
static SRWLOCK lock = SRWLOCK_INIT;
static volatile LONG version = 1;
static void touched(void) { InterlockedIncrement(&version); }
int menu_version(void) { return (int)version; }

#define MW 720
#define ROW 44
static int menu_h(void) { return 96 + IT_N * ROW + 64; }
void menu_size(int *w, int *h) { *w = MW; *h = menu_h(); }

/* rows / values copied under the lock: the renderer may run on the GS stage */
static struct { int sel, page; char val[IT_N][48]; char lab[IT_N][32]; } snap;   /* page: page_top */
static int lic_rows(void) { return IT_N * ROW / LIC_LINE; }   /* the page's lines on screen */
static void snapshot(void) {
    char val[IT_N][48] = { { 0 } }, lab[IT_N][32] = { { 0 } };   /* zeroed past each string: compared whole below */
    for (int i = 0; i < IT_N; i++) { value_text(i, val[i], sizeof val[i]); snprintf(lab[i], sizeof lab[i], "%s", row_label(i)); }
    AcquireSRWLockExclusive(&lock);
    int same = snap.sel == sel && snap.page == page_top && !memcmp(snap.val, val, sizeof val) && !memcmp(snap.lab, lab, sizeof lab);
    snap.sel = sel; snap.page = page_top; memcpy(snap.val, val, sizeof val); memcpy(snap.lab, lab, sizeof lab);
    ReleaseSRWLockExclusive(&lock);
    if (!same) touched();   /* the presenting thread draws and uploads it again */
}

/* pix: MW x menu_h() pixels, top row first, RGBA in memory order (alpha set) */
#ifndef _WIN32
/* Linux: the same picture with font_posix.c (stb_truetype) instead of GDI */
int font_init(void);
void font_fill(u32 *pix, int w, int h, int x0, int y0, int x1, int y1, u32 rgb);
void font_text(u32 *pix, int w, int h, const char *s, int px, int bold, int x0, int y0, int x1, int y1, int align, u32 rgb);
#define C3(r, g, b) ((u32)(r) | (u32)(g) << 8 | (u32)(b) << 16)
void menu_render(u32 *pix) {
    int w = MW, h = menu_h();
    font_init();
    AcquireSRWLockShared(&lock);
    int s = snap.sel, page = snap.page; char val[IT_N][48], lab[IT_N][32]; memcpy(val, snap.val, sizeof val); memcpy(lab, snap.lab, sizeof lab);
    ReleaseSRWLockShared(&lock);
    font_fill(pix, w, h, 0, 0, w, h, C3(18, 20, 26));
    font_text(pix, w, h, page >= 0 ? "Licences" : "Paused", 40, 1, 32, 24, w - 32, 80, 0, C3(255, 255, 255));
    if (page >= 0) {   /* the Licences page */
        for (int k = 0; k < lic_rows() && page + k < N_LIC; k++) {
            int y = 96 + k * LIC_LINE;
            font_text(pix, w, h, lic_text[page + k], 20, 0, 32, y, w - 32, y + LIC_LINE, 0, C3(225, 225, 225));
        }
        font_text(pix, w, h, page + lic_rows() < N_LIC ? "Up/Down: scroll (more below)" : N_LIC > lic_rows() ? "Up/Down: scroll" : "", 18, 0, 32, h - 58, w - 32, h - 37, 2, C3(150, 155, 165));
        font_text(pix, w, h, "Enter/Cross or Esc/Circle: back", 18, 0, 32, h - 37, w - 32, h - 16, 2, C3(150, 155, 165));
        for (int q = 0; q < w * h; q++) pix[q] = (pix[q] & 0xffffffu) | (232u << 24);
        return;
    }
    for (int i = 0; i < IT_N; i++) {
        int y = 96 + i * ROW;
        if (is_header(i)) { font_text(pix, w, h, label[i], 22, 1, 32, y + 10, w - 32, y + ROW, 0, C3(120, 170, 235)); continue; }
        if (i == s) font_fill(pix, w, h, 20, y, w - 20, y + ROW - 4, C3(40, 92, 170));
        font_text(pix, w, h, lab[i], 26, 0, 48, y, w / 2 + 40, y + ROW - 4, 0, i == IT_EXIT ? C3(255, 140, 130) : C3(235, 235, 235));
        if (val[i][0]) {
            char v[64];
            if (i != s || i == IT_EXIT || i == IT_LOGS || i == IT_COPYLOG || i == IT_VERSION || i == IT_LICENCES || i == IT_RESET) snprintf(v, sizeof v, "%s", val[i]); else snprintf(v, sizeof v, "<  %s  >", val[i]);
            font_text(pix, w, h, v, 26, 0, w / 2 - 20, y, w - 48, y + ROW - 4, 1, C3(255, 255, 255));
        }
    }
    /* two lines: one line with both key and PS2 button names runs past the panel in DejaVu Sans */
    font_text(pix, w, h, "Up/Down: choose   Left/Right: change", 18, 0, 32, h - 58, w - 32, h - 37, 2, C3(150, 155, 165));
    font_text(pix, w, h, "Enter/Cross: select   Esc/Circle: resume", 18, 0, 32, h - 37, w - 32, h - 16, 2, C3(150, 155, 165));
    for (int k = 0; k < w * h; k++) pix[k] = (pix[k] & 0xffffffu) | (232u << 24);   /* the panel slightly see-through */
}
#else
void menu_render(u32 *pix) {
    static HDC mdc; static HBITMAP bmp; static u32 *bits; static HFONT f_big, f_norm, f_bold, f_small, f_page;
    int w = MW, h = menu_h();
    if (!mdc) {
        mdc = CreateCompatibleDC(NULL);
        BITMAPINFO bi = { 0 };
        bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        bmp = CreateDIBSection(mdc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
        SelectObject(mdc, bmp);
        f_big = CreateFontA(-40, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
        f_norm = CreateFontA(-26, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
        f_bold = CreateFontA(-22, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
        f_small = CreateFontA(-18, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
        f_page = CreateFontA(-20, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
    }
    if (!bits) { memset(pix, 0, (size_t)w * h * 4); return; }
    AcquireSRWLockShared(&lock);
    int s = snap.sel, page = snap.page; char val[IT_N][48], lab[IT_N][32]; memcpy(val, snap.val, sizeof val); memcpy(lab, snap.lab, sizeof lab);
    ReleaseSRWLockShared(&lock);

    RECT all = { 0, 0, w, h };
    HBRUSH bg = CreateSolidBrush(RGB(18, 20, 26)), hi = CreateSolidBrush(RGB(40, 92, 170));
    FillRect(mdc, &all, bg);
    SetBkMode(mdc, TRANSPARENT);
    SelectObject(mdc, f_big); SetTextColor(mdc, RGB(255, 255, 255));
    RECT t = { 32, 24, w - 32, 80 };
    DrawTextA(mdc, page >= 0 ? "Licences" : "Paused", -1, &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (page >= 0) {   /* the Licences page */
        SelectObject(mdc, f_page); SetTextColor(mdc, RGB(225, 225, 225));
        for (int k = 0; k < lic_rows() && page + k < N_LIC; k++) {
            RECT lr = { 32, 96 + k * LIC_LINE, w - 32, 96 + (k + 1) * LIC_LINE };
            DrawTextA(mdc, lic_text[page + k], -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        SelectObject(mdc, f_small); SetTextColor(mdc, RGB(150, 155, 165));
        RECT fr1 = { 32, h - 58, w - 32, h - 37 }, fr2 = { 32, h - 37, w - 32, h - 16 };
        DrawTextA(mdc, page + lic_rows() < N_LIC ? "Up/Down: scroll (more below)" : N_LIC > lic_rows() ? "Up/Down: scroll" : "", -1, &fr1, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
        DrawTextA(mdc, "Enter/Cross or Esc/Circle: back", -1, &fr2, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
    } else
    for (int i = 0; i < IT_N; i++) {
        int y = 96 + i * ROW;
        RECT r = { 20, y, w - 20, y + ROW - 4 };
        if (is_header(i)) {
            SelectObject(mdc, f_bold); SetTextColor(mdc, RGB(120, 170, 235));
            RECT hr = { 32, y + 10, w - 32, y + ROW };
            DrawTextA(mdc, label[i], -1, &hr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            continue;
        }
        if (i == s) FillRect(mdc, &r, hi);
        SelectObject(mdc, f_norm);
        SetTextColor(mdc, i == IT_EXIT ? RGB(255, 140, 130) : RGB(235, 235, 235));
        RECT lr = { 48, y, w / 2 + 40, y + ROW - 4 };
        DrawTextA(mdc, lab[i], -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SetTextColor(mdc, RGB(255, 255, 255));
        RECT vr = { w / 2 - 20, y, w - 48, y + ROW - 4 };
        if (val[i][0]) {
            char v[64];
            if (i != s || i == IT_EXIT || i == IT_LOGS || i == IT_COPYLOG || i == IT_VERSION || i == IT_LICENCES || i == IT_RESET) snprintf(v, sizeof v, "%s", val[i]); else snprintf(v, sizeof v, "<  %s  >", val[i]);
            DrawTextA(mdc, v, -1, &vr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
    }
    if (page < 0) {   /* the settings' footer (the page drew its own) */
        SelectObject(mdc, f_small); SetTextColor(mdc, RGB(150, 155, 165));
        RECT fr1 = { 32, h - 58, w - 32, h - 37 }, fr2 = { 32, h - 37, w - 32, h - 16 };   /* two lines, as menu_render (Linux) */
        DrawTextA(mdc, "Up/Down: choose   Left/Right: change", -1, &fr1, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);   /* Segoe's line is taller than the 21 px box */
        DrawTextA(mdc, "Enter/Cross: select   Esc/Circle: resume", -1, &fr2, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
    }
    DeleteObject(bg); DeleteObject(hi);
    GdiFlush();
    /* BGRX -> RGBA with the panel slightly see-through */
    for (int k = 0; k < w * h; k++) {
        u32 c = bits[k];
        pix[k] = ((c >> 16) & 0xff) | (c & 0xff00) | ((c & 0xff) << 16) | (232u << 24);
    }
}
#endif

/* ---- input --------------------------------------------------------------------------- */
enum { A_NONE, A_UP, A_DOWN, A_LEFT, A_RIGHT, A_OK, A_BACK, A_CLOSE };   /* A_CLOSE: F1, closes even from the Licences page */
static int keyq[16], nkeys;

/* from the window procedure: 1 = the menu took the key */
/* Android: the phone's Back button (the app's UI thread) opens the menu, or backs out of it */
static volatile int back_request;
void menu_android_back(void) { if (g_menu_open) back_request = 1; else open_request = 1; }

/* F1 opens and closes the menu as Esc does, unless bmx2.ini makes it a PS2 button key */
static int f1_free(void) {
    for (int k = 0; k < CFG_NKEYS; k++) if (g_cfg.keys[k][0] == VK_F1 || g_cfg.keys[k][1] == VK_F1) return 0;
    return 1;
}
int menu_on_key(WPARAM vk, LPARAM l) {
    int repeat = (l >> 30) & 1;           /* auto-repeat of a held key */
    int f1 = vk == VK_F1 && f1_free();
    if (!g_menu_open) {
        if (vk == VK_ESCAPE || f1) { if (!repeat) open_request = 1; return 1; }
        return 0;
    }
    if (repeat && (vk == VK_ESCAPE || vk == VK_RETURN || vk == VK_SPACE || vk == VK_BACK || f1)) return 1;   /* arrows repeat */
    int a = vk == VK_UP ? A_UP : vk == VK_DOWN ? A_DOWN : vk == VK_LEFT ? A_LEFT : vk == VK_RIGHT ? A_RIGHT :
            vk == VK_RETURN || vk == VK_SPACE ? A_OK : vk == VK_ESCAPE || vk == VK_BACK ? A_BACK :
            f1 ? A_CLOSE : A_NONE;
    if (a != A_NONE && nkeys < 16) keyq[nkeys++] = a;
    return 1;
}

/* pad: newly pressed buttons, held d-pad repeats */
#define XB_UP 0x0001
#define XB_DOWN 0x0002
#define XB_LEFT 0x0004
#define XB_RIGHT 0x0008
#define XB_START 0x0010
#define XB_BACK 0x0020
#define XB_A 0x1000
#define XB_B 0x2000
static int pad_prev;
static DWORD repeat_at;
static int pad_actions(int *out, int max) {
    int b = pad_menu_buttons(), n = 0, now = b & ~pad_prev;
    { void pad_shot_held(int held); pad_shot_held((b & PAD_SHOT_BIT) != 0); }   /* Share/Capture while paused (pad.c) */
    DWORD t = GetTickCount();
    int dirs = b & (XB_UP | XB_DOWN | XB_LEFT | XB_RIGHT);
    if (now & dirs) repeat_at = t + 350;
    else if (dirs && (int)(t - repeat_at) >= 0) { now |= dirs; repeat_at = t + 110; }
    pad_prev = b;
    if (now & XB_UP && n < max) out[n++] = A_UP;
    if (now & XB_DOWN && n < max) out[n++] = A_DOWN;
    if (now & XB_LEFT && n < max) out[n++] = A_LEFT;
    if (now & XB_RIGHT && n < max) out[n++] = A_RIGHT;
    if (now & XB_A && n < max) out[n++] = A_OK;
    if (now & (XB_B | PAD_MENU_CHORD) && n < max) out[n++] = A_BACK;
    return n;
}

static int held_any(void) {
    int b = pad_menu_buttons() & (XB_UP | XB_DOWN | XB_LEFT | XB_RIGHT | XB_START | XB_BACK | XB_A | XB_B);
    if (b) return 1;
    if (!gsgl_has_focus()) return 0;
    static const int vk[] = { VK_ESCAPE, VK_RETURN, VK_SPACE, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_BACK };
    for (unsigned k = 0; k < sizeof vk / sizeof vk[0]; k++) if (GetAsyncKeyState(vk[k]) & 0x8000) return 1;
    return 0;
}

static void move(int d) {
    exit_armed = 0; reset_state = 0;
    do { sel = (sel + d + IT_N) % IT_N; } while (is_header(sel));
}

/* write the settings changed and not yet saved into bmx2.ini (on close, on
   Exit game and when the window is closed). A failed write (bmx2.ini locked
   for a moment) keeps them pending: the next close or the exit tries again. */
int menu_save_pending(void) {
    const char *keys[IT_N], *vals[IT_N]; char buf[IT_N][72]; int nk = 0;   /* a monitor name: 63 + "#n" */
    for (int i = 0; i < IT_N; i++) {
        if (!dirty[i] || !ini_key[i]) continue;
        ini_value(i, buf[nk], sizeof buf[nk]);
        keys[nk] = ini_key[i]; vals[nk] = buf[nk]; nk++;
    }
    if (!nk || !config_save(keys, vals, nk)) return 0;
    memset(dirty, 0, sizeof dirty);
    return 1;
}

static int ntest;              /* MENU_TEST, below */
static int test_next(void);

/* ---- the pause loop ---------------------------------------------------------------- */
static void run_menu(void) {
    g_menu_open = 1;
    { extern volatile int g_fast_forward; __atomic_store_n(&g_fast_forward, 0, __ATOMIC_RELEASE); }   /* paused: vsync back on (kernel.c reads Tab again after) */
    back_request = 0;                       /* a Back pressed while the last menu closed is not for this one */
    pad_rumble_stop();
    sel = IT_RESUME; exit_armed = 0; reset_state = 0; nkeys = 0; page_top = -1;   /* dirty[] keeps settings an earlier save failed to write */
    reap_log_opener();
    logs_state = 0; copylog_state = 0;            /* a Log folder / Copy log result shows in the menu it was asked in */
    if (!monitor_start_set) {                     /* the monitor setting the window was placed by (only the menu changes it) */
        snprintf(monitor_start, sizeof monitor_start, "%s", g_cfg.monitor); monitor_start_set = 1;
    }
#if !defined(_WIN32) && !defined(__ANDROID__)
    log_latest = 0;                               /* earlier menus' openers no longer change the row */
#endif
    snapshot();                             /* the panel is ready before it shows */
    g_menu_visible = 1;
    pad_prev = pad_menu_buttons();          /* the buttons that opened it are not presses */
    LOG("menu: opened at frame %llu\n", (unsigned long long)g_frame);
    int done = 0; DWORD stop_at = GetTickCount();
    unsigned pass = 0, armed_pass = 0;   /* Exit game / Reset settings: the confirming press must come in a later
                                            pass than the arming one (Enter and Cross together are not two presses) */
    while (!done) {
        pass++;
        gsgl_pump();
        /* a motor stop a pad refused is sent again once a second (pad_vsync does not run while paused) */
        if (GetTickCount() - stop_at >= 1000) { stop_at = GetTickCount(); pad_rumble_stop(); reap_log_opener(); }
        int act[24], n = 0;
        for (int k = 0; k < nkeys && n < 24; k++) act[n++] = keyq[k];
        nkeys = 0;
        n += pad_actions(act + n, 24 - n);
        if (back_request && n < 24) { back_request = 0; act[n++] = A_BACK; }
        if (ntest > 0) { int t = test_next(); if (t != A_NONE && n < 24) act[n++] = t; }
        for (int k = 0; k < n && !done; k++) {
            if (page_top >= 0) {   /* the Licences page: Up/Down scroll, OK / Back / Left return to the rows */
                int last = N_LIC - lic_rows(); if (last < 0) last = 0;
                if (act[k] == A_UP && page_top > 0) page_top--;
                else if (act[k] == A_DOWN && page_top < last) page_top++;
                else if (act[k] == A_OK || act[k] == A_BACK || act[k] == A_LEFT) page_top = -1;
                else if (act[k] == A_CLOSE) { page_top = -1; done = 1; }
                continue;
            }
            switch (act[k]) {
            case A_UP: move(-1); break;
            case A_DOWN: move(1); break;
            case A_LEFT: case A_RIGHT: change(sel, act[k] == A_LEFT ? -1 : 1); break;
            case A_BACK: case A_CLOSE: done = 1; break;
            case A_OK:
                if (sel == IT_RESUME) done = 1;
                else if (sel == IT_EXIT) {
                    if (exit_armed && pass > armed_pass) { LOG("menu: exit\n"); menu_save_pending(); pad_rumble_stop(); log_opener_wait(); exit(0); }
                    if (!exit_armed) { exit_armed = 1; armed_pass = pass; }
                } else if (sel == IT_LOGS) {
#ifndef __ANDROID__   /* Android: the row only says "Not on Android" */
                    logs_state = open_log_folder();
                    LOG("menu: log folder %s\n", logs_state > 0 ? "opened" : logs_state == -2 ? "busy (4 openers running)" : "could not be opened");
#endif
                } else if (sel == IT_LICENCES) {
                    page_top = 0;
                } else if (sel == IT_RESET) {   /* two presses, as Exit game; saved at once, so the row tells */
                    if (reset_state == 1 && pass > armed_pass) { reset_defaults(); reset_state = menu_save_pending() ? 2 : 3; }
                    else if (reset_state == 0) { reset_state = 1; armed_pass = pass; }
                } else if (sel == IT_COPYLOG) {
#ifndef __ANDROID__   /* Android: the row only says "Not on Android" */
                    copylog_state = copy_log();
#endif
                } else change(sel, 1);
                break;
            }
        }
        snapshot();
        gs_present_again();
        Sleep(16);
    }
    g_menu_visible = 0;
    int saved = menu_save_pending();
    /* keys or buttons still held would reach the game: wait for them to go (1.5 s at most) */
    DWORD t0 = GetTickCount();
    while (held_any() && GetTickCount() - t0 < 1500) { gsgl_pump(); gs_present_again(); Sleep(16); }
    nkeys = 0;
    g_pace_restart = 1;                     /* the pause is not a slow frame */
    { void pad_menu_closed(void); pad_menu_closed(); }   /* a pad plugged back in during the pause works at once */
    g_menu_open = 0;
    LOG("menu: closed%s\n", saved ? ", settings saved" : "");
}

/* MENU_TEST=<frame>:<key>,<key>,... (debug): open the menu at that frame and
   feed it one key every 4 passes: up down left right ok back */
static int test_keys[64], ntest = -1, test_pos; static u64 test_at;
static void test_load(void) {
    ntest = 0;
    const char *e = getenv("MENU_TEST");
    if (!e) return;
    test_at = strtoull(e, 0, 10);
    const char *p = strchr(e, ':');
    while (p && *p && ntest < 64) {
        p++;
        int a = !strncmp(p, "up", 2) ? A_UP : !strncmp(p, "down", 4) ? A_DOWN : !strncmp(p, "left", 4) ? A_LEFT :
                !strncmp(p, "right", 5) ? A_RIGHT : !strncmp(p, "ok", 2) ? A_OK : !strncmp(p, "back", 4) ? A_BACK : A_NONE;
        if (a != A_NONE) test_keys[ntest++] = a;
        p = strchr(p, ',');
    }
    LOG("menu: test at frame %llu with %d keys\n", (unsigned long long)test_at, ntest);
}
/* run_menu asks for the next scripted key (A_NONE: none this pass) */
static int test_next(void) {
    static int pass;
    if (test_pos >= ntest || ++pass % 4) return A_NONE;
    return test_keys[test_pos++];
}

/* pad.c: a player's gamepad was disconnected: open the menu at this vblank (EE thread, as pad.c) */
void menu_request_open(void) { open_request = 1; }

/* every vblank, on the EE thread (kernel.c) */
void menu_vsync(void) {
    if (ntest < 0) test_load();
    if (ntest > 0 && g_frame == test_at) open_request = 1;
    if (g_turbo_cli || !gsgl_window_shown()) return;
    reap_log_opener();   /* Linux: an xdg-open that ended after Resume (no-op otherwise; no getenv) */
    int b = pad_menu_buttons();
    static int combo_prev;
    int combo = (b & PAD_MENU_CHORD) != 0;
    if (combo && !combo_prev) open_request = 1;
    combo_prev = combo;
    if (!open_request) return;
    open_request = 0;
    run_menu();
    combo_prev = (pad_menu_buttons() & PAD_MENU_CHORD) != 0;
}
