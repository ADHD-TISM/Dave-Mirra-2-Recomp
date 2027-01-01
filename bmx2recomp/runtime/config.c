/* bmx2.ini reader (see config.h). Format: `name = value` lines, # or ; comments. */
#include "rt.h"
#include "config.h"
int g_gs_thread_cfg = 1;   /* gsthread.c: 0 = graphics on the EE thread */
#include <ctype.h>
#include <stdlib.h>
#include "plat.h"
#ifdef _WIN32
#include <io.h>
#endif

#define KEY_DEFAULTS { \
        [CFG_UP] = { VK_UP }, [CFG_DOWN] = { VK_DOWN }, [CFG_LEFT] = { VK_LEFT }, [CFG_RIGHT] = { VK_RIGHT }, \
        [CFG_START] = { VK_RETURN }, [CFG_SELECT] = { VK_BACK, VK_RSHIFT }, \
        [CFG_CROSS] = { 'K', VK_SPACE }, [CFG_CIRCLE] = { 'L' }, [CFG_SQUARE] = { 'J' }, [CFG_TRIANGLE] = { 'I' }, \
        [CFG_L1] = { 'Q' }, [CFG_R1] = { 'E' }, [CFG_L2] = { '1' }, [CFG_R2] = { '3' }, \
        [CFG_L3] = { 'Z' }, [CFG_R3] = { 'C' }, \
        [CFG_LS_UP] = { 'W' }, [CFG_LS_DOWN] = { 'S' }, [CFG_LS_LEFT] = { 'A' }, [CFG_LS_RIGHT] = { 'D' }, \
        [CFG_RS_UP] = { VK_NUMPAD8 }, [CFG_RS_DOWN] = { VK_NUMPAD2 }, [CFG_RS_LEFT] = { VK_NUMPAD4 }, [CFG_RS_RIGHT] = { VK_NUMPAD6 } }
#define PAD_DEFAULTS { \
        [CFG_UP] = { PS_DUP }, [CFG_DOWN] = { PS_DDOWN }, [CFG_LEFT] = { PS_DLEFT }, [CFG_RIGHT] = { PS_DRIGHT }, \
        [CFG_START] = { PS_START }, [CFG_SELECT] = { PS_BACK }, [CFG_CROSS] = { PS_A }, [CFG_CIRCLE] = { PS_B }, \
        [CFG_SQUARE] = { PS_X }, [CFG_TRIANGLE] = { PS_Y }, [CFG_L1] = { PS_LB }, [CFG_R1] = { PS_RB }, \
        [CFG_L2] = { PS_LT }, [CFG_R2] = { PS_RT }, [CFG_L3] = { PS_LS }, [CFG_R3] = { PS_RS }, \
        [CFG_LS_UP] = { PS_LSU }, [CFG_LS_DOWN] = { PS_LSD }, [CFG_LS_LEFT] = { PS_LSL }, [CFG_LS_RIGHT] = { PS_LSR }, \
        [CFG_RS_UP] = { PS_RSU }, [CFG_RS_DOWN] = { PS_RSD }, [CFG_RS_LEFT] = { PS_RSL }, [CFG_RS_RIGHT] = { PS_RSR } }
bmx2_cfg g_cfg = {
    .scale = 0, .window_w = 0, .window_h = 0, .fullscreen = 0, .videos_sharp = 1, .stretch = 0, .filter = FILTER_SMOOTH,
    .frame_limit = 1, .vsync = 1, .gamepad = 1, .pad1 = 1, .pad2 = 1, .rumble = 1, .deadzone = -1, .audio_latency = 1, .skip_intro = SKIP_INTRO_AFTER_FIRST,
    .keys = KEY_DEFAULTS,
    .padmap = PAD_DEFAULTS,
};
static const int key_default[CFG_NKEYS][2] = KEY_DEFAULTS;
static const int pad_default[CFG_NKEYS][2] = PAD_DEFAULTS;
void cfg_key_defaults(void) { memcpy(g_cfg.keys, key_default, sizeof key_default); }
void cfg_pad_defaults(void) { memcpy(g_cfg.padmap, pad_default, sizeof pad_default); }
int cfg_pad_is_default(void) { return !memcmp(g_cfg.padmap, pad_default, sizeof pad_default); }

