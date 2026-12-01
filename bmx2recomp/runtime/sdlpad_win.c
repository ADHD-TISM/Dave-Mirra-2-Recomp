/* Windows gamepads through SDL2.dll, read in XInput's layout like plat_sdl.c does
 * on Linux, so PlayStation 4/5, Switch Pro and DirectInput pads work as well as
 * Xbox ones. SDL2.dll (the official release, zlib licence) is loaded at run time
 * from the exe's folder; the setup step puts it there. Without it pad.c uses
 * XInput itself. Only SDL's game controller part is used: no SDL window, no
 * event pump (SDL_PumpEvents would dispatch the game window's messages):
 * SDL_GameControllerUpdate reads the pads and finds new ones, SDL_PeepEvents
 * takes the connect/disconnect events, and the rest of the queue is flushed.
 * The SDL2 ABI used here (functions, enums, the controller device event) has
 * not changed within SDL 2.x. See NOTES.md "Gamepads through SDL on Windows". */
#ifdef _WIN32
#include "rt.h"
#include "plat.h"
#include <stdio.h>
#include <string.h>

typedef struct { unsigned char major, minor, patch; } sdl_version;
typedef union { unsigned int type; struct { unsigned int type, timestamp; int which; } cdevice; unsigned char pad[64]; } sdl_event;
enum { SDL_INIT_GAMECONTROLLER = 0x2000, SDL_GETEVENT = 2,
       SDL_CONTROLLERDEVICEADDED = 0x653, SDL_CONTROLLERDEVICEREMOVED = 0x654, SDL_CONTROLLERDEVICEREMAPPED = 0x655 };
enum { B_A, B_B, B_X, B_Y, B_BACK, B_GUIDE, B_START, B_LSTICK, B_RSTICK, B_LSHOULDER, B_RSHOULDER,
       B_DUP, B_DDOWN, B_DLEFT, B_DRIGHT };
enum { AX_LX, AX_LY, AX_RX, AX_RY, AX_LT, AX_RT };

static struct {
    void (*GetVersion)(sdl_version *);
    int (*SetHint)(const char *, const char *);
    int (*Init)(unsigned);
    const char *(*GetError)(void);
    void (*GameControllerUpdate)(void);
    int (*PeepEvents)(sdl_event *, int, int, unsigned, unsigned);
    void (*FlushEvents)(unsigned, unsigned);
    int (*NumJoysticks)(void);
    int (*IsGameController)(int);
    void *(*GameControllerOpen)(int);
    void (*GameControllerClose)(void *);
    void *(*GameControllerGetJoystick)(void *);
    int (*JoystickInstanceID)(void *);
    int (*GameControllerGetAttached)(void *);
    unsigned char (*GameControllerGetButton)(void *, int);
    short (*GameControllerGetAxis)(void *, int);
    int (*GameControllerRumble)(void *, unsigned short, unsigned short, unsigned);
    const char *(*GameControllerName)(void *);
} S;
static int sdl_on;
static void *slot[4];
static int slot_id[4];

static void add_pad(int device) {
    if (!S.IsGameController(device)) return;
    int k = 0; while (k < 4 && slot[k]) k++;
    if (k == 4) return;
    void *c = S.GameControllerOpen(device);
    if (!c) return;
    int id = S.JoystickInstanceID(S.GameControllerGetJoystick(c));
    for (int i = 0; i < 4; i++) if (slot[i] && slot_id[i] == id) { S.GameControllerClose(c); return; }   /* already open */
    slot[k] = c; slot_id[k] = id;
    const char *n = S.GameControllerName(c);
    LOG("pad: SDL: %s is gamepad %d\n", n ? n : "a controller", k + 1);
}

int plat_sdlpad_open(char *why, int n) {
    char path[MAX_PATH];
    DWORD len = GetModuleFileNameA(NULL, path, sizeof path);
    char *sl = len && len < sizeof path ? strrchr(path, '\\') : NULL;
    if (!sl || (size_t)(sl + 1 - path) + sizeof "SDL2.dll" > sizeof path) { snprintf(why, n, "exe path unknown"); return 0; }
    strcpy(sl + 1, "SDL2.dll");
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) { snprintf(why, n, "no SDL2.dll next to the game"); return 0; }
    /* the full path: never a SDL2.dll found on the search path */
    HMODULE m = LoadLibraryExA(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!m) { snprintf(why, n, "SDL2.dll did not load (error %lu)", (unsigned long)GetLastError()); return 0; }
