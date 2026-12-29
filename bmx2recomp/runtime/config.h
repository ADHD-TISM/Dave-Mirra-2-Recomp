/* bmx2.ini: the settings the launcher edits. Read once at start-up from the
 * current directory (the game folder). Without the file everything keeps the
 * built-in defaults, so development runs from ../disc behave as before. */
#pragma once

enum { CFG_UP, CFG_DOWN, CFG_LEFT, CFG_RIGHT, CFG_START, CFG_SELECT, CFG_CROSS, CFG_CIRCLE,
       CFG_SQUARE, CFG_TRIANGLE, CFG_L1, CFG_R1, CFG_L2, CFG_R2, CFG_L3, CFG_R3,
       CFG_LS_UP, CFG_LS_DOWN, CFG_LS_LEFT, CFG_LS_RIGHT,
       CFG_RS_UP, CFG_RS_DOWN, CFG_RS_LEFT, CFG_RS_RIGHT, CFG_NKEYS };
/* bmx2.ini filter = nearest | smooth (area filter, the default) | bilinear | sharp (sharp bilinear) */
enum { FILTER_NEAREST, FILTER_SMOOTH, FILTER_BILINEAR, FILTER_SHARP, FILTER_N };
/* bmx2.ini skip_intro = after_first (the default) | always (or 1) | never (or 0) */
enum { SKIP_INTRO_NEVER, SKIP_INTRO_ALWAYS, SKIP_INTRO_AFTER_FIRST };
/* bmx2.ini fullscreen = 0 (a window) | 1 (fullscreen) | 2 (borderless), in the menu's order. On Windows borderless
   is one row taller than the monitor, so a driver does not take it for exclusive fullscreen; with SDL it is
   SDL's desktop fullscreen and Fullscreen is the real exclusive mode */
enum { FULL_OFF, FULL_ON, FULL_BORDERLESS, FULL_N };

typedef struct {
    int scale;              /* internal resolution 1..8 (0 = leave the command line's) */
    int scale_match;        /* scale = match: the internal resolution follows the picture's size on screen */
    int window_w, window_h; /* client size; 0 = default */
    int fullscreen;         /* FULL_*: how the window covers its monitor at the start */
    int skip_intro;         /* SKIP_INTRO_*: when to press Start for the player during the boot movies */
    int intro_seen;         /* bmx2.ini intro_seen = 1: the boot movies played once (after_first then skips them) */
    int widescreen;         /* 1 = 16:9: wider 3D view (camera hook in main.c) and a 16:9 picture */
    int stretch;            /* 1 = fill the window instead of 4:3 */
    char monitor[64];       /* bmx2.ini monitor: "" = auto (the old rule), "primary", or part of a monitor's name */
    int log_verbose;        /* bmx2.ini log_level: 0 normal, 1 verbose (memory card, pads, frame timing) */
    int filter;             /* present filter: FILTER_* below */
    int frame_limit;        /* 0 = run as fast as possible */
    int vsync;              /* 1 = present in step with the display's refresh, 60 Hz or more (gs_gl.c choose_vsync) */
    int vsync_two_chip;     /* 1 = keep vsync when another graphics chip drives the monitor (no tearing, uneven frames) */
    int gamepad;            /* 0 = ignore gamepads (old key: config_load moves it to pad1/pad2 = keyboard/off) */
    int rumble;             /* 1 = gamepad vibration when the game asks for it */
    int deadzone;           /* stick deadzone in percent (0-50), or -1: the default (XInput's: left 24%, right 27%) */
    int audio_latency;      /* sound output buffering: 0 low, 1 normal, 2 high (spu2.c; read at start) */
    int pad1;               /* player 1 (port 1): 1 a gamepad and the keyboard, 0 the keyboard alone */
    int pad2;               /* player 2 (port 2): 0 off, 1 the next gamepad (the first one when player 1 is the keyboard) */
    int keys[CFG_NKEYS][2]; /* virtual-key codes, 0 = none */
} bmx2_cfg;

extern bmx2_cfg g_cfg;
void config_load(const char *path);