/* ---- gamepad bindings ------------------------------------------------------------ */
static const char *const src_name[PS_N] = {
    "none", "a", "b", "x", "y", "lb", "rb", "lt", "rt", "back", "start", "ls", "rs",
    "dpad_up", "dpad_down", "dpad_left", "dpad_right",
    "lstick_up", "lstick_down", "lstick_left", "lstick_right",
    "rstick_up", "rstick_down", "rstick_left", "rstick_right",
};
static const char *const src_label[PS_N] = {
    /* PlayStation names, as the game names its buttons: by the button's place, so an Xbox A is Cross */
    "None", "Cross", "Circle", "Square", "Triangle", "L1", "R1", "L2", "R2", "Select", "Start", "L3", "R3",
    "D-pad up", "D-pad down", "D-pad left", "D-pad right",
    "Left stick up", "Left stick down", "Left stick left", "Left stick right",
    "Right stick up", "Right stick down", "Right stick left", "Right stick right",
};
static const char *const ctl_label[CFG_NKEYS] = {
    "D-pad up", "D-pad down", "D-pad left", "D-pad right", "Start", "Select", "Cross", "Circle",
    "Square", "Triangle", "L1", "R1", "L2", "R2", "L3", "R3",
    "Left stick up", "Left stick down", "Left stick left", "Left stick right",
    "Right stick up", "Right stick down", "Right stick left", "Right stick right",
};
/* what each control does in the game: the game's own Options > Controller 1 screen, Normal setup (NOTES.md "Remap
   pages"); Start pauses (the game's pause menu); Select, L3, R3 and the right stick: checked unused while riding */
static const char *const action_label[CFG_NKEYS] = {
    "Accelerate", "Brake", "Navigate left", "Navigate right", "Pause", "Not used", "Jump / Select", "Modifier",
    "Trick", "Grind / stall, Back", "Spin / slide", "Spin / slide", "Spin / slide", "Spin / slide", "Not used", "Not used",
    "Navigate up", "Navigate down", "Navigate left", "Navigate right",
    "Not used", "Not used", "Not used", "Not used",
};
const char *cfg_action_label(int b) { return b >= 0 && b < CFG_NKEYS ? action_label[b] : "?"; }
const char *cfg_source_name(int s) { return s > 0 && s < PS_N ? src_name[s] : "none"; }
const char *cfg_source_label(int s) { return s > 0 && s < PS_N ? src_label[s] : src_label[0]; }
const char *cfg_control_label(int b) { return b >= 0 && b < CFG_NKEYS ? ctl_label[b] : "?"; }
static int parse_source(const char *s) {
    for (int k = 0; k < PS_N; k++) if (!_stricmp(s, src_name[k])) return k;
    return -1;
}

static const char *const key_setting[CFG_NKEYS] = {
    "key_up", "key_down", "key_left", "key_right", "key_start", "key_select", "key_cross", "key_circle",
    "key_square", "key_triangle", "key_l1", "key_r1", "key_l2", "key_r2", "key_l3", "key_r3",
    "key_lstick_up", "key_lstick_down", "key_lstick_left", "key_lstick_right",
    "key_rstick_up", "key_rstick_down", "key_rstick_left", "key_rstick_right",
};

