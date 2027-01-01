/* Pad: the IOP side of padman (sid 0x80000100/0x80000101), high-level.
 *
 * The game runs its own EE libpad ("xpad" flavour, libpad 2200). padPortOpen
 * hands the IOP a 256-byte area: two 128-byte frames that padman DMAs into
 * every vblank, the EE picking the one with the larger frame counter (+0x58).
 * Layout as read by the game's libpad (fn 1d92a8 getDmaStr, 1d9358 padRead,
 * 1d93d8 padGetState, 1d9578 padInfoAct, 1d9698 padInfoComb, 1d97b8
 * padInfoMode):
 *   +0x00 data[32]   (0 = ok, mode id, buttons active low, sticks, pressure)
 *   +0x30 act info, 4 bytes per actuator; +0x40 comb info, 4 bytes each
 *   +0x50 u16 modeTable[4]   +0x58 frame   +0x60 length
 *   +0x64 modeConfig  +0x65 modeCurId  +0x68 nrOfModes  +0x69 modeCurOffs
 *   +0x6a nrOfActuators  +0x6b numActComb  +0x6e lock
 *   +0x70 state (6 stable, 0 disconnected)  +0x71 reqState (0 done, 2 busy)
 *   +0x72 currentTask (1 = info ready)
 *
 * Port 0 slot 0 (player 1) is a DualShock 2 fed from the keyboard (window
 * focused) and a gamepad (bmx2.ini pad1 = gamepad1, the default; pad1 =
 * keyboard: the keyboard alone); port 1 slot 0 (player 2) the next gamepad
 * (pad2 = gamepad, the default: the first one when player 1 is the keyboard),
 * or none (pad2 = off). Each player keeps
 * its pad while it is connected; a player without one takes the lowest free
 * XInput slot with a pad (not always slot 0), player 1 first, and both are
 * picked again when those settings change (scan_pads). Player 2 reads as
 * plugged in only while that controller is connected. Multitap slots 1-3 read
 * as disconnected. The log always says which XInput DLL was loaded, each slot
 * a pad appears in or leaves, and which slot each player uses.
 *
 * PAD_SCRIPT (player 1) and PAD2_SCRIPT (player 2, which then reads as
 * plugged in) = "frame:buttons[,frame:buttons...]" press buttons from a frame
 * on (until the next entry), for headless runs. Buttons are names joined by
 * '+': start select up down left right x square circle triangle l1 r1 l2 r2
 * l3 r3, or '-' for none. Example: PAD_SCRIPT=3700:start,3706:-,3900:x,3906:-
 */
#include "rt.h"
#include "config.h"
#include "iop.h"
#include "plat.h"
#include <stdlib.h>
#include <string.h>

/* button bits of the 16-bit word (data[2] low byte, data[3] high byte), active low */
enum {
    B_SELECT = 1 << 0, B_L3 = 1 << 1, B_R3 = 1 << 2, B_START = 1 << 3,
    B_UP = 1 << 4, B_RIGHT = 1 << 5, B_DOWN = 1 << 6, B_LEFT = 1 << 7,
    B_L2 = 1 << 8, B_R2 = 1 << 9, B_L1 = 1 << 10, B_R1 = 1 << 11,
    B_TRIANGLE = 1 << 12, B_CIRCLE = 1 << 13, B_CROSS = 1 << 14, B_SQUARE = 1 << 15,
};

int g_log_pad;
static u32 area[2][4];          /* EE address per port/slot, 0 = not open */
static u32 frame_no[2][4];
static int pressure_mode[2], analog[2] = { 1, 1 }, mode_lock[2];
/* vibration: padSetActDirect (EE fn 1d99a8) SIF-DMAs a 32-byte block
   {counter, 1, 6, data[6]} into one half (counter & 1) of a 64-byte IOP buffer
   whose address padman returns from open (+20); padSetActAlign (cmd 8) maps
   data bytes to actuators 0 (small motor, on/off) and 1 (large motor, 0-255). */
static u32 act_buf[2];                  /* IOP address per port (slot 0), 0 = none */
static u8 act_align[2][6] = { { 0, 1, 0xff, 0xff, 0xff, 0xff }, { 0, 1, 0xff, 0xff, 0xff, 0xff } };

/* ---- host input ------------------------------------------------------------ */
/* XInput's layout: XInput itself, or SDL game controllers read in it (plat.h) */
typedef plat_xi_state xi_state;
typedef plat_xi_vibration xi_vibration;                 /* left = low-frequency (large) motor */
static DWORD (WINAPI *xi_get)(DWORD, xi_state *);
static DWORD (WINAPI *xi_set)(DWORD, xi_vibration *);
static int xi_tried;
static void xi_load(void);

/* XInputGetState on an empty slot is slow (it looks for the device each call):
   a slot that was empty is tried again only about once a second (see xi_read) */
static u16 rumble_now[4];               /* last motor values sent per XInput slot: large << 8 | small */
#define RUMBLE_UNKNOWN 0xffff           /* not delivered: the game never makes it (small is 0/1) */
static int xi_present[4];               /* the slot's last reads found a pad */
static DWORD last_active[4];   /* GetTickCount when the slot's pad last had a button down or a stick or
                                  trigger moved: real time, as g_frame stands still while the game is paused */
static int active_seen[4];     /* last_active holds a time (a tick can be 0, so no marker value) */
static void slot_seen(DWORD idx, int present) {   /* always logged: player reports need it */
    if (xi_present[idx] == present) return;
    xi_present[idx] = present;
    if (present) active_seen[idx] = 0;   /* a pad (maybe another one) in this slot: not used yet */
    LOG("pad: gamepad slot %lu: pad %s at frame %llu\n", (unsigned long)idx, present ? "connected" : "gone", (unsigned long long)g_frame);
}
/* sdlpad_win.c / plat_sdl.c: SDL opened a pad in slot k. A pad that took a removed pad's slot within one
   read (no empty read between, so slot_seen saw no change) must not inherit that pad's last use */
static unsigned char claimed[4], was_up[4], settle[4];   /* pad_menu_buttons: free slots that claimed a player */
static int menu_claim[2] = { -1, -1 };   /* a slot whose pad claimed this missing player in the paused menu: taken at Resume */
void pad_slot_new(int k) {   /* also no claim from the pad that was there: the new one claims with its own press */
    if (k < 0 || k > 3) return;
    active_seen[k] = 0;
    if (claimed[k]) for (int p = 0; p < 2; p++) if (menu_claim[p] == k) menu_claim[p] = -1;
    claimed[k] = was_up[k] = settle[k] = 0;
}
/* PAD_UNPLUG_TEST=<frame>[,<frame>] (tests, as PAD_SCRIPT; read once): instead of the real pads, slot 0
   holds a resting pad until the first frame and again from the second, and slots 1-3 are empty */
