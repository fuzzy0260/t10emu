package kr.pe.podo.t10emu;

import android.graphics.Bitmap;

/** The player's display as a bitmap, with the brightness of its backlight. */
final class Lcd {
    static final int W = 240, H = 320;
    final Bitmap bitmap = Bitmap.createBitmap(W, H, Bitmap.Config.ARGB_8888);
    private final int[] px = new int[W * H];
    private int serial = -1;

    /** Takes the current picture; true if it is a new one. */
    boolean refresh() {
        int s = Native.screen(px, serial);
        if (s == serial) return false;
        serial = s;
        bitmap.setPixels(px, 0, W, 0, 0, W, H);
        return true;
    }
}