static const struct { const char *name; int vk; } key_names[] = {
    { "up", VK_UP }, { "down", VK_DOWN }, { "left", VK_LEFT }, { "right", VK_RIGHT },
    { "enter", VK_RETURN }, { "backspace", VK_BACK }, { "tab", VK_TAB }, { "space", VK_SPACE },
    { "lshift", VK_LSHIFT }, { "rshift", VK_RSHIFT }, { "lctrl", VK_LCONTROL }, { "rctrl", VK_RCONTROL },
    { "lalt", VK_LMENU }, { "ralt", VK_RMENU }, { "comma", VK_OEM_COMMA }, { "period", VK_OEM_PERIOD },
    { "slash", VK_OEM_2 }, { "semicolon", VK_OEM_1 }, { "none", 0 },
    /* the names RecompLauncher's key chips write (recomplauncher.json "bindings") */
    { "return", VK_RETURN }, { "escape", VK_ESCAPE }, { "shift", VK_SHIFT }, { "ctrl", VK_CONTROL }, { "alt", VK_MENU },
    { "mouse left", VK_LBUTTON }, { "mouse right", VK_RBUTTON }, { "mouse middle", VK_MBUTTON },
    { "mouse 4", VK_XBUTTON1 }, { "mouse 5", VK_XBUTTON2 },
    { "wheel up", 0 }, { "wheel down", 0 },   /* no held state to read: accepted, does nothing */
};
#define NKEY_NAMES (sizeof key_names / sizeof key_names[0])
/* the menu's name of a key named in key_names (the first name of its code is the one bmx2.ini gets) */
static const struct { int vk; const char *label; } key_labels[] = {
    { VK_UP, "Up arrow" }, { VK_DOWN, "Down arrow" }, { VK_LEFT, "Left arrow" }, { VK_RIGHT, "Right arrow" },
    { VK_RETURN, "Enter" }, { VK_BACK, "Backspace" }, { VK_TAB, "Tab" }, { VK_SPACE, "Space" },
    { VK_LSHIFT, "Left Shift" }, { VK_RSHIFT, "Right Shift" }, { VK_LCONTROL, "Left Ctrl" }, { VK_RCONTROL, "Right Ctrl" },
    { VK_LMENU, "Left Alt" }, { VK_RMENU, "Right Alt" }, { VK_OEM_COMMA, "Comma" }, { VK_OEM_PERIOD, "Period" },
    { VK_OEM_2, "Slash" }, { VK_OEM_1, "Semicolon" }, { VK_ESCAPE, "Esc" }, { VK_SHIFT, "Shift" }, { VK_CONTROL, "Ctrl" },
    { VK_MENU, "Alt" }, { VK_LBUTTON, "Left mouse" }, { VK_RBUTTON, "Right mouse" }, { VK_MBUTTON, "Middle mouse" },
    { VK_XBUTTON1, "Mouse 4" }, { VK_XBUTTON2, "Mouse 5" },
};
/* a key's name for bmx2.ini (label 0) or for the menu (label 1) */
static const char *key_text(int vk, int label, char *t, int n) {
    snprintf(t, n, "%s", label ? "None" : "none");
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) snprintf(t, n, "%c", vk);   /* bmx2.ini too: K, as the launcher writes it */
    else if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD0 + 9) snprintf(t, n, label ? "Numpad %d" : "num%d", vk - VK_NUMPAD0);
    else if (vk >= VK_F1 && vk <= VK_F1 + 11) snprintf(t, n, label ? "F%d" : "f%d", vk - VK_F1 + 1);
    else if (vk && label) { for (unsigned k = 0; k < sizeof key_labels / sizeof key_labels[0]; k++) if (key_labels[k].vk == vk) { snprintf(t, n, "%s", key_labels[k].label); break; } }
    else if (vk) { for (unsigned k = 0; k < NKEY_NAMES; k++) if (key_names[k].vk == vk) { snprintf(t, n, "%s", key_names[k].name); break; } }
    return t;
}
const char *cfg_key_setting(int b) { return b >= 0 && b < CFG_NKEYS ? key_setting[b] : "key_none"; }
void cfg_key_value(int b, int label, char *out, int n) {
    char x[24], y[24]; int a = g_cfg.keys[b][0], c = g_cfg.keys[b][1];
    if (a && c) snprintf(out, n, label ? "%s / %s" : "%s, %s", key_text(a, label, x, sizeof x), key_text(c, label, y, sizeof y));
    else snprintf(out, n, "%s", key_text(a ? a : c, label, x, sizeof x));
}
/* the first key or mouse button held now that has a name (Esc is the menu's cancel: never taken), 0 = none */
int cfg_key_held(void) {
#define HELD(vk) (GetAsyncKeyState(vk) & 0x8000)
    for (int k = '0'; k <= 'Z'; k++) if ((k <= '9' || k >= 'A') && HELD(k)) return k;
    for (int k = VK_NUMPAD0; k <= VK_NUMPAD0 + 9; k++) if (HELD(k)) return k;
    for (int k = VK_F1; k <= VK_F1 + 11; k++) if (k != VK_F1 + 10 && HELD(k)) return k;   /* not F11: it switches fullscreen */
    for (unsigned k = 0; k < sizeof key_labels / sizeof key_labels[0]; k++)
        if (key_labels[k].vk != VK_ESCAPE && HELD(key_labels[k].vk)) return key_labels[k].vk;
#undef HELD
    return 0;
}
/* an arrow key no control is set to: it is still that way on the D-pad, so the game's menus work after a remap */
int cfg_arrow_free(int vk) {
    for (int b = 0; b < CFG_NKEYS; b++) if (g_cfg.keys[b][0] == vk || g_cfg.keys[b][1] == vk) return 0;
    return 1;
}
const char *cfg_pad_key(int b) {
    static char k[CFG_NKEYS][32];
    if (b < 0 || b >= CFG_NKEYS) return "pad_none";
    if (!k[b][0]) snprintf(k[b], sizeof k[b], "pad_%s", key_setting[b] + 4);
    return k[b];
}
void cfg_pad_value(int b, char *out, int n) {
    int a = g_cfg.padmap[b][0], c = g_cfg.padmap[b][1];
    if (c) snprintf(out, n, "%s,%s", cfg_source_name(a), cfg_source_name(c));
    else snprintf(out, n, "%s", cfg_source_name(a));
}