static int ut_on = -1; static u64 ut_gone, ut_back;
static DWORD pad_get(DWORD idx, xi_state *x) {
    if (ut_on < 0) {
        const char *e = getenv("PAD_UNPLUG_TEST"); char *p = NULL;
        ut_on = e && *e >= '0' && *e <= '9';
        if (ut_on) {
            ut_gone = strtoull(e, &p, 10); ut_back = *p == ',' ? strtoull(p + 1, NULL, 10) : 0;
            LOG("pad: PAD_UNPLUG_TEST: a test pad in slot 0, gone at frame %llu, back at %llu\n",
                (unsigned long long)ut_gone, (unsigned long long)ut_back);
        }
    }
    if (!ut_on) return xi_get(idx, x);
    if (idx != 0 || (g_frame >= ut_gone && (!ut_back || g_frame < ut_back))) return 1167;   /* not connected */
    memset(x, 0, sizeof *x);
    return 0;
}
static u64 retry_at[4]; static int misses[4];
/* stick deadzones (of 32767): XInput's own by default (left 7849, right 8689), else bmx2.ini deadzone
   percent for both, never under 256 (a resting stick's noise must not override the keyboard's stick keys) */
static int dz_left(void) { int d = g_cfg.deadzone * 32767 / 100; return g_cfg.deadzone < 0 ? 7849 : d < 256 ? 256 : d; }
static int dz_right(void) { return g_cfg.deadzone < 0 ? 8689 : dz_left(); }
static int pad_active(const xi_state *x) {
    int dl = dz_left(), dr = dz_right();   /* the same as the game sees: a drifting stick inside it is idle */
    return x->g.buttons || x->g.lt > 30 || x->g.rt > 30 || abs(x->g.lx) > dl || abs(x->g.ly) > dl ||
           abs(x->g.rx) > dr || abs(x->g.ry) > dr;
}
/* menu.c, when the menu closes: the game's frames did not advance while it was open, so a slot that
   went empty before it would wait out its retry delay after Resume; read every slot again now */
static int latch_new;   /* set when the menu closes: pad_vsync holds back what is still held */
void pad_menu_closed(void) { latch_new = 1; for (int i = 0; i < 4; i++) { retry_at[i] = 0; claimed[i] = was_up[i] = settle[i] = 0; } }   /* misses kept: an empty slot
                                                                               is read once, not 3 times on one frame */
static int xi_read(DWORD idx, xi_state *x) {
    if (!xi_tried) xi_load();
    if (!xi_get || idx > 3 || g_frame < retry_at[idx]) return 0;
    if (pad_get(idx, x) == 0) {
        misses[idx] = 0; slot_seen(idx, 1);
        if (pad_active(x) || ut_on > 0) { last_active[idx] = GetTickCount(); active_seen[idx] = 1; }   /* the test pad counts as in use */
        return 1;
    }    /* a connected pad that misses one read (a wireless blip) is retried next frame;
       only after 3 misses in a row is the slot treated as empty. Empty slots are
       tried again every 0.75-1.5 s (45 + 15 * slot frames), so the slow empty-slot
       reads seldom fall on one frame. */
    if (++misses[idx] >= 3) {
        retry_at[idx] = g_frame + 45 + 15 * idx;
        rumble_now[idx] = RUMBLE_UNKNOWN;   /* resend vibration on replug */
        slot_seen(idx, 0);
    }
    return 0;
}

/* the first XInput slot that has a pad and is not `skip`, or -1. Windows does not
   always put a pad in slot 0 (slot 0 can be empty with the pad in a later slot); a
   device that is in slot 0 (an idle wheel, a virtual copy of a pad) is still taken
   first. */
static int first_pad(int skip) {
    for (int s = 0; s < 4; s++) if (xi_present[s] && s != skip) return s;
    return -1;
}

