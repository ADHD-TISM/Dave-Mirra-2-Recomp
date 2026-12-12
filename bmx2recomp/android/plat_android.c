/* Android: what plat_sdl.c does on Linux. No keyboard. Gamepads and the touch
 * buttons come from the app (Java), which keeps each pad's state in XInput's
 * layout and hands it over with plat_android_pad(); the game reads it once per
 * vblank through plat_xinput_get, as on Windows. Slot 4 is the touch pad: it
 * is read only while no real pad is connected (pad.c scans slots 0-3; the
 * touch pad then answers for slot 0). PAD_SCRIPT still presses buttons. */
#include "plat.h"
#include <pthread.h>

#define NSLOT 5   /* 0-3 gamepads, 4 the touch buttons */
static pthread_mutex_t pad_lock = PTHREAD_MUTEX_INITIALIZER;
static plat_xi_gamepad pads[NSLOT];
static int connected[NSLOT];
static DWORD packets[NSLOT];
static plat_xi_vibration rumble[NSLOT];

SHORT GetAsyncKeyState(int vk) { (void)vk; return 0; }
int plat_vk_from_scancode(int sc) { (void)sc; return 0; }
int MessageBoxA(void *wnd, const char *text, const char *caption, unsigned type) {
    (void)wnd; (void)type; fprintf(stderr, "%s: %s\n", caption, text); return 1;
}

/* the app: pad slot is connected (on) with this state; on = 0 removes it */
void plat_android_pad(int slot, int on, const plat_xi_gamepad *g) {
    if (slot < 0 || slot >= NSLOT) return;
    pthread_mutex_lock(&pad_lock);
    connected[slot] = on;
    if (on && g) { pads[slot] = *g; packets[slot]++; }
    if (!on) memset(&pads[slot], 0, sizeof pads[slot]);
    pthread_mutex_unlock(&pad_lock);
}
/* the app polls the motors (0..65535 each) */
void plat_android_rumble(int slot, int *left, int *right) {
    *left = *right = 0;
    if (slot < 0 || slot >= NSLOT) return;
    pthread_mutex_lock(&pad_lock);
    *left = rumble[slot].left; *right = rumble[slot].right;
    pthread_mutex_unlock(&pad_lock);
}
static int any_real(void) { for (int s = 0; s < 4; s++) if (connected[s]) return 1; return 0; }
/* slot 0 is the touch pad while no real pad is there */
static int map(DWORD idx) { return idx == 0 && !connected[0] && connected[4] && !any_real() ? 4 : (int)idx; }

DWORD plat_xinput_get(DWORD idx, plat_xi_state *s) {
    if (idx >= 4) return 1167;
    pthread_mutex_lock(&pad_lock);
    int k = map(idx), on = connected[k];
    if (on) { s->packet = packets[k]; s->g = pads[k]; }
    pthread_mutex_unlock(&pad_lock);
    return on ? 0 : 1167;   /* ERROR_DEVICE_NOT_CONNECTED */
}
DWORD plat_xinput_set(DWORD idx, plat_xi_vibration *v) {
    if (idx >= 4) return 1167;
    pthread_mutex_lock(&pad_lock);
    int k = map(idx), on = connected[k];
    if (on) rumble[k] = *v;
    pthread_mutex_unlock(&pad_lock);
    return on ? 0 : 1167;
}