/* one key name -> virtual-key code; -1 if unknown */
static int parse_key(const char *s) {
    if (s[0] && !s[1] && isalnum((unsigned char)s[0])) return toupper((unsigned char)s[0]);
    if (!_strnicmp(s, "num", 3) && s[3] >= '0' && s[3] <= '9' && !s[4]) return VK_NUMPAD0 + s[3] - '0';
    if ((s[0] == 'f' || s[0] == 'F') && s[1] >= '1' && s[1] <= '9') {    /* f1 .. f12 */
        int n = atoi(s + 1);
        if (n >= 1 && n <= 12 && (n < 10 ? !s[2] : !s[3])) return VK_F1 + n - 1;
    }
    for (unsigned k = 0; k < sizeof key_names / sizeof key_names[0]; k++)
        if (!_stricmp(s, key_names[k].name)) return key_names[k].vk;
    return -1;
}

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

/* old pad settings seen while reading (config_load moves them to pad1/pad2) */
static int pad1_given, pad2_old_first, pad2_old;
int config_save(const char *const *keys, const char *const *vals, int nkeys);

/* gs_gl.c: which of n monitors the window opens on, for bmx2.ini monitor (want: "" auto, "primary", or
   part of a monitor's own name, case ignored). *how: 0 auto rule, 1 primary asked, 2 name matched,
   3 name not connected (primary used). -1 = none (n == 0). */