static void xi_load(void) {
    xi_tried = 1;
    const char *from = "none";
#ifdef _WIN32
    /* SDL3.dll next to the exe first (every kind of pad), else XInput (Xbox-style pads only) */
    static char sdl_why[128];
    if (plat_sdlpad_open(sdl_why, sizeof sdl_why)) {   /* also with gamepad = 0: the menu can still read a pad */
        /* cdecl functions in WINAPI pointers: the same convention on x86-64, the only target */
        xi_get = (DWORD (WINAPI *)(DWORD, xi_state *))plat_xinput_get;
        xi_set = (DWORD (WINAPI *)(DWORD, xi_vibration *))plat_xinput_set;
        from = sdl_why;
    } else LOG("pad: SDL not used (%s): Xbox-style (XInput) pads only\n", sdl_why);
    const char *dlls[] = { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" };
    for (int i = 0; i < 3 && !xi_get; i++) {
        HMODULE m = LoadLibraryA(dlls[i]);
        if (m) {
            xi_get = (DWORD (WINAPI *)(DWORD, xi_state *))(void *)GetProcAddress(m, "XInputGetState");
            xi_set = (DWORD (WINAPI *)(DWORD, xi_vibration *))(void *)GetProcAddress(m, "XInputSetState");
            if (xi_get) from = dlls[i];
        }
    }
#else
#ifdef __ANDROID__
    xi_get = plat_xinput_get; xi_set = plat_xinput_set; from = "the app (gamepads, slot 0 the touch buttons while no pad is there)";
#else
    xi_get = plat_xinput_get; xi_set = plat_xinput_set; from = "SDL game controllers";
#endif
#endif
    LOG("pad: gamepads %s (bmx2.ini pad1 = %s, pad2 = %s), read through %s%s\n",
        g_cfg.gamepad ? "on" : "off", g_cfg.pad1 ? "gamepad1" : "keyboard", g_cfg.pad2 ? "gamepad" : "off",
        from, xi_get ? "" : ": no XInput, gamepads cannot work");
}

/* the XInput slot that is this player's pad, or -1 (set by scan_pads) */
static int cur_slot[2] = { -1, -1 };
static int player_slot(int port) { return g_cfg.gamepad ? cur_slot[port] : -1; }

/* once per vblank: read every slot, then give each player a pad. A player keeps its
   pad while that slot has one (a second pad never takes over a pad in use); a player
   without one takes the first free slot with a pad: player 1 first, then player 2
   (pad1 = gamepad1), then player 2 (pad2 = gamepad). Logged when it changes. */
static xi_state xs[4]; static int xs_ok[4];
static void scan_pads(void) {
    if (!xi_tried) xi_load();
#ifdef _WIN32
    plat_sdlpad_pump();   /* SDL3.dll: read the pads, take connects and disconnects (no-op without it) */
#endif
    for (DWORD s = 0; s < 4; s++) xs_ok[s] = g_cfg.gamepad && xi_read(s, &xs[s]);
    int want[2] = { g_cfg.gamepad && g_cfg.pad1, g_cfg.gamepad && g_cfg.pad2 };
    {   /* the player 1 or player 2 setting changed (in-game menu): pick both pads again,
           so e.g. Player 1 Keyboard -> Gamepad 1 gives the only pad back to player 1 */
        static int cfg_was = -1; int cfg = g_cfg.gamepad * 4 + g_cfg.pad1 * 2 + g_cfg.pad2;
        if (cfg != cfg_was) { cfg_was = cfg; cur_slot[0] = cur_slot[1] = -1; }
    }
    for (int p = 0; p < 2; p++) {
        if (!want[p]) cur_slot[p] = menu_claim[p] = -1;   /* no pad wanted: a claim from the menu does not stay */
        else if (cur_slot[p] < 0 || !xi_present[cur_slot[p]]) cur_slot[p] = -1;
    }
    static int lost[2] = { -1, -1 };   /* the slot of a pad whose loss paused the game: preferred when it is back */
    for (int p = 0; p < 2; p++)
        if (want[p] && cur_slot[p] < 0) {
            int l = menu_claim[p] >= 0 ? menu_claim[p] : lost[p];   /* the pad that claimed it in the menu, else its old slot */
            cur_slot[p] = l >= 0 && xi_present[l] && l != cur_slot[!p] ? l : first_pad(cur_slot[!p]);
            if (cur_slot[p] >= 0) lost[p] = menu_claim[p] = -1;
        }
    static int was[2] = { -2, -2 };
    for (int p = 0; p < 2; p++) {
        int s = cur_slot[p];
        if (s == was[p]) continue;
        /* the pad this player was using is gone (its slot is empty after 3 missed reads, so not a
           wireless blip; not just moved to the other player by a setting): pause in the menu, as
           consoles do, also when an idle spare pad took its place (the player still holds the
           lost one). Only for a pad used in the last minute, so an idle pad that switches itself
           off (an unused second pad) does not pause the game. Not when the player's setting
           turned the pad off (want is 0 then). Any player: in a two-player game player 2's lost
           pad pauses it too. */
        if (want[p] && was[p] >= 0 && !xi_present[was[p]] &&
            active_seen[was[p]] && (DWORD)(GetTickCount() - last_active[was[p]]) < 60000) {
            LOG("pad: player %d's gamepad was disconnected at frame %llu: the game pauses\n", p + 1, (unsigned long long)g_frame);
            void menu_request_open(void); menu_request_open();
            /* no spare takes over during the pause: the menu then looks for the lost pad (it may come
               back in another slot), and the next pick prefers its slot */
            lost[p] = was[p]; cur_slot[p] = s = -1;
        }
        was[p] = s;
        if (s >= 0) LOG("pad: player %d uses the pad in gamepad slot %d\n", p + 1, s);
        else if (want[p])
            LOG("pad: player %d has no gamepad (none found%s)\n", p + 1, p == 1 && want[0] ? " beyond player 1's" : "");
    }
}

static u64 rumble_retry[4];             /* a send failed (no pad): next try at this frame */
static void rumble_send(int idx, u16 v) {
    if (idx < 0 || idx > 3 || rumble_now[idx] == v || g_frame < rumble_retry[idx]) return;
    if (xi_set && !xi_present[idx]) return;   /* no pad there: sent when one is read again */
    if (g_log_pad) LOG("pad: rumble slot %d large %u small %u at frame %llu\n", idx, v >> 8, (v & 0xff) != 0, (unsigned long long)g_frame);
    if (!xi_set || ut_on > 0) { rumble_now[idx] = v; return; }   /* PAD_UNPLUG_TEST: the test pad has no motors (a real pad in the slot gets nothing) */
    xi_vibration vib = { (WORD)((v >> 8) * 257), (WORD)((v & 0xff) ? 0xffff : 0) };
    /* only a delivered value is remembered; a failed one (no pad, a wireless
       blip) leaves the slot unknown, so the next value, a stop included, is
       retried once a second until it gets through */
    if (xi_set((DWORD)idx, &vib) == 0) rumble_now[idx] = v;
    else { rumble_now[idx] = RUMBLE_UNKNOWN; rumble_retry[idx] = g_frame + 60; }
}
static void rumble_stop_all(void) {
    for (int i = 0; i < 4; i++) if (rumble_now[i]) { rumble_retry[i] = 0; rumble_send(i, 0); }
}

/* menu.c: the raw XInput buttons of the first two pads (the menu reads them even
   with gamepad = 0 while it is open, so a pad can always leave it), and a stop
   for the motors while the game is paused. Both pads' buttons are merged, so Back
   and Start held on one pad is its own bit (PAD_MENU_CHORD): one player's Back with
   the other's Start is not the pause chord */
int pad_menu_buttons(void) {
    extern volatile int g_menu_open;
    if (!xi_tried) xi_load();
    if (!xi_get) return 0;
#ifdef _WIN32
    plat_sdlpad_pump();   /* paused: pad_vsync does not run, so the SDL pads are read here */
#endif
    /* only slots pad_vsync found a pad in (it keeps the miss count); while the
       game is paused g_frame stands still, so an empty slot is tried once a
       second by the clock instead */
    static DWORD retry_at[4]; static unsigned char waiting[4]; DWORD t = GetTickCount(); int b = 0;
    int want[4] = { 0, 0, 0, 0 };   /* the slots read this time */
    int s0 = -1, s1 = -1, claim_for = -1;
    if (g_cfg.gamepad) {
        s0 = player_slot(0); s1 = player_slot(1);
        if (s0 >= 0) want[s0] = 1;
        if (s1 >= 0) want[s1] = 1;
        /* paused with no pad for a player (it dropped out before the pause; pad_vsync does not
           run while paused): every slot no player uses is read too, each empty one at most once
           a second, so a pad turned back on can work the menu in whatever slot it comes back,
           also when an idle spare pad answers in another slot (its buttons are merged, not chosen
           over the returning pad). Player 1: also with player 1 on the keyboard and player 2 off
           (no pad would work the menu otherwise). Player 2: when player 2 is on a gamepad. */
        /* A pad in such a free slot (the returning pad, or a spare) drives the menu only after it claims the
           missing player with a fresh press (a button pressed after a read with none down): that press only
           claims (the buttons count again once all are up), and Resume gives the player that pad. So an idle
           spare, or one someone holds, cannot close the menu, change settings or confirm Exit by itself. */
        int need0 = s0 < 0 && (g_cfg.pad1 || s1 < 0), need1 = s1 < 0 && g_cfg.pad2;
        if (g_menu_open && (need0 || need1))
            for (int c = 0; c < 4; c++) want[c] = 1;
        claim_for = need0 && menu_claim[0] < 0 ? 0 : need1 && menu_claim[1] < 0 ? 1 : -1;
    }
    else if (g_menu_open) want[0] = 1;
    for (int s = 0; s < 4; s++) {
        if (!want[s]) continue;
        /* paused: a slot whose read failed waits a second (the difference is only taken
           while waiting, 1 s from the failure, so the 49.7-day tick wrap cannot block it) */
        if (g_menu_open ? waiting[s] && (int)(t - retry_at[s]) < 0 : !xi_present[s]) continue;
        xi_state x;
        if (pad_get((DWORD)s, &x) == 0) {
            u16 bt = x.g.buttons; waiting[s] = 0;
            if (g_cfg.gamepad && s != s0 && s != s1 && !claimed[s]) {   /* a free slot: claims first */
                if (bt && was_up[s] && claim_for >= 0) {
                    claimed[s] = settle[s] = 1; menu_claim[claim_for] = s;
                    LOG("pad: the pad in gamepad slot %d claims player %d (paused menu)\n", s, claim_for + 1);
                    claim_for = claim_for == 0 && g_cfg.pad2 && s1 < 0 && menu_claim[1] < 0 ? 1 : -1;
                }
                was_up[s] = bt == 0;
                continue;
            }
            if (settle[s]) { if (bt) continue; settle[s] = 0; }   /* the claiming press is not a menu press */
            b |= bt;
            if ((bt & 0x0030) == 0x0030) b |= PAD_MENU_CHORD;   /* Start + Back */
        }
        else {
            waiting[s] = 1; retry_at[s] = t + 1000;
            if (claimed[s])   /* the claiming pad went away: its player can be claimed again (by it or another pad) */
                for (int p = 0; p < 2; p++) if (menu_claim[p] == s) menu_claim[p] = -1;
            claimed[s] = was_up[s] = settle[s] = 0;
        }
    }
    return b;
}
void pad_rumble_stop(void) { rumble_stop_all(); }

/* newest motor values the game DMA'd for a port: large << 8 | small (0 = off) */
static u16 rumble_read(int port) {
    u32 a = act_buf[port];
    if (!a) return 0;
    u32 c0 = ir32(a), c1 = ir32(a + 32);
    if (g_log_pad) {
        static u32 seen[2];
        if (c0 + c1 != seen[port]) { seen[port] = c0 + c1; LOG("pad: act block for player %d: counters %u %u\n", port + 1, c0, c1); }
    }
    u32 half = (s32)(c1 - c0) > 0 ? a + 32 : a;   /* the larger counter is the newer block */
    u8 d[6]; for (int k = 0; k < 6; k++) d[k] = ir8(half + 12 + k);
    u8 small = act_align[port][0] < 6 ? d[act_align[port][0]] : 0;
    u8 large = act_align[port][1] < 6 ? d[act_align[port][1]] : 0;
    return (u16)(large << 8 | (small ? 1 : 0));
}

typedef struct { u16 buttons; u8 lx, ly, rx, ry; } pad_in;

/* rs_up ... rs_right: the right stick pushed all the way (bits above the 16 buttons) */
enum { S_RSU = 1 << 16, S_RSD = 1 << 17, S_RSL = 1 << 18, S_RSR = 1 << 19 };
static const struct { const char *name; u32 bit; } bnames[] = {
    { "select", B_SELECT }, { "l3", B_L3 }, { "r3", B_R3 }, { "start", B_START },
    { "up", B_UP }, { "right", B_RIGHT }, { "down", B_DOWN }, { "left", B_LEFT },
    { "l2", B_L2 }, { "r2", B_R2 }, { "l1", B_L1 }, { "r1", B_R1 },
    { "triangle", B_TRIANGLE }, { "circle", B_CIRCLE }, { "x", B_CROSS }, { "cross", B_CROSS },
    { "square", B_SQUARE }, { "rs_up", S_RSU }, { "rs_down", S_RSD }, { "rs_left", S_RSL }, { "rs_right", S_RSR },
};

typedef struct { u64 frame; u32 buttons; } script_ev;
static script_ev scripts[2][4096];
static int nscripts[2] = { -1, -1 };

static void script_load(int port) {
    script_ev *script = scripts[port];
    int nscript = 0;
    const char *s = getenv(port ? "PAD2_SCRIPT" : "PAD_SCRIPT");
    while (s && *s && nscript < 4096) {
        char *e; u64 f = strtoull(s, &e, 10);
        if (*e != ':') break;
        s = e + 1;
        u32 b = 0;
        while (*s && *s != ',') {
            const char *t = s; while (*s && *s != '+' && *s != ',') s++;
            size_t n = (size_t)(s - t);
            for (unsigned k = 0; k < sizeof bnames / sizeof bnames[0]; k++)
                if (strlen(bnames[k].name) == n && !_strnicmp(t, bnames[k].name, n)) b |= bnames[k].bit;
            if (*s == '+') s++;
        }
        script[nscript].frame = f; script[nscript].buttons = b; nscript++;
        if (*s == ',') s++;
    }
    nscripts[port] = nscript;
    if (nscript) LOG("pad: %d scripted inputs for player %d\n", nscript, port + 1);
}

static u8 stick(int neg, int pos) { return neg && !pos ? 0x00 : pos && !neg ? 0xff : 0x80; }
static u8 axis(SHORT v, int flip) {
    int a = flip ? -(int)v : v;            /* -32768..32767 -> 0..255, 128 centre */
    a = (a + 32768) >> 8; if (a > 255) a = 255; if (a < 0) a = 0;
    return (u8)a;
}

static void gamepad_in(pad_in *p, const xi_state *x);

/* skip_intro: the boot movies end when Start is pressed, so while one of them
   plays (its .PSS was opened by name and the IPU decoded it within 10 frames)
   player 1's Start is pulsed, 4 frames down, 4 up. Any other movie (Cool Stuff,
   rider bios) ends intro mode, as does INTRO.PSS, the last boot movie, ending:
   30 frames with no decode after it decoded at least once. Only decodes since
   the open count, so the previous movie's last decode cannot end it early. */
static int intro_movie = -1;   /* -1 boot, 1 intro movie open, 0 intro over */
static int intro_last;         /* the open movie is INTRO.PSS */
static u64 intro_opened;       /* frame the open movie was opened */
static int intro_shown;        /* frames INTRO.PSS put out decoded pictures (it really played) */
static int intro_left;         /* the player pressed a button at the title after that */
static u64 intro_decodes_seen; /* g_ipu_decodes at the last frame sample (taken again at each movie open) */
/* skip_intro = after_first: the first launch plays the boot movies. Once INTRO.PSS really played
   (60 frames with decoded output) and the player left its title with a button press (intro_over),
   intro_seen = 1 goes into bmx2.ini (deleting that line plays them once more). Written once a run,
   at once: a small file, on the EE thread. A failed write is tried again when the game ends.
   Without a bmx2.ini (development runs) nothing is kept. */
static int intro_save_pending;
static int intro_save(void) {
    int config_save(const char *const *keys, const char *const *vals, int nkeys);
    const char *k[] = { "intro_seen" }, *v[] = { "1" };
    int ok = config_save(k, v, 1);
    LOG(ok ? "pad: intro movies played once: later starts skip them (skip_intro = after_first)\n"
           : intro_save_pending ? "pad: intro_seen could not be written at exit either: the next start plays the intro movies again\n"
           : "pad: intro movies played once, but intro_seen could not be written now: trying again when the game ends\n");
    return ok;
}
static void intro_save_at_exit(void) { if (intro_save_pending) intro_save(); }
/* The title is taken as left when INTRO.PSS stops 30 frames after a button press there. Accepted
   leftover: a 31-frame IPU stall right after a press that did not leave the title also counts; the
   player then saw the whole intro, and the next start only skips what was seen. (Card requests were
   tried as a firmer sign: the game polls the card on the title screen too.) */
static void intro_over(void) {
    if (intro_movie == 0) return;
    intro_movie = 0;
    if (g_cfg.skip_intro == SKIP_INTRO_AFTER_FIRST && !g_cfg.intro_seen && intro_left) {
        g_cfg.intro_seen = 1;
        if (!intro_save()) { intro_save_pending = 1; atexit(intro_save_at_exit); }
    }
}
static int intro_skip(void) {
    return g_cfg.skip_intro == SKIP_INTRO_ALWAYS || (g_cfg.skip_intro == SKIP_INTRO_AFTER_FIRST && g_cfg.intro_seen);
}
void pad_movie_opened(const char *nm) {
    if (g_log_pad) LOG("pad: movie %s opened at frame %llu\n", nm, (unsigned long long)g_frame);
    if (intro_movie == 0) return;
    const char *b = strrchr(nm, '\\'); b = b ? b + 1 : nm;
    if (!_strnicmp(b, "ACCLAIM.PSS", 11) || !_strnicmp(b, "ZINTRO.PSS", 10) || !_strnicmp(b, "INTRO.PSS", 9)) {
        extern u64 g_ipu_decodes;
        intro_movie = 1; intro_last = !_strnicmp(b, "INTRO.PSS", 9); intro_opened = g_frame;
        intro_decodes_seen = g_ipu_decodes;   /* output before this movie does not count for it */
    } else intro_over();
}
/* player: the buttons player 1 holds this frame (before any pulse of ours) */
static int intro_press(int player) {
    extern u64 g_ipu_last_frame, g_ipu_decodes;
    if (intro_movie != 1) return 0;
    int out = g_ipu_decodes != intro_decodes_seen;    /* decoded output came out since the last sample */
    intro_decodes_seen = g_ipu_decodes;
    int decoded = g_ipu_last_frame > intro_opened;             /* this movie has decoded a picture */
    if (decoded && g_frame - g_ipu_last_frame < 10) {
        if (intro_last && out) intro_shown++;          /* a frame of INTRO.PSS counts only with decoded output */
        /* INTRO.PSS loops at the title until the player presses a button (intro_over) */
        if (intro_last && intro_shown >= 60 && player) intro_left = 1;
        return intro_skip() && (g_frame & 4);
    }
    if (decoded && intro_last && g_frame - g_ipu_last_frame > 30) intro_over();
    return 0;
}

/* one player's input; returns whether that player's pad is plugged in */
static int read_host(int port, pad_in *p) {
    p->buttons = 0; p->lx = p->ly = p->rx = p->ry = 0x80;
    if (nscripts[port] < 0) script_load(port);
    u32 sb = 0;
    for (int i = 0; i < nscripts[port]; i++) if (scripts[port][i].frame <= g_frame) sb = scripts[port][i].buttons;
    p->buttons = (u16)sb;
    if (sb & (S_RSU | S_RSD)) p->ry = sb & S_RSU ? 0x00 : 0xff;
    if (sb & (S_RSL | S_RSR)) p->rx = sb & S_RSL ? 0x00 : 0xff;
    int s = player_slot(port);
    if (port == 1) {
        /* plugged in while the slot is kept (scan_pads): one missed read (a wireless
           blip) is a frame without input, as for player 1, not an unplug */
        if (s >= 0 && xs_ok[s]) gamepad_in(p, &xs[s]);
        return s >= 0 || nscripts[1] > 0;
    }

    /* Steam's desktop layout (Steam Deck, Desktop Mode) also sends a key for some pad buttons: Enter for A, Escape for
       Start and B, Tab for Select, the arrows for the d-pad. Such a key while that button of player 1's pad is held, or
       within 150 ms of its press (plat_sdl.c times the button events), is the same press again (Enter would be Start:
       every A paused the game). Linux only, where it was seen; a player without a pad keeps every key */
    extern int gsgl_has_focus(void);
    if (gsgl_has_focus()) {
#if !defined(_WIN32) && !defined(__ANDROID__)
        int plat_pad_echo(int pad, int bits, unsigned ms);
        int held = s >= 0 && xs_ok[s] ? xs[s].g.buttons : 0;
#define ECHO(vk) ((vk) == VK_RETURN ? 0x1000 : (vk) == VK_ESCAPE ? 0x2010 : (vk) == VK_TAB ? 0x0020 : \
                  (vk) == VK_UP ? 0x0001 : (vk) == VK_DOWN ? 0x0002 : (vk) == VK_LEFT ? 0x0004 : (vk) == VK_RIGHT ? 0x0008 : 0)
#define K(vk) ((GetAsyncKeyState(vk) & 0x8000) && !(s >= 0 && ((ECHO(vk) & held) || plat_pad_echo(s, ECHO(vk), 150))))
#else
#define K(vk) (GetAsyncKeyState(vk) & 0x8000)
#define ECHO(vk) 0
#endif
        static const u16 bit[16] = { B_UP, B_DOWN, B_LEFT, B_RIGHT, B_START, B_SELECT, B_CROSS, B_CIRCLE,
                                     B_SQUARE, B_TRIANGLE, B_L1, B_R1, B_L2, B_R2, B_L3, B_R3 };
#define KB(b) ((g_cfg.keys[b][0] && K(g_cfg.keys[b][0])) || (g_cfg.keys[b][1] && K(g_cfg.keys[b][1])))
        for (int k = 0; k < 16; k++) if (KB(k)) p->buttons |= bit[k];
        /* an arrow key no control is set to still works as its D-pad direction, so the game's menus work after the
           arrows were given to other controls; not when that direction was cleared (it has no key on purpose) */
        static const int arrow[4] = { VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT };
        for (int k = 0; k < 4; k++)
            if (K(arrow[k]) && (g_cfg.keys[k][0] || g_cfg.keys[k][1]) && cfg_arrow_free(arrow[k])) p->buttons |= bit[k];
        int l = KB(CFG_LS_LEFT), r = KB(CFG_LS_RIGHT), u = KB(CFG_LS_UP), d = KB(CFG_LS_DOWN);
        if (l || r) p->lx = stick(l, r);
        if (u || d) p->ly = stick(u, d);
        l = KB(CFG_RS_LEFT); r = KB(CFG_RS_RIGHT); u = KB(CFG_RS_UP); d = KB(CFG_RS_DOWN);
        if (l || r) p->rx = stick(l, r);
        if (u || d) p->ry = stick(u, d);
#undef KB
#undef K
#undef ECHO
    }

    if (s >= 0 && xs_ok[s]) gamepad_in(p, &xs[s]);
    if (intro_press(p->buttons)) p->buttons |= B_START;
    return 1;
}

