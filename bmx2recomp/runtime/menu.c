/* In-game menu: Esc (keyboard) or Select+Start (gamepad; Back+Start on an Xbox pad) pauses the game and
 * shows settings and Exit over the picture.
 *
 * The menu runs on the EE thread at a vblank (menu_vsync, from kernel.c): the
 * game does not run while it is open. Each pass presents the last frame again
 * with the overlay (gs_present_again); the GS stage (or the EE thread without
 * the graphics thread) draws it from menu_render(): shapes drawn here, letters
 * from GDI (Windows) or font_posix.c, at the window's size.
 * Settings apply at once; the ones changed here are written to bmx2.ini when
 * the menu closes (config_save). Keys and the mouse come from the window
 * (menu_on_key, menu_on_mouse, on this thread), pad buttons are polled. */
#include "rt.h"
#include "config.h"
#include "plat.h"
#include <stdlib.h>
#include <math.h>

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
static volatile int open_by_esc;   /* the open request came from Escape alone (perhaps Steam's key for Start) */

/* ---- items ---------------------------------------------------------------------- */
/* in tab order: a tab is the rows from its first one to the next tab's */
enum { IT_RESUME, IT_RESET, IT_EXIT,
       IT_FULL, IT_SCALE, IT_FILTER, IT_VIDEOS, IT_VSYNC, IT_WIDE, IT_ASPECT, IT_MONITOR,
       IT_VOLUME,
       IT_PAD1, IT_PAD2, IT_RUMBLE, IT_DEADZONE, IT_REMAP, IT_KEYS,
       IT_LOGS, IT_COPYLOG, IT_ABOUT, IT_N };
enum { TAB_GAME, TAB_DISPLAY, TAB_SOUND, TAB_CONTROLS, TAB_HELP, TAB_N };
static const int tab_first[TAB_N + 1] = { IT_RESUME, IT_FULL, IT_VOLUME, IT_PAD1, IT_LOGS, IT_N };
static const char *const tab_name[TAB_N] = { "Game", "Display", "Sound", "Controls", "Help" };
static int tab_of(int i) { int t = 0; while (i >= tab_first[t + 1]) t++; return t; }
static const char *const label[IT_N] = {
    "Resume", "Reset settings", "Exit game",
    "Window mode", "3D resolution", "Filter", "Videos", "Vsync", "Widescreen", "Picture shape", "Monitor",
    "Volume",
    "Player 1", "Player 2", "Vibration", "Stick deadzone", "Remap controller", "Remap keyboard and mouse",
    "Open log folder", "Copy log", "Version and licences",
};
static const char *const help[IT_N] = {
    [IT_RESUME] = "Go back to the game.",
    [IT_RESET] = "Returns the settings in this menu to their defaults, except Window mode. Your button and key layouts stay as they are.",
    [IT_EXIT] = "Closes the game. Progress since your last save is lost.",
#ifdef __ANDROID__
    [IT_FULL] = "A PC setting. It changes nothing on a phone.",
    [IT_MONITOR] = "A PC setting. It changes nothing on a phone.",
    [IT_LOGS] = "Only in the PC versions.",
    [IT_COPYLOG] = "Only in the PC versions.",
    [IT_KEYS] = "Only in the PC versions.",
#else
    [IT_KEYS] = "Choose the key or mouse button for each action.",
    [IT_FULL] = "Borderless looks like Fullscreen; try it if Alt+Tab makes the game stop for a moment. F11 or Alt+Enter also switches.",
    [IT_MONITOR] = "The screen the game opens on. The window moves there at the next start.",
    [IT_LOGS] = "Opens the game's folder. bmx2.log is the log of this run.",
    [IT_COPYLOG] = "Copies the log of this run, 1 MB at most, to paste into a problem report.",
#endif
    [IT_VSYNC] = "Shows frames in step with the screen, which stops tearing.",
    [IT_SCALE] = "Higher is sharper and needs a faster graphics card. If the game slows down, lower this.",
    [IT_FILTER] = "How the picture is scaled to the window.",
    [IT_VIDEOS] = "Sharp smooths the blocks in the movies and enlarges them crisply. Original shows them as the PS2 did.",
    [IT_WIDE] = "On widens the 3D view to 16:9. A change can wait for the next race.",
    [IT_ASPECT] = "Keep shape leaves black bars where the picture does not fit. Stretch fills the window.",
    [IT_VOLUME] = "The volume of the whole game.",
    [IT_PAD1] = "Gamepad 1 also leaves the keyboard on. Keyboard is the keyboard alone.",
    [IT_PAD2] = "For Multiplayer. Player 2 uses the next gamepad, or the first one when Player 1 is on Keyboard.",
    [IT_RUMBLE] = "The gamepad vibrates when the game asks for it: while grinding and on a few surfaces.",
    [IT_DEADZONE] = "How far a stick must move before it counts. If the rider turns while you do not touch the stick, raise this.",
    [IT_ABOUT] = "The version, and what this program is built from.",
    [IT_REMAP] = "Choose the gamepad button for each action. Players 1 and 2 use the same layout.",
};
/* the Version and licences page: what this program is built from, and under which licences.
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
static int page_top = -1;                 /* the Version and licences page: its first line shown; -1 = the settings rows */
/* the remap pages, rpage 1 the gamepad and 2 the keyboard: Back, Reset to defaults, then one row per PS2 control, in two
   columns. The left column of a row says what the control does in the game, the right one its button or key */
enum { RM_BACK, RM_RESET, RM_FIRST, RM_N = RM_FIRST + CFG_NKEYS, RM_ROWS = (RM_N + 1) / 2 };
enum { RM_TOP = 128, RM_ROW = 36, RM_H = 34 };
int pad_capture(void);
static int rpage, sel2, capture, map_dirty, key_dirty;   /* capture: 1 wait for release, 2 wait for a press, 3 (keys) bound, wait for release */
static DWORD capture_t;
static volatile LONG page_last;           /* the highest page_top: 0 when all lines fit (menu_render) */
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
static int monitor_index(void) {   /* 0 Auto, 1 Primary, 2 + n a monitor by its full name; -1 other text */
    if (!g_cfg.monitor[0]) return 0;
    if (!_stricmp(g_cfg.monitor, "primary")) return 1;
    for (int k = 0; k < gsgl_monitor_count(); k++) if (!strcmp(g_cfg.monitor, gsgl_monitor_name(k))) return 2 + k;
    return -1;
}
extern char g_version[64];   /* main.c: BMX2_VERSION, or "development build" */
static int logs_state;   /* Log folder row: 0 not used yet, 1 opened, -1 could not open */
static const char *const ini_key[IT_N] = {
    [IT_WIDE] = "widescreen", [IT_ASPECT] = "aspect", [IT_FILTER] = "filter", [IT_VIDEOS] = "videos", [IT_FULL] = "fullscreen",
    [IT_VSYNC] = "vsync", [IT_SCALE] = "scale", [IT_VOLUME] = "volume", [IT_PAD1] = "pad1",
    [IT_RUMBLE] = "rumble", [IT_PAD2] = "pad2", [IT_MONITOR] = "monitor", [IT_DEADZONE] = "deadzone",
};

static int on_rail;   /* the arrows are on the section signs at the left, not on the rows */
static int hover = -1;   /* the section sign under the mouse, not chosen yet */
static int by_keyboard;      /* the last action came from the keyboard or mouse: the bottom line names keys, not pad buttons */
static int sel = IT_RESUME, exit_armed, dirty[IT_N];
static int settable(int i) { return ini_key[i] != 0; }
static int is_switch(int i) { return i == IT_VSYNC || i == IT_RUMBLE; }
static int reset_state;   /* Reset settings row: 0 idle, 1 armed (press again), 2 done and saved, 3 done, save failed */
int menu_save_pending(void);
/* setting i back to its default (the launcher's) */
static void set_default(int i) {
    switch (i) {
    case IT_WIDE: g_cfg.widescreen = 0; break;
    case IT_ASPECT: g_cfg.stretch = 0; break;
    case IT_FILTER: __atomic_store_n(&g_cfg.filter, FILTER_SMOOTH, __ATOMIC_RELEASE); break;   /* the presenting thread reads it */
    case IT_VIDEOS: __atomic_store_n(&g_cfg.videos_sharp, 1, __ATOMIC_RELEASE); break;
#ifdef __ANDROID__   /* there the row changes nothing, so nothing is saved */
    case IT_FULL: return;
#else
    case IT_FULL: if (gsgl_is_fullscreen()) gsgl_set_fullscreen(0); break;
#endif
    case IT_VSYNC: if (!g_cfg.vsync) { __atomic_store_n(&g_cfg.vsync, 1, __ATOMIC_RELEASE); gsgl_recheck_vsync(); } break;   /* the presenting thread reads it */
    case IT_SCALE: if (gsgl_scale_setting() != 2) gsgl_request_scale(2); break;
#ifndef __ANDROID__   /* there the row changes nothing */
    case IT_MONITOR: g_cfg.monitor[0] = 0; break;
#endif
    case IT_VOLUME: g_spu_volume = 100; break;
    case IT_PAD1: g_cfg.pad1 = 1; break;
    case IT_PAD2: g_cfg.pad2 = 1; break;
    case IT_RUMBLE: g_cfg.rumble = 1; break;
    case IT_DEADZONE: g_cfg.deadzone = -1; break;
    default: return;
    }
    dirty[i] = 1;
}
/* Reset settings: every setting in this menu except Window mode (switching the window while paused would
   surprise; F11 changes it) */
