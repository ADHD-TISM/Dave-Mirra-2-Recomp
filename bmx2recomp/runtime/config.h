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
    int videos_sharp;       /* bmx2.ini videos = sharp (1, the default) | original: movies cleaned and enlarged (film.c) */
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
    int padmap[CFG_NKEYS][2]; /* PS_ inputs per PS2 control, PS_NONE = none */
} bmx2_cfg;

/* gamepad inputs (XInput layout) a PS2 control can be bound to: bmx2.ini pad_<control> = <input>[,<input>],
   e.g. pad_cross = a,rt (pad_up ... pad_rstick_right: the key_ names with pad_) */
enum { PS_NONE, PS_A, PS_B, PS_X, PS_Y, PS_LB, PS_RB, PS_LT, PS_RT, PS_BACK, PS_START, PS_LS, PS_RS,
       PS_DUP, PS_DDOWN, PS_DLEFT, PS_DRIGHT, PS_LSU, PS_LSD, PS_LSL, PS_LSR, PS_RSU, PS_RSD, PS_RSL, PS_RSR, PS_N };
const char *cfg_source_name(int s);     /* ini name: "a", "lt", "lstick_up", "none" */
const char *cfg_source_label(int s);    /* menu text: "Cross", "L2", "Left stick up" */
const char *cfg_control_label(int b);   /* a PS2 control: "Cross", "Left stick up" */
const char *cfg_action_label(int b);    /* remap pages: what the control does in the game, "Trick" */
const char *cfg_pad_key(int b);         /* "pad_cross" */
void cfg_pad_defaults(void);
int cfg_pad_is_default(void);           /* 1: the gamepad layout is the built-in one */
void cfg_pad_value(int b, char *out, int n);   /* the ini value of control b's gamepad inputs */
const char *cfg_key_setting(int b);     /* "key_cross" */
void cfg_key_defaults(void);
void cfg_key_value(int b, int label, char *out, int n);   /* control b's keys: label 0 for bmx2.ini, 1 for the menu */
int cfg_key_held(void);                 /* the first key or mouse button with a name held now, 0 = none */
int cfg_arrow_free(int vk);             /* 1: no control uses this arrow key */

extern bmx2_cfg g_cfg;
void config_load(const char *path);