/* every gamepad input as 0..255 (config.h PS_): buttons 0 or 255, triggers as read, stick directions past the
   dead zone (so a resting stick does not override the keyboard) rescaled to 1..255 from the dead zone's edge */
static void pad_sources(const xi_state *x, u8 v[PS_N]) {
    memset(v, 0, PS_N);
    static const struct { WORD xb; u8 s; } bt[] = {
        { 0x0001, PS_DUP }, { 0x0002, PS_DDOWN }, { 0x0004, PS_DLEFT }, { 0x0008, PS_DRIGHT },
        { 0x0010, PS_START }, { 0x0020, PS_BACK }, { 0x0040, PS_LS }, { 0x0080, PS_RS },
        { 0x0100, PS_LB }, { 0x0200, PS_RB }, { 0x1000, PS_A }, { 0x2000, PS_B }, { 0x4000, PS_X }, { 0x8000, PS_Y },
    };
    for (unsigned k = 0; k < sizeof bt / sizeof bt[0]; k++) if (x->g.buttons & bt[k].xb) v[bt[k].s] = 255;
    v[PS_LT] = x->g.lt; v[PS_RT] = x->g.rt;
#define DIR(raw, dz, neg, pos) do { int r_ = (raw); if (r_ < -32767) r_ = -32767; \
        if (r_ > (dz)) v[pos] = (u8)(1 + (r_ - (dz)) * 254 / (32767 - (dz))); \
        else if (r_ < -(dz)) v[neg] = (u8)(1 + (-r_ - (dz)) * 254 / (32767 - (dz))); } while (0)
    int dl = dz_left(), dr = dz_right();
    DIR(x->g.lx, dl, PS_LSL, PS_LSR); DIR(x->g.ly, dl, PS_LSD, PS_LSU);   /* XInput y: up is positive */
    DIR(x->g.rx, dr, PS_RSL, PS_RSR); DIR(x->g.ry, dr, PS_RSD, PS_RSU);
