package bmx2.test;

final class Native {
    static { System.loadLibrary("bmx2"); }
    /** Loads the game code; null, or why it failed. */
    static native String load(String path);
    /** Plain dlopen + dlclose; null, or why it failed. */
    static native String probe(String path);
    /** Runs the game; the process ends with it. */
    static native int run(String log, String speed, String[] env, String[] args);
    /** The surface to draw on and the screen's refresh rate; call before run(). */
    static native void surface(android.view.Surface s, int hz);
    /** A new surface after run(), or null: the surface is going (returns once the game has let it go). */
    static native void surfaceChanged(android.view.Surface s);
    /** The app goes to the background (true) or is back (false): the game and its sound wait. */
    static native void pause(boolean on);
    /** A pad's state in XInput's layout; slot 0-3 gamepads, 4 the touch buttons; on = false: gone. */
    static native void pad(int slot, boolean on, int buttons, int lt, int rt, int lx, int ly, int rx, int ry);
    /** The slot's motors, left << 16 | right, 0..65535 each. */
    static native int rumble(int slot);
    /** The phone's Back button: opens the in-game menu, or backs out of it. */
    static native void back();
    /** The in-game menu shows. */
    static native boolean menuOpen();
    /** The screen's refresh rate changed (Hz). */
    static native void refresh(int hz);
    /** The game file version this app needs. */
    static native int abi();
    /** Ends the game's process at once. */
    static native void quit();
    private Native() {}
}
