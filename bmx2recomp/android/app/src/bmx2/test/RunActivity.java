package bmx2.test;

import android.app.Activity;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowManager;
import android.widget.TextView;
import java.io.File;
import java.io.IOException;
import java.util.ArrayList;
import java.util.List;

/** One run of the game with no picture, in its own process (the game ends the process). */
public class RunActivity extends Activity {
    // the scripted Woodward ride (NOTES.md); the same one in android/compare_run.sh
    static final String RIDE = "1000:start,1010:-,2600:x,2610:-,3000:x,3010:-,3400:x,3410:-,4000:x,4010:-,4400:x,4410:-,4800:x,4810:-,"
        + "5200:x,5210:-,5600:x,5610:-,7000:x,7010:-,7300:x,7310:-,7600:x,7610:-,7900:up";
    private static boolean started;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (getIntent().getBooleanExtra("picture", false)) { picture(); return; }
        TextView t = new TextView(this);
        t.setFitsSystemWindows(true);
        setContentView(t);
        File ext = getExternalFilesDir(null), speed = new File(ext, "speed.txt");
        boolean turbo = getIntent().getBooleanExtra("turbo", false), threads = getIntent().getBooleanExtra("threads", true);
        int frames = getIntent().getIntExtra("frames", 10000);
        Handler h = new Handler(Looper.getMainLooper());
        h.post(new Runnable() { @Override public void run() {
            t.setText("Running the scripted ride with no picture. Keep this screen open.\n\n" + MainActivity.tail(MainActivity.text(speed), 12));
            h.postDelayed(this, 1000);
        } });
        if (started) return;   // a rotation, not a new run
        started = true;
        new Thread(() -> {
            try {
                // NOTE: the run always starts with an empty memory card, so every run does the same thing
                File dir = new File(getFilesDir(), "run");
                wipe(dir);
                dir.mkdirs();
                java.nio.file.Files.copy(new File(ext, "SLUS_201.59").toPath(), new File(dir, "SLUS_201.59").toPath());
                java.nio.file.Files.write(new File(dir, "bmx2.ini").toPath(), "gamepad = 0\nvolume = 5\n".getBytes());
                String e = Native.load(MainActivity.install(this, "libgame.so", true).getPath());
                if (e != null) throw new IOException(e);
                List<String> env = new ArrayList<>(), args = new ArrayList<>();
                env.add("PAD_SCRIPT=" + RIDE);
                if (!threads) env.add("GS_THREAD=0");
                if (getIntent().getBooleanExtra("exact", false)) { env.add("GS_HASH=1"); env.add("EE_DUMP=" + new File(ext, "ee.bin")); }
                args.add("bmx2");
                if (turbo) args.add("--turbo");
                args.add("--no-window");
                args.add("--frames"); args.add(Integer.toString(frames));
                args.add("--image"); args.add(new File(ext, "disc.bin").getPath());
                args.add(dir.getPath());
                Native.run(new File(ext, "log.txt").getPath(), speed.getPath(), env.toArray(new String[0]), args.toArray(new String[0]));
            } catch (Throwable e) {
                Log.e(MainActivity.TAG, "run", e);
                try { java.nio.file.Files.write(new File(ext, "log.txt").toPath(), ("RUN FAILED: " + e + "\n").getBytes()); } catch (IOException x) { Log.e(MainActivity.TAG, "log.txt", x); }
                runOnUiThread(() -> { h.removeCallbacksAndMessages(null); t.setText("The run failed: " + e); });
            }
        }, "bmx2").start();
    }

    /** The ride, drawn on the screen. */
    private void picture() {
        SurfaceView v = new SurfaceView(this);
        v.setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
        setContentView(v);
        v.getHolder().addCallback(new SurfaceHolder.Callback() {
            @Override public void surfaceCreated(SurfaceHolder h) {}
            @Override public void surfaceDestroyed(SurfaceHolder h) { if (started) Native.quit(); }
            @Override public void surfaceChanged(SurfaceHolder h, int f, int w, int ht) {
                // the first landscape surface: the activity can start upright for a moment
                if (started || w < ht) return;
                started = true;
                Surface s = h.getSurface();
                if (android.os.Build.VERSION.SDK_INT >= 30) s.setFrameRate(60f, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE);
                Native.surface(s, Math.round(getWindowManager().getDefaultDisplay().getRefreshRate()));
                new Thread(() -> game(), "bmx2").start();
            }
        });
    }

    private void game() {
        File ext = getExternalFilesDir(null);
        try {
            File dir = new File(getFilesDir(), "run");
            wipe(dir);
            dir.mkdirs();
            java.nio.file.Files.copy(new File(ext, "SLUS_201.59").toPath(), new File(dir, "SLUS_201.59").toPath());
            java.nio.file.Files.write(new File(dir, "bmx2.ini").toPath(), "gamepad = 0\nvolume = 5\n".getBytes());
            String e = Native.load(MainActivity.install(this, "libgame.so", true).getPath());
            if (e != null) throw new IOException(e);
            List<String> env = new ArrayList<>(), args = new ArrayList<>();
            String script = getIntent().getStringExtra("script"), more = getIntent().getStringExtra("env");
            env.add("PAD_SCRIPT=" + (script != null ? script : RIDE));
            if (more != null) for (String x : more.split(" ")) env.add(x);
            args.add("bmx2");
            if (getIntent().getBooleanExtra("turbo", false)) args.add("--turbo");
            args.add("--log-frames");
            args.add("--scale"); args.add(Integer.toString(getIntent().getIntExtra("scale", 2)));
            args.add("--frames"); args.add(Integer.toString(getIntent().getIntExtra("frames", 12000)));
            args.add("--image"); args.add(new File(ext, "disc.bin").getPath());
            args.add(dir.getPath());
            Native.run(new File(ext, "log.txt").getPath(), new File(ext, "speed.txt").getPath(), env.toArray(new String[0]), args.toArray(new String[0]));
        } catch (Throwable e) {
            Log.e(MainActivity.TAG, "picture", e);
            finish();
        }
    }

    private static void wipe(File f) {
        File[] l = f.listFiles();
        if (l != null) for (File x : l) wipe(x);
        f.delete();
    }
}