#undef DIR
}
/* how far an input must go to count as a press of a PS2 button: as the built-in layout (triggers past 30) */
static int press_threshold(int s) {
    if (s == PS_LT || s == PS_RT) return 31;
    if (s >= PS_LSU) return 51;                   /* a stick direction: about 40% of its travel past the dead zone */
    return 1;
}
/* a changed layout (bmx2.ini pad_ or the Remap controller page); the built-in one keeps the code below, so it plays
   exactly as before */
static void gamepad_mapped(pad_in *p, const xi_state *xp) {
    static const u16 bit[16] = { B_UP, B_DOWN, B_LEFT, B_RIGHT, B_START, B_SELECT, B_CROSS, B_CIRCLE,
                                 B_SQUARE, B_TRIANGLE, B_L1, B_R1, B_L2, B_R2, B_L3, B_R3 };
    u8 v[PS_N]; pad_sources(xp, v);
    for (int b = 0; b < 16; b++)
        for (int k = 0; k < 2; k++) {
            int s = g_cfg.padmap[b][k];
            if (s > PS_NONE && s < PS_N && v[s] >= press_threshold(s)) p->buttons |= bit[b];
        }
    u8 d[8];   /* stick directions: the strongest input bound to each; only a moved one overrides the keyboard */
    for (int i = 0; i < 8; i++) {
        d[i] = 0;
        for (int k = 0; k < 2; k++) {
            int s = g_cfg.padmap[CFG_LS_UP + i][k];
            if (s > PS_NONE && s < PS_N && v[s] > d[i]) d[i] = v[s];
        }
    }
#define AX(neg, pos) (u8)(128 + ((int)(pos) - (int)(neg)) * 128 / 255 > 255 ? 255 : 128 + ((int)(pos) - (int)(neg)) * 128 / 255)
    if (d[0] || d[1]) p->ly = AX(d[0], d[1]);   /* PS2 y: 0 is up */
    if (d[2] || d[3]) p->lx = AX(d[2], d[3]);
    if (d[4] || d[5]) p->ry = AX(d[4], d[5]);
    if (d[6] || d[7]) p->rx = AX(d[6], d[7]);
#undef AX
}