static int ci_contains(const char *hay, const char *needle) {
    size_t nl = strlen(needle);
    if (!nl) return 0;
    for (; *hay; hay++) if (!_strnicmp(hay, needle, nl)) return 1;
    return 0;
}
int monitor_choose(int n, const char *const *names, const int *primary, const int *wide3440, int wide_last, const char *want, int *how) {
    int prim = -1, i;
    for (i = 0; i < n; i++) if (primary[i]) { prim = i; break; }
    if (prim < 0 && n > 0) prim = 0;
    if (want && want[0] && _stricmp(want, "primary")) {
        /* "Name#k" (the menu writes it when monitors share a name): the k-th monitor named exactly so;
           else the first exact name, then the first one containing the text (case ignored) */
        for (i = 0; i < n; i++) if (!_stricmp(names[i], want)) { *how = 2; return i; }   /* a name that itself ends in #k */
        char base[64]; int k = 1;
        snprintf(base, sizeof base, "%s", want);
        char *h = strrchr(base, '#');
        if (h && h[1] >= '1' && h[1] <= '9' && (!h[2] || (h[2] >= '0' && h[2] <= '9' && !h[3]))) {   /* #2 .. #99 */
            int v = atoi(h + 1);
            if (v >= 2) { k = v; *h = 0; }
        }
        int kth = k > 1;
        for (i = 0; i < n; i++) if (!_stricmp(names[i], base) && --k == 0) { *how = 2; return i; }
        if (kth) { *how = 3; return prim; }   /* "Name#2" and that second one is not connected: the primary one */
        for (i = 0; i < n; i++) if (ci_contains(names[i], base)) { *how = 2; return i; }
        *how = 3; return prim;
    }
    if (want && !_stricmp(want, "primary")) { *how = 1; return prim; }
    *how = 0;   /* auto: a 3440x1440 monitor (as before: Windows took the last one, Linux the first), else any
                   non-primary one, else the primary one */
    if (wide_last) { for (i = n - 1; i >= 0; i--) if (wide3440[i]) return i; }
    else for (i = 0; i < n; i++) if (wide3440[i]) return i;
    for (i = 0; i < n; i++) if (!primary[i]) return i;
    return prim;
}
/* a monitor's name cut to 56 bytes at a UTF-8 character boundary, so "Name#k" fits bmx2.ini's 63 */
void monitor_cut_name(char *s) {
    size_t i = strlen(s);
    if (i <= 56) return;
    i = 56;
    while (i > 0 && ((unsigned char)s[i] & 0xc0) == 0x80) i--;   /* not inside a character */
    s[i] = 0;
}
/* the menu's name for monitor i of n: its own name, or "Name#k" when an earlier one has the same name */
void monitor_key(int n, const char *const *names, int i, char *out, size_t sz) {
    int k = 1;
    for (int j = 0; j < i && j < n; j++) if (!_stricmp(names[j], names[i])) k++;
    if (k == 1) snprintf(out, sz, "%s", names[i]); else snprintf(out, sz, "%s#%d", names[i], k);
}

static int as_bool(const char *v) { return !_stricmp(v, "1") || !_stricmp(v, "on") || !_stricmp(v, "true") || !_stricmp(v, "yes"); }