static void reset_defaults(void) {
    for (int i = 0; i < IT_N; i++) if (i != IT_FULL) set_default(i);
    LOG("menu: settings reset to their defaults (window mode kept)\n");
}
static const char *const filter_label[FILTER_N] = {   /* in FILTER_* order (config.h) */
    [FILTER_NEAREST] = "Sharp pixels", [FILTER_SMOOTH] = "Smooth", [FILTER_BILINEAR] = "Bilinear", [FILTER_SHARP] = "Sharp bilinear" };
static const char *const filter_ini[FILTER_N] = {
    [FILTER_NEAREST] = "nearest", [FILTER_SMOOTH] = "smooth", [FILTER_BILINEAR] = "bilinear", [FILTER_SHARP] = "sharp" };

/* where setting i stands among its *n choices (volume: percent of 100); -1 = none of them, *n = 0 for an action */
static int choice(int i, int *n) {
    switch (i) {
    case IT_FULL: *n = FULL_N; return gsgl_is_fullscreen();
    case IT_SCALE: { int s = gsgl_scale_setting(); *n = gsgl_scale_max() + 1; return !s || s >= *n ? *n - 1 - (s != 0) : s - 1; }
    case IT_FILTER: *n = FILTER_N; return g_cfg.filter;
    case IT_VIDEOS: *n = 2; return !g_cfg.videos_sharp;   /* Sharp, Original */
    case IT_VSYNC: *n = 2; return g_cfg.vsync;
    case IT_WIDE: *n = 2; return g_cfg.widescreen;
    case IT_ASPECT: *n = 2; return g_cfg.stretch;
#ifndef __ANDROID__
    case IT_MONITOR: *n = 2 + gsgl_monitor_count(); return monitor_index();
#endif
    case IT_VOLUME: *n = 100; return g_spu_volume;
    case IT_PAD1: *n = 2; return !g_cfg.pad1;
    case IT_PAD2: *n = 2; return !g_cfg.pad2;
    case IT_RUMBLE: *n = 2; return g_cfg.rumble;
    case IT_DEADZONE: *n = N_DEADZONE; for (int k = 0; k < *n; k++) if (deadzone_steps[k] == g_cfg.deadzone) return k; return -1;
    }
    *n = 0; return 0;
}

static void value_text(int i, char *out, size_t n) {
    out[0] = 0;
    switch (i) {
    case IT_WIDE: snprintf(out, n, "%s%s", g_cfg.widescreen ? "On (16:9)" : "Off (4:3)",
                           g_cfg.widescreen != ws_active() ? ", next race" : ""); break;
    case IT_ASPECT: snprintf(out, n, "%s", g_cfg.stretch ? "Stretch to window" : "Keep shape"); break;
    case IT_FILTER: snprintf(out, n, "%s", filter_label[g_cfg.filter]); break;
    case IT_VIDEOS: snprintf(out, n, "%s", g_cfg.videos_sharp ? "Sharp" : "Original"); break;
    case IT_FULL: { int f = gsgl_is_fullscreen();
                    snprintf(out, n, "%s", f == FULL_BORDERLESS ? "Borderless" : f ? "Fullscreen" : "Windowed"); break; }
    case IT_VSYNC: snprintf(out, n, "%s", g_cfg.vsync ? "On" : "Off"); break;
    case IT_SCALE: { int s = gsgl_scale_setting();
                     if (!s) snprintf(out, n, "Match window (now %dx)", gsgl_scale());
                     else snprintf(out, n, "%dx%s", s, s == 1 ? " (PS2)" : ""); break; }
#ifdef __ANDROID__
    case IT_MONITOR: snprintf(out, n, "%s", "Not on Android"); break;
#else
    case IT_MONITOR: { int m = monitor_index();
        const char *s = m == 0 ? "Auto" : m == 1 ? "Primary" : g_cfg.monitor;   /* -1: the text in bmx2.ini */
        const char *next = monitor_start_set && strcmp(monitor_start, g_cfg.monitor) ? ", next start" : "";
        size_t len = strlen(s);
        if (len <= 17) { snprintf(out, n, "%s%s", s, next); break; }       /* the value column holds about 17, or 30 */
        const char *hash = m >= 2 ? strrchr(s, '#') : NULL;                /* "Name#2": the #2 stays visible */
        size_t keep = hash && strlen(hash) <= 3 ? 14 - strlen(hash) : 14;
        while (keep > 0 && ((unsigned char)s[keep] & 0xc0) == 0x80) keep--;   /* not inside a UTF-8 character */
        snprintf(out, n, "%.*s...%s%s", (int)keep, s, hash && strlen(hash) <= 3 ? hash : "", next); break; }
#endif
    case IT_VOLUME: snprintf(out, n, "%d%%", g_spu_volume); break;
    case IT_PAD1: snprintf(out, n, "%s", g_cfg.pad1 ? "Gamepad 1" : "Keyboard"); break;
    case IT_RUMBLE: snprintf(out, n, "%s", g_cfg.rumble ? "On" : "Off"); break;
    case IT_DEADZONE: if (g_cfg.deadzone < 0) snprintf(out, n, "%s", "Default (24%)"); else snprintf(out, n, "%d%%", g_cfg.deadzone); break;
    case IT_PAD2: snprintf(out, n, "%s", !g_cfg.pad2 ? "Off" : g_cfg.pad1 ? "Gamepad 2" : "Gamepad 1"); break;
#ifdef __ANDROID__
    case IT_LOGS: snprintf(out, n, "%s", "Not on Android"); break;
    case IT_COPYLOG: snprintf(out, n, "%s", "Not on Android"); break;
#else
    case IT_LOGS: snprintf(out, n, "%s", logs_state > 0 ? "Opened" : logs_state == -2 ? "Busy, try again" : logs_state < 0 ? "Could not open" : ""); break;
    case IT_COPYLOG: snprintf(out, n, "%s", copylog_state > 0 ? "Copied" : copylog_state == -1 ? "No log file" : copylog_state < 0 ? "Could not copy" : ""); break;
#endif
#ifdef __ANDROID__
    case IT_KEYS: snprintf(out, n, "%s", "Not on Android"); break;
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
    case IT_VIDEOS: snprintf(out, n, "%s", g_cfg.videos_sharp ? "sharp" : "original"); break;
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
    case IT_VIDEOS: __atomic_store_n(&g_cfg.videos_sharp, !g_cfg.videos_sharp, __ATOMIC_RELEASE); break;   /* from the next picture */
#ifdef __ANDROID__   /* there the row changes nothing, so nothing is saved */
    case IT_FULL: return;
#else
    case IT_FULL: {   /* a mode this PC cannot do (SDL without exclusive fullscreen) is stepped over */
        int was = gsgl_is_fullscreen();
        for (int k = 1; k < FULL_N && gsgl_is_fullscreen() == was; k++) gsgl_set_fullscreen((was + k * dir + k * FULL_N) % FULL_N);
        break; }
#endif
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

/* ---- the picture: the whole window, shapes drawn here, letters from GDI or font_posix.c ---- */
static SRWLOCK lock = SRWLOCK_INIT;
static volatile LONG version = 1;
static void touched(void) { InterlockedIncrement(&version); }
int menu_version(void) { return (int)version; }

/* the picture for a window of cw x ch: its own size, or that shape at 1440 lines (8192 columns) at most: a larger one
   is scaled up */
volatile int g_menu_tex_max;   /* GL_MAX_TEXTURE_SIZE (gs_gl.c), 0 until the first menu picture: 8192 is used then */
void menu_size(int cw, int ch, int *w, int *h) {
    if (cw < 1) cw = 1;
    if (ch < 1) ch = 1;
    /* gs_gl.c sets the GPU's texture limit; the mouse (queue_mouse) and the picture use this same size */
    int lim = __atomic_load_n(&g_menu_tex_max, __ATOMIC_ACQUIRE); if (lim < 64 || lim > 8192) lim = 8192;
    double k = ch > 1440 ? 1440.0 / ch : 1.0;
    if (cw * k > lim) k = (double)lim / cw;
    if (ch * k > lim) k = (double)lim / ch;
    *w = (int)(cw * k + 0.5); *h = (int)(ch * k + 0.5);
    if (*w < 1) *w = 1;
    if (*h < 1) *h = 1;
}

/* rows / values copied under the lock: the renderer may run on the GS stage */
typedef struct { int sel, rail, hover, page, keyboard, rpage, sel2, capture; int at[IT_N], count[IT_N]; char val[IT_N][64]; char rm[RM_N][48]; } snap_t;   /* page: page_top */
static snap_t snap;
/* the right column of remap row i: the control's button or key, "None" when it has none */
static void remap_text(int i, char *out, size_t n) {
    out[0] = 0;
    if (!rpage || i < RM_FIRST || i >= RM_N) return;
    int b = i - RM_FIRST, a = g_cfg.padmap[b][0], c = g_cfg.padmap[b][1];
    if (capture && capture < 3 && sel2 == i) snprintf(out, n, "press...");
    else if (rpage == 2) cfg_key_value(b, 1, out, (int)n);
    else if (a && c) snprintf(out, n, "%s / %s", cfg_source_label(a), cfg_source_label(c));
    else snprintf(out, n, "%s", cfg_source_label(a ? a : c));
}
static void snapshot(void) {
    static snap_t s;
    memset(&s, 0, sizeof s);                 /* zeroed past each string: compared whole below */
    s.sel = sel; s.rail = on_rail; s.hover = hover; s.page = page_top; s.keyboard = by_keyboard;
    s.rpage = rpage; s.sel2 = sel2; s.capture = capture;
    for (int i = 0; i < IT_N; i++) {
        value_text(i, s.val[i], sizeof s.val[i]);
        s.at[i] = choice(i, &s.count[i]);
    }
    for (int i = 0; i < RM_N; i++) remap_text(i, s.rm[i], sizeof s.rm[i]);
    AcquireSRWLockExclusive(&lock);
    int same = !memcmp(&snap, &s, sizeof s);
    snap = s;
    ReleaseSRWLockExclusive(&lock);
    if (!same) touched();   /* the presenting thread draws and uploads it again */
}

/* debug: MENU_DUMP=<file.ppm> saves the menu each time it is drawn */
static void menu_dump(const u32 *pix, int w, int h) {
    static int init; static const char *d; if (!init) { init = 1; d = getenv("MENU_DUMP"); }
    FILE *f = d ? fopen(d, "wb") : 0;
    if (f) { fprintf(f, "P6\n%d %d\n255\n", w, h); for (int k = 0; k < w * h; k++) { u8 rgb[3] = { (u8)pix[k], (u8)(pix[k] >> 8), (u8)(pix[k] >> 16) }; fwrite(rgb, 1, 3, f); } fclose(f); }
}

/* Drawing: positions are in units of 1/720 of the window's height (less in a narrow window), from the corner of the
   centred content area. A colour is an RGB() value, which is also the picture's own byte order. */
#ifndef RGB
#define RGB(r, g, b) ((u32)(r) | (u32)(g) << 8 | (u32)(b) << 16)
#endif
#define C_TEXT RGB(214, 218, 226)
#define C_DIM RGB(180, 186, 198)
#define C_WHITE RGB(244, 245, 247)
#define C_DARK RGB(16, 18, 24)
#define C_OFF RGB(89, 96, 110)
#define C_PANEL RGB(29, 34, 48)
#define C_ACCENT RGB(150, 214, 60)      /* this game's colour */
enum { F_TITLE, F_BODY, F_BOLD, F_SMALL, F_N };
/* where things are, in those units: drawn and hit by the mouse from the same numbers */
enum { TOP = 140, ROW = 56, ROW_H = 52, RAIL = 56, SIGN = 66, GAP = 24, BAR_X = 218, BAR_W = 110 };
#define SIDE_W(cw) ((cw) >= 1000 ? 360.0f : 280.0f)
static void layout(int w, int h, float *u, float *ox, float *oy, float *cw) {   /* units, corner, width of the content */
    *u = (float)h / 720; if (*u > (float)w / 900) *u = (float)w / 900;
    float vw = (float)w / *u; *cw = vw - 80 < 1120 ? vw - 80 : 1120;
    *ox = (vw - *cw) / 2; *oy = ((float)h / *u - 720) / 2;
}
static volatile LONG less_at;            /* row << 16 | x of its "less" arrow, as last drawn: a click there lowers the value */
static u32 *px; static int pw, ph;       /* the picture being drawn */
static float unit, org_x, org_y;         /* pixels per unit; the content area's corner in units */

static void blend(u32 *d, u32 c, float cover) {
    int a = (int)(cover * 255 + 0.5f);
    if (a <= 0) return;
    if (a >= 255) { *d = c | 0xff000000u; return; }
    int keep = (int)(*d >> 24) * (255 - a) / 255, all = a + keep; u32 o = (u32)all << 24;
    for (int s = 0; s < 24; s += 8) o |= (u32)(((int)(c >> s & 255) * a + (int)(*d >> s & 255) * keep) / all) << s;
    *d = o;
}
/* a rectangle with corners of radius r, filled, or only its edge (ring units thick) */
static void rrect(float x, float y, float w, float h, float r, float ring, u32 c) {
    float x0 = (org_x + x) * unit, y0 = (org_y + y) * unit, hw = w * unit / 2, hh = h * unit / 2, cx = x0 + hw, cy = y0 + hh;
    r *= unit; ring *= unit;
    int ix0 = (int)floorf(x0) - 1, iy0 = (int)floorf(y0) - 1, ix1 = (int)ceilf(x0 + 2 * hw) + 1, iy1 = (int)ceilf(y0 + 2 * hh) + 1;
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > pw) ix1 = pw;
    if (iy1 > ph) iy1 = ph;
    for (int j = iy0; j < iy1; j++) for (int i = ix0; i < ix1; i++) {
        float qx = fabsf(i + 0.5f - cx) - (hw - r), qy = fabsf(j + 0.5f - cy) - (hh - r);
        float ax = qx > 0 ? qx : 0, ay = qy > 0 ? qy : 0, in = qx > qy ? qx : qy;
        float d = sqrtf(ax * ax + ay * ay) + (in < 0 ? in : 0) - r;   /* distance to the edge, negative inside */
        if (ring > 0) d = fabsf(d + ring / 2) - ring / 2;
        blend(&px[(size_t)j * pw + i], c, d < -0.5f ? 1 : d > 0.5f ? 0 : 0.5f - d);
    }
}
static void circle(float cx, float cy, float r, float ring, u32 c) { rrect(cx - r, cy - r, 2 * r, 2 * r, r, ring, c); }
/* a line with round ends */
static void line(float xa, float ya, float xb, float yb, float thick, u32 c) {
    float ax = (org_x + xa) * unit, ay = (org_y + ya) * unit, bx = (org_x + xb) * unit, by = (org_y + yb) * unit, r = thick * unit / 2;
    float vx = bx - ax, vy = by - ay, len = vx * vx + vy * vy;
    int ix0 = (int)((ax < bx ? ax : bx) - r) - 1, iy0 = (int)((ay < by ? ay : by) - r) - 1;
    int ix1 = (int)((ax > bx ? ax : bx) + r) + 2, iy1 = (int)((ay > by ? ay : by) + r) + 2;
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > pw) ix1 = pw;
    if (iy1 > ph) iy1 = ph;
    for (int j = iy0; j < iy1; j++) for (int i = ix0; i < ix1; i++) {
        float qx = i + 0.5f - ax, qy = j + 0.5f - ay, t = len > 0 ? (qx * vx + qy * vy) / len : 0;
        t = t < 0 ? 0 : t > 1 ? 1 : t; qx -= vx * t; qy -= vy * t;
        float d = sqrtf(qx * qx + qy * qy) - r;
        blend(&px[(size_t)j * pw + i], c, d < -0.5f ? 1 : d > 0.5f ? 0 : 0.5f - d);
    }
}