/* menu.c (Remap controller): the gamepad input the players' pads press hardest now, PS_NONE if none. Triggers
   and sticks count from more than half way, so a resting one is never taken */
int pad_capture(void) {
    if (!xi_tried) xi_load();
    if (!xi_get) return PS_NONE;
    int slot[2] = { player_slot(0), player_slot(1) }, best = PS_NONE, bv = 0;
    if (slot[0] < 0 && slot[1] < 0) slot[0] = first_pad(-1);   /* both players on the keyboard: the first pad */
    for (int i = 0; i < 2; i++) {
        xi_state x;
        if (slot[i] < 0 || pad_get((DWORD)slot[i], &x) != 0) continue;
        u8 v[PS_N]; pad_sources(&x, v);
        for (int k = 1; k < PS_N; k++) {
            int need = k == PS_LT || k == PS_RT ? 160 : k >= PS_LSU ? 129 : 1;
            if (v[k] >= need && v[k] > bv) { bv = v[k]; best = k; }
        }
    }
    return best;
}
static void gamepad_in(pad_in *p, const xi_state *xp) {
    if (!cfg_pad_is_default()) { gamepad_mapped(p, xp); return; }
    const xi_state x = *xp;
    {
        WORD w = x.g.buttons;
        static const struct { WORD xb; u16 bit; } map[] = {
            { 0x0001, B_UP }, { 0x0002, B_DOWN }, { 0x0004, B_LEFT }, { 0x0008, B_RIGHT },
            { 0x0010, B_START }, { 0x0020, B_SELECT }, { 0x0040, B_L3 }, { 0x0080, B_R3 },
            { 0x0100, B_L1 }, { 0x0200, B_R1 },
            { 0x1000, B_CROSS }, { 0x2000, B_CIRCLE }, { 0x4000, B_SQUARE }, { 0x8000, B_TRIANGLE },
        };
        for (unsigned k = 0; k < sizeof map / sizeof map[0]; k++) if (w & map[k].xb) p->buttons |= map[k].bit;
        if (x.g.lt > 30) p->buttons |= B_L2;
        if (x.g.rt > 30) p->buttons |= B_R2;
        /* dead zone so a resting stick does not override the keyboard: XInput's own values by default
           (left 7849, right 8689 of 32767), else bmx2.ini deadzone percent for both sticks */
        int dl = dz_left(), dr = dz_right();
        if (abs(x.g.lx) > dl) p->lx = axis(x.g.lx, 0);
        if (abs(x.g.ly) > dl) p->ly = axis(x.g.ly, 1);
        if (abs(x.g.rx) > dr) p->rx = axis(x.g.rx, 0);
        if (abs(x.g.ry) > dr) p->ry = axis(x.g.ry, 1);
    }
}