static void set(const char *k, char *v, int line) {
    if (!_stricmp(k, "scale")) {
        int n = atoi(v);
        if (!_stricmp(v, "match")) { g_cfg.scale_match = 1; g_cfg.scale = 0; }
        else if (n >= 1 && n <= 8) { g_cfg.scale = n; g_cfg.scale_match = 0; }
        else LOG("bmx2.ini line %d: scale must be 1 to 8 or match, not \"%s\"\n", line, v);
    }
    else if (!_stricmp(k, "window_size")) {
        int w, h;
        if (_stricmp(v, "auto") && sscanf(v, "%dx%d", &w, &h) == 2 && w >= 320 && h >= 240) { g_cfg.window_w = w; g_cfg.window_h = h; }
    }
    else if (!_stricmp(k, "videos")) g_cfg.videos_sharp = _stricmp(v, "original") != 0;   /* sharp | original */
    else if (!_stricmp(k, "fullscreen")) g_cfg.fullscreen = !strcmp(v, "2") || !_stricmp(v, "borderless") ? FULL_BORDERLESS : as_bool(v) ? FULL_ON : FULL_OFF;
    else if (!_stricmp(k, "aspect")) g_cfg.stretch = !_stricmp(v, "stretch");
    else if (!_stricmp(k, "log_level")) {   /* normal | verbose (main.c turns on the card, pad and frame logs) */
        if (!_stricmp(v, "verbose")) g_cfg.log_verbose = 1;
        else {
            g_cfg.log_verbose = 0;
            if (_stricmp(v, "normal")) LOG("bmx2.ini line %d: log_level \"%s\" read as normal (normal or verbose)\n", line, v);
        }
    }
    else if (!_stricmp(k, "monitor")) {   /* auto (or empty) | primary | part of a monitor's name (gs_gl.c) */
        if (!_stricmp(v, "auto")) g_cfg.monitor[0] = 0;
        else snprintf(g_cfg.monitor, sizeof g_cfg.monitor, "%s", v);
    }
    else if (!_stricmp(k, "filter")) {
        if (!_stricmp(v, "nearest")) g_cfg.filter = FILTER_NEAREST;
        else if (!_stricmp(v, "bilinear")) g_cfg.filter = FILTER_BILINEAR;
        else if (!_stricmp(v, "sharp")) g_cfg.filter = FILTER_SHARP;
        else g_cfg.filter = FILTER_SMOOTH;   /* smooth, and anything unknown as before */
    }
    else if (!_stricmp(k, "frame_limit")) g_cfg.frame_limit = as_bool(v);
    else if (!_stricmp(k, "vsync")) g_cfg.vsync = as_bool(v);
    else if (!_stricmp(k, "vsync_two_chip")) g_cfg.vsync_two_chip = as_bool(v);
    else if (!_stricmp(k, "volume")) { char e[32]; int n = atoi(v); if (n < 0) n = 0; if (n > 100) n = 100;   /* spu2.c reads SPU_VOLUME */
                                       if (!getenv("SPU_VOLUME")) { snprintf(e, sizeof e, "SPU_VOLUME=%d", n); _putenv(e); } }
    else if (!_stricmp(k, "gs_thread")) g_gs_thread_cfg = as_bool(v);
    else if (!_stricmp(k, "gamepad")) g_cfg.gamepad = as_bool(v);
    else if (!_stricmp(k, "widescreen")) g_cfg.widescreen = as_bool(v);
    else if (!_stricmp(k, "skip_intro")) {
        if (!_stricmp(v, "after_first")) g_cfg.skip_intro = SKIP_INTRO_AFTER_FIRST;
        else if (!_stricmp(v, "always") || as_bool(v)) g_cfg.skip_intro = SKIP_INTRO_ALWAYS;
        else {   /* never, and anything else, as the old on/off reading had it ("0 # a comment" stays off) */
            g_cfg.skip_intro = SKIP_INTRO_NEVER;
            if (_stricmp(v, "never") && _stricmp(v, "0") && _stricmp(v, "off") && _stricmp(v, "false") && _stricmp(v, "no"))
                LOG("bmx2.ini line %d: skip_intro \"%s\" read as never (after_first, always or never)\n", line, v);
        }
    }
    else if (!_stricmp(k, "intro_seen")) g_cfg.intro_seen = as_bool(v);
    else if (!_stricmp(k, "rumble")) g_cfg.rumble = as_bool(v);
    else if (!_stricmp(k, "audio_latency")) {   /* low | normal | high */
        g_cfg.audio_latency = !_stricmp(v, "low") ? 0 : !_stricmp(v, "high") ? 2 : 1;
        if (_stricmp(v, "low") && _stricmp(v, "normal") && _stricmp(v, "high"))
            LOG("bmx2.ini line %d: audio_latency \"%s\" read as normal (low, normal or high)\n", line, v);
    }
    else if (!_stricmp(k, "deadzone")) {   /* default | 0..50 (percent of a stick's travel ignored around the centre) */
        char *end; long d = strtol(v, &end, 10);
        if (!_stricmp(v, "default") || !_stricmp(v, "auto")) g_cfg.deadzone = -1;
        else if (end != v && (!*end || (*end == '%' && !end[1])) && d >= 0) {   /* "30" or "30%" */
            g_cfg.deadzone = d > 50 ? 50 : (int)d;
            if (d > 50) LOG("bmx2.ini line %d: deadzone \"%s\" read as 50 (the highest)\n", line, v);
        }
        else { g_cfg.deadzone = -1; LOG("bmx2.ini line %d: deadzone \"%s\" read as default (default or 0 to 50)\n", line, v); }
    }
    else if (!_stricmp(k, "pad1")) { g_cfg.pad1 = _stricmp(v, "keyboard") != 0; pad1_given = 1; }
    else if (!_stricmp(k, "pad2")) {
        g_cfg.pad2 = !(!_stricmp(v, "off") || !_stricmp(v, "0"));
        /* before pad1 (v1.0.1): gamepad2 = the second pad, gamepad1 = the first pad and player 1 the keyboard */
        pad2_old = !_stricmp(v, "gamepad1") || !_stricmp(v, "gamepad2");
        pad2_old_first = !_stricmp(v, "gamepad1");
    }
    /* debug switches the runtime reads from the environment (once, lazily) */
    else if (!_stricmp(k, "async_tex_sync")) { if (as_bool(v)) _putenv("GS_ASYNC_TEX_SYNC=1"); }
    else if (!_stricmp(k, "exact_gs_sync")) {}   /* old key: exact is the default now */
    else if (!_stricmp(k, "vu_mode")) {
        if (!_stricmp(v, "interpreter")) _putenv("VU_INTERP=1");
        else if (!_stricmp(v, "check")) _putenv("VU_CHECK=1");
    }
    else if (!_strnicmp(k, "pad_", 4)) {
        for (int b = 0; b < CFG_NKEYS; b++) {
            if (_stricmp(k + 4, key_setting[b] + 4)) continue;
            int s[2] = { PS_NONE, PS_NONE }, n = 0;
            for (char *p = strtok(v, ","); p && n < 2; p = strtok(NULL, ",")) {
                int c = parse_source(trim(p));
                if (c < 0) { LOG("bmx2.ini line %d: unknown gamepad input \"%s\" for %s (use a b x y lb rb lt rt back start ls rs dpad_up ... lstick_up ... rstick_right none)\n", line, trim(p), k); return; }
                s[n++] = c;
            }
            g_cfg.padmap[b][0] = s[0]; g_cfg.padmap[b][1] = s[1];
            return;
        }
        LOG("bmx2.ini line %d: unknown setting %s\n", line, k);
    }
    else {
        for (int b = 0; b < CFG_NKEYS; b++) {
            if (_stricmp(k, key_setting[b])) continue;
            int vk[2] = { 0, 0 }, n = 0;
            for (char *p = strtok(v, ","); p && n < 2; p = strtok(NULL, ",")) {
                int c = parse_key(trim(p));
                if (c < 0) { LOG("bmx2.ini line %d: unknown key \"%s\" for %s\n", line, trim(p), k); return; }
                if (!c && !_strnicmp(trim(p), "wheel", 5)) LOG("bmx2.ini line %d: the mouse wheel cannot be a pad button yet (%s)\n", line, k);
                vk[n++] = c;
            }
            g_cfg.keys[b][0] = vk[0]; g_cfg.keys[b][1] = vk[1];
            return;
        }
    }
}

