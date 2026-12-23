package kr.pe.podo.t10emu;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/** The emulator (src/main/cpp/t10jni.c). */
final class Native {
    static { System.loadLibrary("t10emu"); }
    /** Touch keys; the values are those in button_map.png. POWER and HOLD are the switch on the side: HOLD changes with every press. */
    static final int LEFT = 0x02, BACK = 0x04, UP = 0x08, OK = 0x10, MENU = 0x20, RIGHT = 0x40, DOWN = 0x80, POWER = 1, HOLD = 3;
    /** In the order of Status.light. */
    static final int[] KEYS = {LEFT, BACK, UP, OK, MENU, RIGHT, DOWN};
    static final int ON = 0, BOOTING = 1, OFF = 2, FAILED = 3, INSTALLING = 4;
    static final int STOPPED = 0, PAUSED = 3;

    static native void start(byte[] firmware, byte[] data, byte[] user, byte[] ui, int secondsEast, int startVolume, boolean resume);
    static native void stop();
    static native void button(int button, boolean down);
    static final int PLAY = 0, PAUSE = 1, NEXT = 2, PREVIOUS = 3;
    /** The phone's media keys. In a menu of the player NEXT and PREVIOUS do nothing, and PAUSE stops the whole player. */
    static native void media(int what);
    static native void powerCycle();
    /** 1..30: start-up sound and volume at every switch-on from now on; 0: the firmware's own. */
    static native void startVolume(int v);
    static native void setVisible(boolean v);
    static native void allowMic(boolean v);
    static native int screen(int[] argb, int serial);
    static native void status(int[] out);
    private static native void select(byte[] name);
    private static native byte[] versions(byte[] firmware, byte[] installed);
    private static native byte[] text(int which);

    /** Switches the player off and on again as this version (installed first when needed). */
    static void select(String name) { select(name.getBytes(StandardCharsets.UTF_8)); }

    /** One firmware version, or one of its user interfaces: T10V306MSC, T10V307MSC_Night. */
    static final class Version {
        final String name;
        final boolean installed;
        Version(String name, boolean installed) { this.name = name; this.installed = installed; }
        @Override public String toString() { return name.replaceFirst("^T10V(\\d)(\\d\\d)(MSC|MTP)", "V$1.$2 $3").replace('_', ' '); }
    }
    static List<Version> versions(String firmware, String installed) {
        List<Version> l = new ArrayList<>();
        for (String s : new String(versions(firmware.getBytes(StandardCharsets.UTF_8), installed.getBytes(StandardCharsets.UTF_8)), StandardCharsets.UTF_8).split("\n")) {
            String[] p = s.split("\t");
            if (p.length == 2) l.add(new Version(p[0], p[1].equals("1")));
        }
        return l;
    }

    /** What the player is doing, read in one go. */
    static final class Status {
        final int power, speed, state, elapsed, total, index, count, rate, kbps;
        final boolean recording, loaded, asleep, held, lit;
        final int[] light = new int[7];                     // opacity of each key's light, 0..255
        final String note, title, artist, album, version;

        Status() { this(true); }
        /** Without the names: cheap enough for every picture. */
        Status(boolean names) {
            int[] v = new int[21];
            status(v);
            power = v[0]; recording = v[1] != 0; speed = v[2]; loaded = v[3] != 0; state = v[4]; elapsed = v[5]; total = v[6];
            index = v[7]; count = v[8]; held = v[9] != 0; asleep = v[10] != 0; rate = v[11]; kbps = v[12]; lit = v[13] != 0;
            System.arraycopy(v, 14, light, 0, 7);
            if (!names) { note = title = artist = album = version = ""; return; }
            note = str(0);
            String t = str(2);
            title = t.isEmpty() ? str(1).replaceFirst("\\.[A-Za-z0-9]{2,4}$", "") : t;
            artist = str(3); album = str(4); version = str(5);
        }
        boolean playing() { return power == ON && loaded && state != STOPPED && state != PAUSED; }
    }
    private static String str(int which) { return new String(text(which), StandardCharsets.UTF_8); }
    private Native() { }
}