/* ---- the DMA'd frame ------------------------------------------------------- */
static void put8(u32 a, u8 v) { mw8(a, v); }

static void write_frame(int port, int slot, const pad_in *in, int plugged) {
    u32 base = area[port][slot];
    if (!base) return;
    u32 n = ++frame_no[port][slot];
    u32 f = base + 128 * (n & 1);
    for (u32 k = 0; k < 128; k += 4) mw32(f + k, 0);
    mw32(f + 0x58, n);
    put8(f + 0x72, 1);                 /* currentTask: info ready */
    put8(f + 0x71, 0);                 /* reqState: complete */
    if (slot != 0 || !plugged) {       /* nothing plugged in */
        put8(f + 0x70, 0);
        return;
    }
    u8 id = !analog[port] ? 0x41 : pressure_mode[port] ? 0x79 : 0x73;
    put8(f + 0x70, 6);                 /* stable */
    put8(f + 0x64, 2);                 /* modeConfig: mode info read */
    put8(f + 0x65, id);
    put8(f + 0x66, 3);                 /* model: DualShock 2 */
    put8(f + 0x67, 1);
    mw16(f + 0x50, 4); mw16(f + 0x52, 7);     /* modeTable: digital, dualshock */
    put8(f + 0x68, 2);
    put8(f + 0x69, analog[port] ? 1 : 0);
    put8(f + 0x6a, 2);                 /* two motors */
    put8(f + 0x30, 0); put8(f + 0x31, 1); put8(f + 0x32, 0); put8(f + 0x33, 1);       /* small: on/off */
    put8(f + 0x34, 0); put8(f + 0x35, 1); put8(f + 0x36, 1); put8(f + 0x37, 0x14);    /* large: 8-bit level */
    put8(f + 0x6b, 1);
    put8(f + 0x40, 0); put8(f + 0x41, 1); put8(f + 0x42, 0); put8(f + 0x43, 0);
    put8(f + 0x6e, (u8)mode_lock[port]);
    /* button mask (padInfoPressMode, EE fn 1d9ca0): a DualShock 2 always has the 18
       pressure-capable buttons; the game's pad setup (fn 112d98 step 70) gives up without */
    put8(f + 0x79, 0xff); put8(f + 0x7a, 0xff); put8(f + 0x7b, 0x03);

    u16 b = (u16)~in->buttons;
    u8 d[32]; memset(d, 0, sizeof d);
    d[0] = 0; d[1] = id; d[2] = (u8)b; d[3] = (u8)(b >> 8);
    u32 len = 4;
    if (id != 0x41) {
        d[4] = in->rx; d[5] = in->ry; d[6] = in->lx; d[7] = in->ly;
        len = 8;
    }
    if (id == 0x79) {
        static const u16 order[12] = { B_RIGHT, B_LEFT, B_UP, B_DOWN, B_TRIANGLE, B_CIRCLE,
                                       B_CROSS, B_SQUARE, B_L1, B_R1, B_L2, B_R2 };
        for (int k = 0; k < 12; k++) d[8 + k] = (in->buttons & order[k]) ? 0xff : 0;
        len = 20;
    }
    for (int k = 0; k < 32; k++) put8(f + k, d[k]);
    mw32(f + 0x60, len);
}

/* the pad's own Share / Capture / mic button (SDL MISC1, PAD_SHOT_BIT): a screenshot as F12 takes, once per
   press; the PS2 pad never sees the button, and XInput alone has none. One state for play (pad_vsync) and
   the pause menu (menu.c), both reading the players' pads, so a press is neither lost nor taken twice. */
void pad_shot_held(int held) {
    static int was;
    void gsgl_request_screenshot(void);
    if (held && !was) { gsgl_request_screenshot(); if (g_log_pad) LOG("pad: screenshot button\n"); }
    was = held;
}