#define F(name) if (!(*(FARPROC *)&S.name = GetProcAddress(m, "SDL_" #name))) { snprintf(why, n, "SDL2.dll has no SDL_" #name); return 0; }
    F(GetVersion) F(SetHint) F(Init) F(GetError) F(GameControllerUpdate) F(PeepEvents) F(FlushEvents) F(NumJoysticks)
    F(IsGameController) F(GameControllerOpen) F(GameControllerClose) F(GameControllerGetJoystick) F(JoystickInstanceID)
    F(GameControllerGetAttached) F(GameControllerGetButton) F(GameControllerGetAxis) F(GameControllerRumble) F(GameControllerName)
#undef F
    sdl_version v; S.GetVersion(&v);
    if (v.major != 2) { snprintf(why, n, "SDL2.dll is version %u.%u.%u, not 2.x", v.major, v.minor, v.patch); return 0; }
    S.SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");   /* the window is not SDL's: read pads always, as XInput does */
    S.SetHint("SDL_JOYSTICK_THREAD", "1");                    /* raw input devices on SDL's own thread (no message pump here) */
    if (S.Init(SDL_INIT_GAMECONTROLLER) != 0) { snprintf(why, n, "SDL_Init failed: %s", S.GetError()); return 0; }
    sdl_on = 1;
    for (int d = 0, nd = S.NumJoysticks(); d < nd; d++) add_pad(d);
    S.FlushEvents(0, 0xffff);   /* the connect events for those pads */
    snprintf(why, n, "SDL %u.%u.%u", v.major, v.minor, v.patch);
    return 1;
}

void plat_sdlpad_pump(void) {
    if (!sdl_on) return;
    S.GameControllerUpdate();
    sdl_event e[16]; int got;
    while ((got = S.PeepEvents(e, 16, SDL_GETEVENT, SDL_CONTROLLERDEVICEADDED, SDL_CONTROLLERDEVICEREMOVED)) > 0)
        for (int i = 0; i < got; i++) {
            if (e[i].type == SDL_CONTROLLERDEVICEADDED) add_pad(e[i].cdevice.which);
            else for (int k = 0; k < 4; k++)
                if (slot[k] && slot_id[k] == e[i].cdevice.which) {
                    LOG("pad: SDL: gamepad %d disconnected\n", k + 1);
                    S.GameControllerClose(slot[k]); slot[k] = NULL;
                }
        }
    S.FlushEvents(0, 0xffff);   /* button/axis events and the rest: the pads are read directly */
}

DWORD plat_xinput_get(DWORD idx, plat_xi_state *s) {
    if (idx > 3 || !slot[idx] || !S.GameControllerGetAttached(slot[idx])) return 1167;   /* ERROR_DEVICE_NOT_CONNECTED */
    void *c = slot[idx];
    static const struct { int b; WORD xb; } map[] = {
        { B_DUP, 0x0001 }, { B_DDOWN, 0x0002 }, { B_DLEFT, 0x0004 }, { B_DRIGHT, 0x0008 },
        { B_START, 0x0010 }, { B_BACK, 0x0020 }, { B_LSTICK, 0x0040 }, { B_RSTICK, 0x0080 },
        { B_LSHOULDER, 0x0100 }, { B_RSHOULDER, 0x0200 },
        { B_A, 0x1000 }, { B_B, 0x2000 }, { B_X, 0x4000 }, { B_Y, 0x8000 },
    };
    memset(s, 0, sizeof *s);
    for (unsigned k = 0; k < sizeof map / sizeof map[0]; k++)
        if (S.GameControllerGetButton(c, map[k].b)) s->g.buttons |= map[k].xb;
    /* triggers 0..32767 -> 0..255; sticks as XInput: y up is positive */
    s->g.lt = (BYTE)(S.GameControllerGetAxis(c, AX_LT) >> 7);
    s->g.rt = (BYTE)(S.GameControllerGetAxis(c, AX_RT) >> 7);
    s->g.lx = S.GameControllerGetAxis(c, AX_LX);
    s->g.ly = (SHORT)(-1 - S.GameControllerGetAxis(c, AX_LY));
    s->g.rx = S.GameControllerGetAxis(c, AX_RX);
    s->g.ry = (SHORT)(-1 - S.GameControllerGetAxis(c, AX_RY));
    return 0;
}

DWORD plat_xinput_set(DWORD idx, plat_xi_vibration *v) {
    if (idx > 3 || !slot[idx]) return 1167;
    /* XInput motors run until the next value; SDL caps a rumble at about 65 s */
    S.GameControllerRumble(slot[idx], v->left, v->right, v->left || v->right ? 0xffffffffu : 0);
    return 0;
}
#endif
