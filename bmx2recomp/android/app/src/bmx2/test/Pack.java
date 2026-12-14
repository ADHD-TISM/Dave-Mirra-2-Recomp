package bmx2.test;

import android.content.Context;
import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/** The game pack the player's PC makes (step 5): a zip with
 *    pack.txt      "abi=<n>" (the game file version; Native.abi() must match), more lines ignored
 *    libgame.so    the translated game code, arm64
 *    SLUS_201.59   the game's program from the disc
 *    disc.bin | disc.chd   the disc image
 *  Imported into the app's private folder files/pack. NEVER publish a pack: it holds the game. */
final class Pack {
    static final String[] DISCS = { "disc.bin", "disc.chd", "disc.iso" };
    final File code, elf, disc;
    private Pack(File dir, File disc) { code = new File(dir, "libgame.so"); elf = new File(dir, "SLUS_201.59"); this.disc = disc; }

    static File dir(Context c) { return new File(c.getFilesDir(), "pack"); }

    /** an import is running in this process: installed() must not repair the folders under it */
    private static final java.util.concurrent.atomic.AtomicBoolean importing = new java.util.concurrent.atomic.AtomicBoolean();

    /** the imported pack, or null */
    static Pack installed(Context c) {
        File d = dir(c), old = new File(c.getFilesDir(), "pack.old");
        if (!importing.get()) {
            if (!d.exists() && old.exists()) old.renameTo(d);   // the app ended between the two renames of an import
            if (d.exists() && old.exists()) wipe(old);
        }
        if (!new File(d, "libgame.so").canRead() || !new File(d, "SLUS_201.59").canRead() || abiOf(new File(d, "pack.txt")) != Native.abi()) return null;
        for (String n : DISCS) { File f = new File(d, n); if (f.canRead()) return new Pack(d, f); }
        return null;
    }

    /** files/pack holds a pack made for another app version (an update changed it): its version, else -1 */
    static int stale(Context c) {
        File t = new File(dir(c), "pack.txt");
        if (!t.exists()) return -1;
        int a = abiOf(t);
        return a != Native.abi() ? a : -1;
    }

    static int abiOf(File f) {
        try (BufferedReader r = new BufferedReader(new InputStreamReader(new FileInputStream(f), StandardCharsets.UTF_8))) {
            for (String l; (l = r.readLine()) != null; ) if (l.trim().startsWith("abi=")) return Integer.parseInt(l.trim().substring(4).trim());
        } catch (IOException | NumberFormatException e) { /* no version: not a pack */ }
        return -1;
    }

    interface Progress { void at(long bytes, String what); }

    private static boolean wanted(String n) {
        if (n.equals("pack.txt") || n.equals("libgame.so") || n.equals("SLUS_201.59")) return true;
        for (String d : DISCS) if (n.equals(d)) return true;
        return false;
    }