static char loaded_path[MAX_PATH];   /* config_save writes back here; empty = no file was read */

void config_load(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    snprintf(loaded_path, sizeof loaded_path, "%s", path);
    char buf[512];
    int line = 0;
    while (fgets(buf, sizeof buf, f)) {
        line++;
        char *s = trim(buf);
        if (!*s || *s == '#' || *s == ';') continue;
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        set(trim(s), trim(eq + 1), line);
    }
    fclose(f);
    LOG("config: read %s\n", log_name(path));
    /* old pad settings to the Player 1 / Player 2 pair, written back so RecompLauncher shows them:
       pad2 = gamepad1 -> pad1 = keyboard, pad2 = gamepad; gamepad = 0 -> both keyboard/off */
    if (pad2_old || !g_cfg.gamepad) {
        if (pad2_old_first && !pad1_given) g_cfg.pad1 = 0;
        if (!g_cfg.gamepad) { g_cfg.pad1 = 0; g_cfg.pad2 = 0; g_cfg.gamepad = 1; }
        const char *keys[] = { "pad1", "pad2", "gamepad" };
        const char *vals[] = { g_cfg.pad1 ? "gamepad1" : "keyboard", g_cfg.pad2 ? "gamepad" : "off", "1" };
        LOG("config: old pad settings moved to pad1 = %s, pad2 = %s\n", vals[0], vals[1]);
        config_save(keys, vals, 3);
    }
}