/* text: drawn white on black into a small bitmap (tbits, tw x th); its brightness is the ink */
#define TEXT_H 64
static u32 *tbits; static int tw, th;
static const struct { int size, bold, line; } fnt[F_N] = { { 40, 1, 53 }, { 23, 0, 31 }, { 23, 1, 31 }, { 18, 0, 24 } };   /* line: a paragraph's */
enum { LEFT, RIGHT, CENTRE };   /* font_text's too */
#ifdef _WIN32
static HDC tdc; static HBITMAP tbmp; static HFONT font[F_N]; static float font_unit;
static int text_setup(void) {
    int w = pw, h = (int)(TEXT_H * unit) + 1;
    if (!tdc) { tdc = CreateCompatibleDC(NULL); if (!tdc) return 0; SetBkMode(tdc, TRANSPARENT); SetTextColor(tdc, RGB(255, 255, 255)); }
    if (!tbits || tw != w || th != h) {
        BITMAPINFO bi = { 0 };
        bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        u32 *bits = NULL; HBITMAP b = CreateDIBSection(tdc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
        if (!b || !bits) { if (b) DeleteObject(b); return 0; }
        SelectObject(tdc, b);
        if (tbmp) DeleteObject(tbmp);
        tbmp = b; tbits = bits; tw = w; th = h;
    }
    if (font_unit != unit) {
        SelectObject(tdc, GetStockObject(SYSTEM_FONT));   /* a font in use cannot be deleted */
        for (int i = 0; i < F_N; i++) {
            if (font[i]) DeleteObject(font[i]);
            font[i] = CreateFontA(-(int)(fnt[i].size * unit + 0.5f), 0, 0, 0, fnt[i].bold ? FW_SEMIBOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Segoe UI");
        }
        font_unit = unit;
    }
    return 1;
}
static float text_w(int f, const char *s) {
    RECT r = { 0 }; SelectObject(tdc, font[f]);
    DrawTextA(tdc, s, -1, &r, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    return (float)r.right / unit;
}
static void ink(int f, const char *s, int w, int h, int how) {
    RECT r = { 0, 0, w, h }; SelectObject(tdc, font[f]);
    IntersectClipRect(tdc, 0, 0, w, h);
    DrawTextA(tdc, s, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | (how == RIGHT ? DT_RIGHT : how == CENTRE ? DT_CENTER : DT_LEFT));
    SelectClipRgn(tdc, NULL); GdiFlush();
}
#else
#define LOWER 0.9f   /* DejaVu Sans is wider than Segoe UI */
int font_init(void); float font_width(const char *s, int px, int bold);
void font_text(u32 *pix, int w, int h, const char *s, int px, int bold, int x0, int y0, int x1, int y1, int align, u32 rgb);
static int text_setup(void) {
    int w = pw, h = (int)(TEXT_H * unit) + 1;
    font_init();   /* no font: the menu without text */
    if (tbits && tw == w && th == h) return 1;
    u32 *b = malloc((size_t)w * h * 4);
    if (!b) return 0;
    free(tbits); tbits = b; tw = w; th = h;
    return 1;
}
static int font_px(int f) { return (int)((float)fnt[f].size * unit * LOWER + 0.5f); }
static float text_w(int f, const char *s) { return ceilf(font_width(s, font_px(f), fnt[f].bold)) / unit; }
static void ink(int f, const char *s, int w, int h, int how) { font_text(tbits, tw, th, s, font_px(f), fnt[f].bold, 0, 0, w, h, how, RGB(255, 255, 255)); }
#endif
/* one line in the box x, y, w, h (units), centred up and down; too long for it: cut, with "..." */
static void text(int f, const char *s, float x, float y, float w, float h, int how, u32 c) {
    int x0 = (int)((org_x + x) * unit + 0.5f), y0 = (int)((org_y + y) * unit + 0.5f), wd = (int)(w * unit), hd = (int)(h * unit + 0.5f);
    char cut[128];
    if (wd > tw) wd = tw;
    if (hd > th) hd = th;
    if (!s[0] || wd <= 0 || hd <= 0) return;
    if (text_w(f, s) > w + 1) {
        size_t n = strlen(s); if (n > sizeof cut - 4) n = sizeof cut - 4;
        do {
            while (n > 0 && ((unsigned char)s[n] & 0xc0) == 0x80) n--;   /* not inside a UTF-8 character */
            snprintf(cut, sizeof cut, "%.*s...", (int)n, s);
        } while (n > 0 && text_w(f, cut) > w && n--);
        s = cut;
    }
    for (int j = 0; j < hd; j++) memset(tbits + (size_t)j * tw, 0, (size_t)wd * 4);
    ink(f, s, wd, hd, how);
    for (int j = 0; j < hd; j++) for (int i = 0; i < wd; i++) {
        u32 a = tbits[(size_t)j * tw + i] >> 8 & 255; int dx = x0 + i, dy = y0 + j;
        if (a && dx >= 0 && dy >= 0 && dx < pw && dy < ph) blend(&px[(size_t)dy * pw + dx], c, a / 255.0f);
    }
}
/* a paragraph w wide, broken at spaces; draw 0 only measures. Returns its height */
static float para(int f, const char *s, float x, float y, float w, u32 c, int draw) {
    float y0 = y, lh = (float)fnt[f].line; char ln[128];
    while (*s) {
        size_t best = 0, k = 0;
        for (;;) {
            while (s[k] && s[k] != ' ') k++;
            if (k >= sizeof ln) break;
            memcpy(ln, s, k); ln[k] = 0;
            if (best && text_w(f, ln) > w) break;
            best = k;
            if (!s[k]) break;
            k++;
        }
        if (!best) best = sizeof ln - 1;   /* one endless word */
        memcpy(ln, s, best); ln[best] = 0;
        if (draw) text(f, ln, x, y, w + 1, lh, LEFT, c);
        for (s += best; *s == ' ';) s++;
        y += lh;
    }
    return y - y0;
}

/* the tab's sign, about 28 units wide, around cx, cy */
static void tab_sign(int t, float cx, float cy, u32 c) {
    switch (t) {
    case TAB_GAME:
        rrect(cx - 15, cy - 9, 30, 19, 8, 2.4f, c);
        line(cx - 8, cy, cx - 2, cy, 2.2f, c); line(cx - 5, cy - 3, cx - 5, cy + 3, 2.2f, c);
        circle(cx + 5, cy + 2, 1.8f, 0, c); circle(cx + 9, cy - 2, 1.8f, 0, c); break;
    case TAB_DISPLAY: rrect(cx - 14, cy - 12, 28, 19, 3, 2.4f, c); line(cx, cy + 7, cx, cy + 12, 2.4f, c); line(cx - 6, cy + 12, cx + 6, cy + 12, 2.4f, c); break;
    case TAB_SOUND:
        for (int k = 0; k < 5; k++) { static const float len[5] = { 4, 9, 12, 7, 3 }; line(cx - 12 + 6 * k, cy - len[k], cx - 12 + 6 * k, cy + len[k], 2.8f, c); }
        break;
    case TAB_CONTROLS:
        for (int k = 0; k < 3; k++) {
            static const float knob[3] = { 5, -5, 3 }; float y = cy - 8 + 8 * k, kx = cx + knob[k];
            line(cx - 12, y, kx - 4, y, 2.2f, c); line(kx + 4, y, cx + 12, y, 2.2f, c); circle(kx, y, 3.6f, 2, c);
        }
        break;
    default: circle(cx, cy, 13, 2.4f, c); text(F_BOLD, "?", cx - 13, cy - 14, 26, 26, CENTRE, c); break;
    }
}

/* one hint of the bottom line: a key cap or a pad button's sign ("X" cross, "O" circle, "^" triangle), then what it does.
   Returns where the next one starts */
static float hint(float x, const char *cap, const char *cap2, const char *what) {
    float y = 655;
    for (int k = 0; k < 2; k++, cap = cap2) {
        if (!cap) break;
        float cx = x + 13, cy = y + 13;
        if (!strcmp(cap, "X") || !strcmp(cap, "O") || !strcmp(cap, "^")) {
            circle(cx, cy, 13, 1.6f, C_DIM);
            if (*cap == 'X') { line(cx - 4.5f, cy - 4.5f, cx + 4.5f, cy + 4.5f, 2, C_WHITE); line(cx - 4.5f, cy + 4.5f, cx + 4.5f, cy - 4.5f, 2, C_WHITE); }
            else if (*cap == 'O') circle(cx, cy, 6, 2, C_WHITE);
            else { line(cx, cy - 6.5f, cx - 6, cy + 4, 2, C_WHITE); line(cx, cy - 6.5f, cx + 6, cy + 4, 2, C_WHITE); line(cx - 6, cy + 4, cx + 6, cy + 4, 2, C_WHITE); }
            x += 32;
        } else {
            float w = text_w(F_SMALL, cap) + 16; if (w < 26) w = 26;
            rrect(x, y, w, 26, 6, 1.6f, C_DIM); text(F_SMALL, cap, x, y, w, 25, CENTRE, C_WHITE);
            x += w + 6;
        }
    }
    float w = text_w(F_SMALL, what) + 4;
    text(F_SMALL, what, x + 2, y, w, 25, LEFT, C_DIM);
    return x + w + 24;
}

/* the right side of a setting's row: a switch, or its value between two arrows on the chosen row */
static void row_value(const snap_t *sn, int i, float right, float y, float h, float room) {
    int on = i == sn->sel && !sn->rail; u32 c = on ? C_DARK : C_WHITE; float cy = y + h / 2;
    if (is_switch(i)) {
        int yes = sn->at[i] == 1;
        rrect(right - 46, cy - 13, 46, 26, 13, 0, yes ? C_ACCENT : C_OFF);
        circle(yes ? right - 13 : right - 33, cy, 9, 0, RGB(255, 255, 255));
        return;
    }
    if (!settable(i)) {
        if (sn->val[i][0]) text(F_BODY, sn->val[i], right - room, y, room, h - 2, RIGHT, c);
        else if (i == IT_ABOUT || i == IT_REMAP || i == IT_KEYS) { line(right - 9, cy - 6, right - 3, cy, 2.2f, c); line(right - 3, cy, right - 9, cy + 6, 2.2f, c); }
        return;
    }
    float w = text_w(F_BODY, sn->val[i]) + 2, max = room - 44;
    if (w > max) w = max;
    float x = right - (on ? 22 : 0) - w;
    text(F_BODY, sn->val[i], x, y, w, h - 2, RIGHT, c);
    if (on) {
        line(right - 9, cy - 6, right - 3, cy, 2.2f, c); line(right - 3, cy, right - 9, cy + 6, 2.2f, c);
        x -= 22; InterlockedExchange(&less_at, i << 16 | (int)x); line(x + 9, cy - 6, x + 3, cy, 2.2f, c); line(x + 3, cy, x + 9, cy + 6, 2.2f, c);
    }
    if (i == IT_VOLUME) {
        x = right - BAR_X;            /* a fixed place: the bar must not move with the number */
        rrect(x, cy - 3, BAR_W, 6, 3, 0, C_OFF);
        if (sn->at[i] > 0) rrect(x, cy - 3, BAR_W * sn->at[i] / 100.0f, 6, 3, 0, C_ACCENT);
    }
}

static const char *const tab_help[TAB_N] = {
    "Resume, resetting and leaving the game.", "The window, sharpness and shape of the picture.",
    "How loud the game is.", "Who plays with what, vibration and the sticks.",
    "The log for problem reports, the version and the licences.",
};

static void draw_main(const snap_t *sn, float cw) {
    int s = sn->sel, t = tab_of(s); const float top = TOP, gap = GAP, rail = RAIL;
    float side = SIDE_W(cw), rx = rail + gap, rw = cw - rx - side - gap, sx = cw - side;
    for (int k = 0; k < TAB_N; k++) {
        float y = top + SIGN * k;
        if (k == t) rrect(0, y, rail, rail, 16, 0, sn->rail ? C_WHITE : C_ACCENT);
        else if (k == sn->hover) rrect(0, y, rail, rail, 16, 0, C_OFF);
        tab_sign(k, rail / 2, y + rail / 2, k == t ? C_DARK : k == sn->hover ? C_WHITE : C_DIM);
    }
    for (int i = tab_first[t]; i < tab_first[t + 1]; i++) {
        float y = top + ROW * (float)(i - tab_first[t]), h = ROW_H; int on = i == s && !sn->rail;
        if (on) rrect(rx, y, rw, h, 14, 0, C_WHITE);
        float lw = text_w(on ? F_BOLD : F_BODY, label[i]) + 4;
        text(on ? F_BOLD : F_BODY, label[i], rx + 18, y, lw, h - 2, LEFT,
             i == IT_EXIT ? on ? RGB(176, 32, 40) : RGB(255, 140, 130) : on ? C_DARK : C_TEXT);
        row_value(sn, i, rx + rw - 18, y, h, rw - 36 - lw - 10);
    }
    int kb = sn->keyboard; float x;
    if (sn->rail) {   /* what the section holds */
        float in = side - 48, hh = para(F_SMALL, tab_help[t], 0, 0, in, 0, 0);
        rrect(sx, top, side, 24 + 44 + 34 + hh + 24, 18, 0, C_PANEL);
        tab_sign(t, sx + 24 + 15, top + 24 + 15, C_ACCENT);
        text(F_BOLD, tab_name[t], sx + 24, top + 68, in, 32, LEFT, C_WHITE);
        para(F_SMALL, tab_help[t], sx + 24, top + 102, in, C_TEXT, 1);
        x = hint(0, "Up", "Down", "Section"); x = hint(x, "Right", NULL, "Open"); hint(x, kb ? "Esc" : "O", NULL, "Resume");
        return;
    }
    /* what the chosen row does */
    const char *v = sn->val[s]; int n = settable(s) && s != IT_VOLUME ? sn->count[s] : 0;
    float in = side - 48, hh = para(F_SMALL, help[s], 0, 0, in, 0, 0), vh = v[0] ? para(F_BODY, v, 0, 0, in, 0, 0) + 8 : 0;
    float nh = para(F_BOLD, label[s], 0, 0, in, 0, 0);
    rrect(sx, top, side, 24 + 34 + 10 + nh + 6 + vh + hh + (n ? 24 : 0) + 24, 18, 0, C_PANEL);
    float y = top + 24;
    tab_sign(t, sx + 24 + 15, y + 15, C_ACCENT); y += 44;
    para(F_BOLD, label[s], sx + 24, y, in, C_WHITE, 1); y += nh + 6;
    if (v[0]) { para(F_BODY, v, sx + 24, y, in, C_ACCENT, 1); y += vh; }
    para(F_SMALL, help[s], sx + 24, y, in, C_TEXT, 1); y += hh + 18;
    float pip = n ? (in - 6 * (float)(n - 1)) / (float)n : 0; if (pip > 26) pip = 26;
    for (int k = 0; k < n; k++) rrect(sx + 24 + (pip + 6) * (float)k, y, pip, 5, 2.5f, 0, k == sn->at[s] ? C_ACCENT : C_OFF);

    x = hint(0, kb ? "Q" : "L1", kb ? "E" : "R1", "Section");
    x = hint(x, kb ? "Enter" : "X", NULL, "Select");
    x = hint(x, kb ? "Esc" : "O", NULL, s == IT_RESUME ? "Resume" : "Back");
    if (settable(s)) x = hint(x, kb ? "Del" : "^", NULL, "Default");
    if (s == IT_RESUME) hint(x, "Left", NULL, "Sections");
}

/* the Version and licences page: from line page_top on, in two columns where they fit; scrolls when not all lines do */
static void draw_about(const snap_t *sn, float cw) {
    const float top = 128, lh = 23, col = (cw - 24) / 2; const int rows = 22;
    float widest = 0; for (int k = 0; k < N_LIC; k++) { float w = text_w(F_SMALL, lic_text[k]); if (w > widest) widest = w; }
    int cols = widest <= col ? 2 : 1, last = N_LIC + 2 - rows * cols, from = sn->page;
    if (last < 0) last = 0;
    if (from > last) from = last;   /* the window grew */
    InterlockedExchange(&page_last, last);
    for (int k = 0; k < rows * cols && from + k < N_LIC + 2; k++) {
        char ver[96]; int n = from + k - 2;   /* the version, an empty line, the licences */
#ifdef __ANDROID__   /* the app names its own version unless it passes BMX2_VERSION */
        if (!strcmp(g_version, "development build")) snprintf(ver, sizeof ver, "%s", "Version: see the app's info"); else
#endif
        snprintf(ver, sizeof ver, "Version: %s", g_version);
        if (n != -1) text(F_SMALL, n < 0 ? ver : lic_text[n], (float)(k / rows) * (col + 24), top + lh * (float)(k % rows), cols == 2 ? col : cw, lh, LEFT, n < 0 ? C_ACCENT : C_TEXT);
    }
    float x = hint(0, sn->keyboard ? "Esc" : "O", NULL, "Back");
    if (last) hint(x, "Up", "Down", from < last ? "Scroll: more below" : "Scroll");
}

/* the remap pages, two columns: the action on the left of each row, its button or key on the right; a control with
   none is red, so a control left without one after a change is seen */
static void draw_remap(const snap_t *sn, float cw) {
    float col = (cw - 24) / 2;
    for (int i = 0; i < RM_N; i++) {
        float x = (float)(i / RM_ROWS) * (col + 24), y = RM_TOP + RM_ROW * (float)(i % RM_ROWS); int on = i == sn->sel2;
        if (on) rrect(x, y, col, RM_H, 10, 0, C_WHITE);
        const char *l = i == RM_BACK ? "Back" : i == RM_RESET ? "Reset to defaults" : cfg_action_label(i - RM_FIRST);
        float lw = text_w(F_SMALL, l) + 4;
        text(F_SMALL, l, x + 14, y, lw, RM_H - 1, LEFT, on ? C_DARK : i < RM_FIRST ? C_ACCENT : C_TEXT);
        int none = i >= RM_FIRST && !strcmp(sn->rm[i], "None");
        text(F_SMALL, sn->rm[i], x + 14 + lw + 8, y, col - 36 - lw, RM_H - 1, RIGHT,
             on && sn->capture ? RGB(176, 32, 40) : none ? on ? RGB(176, 32, 40) : RGB(255, 140, 130) : on ? C_DARK : C_WHITE);
    }
    int kb = sn->keyboard; float x = 0;
    if (sn->capture) {
        const char *m = sn->rpage == 2 ? "Press the key or mouse button to use" : "Press the pad button, trigger or stick direction to use";
        float w = text_w(F_SMALL, m) + 4; text(F_SMALL, m, 0, 655, w, 25, LEFT, C_ACCENT);
        hint(w + 24, "Esc", NULL, "Cancel");
        return;
    }
    x = hint(x, kb ? "Enter" : "X", NULL, sn->sel2 < RM_FIRST ? "Select" : "Change");
    if (sn->sel2 >= RM_FIRST) x = hint(x, kb ? "Del" : "^", NULL, "Clear");
    hint(x, kb ? "Esc" : "O", NULL, "Back");
}

/* pix: w x h pixels (menu_size), top row first, RGBA in memory order, alpha not multiplied in */
void menu_render(u32 *pix, int w, int h) {
    px = pix; pw = w; ph = h;
    float cw; layout(w, h, &unit, &org_x, &org_y, &cw);
    if (!text_setup()) { memset(pix, 0, (size_t)w * h * 4); touched(); return; }   /* out of memory: a new version, so the renderer asks again (Codex) */
    for (size_t k = 0; k < (size_t)w * h; k++) pix[k] = RGB(11, 13, 18) | 195u << 24;   /* the game shows through, dimmed */
    static snap_t sn;
    AcquireSRWLockShared(&lock);
    sn = snap;
    ReleaseSRWLockShared(&lock);
    text(F_SMALL, "Dave Mirra Freestyle BMX 2", 0, 36, 500, 26, LEFT, C_DIM);
    text(F_TITLE, sn.rpage ? label[sn.rpage == 2 ? IT_KEYS : IT_REMAP] : sn.page >= 0 ? label[IT_ABOUT] : tab_name[tab_of(sn.sel)],
         0, 60, cw - 120, 56, LEFT, C_WHITE);
    float px0 = cw - text_w(F_SMALL, "Paused") - 4;
    text(F_SMALL, "Paused", px0, 36, cw - px0, 26, LEFT, C_DIM);
    line(px0 - 18, 44, px0 - 18, 55, 3, C_DIM); line(px0 - 11, 44, px0 - 11, 55, 3, C_DIM);
    if (sn.rpage) draw_remap(&sn, cw);
    else if (sn.page >= 0) draw_about(&sn, cw);
    else draw_main(&sn, cw);
    menu_dump(pix, w, h);
}

/* ---- input --------------------------------------------------------------------------- */
enum { A_NONE, A_UP, A_DOWN, A_LEFT, A_RIGHT, A_OK, A_BACK, A_CLEAR, A_PREV, A_NEXT, A_CLOSE };   /* A_CLOSE: F1 or Back+Start, closes from anywhere */
static int keyq[16], nkeys;
static int arrow_fresh[4];   /* this menu saw a fresh press of that arrow: only then does holding it repeat */

/* from the window procedure: 1 = the menu took the key */
/* Android: the phone's Back button (the app's UI thread) opens the menu, or backs out of it */
static volatile int back_request;
void menu_android_back(void) { if (g_menu_open) back_request = 1; else { by_keyboard = 0; open_request = 1; open_by_esc = 0; } }

/* F1 opens and closes the menu as Esc does, unless bmx2.ini makes it a PS2 button key */
static int f1_free(void) {
    for (int k = 0; k < CFG_NKEYS; k++) if (g_cfg.keys[k][0] == VK_F1 || g_cfg.keys[k][1] == VK_F1) return 0;
    return 1;
}
/* Steam's desktop layout (Steam Deck, Desktop Mode) also sends a key for some pad buttons: Escape for Start and B,
   Enter for A, the arrows for the d-pad. The game reads the pad itself, so such a key while that button is held, or
   within PAD_ECHO_MS of its press, is the same press again and is left out. A key that comes first, in the same
   pass as the press or the one before, is left out after the keys' one-pass wait (run_menu, kept). pad_seen and
   pad_edge_at: from pad_menu_buttons */
#define PAD_ECHO_MS 150
#define A_PADLIKE (1 << 26)   /* on a queued key action (never a mouse one): a key Steam sends for a pad button */
static int pad_seen, pad_edge_set; static DWORD pad_edge_at[16];
static int kept[16], nkept;   /* the key queue of the last pass, waiting for this pass's pad read */
static void note_pad(int b) {
    int now = b & ~pad_seen & 0xffff; DWORD t = GetTickCount();
    for (int k = 0; k < 16; k++) if (now >> k & 1) pad_edge_at[k] = t;
    pad_edge_set |= now; pad_seen = b;
}
static int key_pad_bits(WPARAM vk) {   /* the pad buttons Steam's desktop layout sends this key for */
    return vk == VK_ESCAPE ? 0x0010 | 0x2000 : vk == VK_RETURN ? 0x1000 : vk == VK_UP ? 0x0001 : vk == VK_DOWN ? 0x0002 :
           vk == VK_LEFT ? 0x0004 : vk == VK_RIGHT ? 0x0008 : 0;   /* XB_START | XB_B, XB_A, the d-pad (below) */
}
#if !defined(_WIN32) && !defined(__ANDROID__)
int plat_pad_echo(int pad, int bits, unsigned ms);   /* plat_sdl.c: the same, from the pads' button events */
#endif
static int pad_echo_bits(int bits) {   /* one of these buttons is held, or was pressed within PAD_ECHO_MS */
    if (!bits) return 0;
    if (pad_seen & bits) return 1;
#if !defined(_WIN32) && !defined(__ANDROID__)
    if (plat_pad_echo(-1, bits, PAD_ECHO_MS)) return 1;   /* a press over before this frame's read, or a slow frame */
#endif
    DWORD t = GetTickCount();
    for (int k = 0; k < 16; k++) if (bits >> k & pad_edge_set >> k & 1 && t - pad_edge_at[k] < PAD_ECHO_MS) return 1;
    return 0;
}
static int pad_echo(WPARAM vk) { return pad_echo_bits(key_pad_bits(vk)); }
static int act_pad_bits(int a) {   /* key_pad_bits for a queued key action */
    return a == A_BACK ? key_pad_bits(VK_ESCAPE) : a == A_OK ? key_pad_bits(VK_RETURN) : a == A_UP ? key_pad_bits(VK_UP) :
           a == A_DOWN ? key_pad_bits(VK_DOWN) : a == A_LEFT ? key_pad_bits(VK_LEFT) : a == A_RIGHT ? key_pad_bits(VK_RIGHT) : 0;
}
int menu_on_key(WPARAM vk, LPARAM l) {
    int repeat = (l >> 30) & 1;           /* auto-repeat of a held key */
    if (g_menu_open && capture && rpage == 2) return 1;   /* a key binding: capture_key reads the key itself; F1 must not close (Codex) */
    int f1 = vk == VK_F1 && f1_free();
    if (pad_echo(vk)) return 1;
    if (!g_menu_open) {
        if (vk == VK_ESCAPE || f1) { if (!repeat) { open_by_esc = vk == VK_ESCAPE && (!open_request || open_by_esc); open_request = 1; by_keyboard = 1; } return 1; }
        return 0;
    }
    if (repeat && (vk == VK_ESCAPE || vk == VK_RETURN || vk == VK_SPACE || vk == VK_BACK || vk == VK_DELETE || vk == 'Q' || vk == 'E' || f1)) return 1;   /* arrows repeat */
    if (vk >= VK_LEFT && vk <= VK_DOWN) {   /* VK_LEFT, VK_UP, VK_RIGHT, VK_DOWN are 0x25..0x28 */
        if (!repeat) arrow_fresh[vk - VK_LEFT] = 1;
        else if (!arrow_fresh[vk - VK_LEFT]) return 1;
    }
    int a = vk == VK_UP ? A_UP : vk == VK_DOWN ? A_DOWN : vk == VK_LEFT ? A_LEFT : vk == VK_RIGHT ? A_RIGHT :
            vk == VK_RETURN || vk == VK_SPACE ? A_OK : vk == VK_ESCAPE || vk == VK_BACK ? A_BACK :
            vk == VK_DELETE ? A_CLEAR : vk == 'Q' ? A_PREV : vk == 'E' ? A_NEXT : f1 ? A_CLOSE : A_NONE;
    if (a != A_NONE) by_keyboard = 1;
    if (a != A_NONE && nkeys < 16) keyq[nkeys++] = a | (key_pad_bits(vk) ? A_PADLIKE : 0);
    return 1;
}

/* the mouse, from the window procedure (this thread): a move (click 0), left (1) or right (2) click at x, y of a client area w x h. It waits
   in the key queue, so it keeps its place among the keys: A_MOUSE | click | y + 4096 | x + 4096, in menu units */
#define A_MOUSE (1 << 30)
#define A_CLICK (1 << 28)
#define A_RCLICK (1 << 29)   /* right: the value before, less volume */
#define A_TESTKEY (1 << 27)  /* MENU_TEST k<code> */
static float mouse_cw;
#ifdef _WIN32
static DWORD mouse_pos;
#endif
static void queue_mouse(int click, int x, int y, int w, int h) {
    if (w < 1 || h < 1) return;
    int mw, mh; menu_size(w, h, &mw, &mh);   /* the picture's own size, as menu_render has it */
    float u, ox, oy; layout(mw, mh, &u, &ox, &oy, &mouse_cw);
    int mx = (int)floorf((float)x * mw / w / u - ox) + 4096, my = (int)floorf((float)y * mh / h / u - oy) + 4096;
    if (mx < 0 || mx > 16383 || my < 0 || my > 16383) return;
    int a = A_MOUSE | (click == 1 ? A_CLICK : click ? A_RCLICK : 0) | my << 14 | mx;
    by_keyboard = 1;
    if (nkeys && keyq[nkeys - 1] & A_MOUSE && !(keyq[nkeys - 1] & (A_CLICK | A_RCLICK))) keyq[nkeys - 1] = a;   /* only the last move counts */
    else if (nkeys < 16) keyq[nkeys++] = a;
}
void menu_on_mouse(int click, int x, int y, int w, int h) {
    if (!g_menu_visible) return;
#ifdef _WIN32
    DWORD at = GetMessagePos();
    if (!click && at == mouse_pos) return;   /* Windows also sends moves when only the window changed */
    mouse_pos = at;
#endif
    queue_mouse(click, x, y, w, h);
}

/* pad: newly pressed buttons, held d-pad repeats */
#define XB_UP 0x0001
#define XB_DOWN 0x0002
#define XB_LEFT 0x0004
#define XB_RIGHT 0x0008
#define XB_START 0x0010
#define XB_BACK 0x0020
#define XB_LB 0x0100
#define XB_RB 0x0200
#define XB_A 0x1000
#define XB_B 0x2000
#define XB_Y 0x8000
static int pad_prev;
static DWORD repeat_at;
static int rep_armed;   /* a direction was pressed (an edge): only then does holding repeat */
static int pad_actions(int *out, int max) {
    int b = pad_menu_buttons(), n = 0, now = b & ~pad_prev;
    note_pad(b);
    { void pad_shot_held(int held); pad_shot_held((b & PAD_SHOT_BIT) != 0); }   /* Share/Capture while paused (pad.c) */
    DWORD t = GetTickCount();
    int dirs = b & (XB_UP | XB_DOWN | XB_LEFT | XB_RIGHT);
    if (now & dirs) { repeat_at = t + 350; rep_armed = 1; }
    else if (!dirs) rep_armed = 0;
    else if (rep_armed && (int)(t - repeat_at) >= 0) { now |= dirs; repeat_at = t + 110; }
    pad_prev = b;
    if (now & XB_UP && n < max) out[n++] = A_UP;
    if (now & XB_DOWN && n < max) out[n++] = A_DOWN;
    if (now & XB_LEFT && n < max) out[n++] = A_LEFT;
    if (now & XB_RIGHT && n < max) out[n++] = A_RIGHT;
    if (now & XB_A && !(now & dirs) && n < max) out[n++] = A_OK;   /* not on a row another pad moved to in the same poll */
    if (now & XB_Y && !(now & dirs) && n < max) out[n++] = A_CLEAR;
    if (now & XB_LB && n < max) out[n++] = A_PREV;
    if (now & XB_RB && n < max) out[n++] = A_NEXT;
    if (now & PAD_MENU_CHORD && n < max) out[n++] = A_CLOSE;
    else if (now & XB_B && n < max) out[n++] = A_BACK;
    if (n) by_keyboard = 0;
    return n;
}

static void go(int i) { sel = i; exit_armed = reset_state = 0; }
static void move(int d) {   /* up / down inside the tab */
    int t = tab_of(sel), a = tab_first[t], n = tab_first[t + 1] - a;
    go(a + (sel - a + d + n) % n);
}
static void move_tab(int d) { go(tab_first[(tab_of(sel) + d + TAB_N) % TAB_N]); }

/* between the rows and the section signs. A direction still held must be pressed again: it would go on to change a
   section or a value there */
static void to_rail(int on) { on_rail = on; go(sel); memset(arrow_fresh, 0, sizeof arrow_fresh); rep_armed = 0; }

/* write the settings changed and not yet saved into bmx2.ini (on close, on
   Exit game and when the window is closed). A failed write (bmx2.ini locked
   for a moment) keeps them pending: the next close or the exit tries again. */
int menu_save_pending(void) {
    enum { MAXK = IT_N + 2 * CFG_NKEYS };
    const char *keys[MAXK], *vals[MAXK]; char buf[MAXK][72]; int nk = 0;   /* a monitor name: 63 + "#n" */
    for (int i = 0; i < IT_N; i++) {
        if (!dirty[i] || !ini_key[i]) continue;
        ini_value(i, buf[nk], sizeof buf[nk]);
        keys[nk] = ini_key[i]; vals[nk] = buf[nk]; nk++;
    }
    /* a changed layout: every control of it, so the file holds the whole layout */
    if (map_dirty) for (int b = 0; b < CFG_NKEYS; b++) { cfg_pad_value(b, buf[nk], sizeof buf[nk]); keys[nk] = cfg_pad_key(b); vals[nk] = buf[nk]; nk++; }
    if (key_dirty) for (int b = 0; b < CFG_NKEYS; b++) { cfg_key_value(b, 0, buf[nk], sizeof buf[nk]); keys[nk] = cfg_key_setting(b); vals[nk] = buf[nk]; nk++; }
    if (!nk || !config_save(keys, vals, nk)) return 0;
    memset(dirty, 0, sizeof dirty); map_dirty = key_dirty = 0;
    return 1;
}

/* control b of layout m (gamepad inputs or keys, 0 = none in both) gets input s alone. A control that had s gets b's
   old input in its place, so no control loses its button and no input does two things. If b had none, a control
   with a second input keeps only that one, and a control with s alone keeps it too (s then works both): no control
   is left without a button (Codex) */
static void remap_bind(int (*m)[2], int b, int s, const char *what) {
    if (m[b][0] == s || m[b][1] == s) return;   /* already b's: its other input stays */
    int old = m[b][0] ? m[b][0] : m[b][1];
    for (int c = 0; c < CFG_NKEYS; c++) {
        if (c == b) continue;
        for (int k = 0; k < 2; k++) {
            if (m[c][k] != s) continue;
            if (!old && !m[c][!k]) { LOG("menu: %s keeps the %s it shares with %s\n", cfg_control_label(c), what, cfg_control_label(b)); continue; }
            m[c][k] = old;
            if (!m[c][0] && m[c][1]) { m[c][0] = m[c][1]; m[c][1] = 0; }
            LOG("menu: %s now has the %s %s had\n", cfg_control_label(c), what, cfg_control_label(b));
        }
    }
    m[b][0] = s; m[b][1] = 0;
}

/* one action on a remap page; returns 1 to leave the page */
static int remap_action(int a) {
    int *changed = rpage == 2 ? &key_dirty : &map_dirty;
    switch (a) {
    case A_UP: sel2 = (sel2 + RM_N - 1) % RM_N; break;
    case A_DOWN: sel2 = (sel2 + 1) % RM_N; break;
    case A_LEFT: case A_RIGHT: { int t = (1 - sel2 / RM_ROWS) * RM_ROWS + sel2 % RM_ROWS; sel2 = t < RM_N ? t : RM_N - 1; break; }
    case A_BACK: return 1;
    case A_CLEAR:
        if (sel2 >= RM_FIRST) { int *m = rpage == 2 ? g_cfg.keys[sel2 - RM_FIRST] : g_cfg.padmap[sel2 - RM_FIRST]; m[0] = m[1] = 0; *changed = 1; }
        break;
    case A_OK:
        if (sel2 == RM_BACK) return 1;
        if (sel2 == RM_RESET) { if (rpage == 2) cfg_key_defaults(); else cfg_pad_defaults(); *changed = 1; LOG("menu: %s layout reset\n", rpage == 2 ? "key" : "gamepad"); break; }
        capture = 1; capture_t = GetTickCount();
        LOG("menu: binding %s\n", cfg_control_label(sel2 - RM_FIRST));
        break;
    }
    return 0;
}
/* Remap controller: wait until nothing is held, then take the first input pressed (8 s at most) */
static void capture_pad(void) {
    if (GetTickCount() - capture_t > 8000) { capture = 0; LOG("menu: binding timed out\n"); return; }
    if (!gsgl_has_focus()) { capture = 1; return; }   /* in the background: take nothing, and wait for neutral again */
    int s = pad_capture();
    if (capture == 1) { if (!s) capture = 2; return; }
    if (!s) return;
    int b = sel2 - RM_FIRST;
    remap_bind(g_cfg.padmap, b, s, "gamepad input"); map_dirty = 1;
    LOG("menu: %s -> %s\n", cfg_control_label(b), cfg_source_name(s));
    capture = 0;
    if (sel2 + 1 < RM_N) sel2++;              /* on to the next control */
    pad_prev = 0xffff; rep_armed = 0;         /* the press is not a menu action: wait for its release */
}
/* Remap keyboard and mouse: the same for a key or mouse button. Its own key message is dropped while capture is set,
   so capture stays set until the key is released: Enter just bound must not select a row, nor a held arrow move */
static int test_vk, ntest;   /* MENU_TEST: k<code> holds that key for the binding; ntest: steps, 0 without a test */
static void capture_key(void) {
    if (capture < 3 && GetTickCount() - capture_t > 8000) { capture = 0; LOG("menu: binding timed out\n"); return; }
    if (ntest <= 0 && !gsgl_has_focus()) { capture = capture == 3 ? 0 : 1; return; }
    if (ntest <= 0 && capture < 3 && GetAsyncKeyState(VK_ESCAPE) & 0x8000) { capture = 0; LOG("menu: binding cancelled\n"); return; }
    int vk = ntest > 0 ? test_vk : cfg_key_held(), b = sel2 - RM_FIRST;
    if (capture != 2) {
        if (vk) return;
        if (capture == 1) { capture = 2; return; }
        capture = 0; memset(arrow_fresh, 0, sizeof arrow_fresh);
        if (sel2 + 1 < RM_N) sel2++;
        return;
    }
    if (!vk) return;
    remap_bind(g_cfg.keys, b, vk, "key"); key_dirty = 1; capture = 3; test_vk = 0;
    char t[64]; cfg_key_value(b, 0, t, sizeof t);
    LOG("menu: %s -> key %s\n", cfg_control_label(b), t);
}

/* a mouse action: moves the choice to what is under it and returns what a click does there; other actions pass through */
static int mouse_act(int a) {
    if (!(a & A_MOUSE)) { if (a != A_NONE) hover = -1; return a; }
    int click = a & A_CLICK, back = a & A_RCLICK, x = (a & 16383) - 4096, y = (a >> 14 & 16383) - 4096;
    hover = -1;
    LONG less = __atomic_load_n(&less_at, __ATOMIC_ACQUIRE); int lx = less & 0xffff, lrow = less >> 16, on_less = x >= lx - 10 && x < lx + 22;
    if (rpage) {
        int col = (int)(mouse_cw - 24) / 2, c = x >= col + 24, r = (y - RM_TOP) / RM_ROW, i = c * RM_ROWS + r;
        if (x < 0 || x >= 2 * col + 24 || (!c && x >= col) || y < RM_TOP || (y - RM_TOP) % RM_ROW >= RM_H || r >= RM_ROWS || i >= RM_N) return A_NONE;
        if (!capture) sel2 = i;
        return click ? A_OK : A_NONE;
    }
    if (page_top >= 0) return click ? A_BACK : A_NONE;   /* the licences */
    if (y < TOP) return A_NONE;
    if (x >= 0 && x < RAIL) {
        int t = (y - TOP) / SIGN;
        if (t >= TAB_N || (y - TOP) % SIGN >= RAIL) return A_NONE;
        hover = t;
        if (click) { if (t != tab_of(sel)) go(tab_first[t]); to_rail(1); hover = -1; }
        return A_NONE;
    }
    int t = tab_of(sel), i = tab_first[t] + (y - TOP) / ROW, right = (int)(mouse_cw - SIDE_W(mouse_cw)) - GAP;
    if (x < RAIL + GAP || x >= right || (y - TOP) % ROW >= ROW_H || i >= tab_first[t + 1]) return A_NONE;
    int was = i == sel && !on_rail;   /* only then its arrows are drawn */
    if (!was) { on_rail = 0; go(i); }   /* not on every move: it would take back "Press again" */
    if (back) return settable(i) ? A_LEFT : A_NONE;   /* Left on Resume would go to the section signs */
    if (!click) return A_NONE;
    if (i == IT_VOLUME && x >= right - 18 - BAR_X - 6 && x < right - 18 - BAR_X + BAR_W + 6) {   /* on the bar: that volume, in tens */
        int v = ((x - (right - 18 - BAR_X)) * 10 + BAR_W / 2) / BAR_W * 10; v = v < 0 ? 0 : v > 100 ? 100 : v;
        if (v != g_spu_volume) { g_spu_volume = v; dirty[i] = 1; }
        return A_NONE;
    }
    return settable(i) && !is_switch(i) && was && lrow == i && on_less ? A_LEFT : A_OK;
}

static int test_next(void);

/* ---- the pause loop ---------------------------------------------------------------- */
static void run_menu(void) {
    g_menu_open = 1;
    { extern volatile int g_fast_forward; __atomic_store_n(&g_fast_forward, 0, __ATOMIC_RELEASE); }   /* paused: vsync back on (kernel.c reads Tab again after) */
    back_request = 0;                       /* a Back pressed while the last menu closed is not for this one */
    pad_rumble_stop();
    on_rail = 0; hover = -1; go(IT_RESUME);
#ifdef _WIN32
    { POINT q; if (GetCursorPos(&q)) mouse_pos = (DWORD)MAKELONG(q.x, q.y); }   /* where it lies chooses nothing until it moves */
#endif
    memset(arrow_fresh, 0, sizeof arrow_fresh); rep_armed = 0;
    nkeys = nkept = 0; page_top = -1; rpage = capture = 0;   /* dirty[] keeps settings an earlier save failed to write */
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
        int act[40], n = 0, pact[16], np = pad_actions(pact, 16);   /* the pad first: its read decides on the keys */
        unsigned from[40];   /* the pass each action was polled in (for the two-press confirmations) */
        /* the keys and mouse wait one pass, in order, so the pad is read after them: a key Steam may send for a pad
           button is then left out when that button is held or was just pressed */
        for (int k = 0; k < nkept; k++) {
            int a = kept[k];
            if (!(a & A_MOUSE) && a & A_PADLIKE) { a &= ~A_PADLIKE; if (pad_echo_bits(act_pad_bits(a))) continue; }
            from[n] = pass - 1; act[n++] = a;
        }
        int pad_at = n;   /* act[pad_at .. pad_at + np): the pad's */
        for (int k = 0; k < np; k++) { from[n] = pass; act[n++] = pact[k]; }
        for (nkept = 0; nkept < nkeys; nkept++) kept[nkept] = keyq[nkept];
        nkeys = 0;
        if (back_request && n < 40) { back_request = 0; from[n] = pass; act[n++] = A_BACK; }
        if (ntest > 0) { int t = test_next(); if (t != A_NONE && n < 40) { from[n] = pass; act[n++] = t; } }
        /* Select+Start closes even when another action in the same poll would come first */
        for (int k = 0; k < n; k++) if (act[k] == A_CLOSE) { page_top = -1; rpage = capture = 0; done = 1; }
        if (capture && !done) {   /* binding: pad and menu input go to the binding; Esc (keyboard) cancels */
            if (rpage == 2) capture_key();   /* it reads Esc itself: Backspace is a key to bind */
            else {
                for (int k = 0; k < n; k++) if (act[k] == A_BACK && (k < pad_at || k >= pad_at + np)) { capture = 0; LOG("menu: binding cancelled\n"); }
                if (capture) capture_pad();
            }
            n = 0;
        }
        for (int k = 0; k < n && !done; k++) {
            int a = mouse_act(act[k]);
            if (rpage) {
                if (!capture && remap_action(a)) { rpage = 0; n = 0; }
                continue;
            }
            if (page_top >= 0) {   /* the licences: Up/Down scroll, OK / Back / Left return to the rows */
                int last = (int)__atomic_load_n(&page_last, __ATOMIC_ACQUIRE); if (page_top > last) page_top = last;
                if (a == A_UP && page_top > 0) page_top--;
                else if (a == A_DOWN && page_top < last) page_top++;
                else if (a == A_OK || a == A_BACK || a == A_LEFT) page_top = -1;
                else if (a == A_CLOSE) { page_top = -1; done = 1; }
                continue;
            }
            if (on_rail) {   /* the section signs: up and down choose, right or OK goes to the rows */
                if (a == A_UP || a == A_PREV) move_tab(-1);
                else if (a == A_DOWN || a == A_NEXT) move_tab(1);
                else if (a == A_RIGHT || a == A_OK) { to_rail(0); n = 0; }
                else if (a == A_BACK || a == A_CLOSE) done = 1;
                continue;
            }
            /* only Back leaves the rows; on Resume Back closes the menu, so there Left goes to the section signs */
            if (a == A_LEFT && sel == IT_RESUME) { to_rail(1); n = 0; break; }
            switch (a) {
            case A_UP: move(-1); break;
            case A_DOWN: move(1); break;
            case A_LEFT: case A_RIGHT: change(sel, a == A_LEFT ? -1 : 1); break;
            case A_PREV: move_tab(-1); break;
            case A_NEXT: move_tab(1); break;
            case A_CLEAR: set_default(sel); break;
            case A_BACK:   /* one level back: the section signs first; from Resume, where the menu opens, out */
                if (sel == IT_RESUME) done = 1; else { to_rail(1); n = 0; }
                break;
            case A_CLOSE: done = 1; break;
            case A_OK:
                if (sel == IT_RESUME) done = 1;
                else if (sel == IT_EXIT) {
                    if (exit_armed && from[k] > armed_pass) { LOG("menu: exit\n"); menu_save_pending(); pad_rumble_stop(); log_opener_wait(); exit(0); }
                    if (!exit_armed) { exit_armed = 1; armed_pass = from[k]; }
                } else if (sel == IT_LOGS) {
#ifndef __ANDROID__   /* Android: the row only says "Not on Android" */
                    logs_state = open_log_folder();
                    LOG("menu: log folder %s\n", logs_state > 0 ? "opened" : logs_state == -2 ? "busy (4 openers running)" : "could not be opened");
#endif
                } else if (sel == IT_ABOUT) {
                    page_top = 0; n = 0;   /* a second click must not hit a page not drawn yet */
                } else if (sel == IT_REMAP) {
                    rpage = 1; sel2 = RM_FIRST; n = 0;
#ifndef __ANDROID__   /* Android: the row only says "Not on Android" */
                } else if (sel == IT_KEYS) {
                    rpage = 2; sel2 = RM_FIRST; n = 0;
#endif
                } else if (sel == IT_RESET) {   /* two presses, as Exit game; saved at once, so the row tells */
                    if (reset_state == 1 && from[k] > armed_pass) { reset_defaults(); reset_state = menu_save_pending() ? 2 : 3; }
                    else if (reset_state == 0) { reset_state = 1; armed_pass = from[k]; }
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
    nkeys = 0;
    g_pace_restart = 1;                     /* the pause is not a slow frame */
    { void pad_menu_closed(void); pad_menu_closed(); }   /* a pad plugged back in during the pause works at once */
    g_menu_open = 0;
    LOG("menu: closed%s\n", saved ? ", settings saved" : "");
}

/* MENU_TEST=<frame>:<key>,<key>,... (debug): open the menu at that frame and
   feed it one key every 4 passes: up down left right ok back clear prev next; k<code> holds that virtual key for a binding;
   m<x>x<y> moves the mouse there, c<x>x<y> clicks there, r<x>x<y> with the right button (pixels of the window) */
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
                !strncmp(p, "right", 5) ? A_RIGHT : !strncmp(p, "ok", 2) ? A_OK : !strncmp(p, "back", 4) ? A_BACK : !strncmp(p, "close", 5) ? A_CLOSE : !strncmp(p, "clear", 5) ? A_CLEAR :
                !strncmp(p, "prev", 4) ? A_PREV : !strncmp(p, "next", 4) ? A_NEXT : A_NONE;
        int x, y; if (a == A_NONE && (*p == 'm' || *p == 'c' || *p == 'r') && sscanf(p + 1, "%dx%d", &x, &y) == 2) a = A_MOUSE | (*p == 'c' ? A_CLICK : *p == 'r' ? A_RCLICK : 0) | (y & 16383) << 14 | (x & 16383);
        if (a == A_NONE && *p == 'k' && sscanf(p + 1, "%d", &x) == 1 && x > 0 && x < 256) a = A_TESTKEY | x;   /* k<code>: hold that key */
        if (a != A_NONE) test_keys[ntest++] = a;
        p = strchr(p, ',');
    }
    LOG("menu: test at frame %llu with %d keys\n", (unsigned long long)test_at, ntest);
}
/* run_menu asks for the next scripted key (A_NONE: none this pass) */
void gsgl_client_size(int *w, int *h);
static int test_next(void) {
    static int pass;
    if (test_pos >= ntest || ++pass % 4) return A_NONE;
    int a = test_keys[test_pos++];
    test_vk = a & A_TESTKEY ? a & 255 : 0;   /* held until the next step */
    if (a & A_TESTKEY) return A_NONE;
    if (a & A_MOUSE) { int w, h; gsgl_client_size(&w, &h); queue_mouse(a & A_CLICK ? 1 : a & A_RCLICK ? 2 : 0, a & 16383, a >> 14 & 16383, w, h); return A_NONE; }
    return a;
}

/* pad.c: a player's gamepad was disconnected: open the menu at this vblank (EE thread, as pad.c) */
void menu_request_open(void) { open_request = 1; open_by_esc = 0; }

/* every vblank, on the EE thread (kernel.c) */
void menu_vsync(void) {
    if (ntest < 0) test_load();
    if (ntest > 0 && g_frame == test_at) { open_request = 1; open_by_esc = 0; }
    if (g_turbo_cli || !gsgl_window_shown()) return;
    reap_log_opener();   /* Linux: an xdg-open that ended after Resume (no-op otherwise; no getenv) */
    int b = pad_menu_buttons();
    note_pad(b);
    static int combo_prev;
    int combo = (b & PAD_MENU_CHORD) != 0;
    if (combo && !combo_prev) { open_request = 1; open_by_esc = 0; by_keyboard = 0; }
    combo_prev = combo;
    if (!open_request) return;
    /* Escape that came before this read of the pad, with Start or B held: Steam's key for the pad button, so Start
       alone does not open the menu (Select+Start does) */
    if (open_by_esc && pad_echo(VK_ESCAPE)) { open_request = open_by_esc = 0; return; }
    open_request = 0; open_by_esc = 0;
    run_menu();
    combo_prev = (pad_menu_buttons() & PAD_MENU_CHORD) != 0;
}
