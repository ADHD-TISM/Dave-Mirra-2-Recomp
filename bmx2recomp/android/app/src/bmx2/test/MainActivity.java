package bmx2.test;

import android.app.Activity;
import android.content.Intent;
import android.os.Build;
import android.os.Bundle;
import android.util.Log;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/** Shows the loading test and the last run's result; starts a run. */
public class MainActivity extends Activity {
    static final String TAG = "bmx2test";
    private TextView out;
    private Button[] buttons;
    private Button playButton;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        LinearLayout l = new LinearLayout(this);
        l.setOrientation(LinearLayout.VERTICAL);
        l.setFitsSystemWindows(true);
        playButton = button(l, "Play", () -> play());
        button(l, "Import a game pack", () -> pickPack());
        button(l, "Licences", () -> licences());
        if (debug(this)) buttons = new Button[] {   // the test build only (debuggable): never in the release
            button(l, "Import the files copied by adb", () -> importLoose()),
            button(l, "1. Loading test", () -> loadTest()),
            button(l, "Picture: ride Woodward", () -> picture()),
            button(l, "2. Speed test: real time (3 min)", () -> start(false, true)),
            button(l, "3. Speed test: as fast as it goes", () -> start(true, true)),
            button(l, "4. Exactness test (1 thread)", () -> start(true, false)),
        };
        out = new TextView(this);
        out.setTextIsSelectable(true);
        out.setTextSize(debug(this) ? 12 : 16);
        out.setPadding(24, 24, 24, 24);
        ScrollView s = new ScrollView(this);
        s.addView(out);
        l.addView(s);
        setContentView(l);
        auto(getIntent());
    }
    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); setIntent(i); auto(i); }
    /** The test build (debuggable): its test buttons and adb commands. build_release.sh turns the flag off. */
    static boolean debug(android.content.Context c) { return (c.getApplicationInfo().flags & android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE) != 0; }
    private void auto(Intent i) {
        if (!debug(this)) return;   // the release takes no commands from other apps or adb
        String auto = i.getStringExtra("auto");   // adb: am start -n bmx2.test/.MainActivity --es auto load|real|turbo|exact
        if ("play".equals(auto)) play();
        else if ("import".equals(auto)) importLoose();
        else if ("importzip".equals(auto)) runImport("pack.zip", () -> {   // adb test: the pack pushed as files/pack.zip
            try (InputStream in = new FileInputStream(new File(getExternalFilesDir(null), "pack.zip"))) { return Pack.importZip(this, in, this::progress); }
        });
        else if ("picture".equals(auto)) picture();
        else if ("load".equals(auto)) loadTest();
        else if ("real".equals(auto)) start(false, true);
        else if ("turbo".equals(auto)) start(true, true);
        else if ("exact".equals(auto)) start(true, false);
        else if ("exactmt".equals(auto)) start(true, true, true);
    }

    @Override protected void onResume() { super.onResume(); shown = this; refresh(); }
    @Override protected void onPause() { if (shown == this) shown = null; super.onPause(); }
    private void refresh() {
        Pack p = Pack.installed(this);
        String done = busy == null && result != null ? result + "\n\n" : "";   // the last import's result
        if (!debug(this)) {   // the release: only what a player needs
            String last = tail(text(new File(getExternalFilesDir(null), "log.txt")), 3);
            String steps = "\n\nSet up once, in 3 steps:\n\n"
                + "1. On your PC, open RecompLauncher and choose Dave Mirra Freestyle BMX 2. Tick \"Also make the Android game file\" and run the setup. "
                + "It makes \"Dave Mirra 2 - Android game pack.zip\" (about 700 MB) in the game's folder.\n\n"
                + "2. Copy that file to this phone, for example to its Download folder over a USB cable. "
                + "It holds your game: do not share it.\n\n"
                + "3. Press \"Import a game pack\" above and pick the file. When the import is done, you can delete the zip.";
            String none = Pack.stale(this) >= 0
                ? "Your game pack was made for an older version of this app. Make it again with the newest PC setup." + steps
                : "No game pack yet." + steps;
            playButton.setEnabled(p != null && busy == null);
            out.setText(done + (busy != null ? busy : p != null ? "Game pack ready. Press Play." : none)
                + (last.contains("RUN FAILED: ") ? "\n\nThe last start failed:\n" + last.substring(last.indexOf("RUN FAILED: ") + 12).split("\n")[0] : ""));
            return;
        }
        out.setText(done + (busy != null ? busy + "\n\n" : p != null ? "Game pack ready: " + p.disc.getName() + "\n" : "No game pack yet: import one.\n")
            + Build.MANUFACTURER + " " + Build.MODEL + ", Android " + Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + ")\n"
            + missing() + "\n" + text(new File(getFilesDir(), "load.txt")) + "\n" + tail(text(new File(getExternalFilesDir(null), "speed.txt")), 30)
            + "\n" + tail(text(new File(getExternalFilesDir(null), "log.txt")), 14));
    }

    // ---- the game pack and playing ------------------------------------------------------------
    private static final int PICK = 1;
    // process-wide, so a recreated screen (rotation, theme) still knows about a running import and its result
    private static volatile String busy;   // an import in progress: what it is doing
    private static volatile String result;   // the last import's result, shown until the next import
    private static volatile MainActivity shown;   // the screen to update

    private void play() {
        if (busy != null) return;
        if (Pack.installed(this) == null) { out.setText("No game pack yet: import one first."); return; }
        android.content.Intent g = debug(this) ? getIntent() : new Intent();   // test options only in the test build
        startActivity(new Intent(this, GameActivity.class).putExtra("script", g.getStringExtra("script")).putExtra("env", g.getStringExtra("env"))
            .putExtra("scale", g.getIntExtra("scale", 0)).putExtra("frames", g.getIntExtra("frames", 0)).putExtra("args", g.getStringExtra("args")));
    }
    private void pickPack() {
        if (busy != null) return;
        startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), PICK);
    }
    @Override protected void onActivityResult(int req, int res, Intent data) {
        super.onActivityResult(req, res, data);
        if (req != PICK || res != RESULT_OK || data == null || data.getData() == null) return;
        android.net.Uri u = data.getData();
        runImport("the game pack", () -> {
            try (InputStream i = getContentResolver().openInputStream(u)) {
                if (i == null) return "cannot open the file";
                return Pack.importZip(this, i, this::progress);
            }
        });
    }
    private void importLoose() { runImport("the files copied by adb", () -> Pack.importLoose(this, getExternalFilesDir(null), this::progress)); }
    private interface Job { String run() throws IOException; }
    private void runImport(String what, Job j) {
        if (busy != null) return;
        busy = "Importing " + what + "..."; result = null;
        onResumeText();
        new Thread(() -> {
            String r;
            try { String e = j.run(); r = e == null ? "Game pack imported. Press Play." : "Not imported: " + e; }
            catch (Throwable t) { Log.e(TAG, "import", t); r = "Not imported: " + t; }
            Log.i(TAG, "import: " + r);
            final String msg = r;
            busy = null; result = msg;
            MainActivity a = shown;
            if (a != null) a.runOnUiThread(a::onResumeText);
        }, "import").start();
    }
    private void progress(long bytes, String what) {
        busy = "Importing: " + what + ", " + (bytes >> 20) + " MB so far";
        MainActivity a = shown;
        if (a != null) a.runOnUiThread(a::onResumeText);
    }

    /** the third-party licences (assets/NOTICES.txt, made by android/notices.py) */
    private void licences() {
        try (InputStream i = getAssets().open("NOTICES.txt")) {
            java.io.ByteArrayOutputStream b = new java.io.ByteArrayOutputStream();   // readAllBytes needs API 33
            byte[] buf = new byte[8192];
            for (int n; (n = i.read(buf)) > 0; ) b.write(buf, 0, n);
            out.setText(new String(b.toByteArray(), StandardCharsets.UTF_8));
        } catch (IOException e) { out.setText("The licence notices are missing: " + e); }
    }

    private Button button(LinearLayout l, String t, Runnable r) {
        Button b = new Button(this);
        b.setText(t);
        b.setOnClickListener(v -> r.run());
        l.addView(b);
        return b;
    }

    private String missing() {
        StringBuilder s = new StringBuilder();
        for (String n : new String[] { "libgame.so", "SLUS_201.59", "disc.bin" })
            if (!new File(getExternalFilesDir(null), n).canRead()) s.append("MISSING: ").append(n).append('\n');
        return s.length() == 0 ? "All 3 game files are here.\n" : s + "Copy them to " + getExternalFilesDir(null) + "\n";
    }

    /** Copies libgame.so into private storage (read-only unless asked) and returns it. */
    static File install(Activity a, String name, boolean readOnly) throws IOException {
        File dir = new File(a.getFilesDir(), "game"), f = new File(dir, name);
        dir.mkdirs();
        Files.deleteIfExists(f.toPath());
        try (InputStream i = new FileInputStream(new File(a.getExternalFilesDir(null), "libgame.so")); OutputStream o = new FileOutputStream(f)) {
            // before the content, as Android's documentation asks; the open stream can still write
            if (readOnly && !f.setReadOnly()) throw new IOException("cannot make it read-only");
            byte[] buf = new byte[1 << 16];
            for (int n; (n = i.read(buf)) > 0; ) o.write(buf, 0, n);
        }
        return f;
    }

    /** Can Android load code from private storage? */
    private void loadTest() {
        StringBuilder s = new StringBuilder("Loading test, API " + Build.VERSION.SDK_INT + ", app targets " + getApplicationInfo().targetSdkVersion + "\n");
        try {
            String e = Native.probe(install(this, "t1.so", true).getPath());
            s.append("dlopen, read-only file: ").append(e == null ? "OK" : e).append('\n');
            s.append("System.load, read-only file: ").append(sysLoad(install(this, "t2.so", true))).append('\n');
            e = Native.probe(install(this, "t3.so", false).getPath());
            s.append("dlopen, writable file: ").append(e == null ? "OK" : e).append('\n');
            s.append("System.load, writable file: ").append(sysLoad(install(this, "t4.so", false))).append('\n');
            e = Native.load(install(this, "t5.so", true).getPath());
            s.append("Game code ready: ").append(e == null ? "OK" : e).append('\n');
        } catch (IOException e) { s.append(e).append('\n'); }
        Log.i(TAG, s.toString());
        try { Files.write(new File(getFilesDir(), "load.txt").toPath(), s.toString().getBytes(StandardCharsets.UTF_8)); } catch (IOException e) { Log.e(TAG, "load.txt", e); }
        onResumeText();
    }
    private void onResumeText() { if (out != null) refresh(); }

    private static String sysLoad(File f) {
        try { System.load(f.getPath()); return "OK"; } catch (Throwable t) { return t.toString(); }
    }

    private void picture() {
        startActivity(new Intent(this, RunActivity.class).putExtra("picture", true).putExtra("turbo", getIntent().getBooleanExtra("turbo", false))
            .putExtra("scale", getIntent().getIntExtra("scale", 2)).putExtra("frames", getIntent().getIntExtra("frames", 12000))
            .putExtra("script", getIntent().getStringExtra("script")).putExtra("env", getIntent().getStringExtra("env")));
    }
    private void start(boolean turbo, boolean threads) { start(turbo, threads, !threads); }
    private void start(boolean turbo, boolean threads, boolean exact) {
        startActivity(new Intent(this, RunActivity.class).putExtra("turbo", turbo).putExtra("threads", threads).putExtra("exact", exact)
            .putExtra("frames", getIntent().getIntExtra("frames", 10000)));
    }

    static String text(File f) {
        try { return new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8); } catch (IOException e) { return ""; }
    }
    static String tail(String s, int lines) {
        String[] l = s.split("\n");
        StringBuilder r = new StringBuilder();
        for (int i = Math.max(0, l.length - lines); i < l.length; i++) r.append(l[i]).append('\n');
        return r.toString();
    }
}