void pad_vsync(void) {
    static u16 last[2]; static int was[2] = { -1, -1 };
    scan_pads();
    {   int any = 0;   /* the players' pads, as the pause menu reads them (a pad no player uses takes none) */
        for (int p = 0; p < 2; p++) { int s = player_slot(p); if (s >= 0 && xs_ok[s] && (xs[s].g.buttons & PAD_SHOT_BIT)) any = 1; }
        pad_shot_held(any);
    }
    for (int p = 0; p < 2; p++) {
        pad_in in;
        int plugged = read_host(p, &in);
        {   /* the menu just closed: buttons and stick axes still held (an input just bound, the Resume press,
               Select+Start) do not reach the game until each is let go; no wait, no time limit, either player.
               A frame the player's pad missed (a wireless blip) neither starts nor ends a hold-back, so the held
               press cannot slip through on the next good read. Scripted players (PAD_SCRIPT tests) are left alone */
            static u16 lb[2]; static u8 lax[2], lside[2], pend[2];
            u8 *ax[4] = { &in.lx, &in.ly, &in.rx, &in.ry };
            int sl = player_slot(p), good = sl < 0 || xs_ok[sl] || misses[sl] >= 3;   /* 3 misses: the pad is gone */
            if (latch_new) { pend[p] = nscripts[p] <= 0; lb[p] = 0; lax[p] = lside[p] = 0; }
            if (pend[p]) {   /* capture; until the pad reads, what the keyboard holds is added (so it cannot leak either) */
                lb[p] |= in.buttons;
                for (int a = 0; a < 4; a++) if (*ax[a] != 128 && !(lax[p] >> a & 1)) { lax[p] |= 1 << a; if (*ax[a] > 128) lside[p] |= 1 << a; }
                if (good) pend[p] = 0;
            }
            else lb[p] &= in.buttons;
            in.buttons &= ~lb[p];
            for (int a = 0; a < 4; a++) if (lax[p] >> a & 1) {
                int v = *ax[a], side = lside[p] >> a & 1;
                if (good && (v == 128 || (v > 128) != side)) lax[p] &= ~(1 << a);   /* at rest, or pushed the other way */
                else *ax[a] = 128;
            }
        }
        if (g_log_pad && in.buttons != last[p]) LOG("pad: player %d frame %llu buttons %04x\n", p + 1, (unsigned long long)g_frame, in.buttons);
        if (plugged != was[p] && (p || g_log_pad)) LOG("pad: player %d pad %s at frame %llu\n", p + 1, plugged ? "plugged in" : "unplugged", (unsigned long long)g_frame);
        last[p] = in.buttons; was[p] = plugged;
        for (int s = 0; s < 4; s++) write_frame(p, s, &in, plugged);
    }
    latch_new = 0;
    {   /* vibration (bmx2.ini rumble = 0 turns it off) */
        static int hooked; static u64 test_at;
        if (!hooked) {
            hooked = 1; atexit(rumble_stop_all);
            const char *e = getenv("PAD_RUMBLE_TEST");   /* debug: frame to call the game's vibrate fn */
            if (e) test_at = strtoull(e, 0, 10);
        }
        if (test_at && g_frame == test_at) {   /* fn 16bb80(player 0, large motor, 255); debug only: safe because 16bb80 makes no blocking syscall */
            ee_state save = ee;
            GD(4) = 0; GD(5) = 1; GD(6) = 255; GD(29) -= 0x1000;
            LOG("pad: rumble test call at frame %llu\n", (unsigned long long)g_frame);
            ee_call(0x0016bb80);
            ee = save;
        }
        u16 v[4] = { 0, 0, 0, 0 };
        for (int p = 0; p < 2; p++) {
            int idx = player_slot(p);
            if (idx >= 0 && g_cfg.rumble && was[p] == 1) v[idx] |= rumble_read(p);
        }
        for (int i = 0; i < 4; i++) rumble_send(i, v[i]);
    }
}

/* padman RPC: buf is the 128-byte request/reply in IOP RAM (sif.c server buffer).
 * Command numbers and reply offsets as the game's libpad sends and reads them
 * (fn 1d9008 open, 1d98f0 setMainMode, 1d9a60 setActAlign, 1d9bf0 setButtonInfo,
 * 1d9e80 getPortMax, 1d9ee8 getSlotMax, 1d91f0 close, 1d9f50 version):
 *   1 open(port, slot, -, area)   +12 result, +20 IOP address of the 64-byte act buffer
 *   6 setMainMode(mode, lock), 8 setActAlign(data[6] at +12): result at +20;
 *   10 setButtonInfo(mask): result at +16 (1 = accepted; the game then waits on the
 *       frame's reqState)
 *   12 getPortMax, 13 getSlotMax(port), 14 close, 16 init, 18 version: result at +12
 * The button mask (padInfoPressMode) is read from the frame (+0x79), not by RPC. */
void pad_rpc(u8 *buf) {
    u32 w[8]; memcpy(w, buf, 32);
    u32 cmd = w[0], port = w[1] & 1, slot = w[2] & 3, ret = 1, ret20 = 1;
    u32 iop = (u32)(buf - iop_ram);
    switch (cmd) {
    case 1:                                                              /* open */
        area[port][slot] = w[4]; frame_no[port][slot] = 0;
        if (slot == 0) {
            act_buf[port] = iop + 0x800 + 64 * port;                     /* free space in the server buffer */
            for (u32 k = 0; k < 64; k += 4) iw32(act_buf[port] + k, 0);
            ret20 = act_buf[port];
        } else ret20 = 0;
        break;
    case 6:                                                              /* setMainMode(port, slot, mode, lock) */
        if (slot == 0) { analog[port] = w[3] != 0; mode_lock[port] = w[4] == 3; if (!analog[port]) pressure_mode[port] = 0; }
        else ret20 = 0;
        break;
    case 8:                                                              /* setActAlign(port, slot, data[6]) */
        if (slot == 0) memcpy(act_align[port], buf + 12, 6); else ret20 = 0;
        break;
    case 10:                                                             /* setButtonInfo(port, slot, mask) */
        if (slot == 0) pressure_mode[port] = (w[3] & 0x3ffff) != 0; else ret20 = 0;
        break;
    case 12: ret = 2; break;                                             /* getPortMax */
    case 13: ret = 1; break;                                             /* getSlotMax */
    case 14:                                                             /* close */
        area[port][slot] = 0;
        if (slot == 0) act_buf[port] = 0;
        break;
    case 16: ret = 1; break;                                             /* init */
    case 18: memset(buf, 0, 128); ret = 0x400; break;                    /* module version */
    default: break;                                                      /* 11 vref, 20 end */
    }
    if (g_log_pad || (cmd != 6 && cmd != 8 && cmd != 10))
        LOG("pad: cmd %u port %u slot %u args %08x %08x -> %#x / %#x\n", cmd, port, slot, w[3], w[4], ret, ret20);
    memcpy(buf + 12, &ret, 4);
    if (cmd == 1 || cmd == 6 || cmd == 8) memcpy(buf + 20, &ret20, 4);
    if (cmd == 10) memcpy(buf + 16, &ret20, 4);
}
