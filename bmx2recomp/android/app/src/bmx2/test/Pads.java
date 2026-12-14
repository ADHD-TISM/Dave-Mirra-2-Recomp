package bmx2.test;

import android.os.Build;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;

/** Gamepads: Android's key and motion events, kept per pad in XInput's layout and handed to
 *  the game (Native.pad). Slots 0-3 in the order the pads were seen; a pad keeps its slot
 *  until it is disconnected. The game's motors are read back and played on the pad. */
final class Pads {
    // XInput buttons (pad.c reads this layout)
    static final int UP = 0x1, DOWN = 0x2, LEFT = 0x4, RIGHT = 0x8, START = 0x10, BACK = 0x20, LTHUMB = 0x40, RTHUMB = 0x80,
        LB = 0x100, RB = 0x200, A = 0x1000, B = 0x2000, X = 0x4000, Y = 0x8000;
    private final int[] dev = { -1, -1, -1, -1 };
    private final int[] keys = new int[4], hat = new int[4];
    private final boolean[] l2 = new boolean[4], r2 = new boolean[4];
    private final float[][] ax = new float[4][6];   // lx ly rx ry lt rt
    private final int[] lastAmp = new int[4];
    private final long[] ampUntil = new long[4];

    static boolean isPad(InputDevice d) {
        if (d == null || d.isVirtual()) return false;
        int s = d.getSources();
        return (s & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD || (s & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
    }

    /** the pads already connected when the game starts */
    void scan() { for (int id : InputDevice.getDeviceIds()) if (isPad(InputDevice.getDevice(id))) slot(id, true); }

    private int slot(int id, boolean assign) {
        for (int s = 0; s < 4; s++) if (dev[s] == id) return s;
        if (!assign) return -1;
        for (int s = 0; s < 4; s++) if (dev[s] < 0) { dev[s] = id; keys[s] = hat[s] = 0; l2[s] = r2[s] = false; ax[s] = new float[6]; send(s); return s; }
        return -1;
    }
    void removed(int id) {
        int s = slot(id, false);
        if (s < 0) return;
        dev[s] = -1;
        Native.pad(s, false, 0, 0, 0, 0, 0, 0, 0);
    }
    boolean any() { for (int d : dev) if (d >= 0) return true; return false; }

    private static int bit(int code) {
        switch (code) {
            case KeyEvent.KEYCODE_DPAD_UP: return UP;
            case KeyEvent.KEYCODE_DPAD_DOWN: return DOWN;
            case KeyEvent.KEYCODE_DPAD_LEFT: return LEFT;
            case KeyEvent.KEYCODE_DPAD_RIGHT: return RIGHT;
            case KeyEvent.KEYCODE_BUTTON_START: return START;
            case KeyEvent.KEYCODE_BUTTON_SELECT: return BACK;
            case KeyEvent.KEYCODE_BUTTON_THUMBL: return LTHUMB;
            case KeyEvent.KEYCODE_BUTTON_THUMBR: return RTHUMB;
            case KeyEvent.KEYCODE_BUTTON_L1: return LB;
            case KeyEvent.KEYCODE_BUTTON_R1: return RB;
            case KeyEvent.KEYCODE_BUTTON_A: case KeyEvent.KEYCODE_DPAD_CENTER: return A;
            case KeyEvent.KEYCODE_BUTTON_B: return B;
            case KeyEvent.KEYCODE_BUTTON_X: return X;
            case KeyEvent.KEYCODE_BUTTON_Y: return Y;
            default: return 0;
        }
    }

    /** true: the event was a pad's and is used up */
    boolean key(KeyEvent e) {
        if (!isPad(e.getDevice())) return false;
        int code = e.getKeyCode();
        boolean down = e.getAction() == KeyEvent.ACTION_DOWN;
        if (code == KeyEvent.KEYCODE_BUTTON_MODE || code == KeyEvent.KEYCODE_BACK) {   // the pad's guide or back button: the in-game menu
            if (down && e.getRepeatCount() == 0) Native.back();
            return true;
        }
        int s = slot(e.getDeviceId(), true);
        if (s < 0) return false;
        if (code == KeyEvent.KEYCODE_BUTTON_L2) l2[s] = down;
        else if (code == KeyEvent.KEYCODE_BUTTON_R2) r2[s] = down;
        else {
            int b = bit(code);
            if (b == 0) return false;
            keys[s] = down ? keys[s] | b : keys[s] & ~b;
        }
        send(s);
        return true;
    }

    boolean motion(MotionEvent e) {
        if ((e.getSource() & InputDevice.SOURCE_JOYSTICK) != InputDevice.SOURCE_JOYSTICK || e.getAction() != MotionEvent.ACTION_MOVE) return false;
        int s = slot(e.getDeviceId(), true);
        if (s < 0) return false;
        float[] a = ax[s];
        a[0] = e.getAxisValue(MotionEvent.AXIS_X); a[1] = e.getAxisValue(MotionEvent.AXIS_Y);
        a[2] = e.getAxisValue(MotionEvent.AXIS_Z); a[3] = e.getAxisValue(MotionEvent.AXIS_RZ);
        a[4] = Math.max(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE));
        a[5] = Math.max(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS));
        float hx = e.getAxisValue(MotionEvent.AXIS_HAT_X), hy = e.getAxisValue(MotionEvent.AXIS_HAT_Y);
        hat[s] = (hx < -0.5f ? LEFT : hx > 0.5f ? RIGHT : 0) | (hy < -0.5f ? UP : hy > 0.5f ? DOWN : 0);
        send(s);
        return true;
    }

    private static int stick(float v) { return Math.max(-32768, Math.min(32767, Math.round(v * 32767f))); }
    private static int trig(float v, boolean dig) { return dig ? 255 : Math.max(0, Math.min(255, Math.round(v * 255f))); }
    private void send(int s) {
        float[] a = ax[s];
        // XInput's sticks point up with positive Y; Android's point down
        Native.pad(s, true, keys[s] | hat[s], trig(a[4], l2[s]), trig(a[5], r2[s]), stick(a[0]), stick(-a[1]), stick(a[2]), stick(-a[3]));
    }

    /** every 50 ms: the game's motors on the pads that have one */
    void rumble() {
        long now = System.currentTimeMillis();
        for (int s = 0; s < 4; s++) {
            if (dev[s] < 0) continue;
            int m = Native.rumble(s), amp = Math.max(m >>> 16, m & 0xffff) >> 8;
            if (amp == lastAmp[s] && (amp == 0 || now < ampUntil[s])) continue;
            InputDevice d = InputDevice.getDevice(dev[s]);
            if (d == null) continue;
            Vibrator v = Build.VERSION.SDK_INT >= 31 ? d.getVibratorManager().getDefaultVibrator() : d.getVibrator();
            if (v == null || !v.hasVibrator()) continue;
            if (amp == 0) v.cancel();
            else { v.vibrate(VibrationEffect.createOneShot(200, Math.max(1, Math.min(255, amp)))); ampUntil[s] = now + 150; }
            lastAmp[s] = amp;
        }
    }
}
