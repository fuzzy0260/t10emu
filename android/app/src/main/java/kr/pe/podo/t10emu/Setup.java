package kr.pe.podo.t10emu;

import android.Manifest;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.List;
import java.util.Locale;

/** Where things are: the update archives and the installed versions (in the app's own storage), and the user's folder. */
final class Setup {
    static File firmware(Context c) { return new File(c.getFilesDir(), "firmware"); }
    static File data(Context c) { return new File(c.getFilesDir(), "data"); }
    static List<Native.Version> versions(Context c) { return Native.versions(firmware(c).getPath(), new File(data(c), "ui").getPath()); }
    private static SharedPreferences prefs(Context c) { return c.getSharedPreferences("setup", Context.MODE_PRIVATE); }

    static File music(Context c) {
        String p = prefs(c).getString("music", null);
        if (p != null) return new File(p);
        return new File(Environment.getExternalStorageDirectory(), "t10emu");
    }
    static void setMusic(Context c, File f) { prefs(c).edit().putString("music", f.getPath()).apply(); }

    /** The version in use; empty: the emulator chooses. */
    static String version(Context c) { return prefs(c).getString("version", ""); }
    static void setVersion(Context c, String v) { prefs(c).edit().putString("version", v).apply(); }

    /** A large display and large keys, instead of the whole player. */
    static boolean large(Context c) { return prefs(c).getBoolean("large", false); }
    static void setLarge(Context c, boolean v) { prefs(c).edit().putBoolean("large", v).apply(); }

    /** Start at full volume, start-up sound included; otherwise as the firmware does (12, then the last volume but 15 at most). */
    static boolean fullVolume(Context c) { return prefs(c).getBoolean("full_volume", true); }
    static void setFullVolume(Context c, boolean v) { prefs(c).edit().putBoolean("full_volume", v).apply(); }
    static int startVolume(Context c) { return fullVolume(c) ? 30 : 0; }

    /** Go on exactly where the last session ended; otherwise the player starts afresh, with its settings kept. */
    static boolean resume(Context c) { return prefs(c).getBoolean("resume", false); }
    static void setResume(Context c, boolean v) { prefs(c).edit().putBoolean("resume", v).apply(); }

    /** Leaving the app leaves the player's display behind in a small window. */
    static boolean pip(Context c) { return prefs(c).getBoolean("pip", true); }
    static void setPip(Context c, boolean v) { prefs(c).edit().putBoolean("pip", v).apply(); }

    static boolean hasFirmware(Context c) {
        String[] z = firmware(c).list((d, n) -> n.toLowerCase(Locale.ROOT).endsWith(".zip")), u = new File(data(c), "ui").list();
        return (z != null && z.length > 0) || (u != null && u.length > 0);
    }
    /** May the app read and write the user's folder? Before Android 11 this is an ordinary permission. */
    static boolean files(Context c) {
        if (Build.VERSION.SDK_INT >= 30) return Environment.isExternalStorageManager();
        return c.checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED
                && c.checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
    }
    static boolean ready(Context c) { return files(c) && hasFirmware(c); }

    /** Copies one of Samsung's update archives into the app. It is kept only if there is a YP-T10 firmware in it. */
    static void importFirmware(Context c, Uri zip) throws IOException {
        String name = "update.zip";
        try (Cursor q = c.getContentResolver().query(zip, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (q != null && q.moveToFirst() && q.getString(0) != null) name = q.getString(0);
        }
        name = name.replaceAll("[^A-Za-z0-9._-]", "_").replaceFirst("^\\.+", "");
        if (!name.toLowerCase(Locale.ROOT).endsWith(".zip")) name += ".zip";
        File tmp = new File(c.getCacheDir(), "import"), f = new File(tmp, name), to = new File(firmware(c), name);
        delete(tmp);
        if (!tmp.mkdirs() || (!firmware(c).isDirectory() && !firmware(c).mkdirs())) throw new IOException("mkdir");
        try {
            try (InputStream in = c.getContentResolver().openInputStream(zip); FileOutputStream o = new FileOutputStream(f)) {
                if (in == null) throw new IOException(name);
                byte[] b = new byte[1 << 16];
                long total = 0;
                for (int k; (k = in.read(b)) > 0; o.write(b, 0, k)) if ((total += k) > (400L << 20)) throw new IOException(c.getString(R.string.bad_zip));
            }
            if (Native.versions(tmp.getPath(), new File(tmp, "none").getPath()).isEmpty()) throw new IOException(c.getString(R.string.bad_zip));
            if (!f.renameTo(to)) throw new IOException("rename");
        } finally { delete(tmp); }
    }
    private static void delete(File f) {
        File[] l = f.listFiles();
        if (l != null) for (File x : l) x.delete();
        f.delete();
    }

    /** The real path behind a folder picked in the system's dialog, or null (cloud folders have none). */
    static File path(Uri tree) {
        if (!"com.android.externalstorage.documents".equals(tree.getAuthority())) return null;
        String[] id = DocumentsContract.getTreeDocumentId(tree).split(":", 2);
        File root = id[0].equals("primary") ? Environment.getExternalStorageDirectory() : new File("/storage", id[0]);
        File f = id.length > 1 && !id[1].isEmpty() ? new File(root, id[1]) : root;
        return f.isDirectory() ? f : null;
    }
    private Setup() { }
}