/* The in-game menu (menu.c) changed these settings: write them into bmx2.ini.
 * The whole file is read; each `key = value` line of a changed key is replaced
 * in place (comments, order, line endings and the other settings stay), a key
 * the file lacks is added at the end. The new text goes to bmx2.ini.new, which
 * then replaces the file; on any error the file is left as it was. Only if a
 * bmx2.ini was read at start-up: development runs without one keep it so. */
int config_save(const char *const *keys, const char *const *vals, int nkeys) {
    if (nkeys <= 0) return 0;
    if (!loaded_path[0]) { LOG("config: no bmx2.ini was read, menu changes are not saved\n"); return 0; }
    FILE *f = fopen(loaded_path, "rb");
    if (!f) { LOG("config: cannot read %s, menu changes are not saved\n", log_name(loaded_path)); return 0; }
    fseek(f, 0, SEEK_END); long size = ftell(f); fseek(f, 0, SEEK_SET);
    char *text = size >= 0 && size < (16 << 20) ? malloc((size_t)size + 1) : NULL;
    size_t got = text ? fread(text, 1, (size_t)size, f) : 0;
    fclose(f);
    if (!text || got != (size_t)size) { free(text); LOG("config: cannot read %s, menu changes are not saved\n", log_name(loaded_path)); return 0; }
    text[size] = 0;
    if (memchr(text, 0, (size_t)size)) {    /* UTF-16 or binary: the line walk below would cut it short */
        free(text); LOG("config: %s is not plain text, menu changes are not saved\n", log_name(loaded_path)); return 0;
    }
    char tmp[MAX_PATH + 8]; snprintf(tmp, sizeof tmp, "%s.new", loaded_path);
    FILE *o = fopen(tmp, "wb");
    if (!o) { free(text); LOG("config: cannot write %s\n", log_name(tmp)); return 0; }
    int done[128] = { 0 };
    const char *eol = strstr(text, "\r\n") ? "\r\n" : "\n";
    for (char *line = text; *line; ) {
        char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line) + 1 : strlen(line);
        /* the key of this line: text before '=' with blanks trimmed, if not a comment */
        const char *p = line; while (*p == ' ' || *p == '\t') p++;
        int hit = -1;
        if (*p != '#' && *p != ';') {
            const char *eq = memchr(p, '=', len - (size_t)(p - line));
            if (eq) {
                const char *ke = eq; while (ke > p && (ke[-1] == ' ' || ke[-1] == '\t')) ke--;
                for (int i = 0; i < nkeys && i < 128; i++)
                    if (strlen(keys[i]) == (size_t)(ke - p) && !_strnicmp(p, keys[i], (size_t)(ke - p))) hit = i;
            }
        }
        if (hit >= 0) { fprintf(o, "%s = %s%s", keys[hit], vals[hit], end ? eol : ""); done[hit] = 1; }
        else fwrite(line, 1, len, o);
        line += len;
    }
    int last_nl = size == 0 || text[size - 1] == '\n';
    for (int i = 0; i < nkeys && i < 128; i++)
        if (!done[i]) { fprintf(o, "%s%s = %s%s", last_nl ? "" : eol, keys[i], vals[i], eol); last_nl = 1; }
    free(text);
    int ok = fflush(o) == 0 && !ferror(o);
#ifdef _WIN32
    if (ok) ok = FlushFileBuffers((HANDLE)_get_osfhandle(_fileno(o))) != 0;   /* on disk before it replaces the old file */
    ok = fclose(o) == 0 && ok;
    if (ok) ok = MoveFileExA(tmp, loaded_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    if (!ok) DeleteFileA(tmp);
#else
    if (ok) ok = fsync(fileno(o)) == 0;                    /* on disk before it replaces the old file */
    ok = fclose(o) == 0 && ok;
    if (ok) ok = rename(tmp, loaded_path) == 0;            /* replaces it in one step */
    if (!ok) remove(tmp);
#endif
    LOG(ok ? "config: menu settings written to %s\n" : "config: could not write %s, it is unchanged\n", log_name(loaded_path));
    return ok;
}