    /** reads a pack zip into files/pack (the old pack stays until the new one is complete); null or why it failed */
    static String importZip(Context c, InputStream in, Progress p) throws IOException {
        return guarded(c, tmp -> {
            long total = 0;
            try (ZipInputStream z = new ZipInputStream(in)) {
                for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
                    String n = e.getName();
                    if (e.isDirectory() || !wanted(n)) continue;   // only these names, at the top: nothing can land outside tmp
                    File f = new File(tmp, n);
                    if (f.exists()) return "the pack holds " + n + " twice";
                    total = copy(z, f, n.equals("libgame.so"), total, n, p);
                }
            }
            return null;
        });
    }

    private interface Fill { String into(File tmp) throws IOException; }
    /** one import at a time; files/pack.new is always removed unless it became the pack */
    private static String guarded(Context c, Fill fill) throws IOException {
        if (!importing.compareAndSet(false, true)) return "another import is still running";
        File tmp = new File(c.getFilesDir(), "pack.new");
        try {
            wipe(tmp);
            if (!tmp.mkdirs()) throw new IOException("cannot make " + tmp);
            String why = fill.into(tmp);
            return why != null ? why : finish(c, tmp);
        } finally {
            wipe(tmp);   // gone already when finish() moved it into place
            importing.set(false);
        }
    }

    /** test builds: the three files copied by adb into the app's external folder (pack.txt made here) */
    static String importLoose(Context c, File ext, Progress p) throws IOException {
        return guarded(c, tmp -> {
            long total = 0;
            for (String n : new String[] { "libgame.so", "SLUS_201.59", "disc.bin", "disc.chd" }) {
                File f = new File(ext, n);
                if (!f.canRead()) continue;
                try (InputStream i = new FileInputStream(f)) { total = copy(i, new File(tmp, n), n.equals("libgame.so"), total, n, p); }
            }
            try (OutputStream o = new FileOutputStream(new File(tmp, "pack.txt"))) { o.write(("abi=" + Native.abi() + "\nfrom=adb\n").getBytes(StandardCharsets.UTF_8)); }
            return null;
        });
    }

    private static long copy(InputStream i, File f, boolean readOnly, long total, String what, Progress p) throws IOException {
        try (OutputStream o = new FileOutputStream(f)) {
            // Android 14+ loads code only from a read-only file: read-only before the content, as its documentation asks
            if (readOnly && !f.setReadOnly()) throw new IOException("cannot make " + f + " read-only");
            byte[] buf = new byte[1 << 20];
            long next = total;
            for (int n; (n = i.read(buf)) > 0; ) {
                o.write(buf, 0, n); total += n;
                if (total >= next) { p.at(total, what); next = total + (16 << 20); }
            }
        }
        return total;
    }

    private static String finish(Context c, File tmp) throws IOException {
        int abi = abiOf(new File(tmp, "pack.txt"));
        String why = abi < 0 ? "this is not a game pack (no pack.txt)"
            : abi != Native.abi() ? "this game pack is version " + abi + "; this app needs version " + Native.abi() + ". Make the pack again with the newest PC setup."
            : !new File(tmp, "libgame.so").exists() ? "the pack has no libgame.so"
            : !new File(tmp, "SLUS_201.59").exists() ? "the pack has no SLUS_201.59"
            : null;
        boolean disc = false;
        for (String n : DISCS) disc |= new File(tmp, n).exists();
        if (why == null && !disc) why = "the pack has no disc image";
        // not loaded here (that would run its code in this process): the game loads it, checking its version and parts
        if (why == null && !arm64Elf(c, new File(tmp, "libgame.so"))) why = "libgame.so is not a 64-bit ARM library";
        if (why != null) return why;   // guarded() removes tmp
        // the old pack stays whole until the new one is in place (installed() puts it back if the app ends between)
        File d = dir(c), old = new File(c.getFilesDir(), "pack.old");
        wipe(old);
        if (d.exists() && !d.renameTo(old)) throw new IOException("cannot move the old pack aside");
        if (!tmp.renameTo(d)) { old.renameTo(d); throw new IOException("cannot move the pack into place"); }
        wipe(old);
        return null;
    }

    private static boolean arm64Elf(Context c, File f) {
        byte[] h = new byte[20];
        try (InputStream i = new FileInputStream(f)) {
            if (i.read(h) != 20) return false;
        } catch (IOException e) { return false; }
        // ELF, 64-bit, little-endian, shared object (3), machine AArch64 (183); x86-64 (62) when the app's own library is
        // x86-64 (the test build on an emulator). Not os.arch: x86 Chromebooks run this arm64 app by translation
        int machine = c.getApplicationInfo().nativeLibraryDir.endsWith("x86_64") ? 62 : 183;
        return h[0] == 0x7f && h[1] == 'E' && h[2] == 'L' && h[3] == 'F' && h[4] == 2 && h[5] == 1 && h[16] == 3 && (h[18] & 0xff) == machine && h[19] == 0;
    }

    static void wipe(File f) {
        File[] l = f.listFiles();
        if (l != null) for (File x : l) wipe(x);
        f.delete();
    }
}
