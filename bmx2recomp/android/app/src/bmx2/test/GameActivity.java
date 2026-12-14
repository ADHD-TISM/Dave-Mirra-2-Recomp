package bmx2.test;

import android.app.Activity;
import android.content.Context;
import android.hardware.input.InputManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;

/** The game, in its own process (the game ends the process when it ends).
 *  In the background the game waits (Native.pause); the surface may go and come back. */
public class GameActivity extends Activity implements InputManager.InputDeviceListener {
    private static boolean started;            // per process: the game runs once
    private boolean resumed, haveSurface;
    private final Pads pads = new Pads();
    private final Handler h = new Handler(Looper.getMainLooper());
    private TouchPad touch;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= 28)
            getWindow().getAttributes().layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        sixtyHz();
        FrameLayout root = new FrameLayout(this);
        SurfaceView v = new SurfaceView(this);
        root.addView(v);
        touch = new TouchPad(this);
        root.addView(touch);
        setContentView(root);
        immersive(root);
        v.getHolder().addCallback(new SurfaceHolder.Callback() {
            @Override public void surfaceCreated(SurfaceHolder sh) {
                if (!started) return;
                Native.surfaceChanged(sh.getSurface());
                haveSurface = true;
                resumeIfReady();
            }
            @Override public void surfaceDestroyed(SurfaceHolder sh) {
                haveSurface = false;
                if (!started) return;
                Native.pause(true);
                Native.surfaceChanged(null);   // returns once the game has let it go
            }
            @Override public void surfaceChanged(SurfaceHolder sh, int f, int w, int ht) {
                // the first landscape surface: the activity can start upright for a moment
                if (started || w < ht) return;
                started = true;
                haveSurface = true;
                Surface s = sh.getSurface();
                if (Build.VERSION.SDK_INT >= 30) s.setFrameRate(60f, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE);
                Native.surface(s, Math.round(getWindowManager().getDefaultDisplay().getRefreshRate()));
                h.postDelayed(() -> Native.refresh(Math.round(getWindowManager().getDefaultDisplay().getRefreshRate())), 1000);   // after a mode switch
                new Thread(() -> game(), "bmx2").start();
            }
        });
        ((InputManager) getSystemService(Context.INPUT_SERVICE)).registerInputDeviceListener(this, h);
        pads.scan();
        touch.setPadConnected(pads.any());
        h.post(rumbleLoop);
        if (Build.VERSION.SDK_INT >= 33)   // Android 13+: the back gesture (predictive Back skips onKeyDown from 16 on)
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(android.window.OnBackInvokedDispatcher.PRIORITY_DEFAULT, () -> { if (started) Native.back(); });
    }
    private final Runnable rumbleLoop = new Runnable() { @Override public void run() { pads.rumble(); touch.setMenuOpen(Native.menuOpen()); h.postDelayed(this, 50); } };
    @Override protected void onDestroy() {
        h.removeCallbacksAndMessages(null);
        ((InputManager) getSystemService(Context.INPUT_SERVICE)).unregisterInputDeviceListener(this);
        if (displays != null) ((android.hardware.display.DisplayManager) getSystemService(Context.DISPLAY_SERVICE)).unregisterDisplayListener(displays);
        super.onDestroy();
    }
    private android.hardware.display.DisplayManager.DisplayListener displays;

    /** The game makes 60 frames a second: on a 90 or 120 Hz screen, ask for its 60 Hz mode while the game shows
     *  (at 90 Hz each frame would show for 1 or 2 refreshes: uneven). The game learns the rate (Native.refresh). */
    private void sixtyHz() {
        android.view.Display d = getWindowManager().getDefaultDisplay();
        android.view.Display.Mode cur = d.getMode(), best = null;
        for (android.view.Display.Mode m : d.getSupportedModes())
            if (m.getPhysicalWidth() == cur.getPhysicalWidth() && m.getPhysicalHeight() == cur.getPhysicalHeight() && Math.abs(m.getRefreshRate() - 60f) < 1f) best = m;
        if (best != null && best.getModeId() != cur.getModeId()) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.preferredDisplayModeId = best.getModeId();
            getWindow().setAttributes(lp);
        }
        ((android.hardware.display.DisplayManager) getSystemService(Context.DISPLAY_SERVICE)).registerDisplayListener(displays = new android.hardware.display.DisplayManager.DisplayListener() {
            @Override public void onDisplayAdded(int id) {}
            @Override public void onDisplayRemoved(int id) {}
            @Override public void onDisplayChanged(int id) {
                if (id == d.getDisplayId() && started) Native.refresh(Math.round(d.getRefreshRate()));
            }
        }, h);
    }

    private static void immersive(View v) {
        v.setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
    }

    private void resumeIfReady() { if (started && resumed && haveSurface) Native.pause(false); }
    @Override protected void onResume() { super.onResume(); resumed = true; immersive(getWindow().getDecorView()); resumeIfReady(); }
    @Override protected void onPause() { super.onPause(); resumed = false; if (started) Native.pause(true); }
    @Override public void onWindowFocusChanged(boolean f) { super.onWindowFocusChanged(f); if (f) immersive(getWindow().getDecorView()); }

    // ---- input: pads first, then the phone's own Back button opens the in-game menu
    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        if (pads.key(e)) { touch.setPadConnected(true); return true; }
        if (e.getKeyCode() == KeyEvent.KEYCODE_BACK) {
            if (e.getAction() == KeyEvent.ACTION_DOWN && e.getRepeatCount() == 0 && started) Native.back();
            return true;
        }
        return super.dispatchKeyEvent(e);
    }
    @Override public boolean dispatchGenericMotionEvent(MotionEvent e) {
        if (pads.motion(e)) { touch.setPadConnected(true); return true; }
        return super.dispatchGenericMotionEvent(e);
    }
    @Override public void onInputDeviceAdded(int id) { if (Pads.isPad(InputDevice.getDevice(id))) { pads.scan(); touch.setPadConnected(true); } }
    @Override public void onInputDeviceRemoved(int id) { pads.removed(id); touch.setPadConnected(pads.any()); }
    @Override public void onInputDeviceChanged(int id) {}

    private void game() {
        File ext = getExternalFilesDir(null);
        try {
            Pack p = Pack.installed(this);
            if (p == null) throw new IOException("no game pack: import one first");
            File dir = new File(getFilesDir(), "play");   // the memory card and settings live here
            dir.mkdirs();
            File elf = new File(dir, "SLUS_201.59");
            if (!elf.exists() || elf.length() != p.elf.length()) Files.copy(p.elf.toPath(), elf.toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING);
            File ini = new File(dir, "bmx2.ini");
            if (!ini.exists()) Files.write(ini.toPath(), "gamepad = 1\npad1 = gamepad1\npad2 = gamepad\nscale = 2\n".getBytes());
            String e = Native.load(p.code.getPath());
            if (e != null) throw new IOException(e);
            List<String> env = new ArrayList<>(), args = new ArrayList<>();
            String script = getIntent().getStringExtra("script"), more = getIntent().getStringExtra("env");
            if (script != null) env.add("PAD_SCRIPT=" + script);
            if (more != null) for (String x : more.split(" ")) if (!x.isEmpty()) env.add(x);
            args.add("bmx2");
            int scale = getIntent().getIntExtra("scale", 0), frames = getIntent().getIntExtra("frames", 0);
            if (scale > 0) { args.add("--scale"); args.add(Integer.toString(scale)); }
            if (frames > 0) { args.add("--frames"); args.add(Integer.toString(frames)); }
            String extra = getIntent().getStringExtra("args");   // tests: more words for the game, e.g. --log-frames
            if (extra != null) for (String x : extra.split(" ")) if (!x.isEmpty()) args.add(x);
            args.add("--image"); args.add(p.disc.getPath());
            args.add(dir.getPath());
            String speed = MainActivity.debug(this) ? new File(ext, "speed.txt").getPath() : null;   // the speed log: test builds only
            int r = Native.run(new File(ext, "log.txt").getPath(), speed, env.toArray(new String[0]), args.toArray(new String[0]));
            throw new IOException("the game ended at once (" + r + ")");   // run() ends the process when the game ends
        } catch (Throwable e) {
            Log.e(MainActivity.TAG, "game", e);
            try { Files.write(new File(ext, "log.txt").toPath(), ("RUN FAILED: " + e + "\n").getBytes()); } catch (IOException x) { Log.e(MainActivity.TAG, "log.txt", x); }
            // this process cannot start a game again (started, a half-loaded library): show why, then end it
            runOnUiThread(() -> { android.widget.Toast.makeText(this, "The game could not start: " + e.getMessage(), android.widget.Toast.LENGTH_LONG).show(); finish(); });
            new Handler(Looper.getMainLooper()).postDelayed(Native::quit, 3500);   // not h: onDestroy clears it
        }
    }
}
