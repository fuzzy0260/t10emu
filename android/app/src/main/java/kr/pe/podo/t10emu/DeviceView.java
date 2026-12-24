package kr.pe.podo.t10emu;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.util.Log;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.View;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.HashMap;
import java.util.Iterator;
import java.util.Map;
import org.json.JSONException;
import org.json.JSONObject;

/** The whole player, drawn from the pictures in design/assets, or (plain) only its display and keys. The keys are where they are on the real one, and lit as the firmware wants. */
@SuppressLint("ViewConstructor")
final class DeviceView extends View implements MainActivity.Display {
    private final JSONObject layout;
    private final Map<String, Bitmap> pictures = new HashMap<>();
    private final Map<String, Rect> places = new HashMap<>();
    private final Bitmap[] lights = new Bitmap[7];                      // the light of each key, cut out of keys.png
    private final Rect[] spots = new Rect[7];
    private final int[] light = new int[7];
    private final Lcd lcd = new Lcd();
    private final Paint smooth = new Paint(Paint.FILTER_BITMAP_FLAG), glow = new Paint(Paint.FILTER_BITMAP_FLAG), sharp = new Paint(), dark = new Paint();
    private final Rect screen = new Rect(), glass = new Rect();         // the display in the pictures, and in this view
    private final boolean plain;
    private final Runnable leave;                                       // what a touch on the enlarged display does
    private String scale = "";
    private byte[] map = new byte[0];
    private int mapW, finger = -1, held;                                // the finger on the player, and the button under it
    private float left, top, zoom = 1;
    private boolean off, hold, large, tap;

    DeviceView(Context c, boolean plain, Runnable leave) throws IOException, JSONException {
        super(c);
        this.plain = plain;
        this.leave = leave;
        try (InputStream in = c.getAssets().open("layout.json")) {
            ByteArrayOutputStream o = new ByteArrayOutputStream();
            byte[] b = new byte[8192];
            for (int n; (n = in.read(b)) > 0; ) o.write(b, 0, n);
            layout = new JSONObject(new String(o.toByteArray(), StandardCharsets.UTF_8));
        }
        setBackgroundColor(0xFFD9DADE);
        sharp.setFilterBitmap(false);
    }

    void enlarge(boolean on) {
        if (on == large) return;
        large = on;
        finger = -1; tap = false; press(0);
        place(getWidth(), getHeight());
        invalidate();
    }
    @Override protected void onSizeChanged(int w, int h, int ow, int oh) { place(w, h); }
    private void place(int w, int h) {
        if (w <= 0 || h <= 0) return;
        try { if (plain) placeKeys(w, h); else placePlayer(w, h); } catch (IOException | JSONException e) { Log.e("t10emu", "assets", e); }
    }
    /** As large as fits with a whole number of pixels for each dot of the display, so that the dots stay sharp and even. Enlarged: as large as fits. */
    private void placePlayer(int w, int h) throws IOException, JSONException {
        JSONObject all = layout.getJSONObject("scales");
        float m = 8 * getResources().getDisplayMetrics().density;
        String use = null;
        double least = Double.MAX_VALUE, most = 0;
        for (Iterator<String> i = all.keys(); !large && i.hasNext(); ) {
            String k = i.next();
            Rect b = rect(all.getJSONObject(k).getJSONObject("body"));
            double dot = all.getJSONObject(k).getJSONObject("screen").getDouble("pixel");
            if (dot != Math.floor(dot)) continue;
            if (b.width() <= w - 2 * m && b.height() <= h - 2 * m) { if (dot > most) { use = k; most = dot; } }
            else if (most == 0 && dot < least) { use = k; least = dot; }           // not even one pixel for each dot fits: shrunk
        }
        if (large) {
            Rect b = rect(all.getJSONObject("x1").getJSONObject("body"));
            use = atLeast(all, Math.min((w - 2 * m) / b.width(), (h - 2 * m) / b.height()));
        }
        if (use == null) return;
        JSONObject s = all.getJSONObject(use);
        if (!use.equals(scale)) load(use, s);
        Rect b = rect(s.getJSONObject("body"));
        zoom = most > 0 ? 1 : Math.max(0.1f, Math.min((w - 2 * m) / b.width(), (h - 2 * m) / b.height()));
        left = Math.round((w - b.width() * zoom) / 2 - b.left * zoom);
        top = Math.round((h - b.height() * zoom) / 2 - b.top * zoom);
        glass.set(Math.round(left + screen.left * zoom), Math.round(top + screen.top * zoom), Math.round(left + screen.right * zoom), Math.round(top + screen.bottom * zoom));
    }
    /** The keys at the bottom, always in the same place, and the display above them. Enlarged, the display is as wide as the phone. */
    private void placeKeys(int w, int h) throws IOException, JSONException {
        JSONObject all = layout.getJSONObject("scales");
        float d = getResources().getDisplayMetrics().density, size = Math.min(222.4f * d, Math.min(w * 0.7f, h * 0.45f));
        String use = atLeast(all, size / rect(all.getJSONObject("x1").getJSONObject("layers").getJSONObject("keys.png")).width());
        JSONObject s = all.getJSONObject(use);
        if (!use.equals(scale)) load(use, s);
        Rect k = rect(s.getJSONObject("layers").getJSONObject("keys.png"));
        zoom = size / k.width();
        if (Math.abs(zoom - 1) < 0.02f) zoom = 1;                                  // the picture as it is, sharp
        left = Math.round((w - k.width() * zoom) / 2 - k.left * zoom);
        top = Math.round(h - 12 * d - k.bottom * zoom);
        float room = top + k.top * zoom - (large ? 0 : 12 * d), dot = Math.min((float) w / Lcd.W, room / Lcd.H);
        if (!large && dot >= 1) dot = (float) Math.floor(dot);                     // whole pixels for each dot
        int pw = Math.round(dot * Lcd.W), ph = Math.round(dot * Lcd.H), x = (w - pw) / 2, y = large ? 0 : Math.round((room - ph) / 2);
        glass.set(x, y, x + pw, y + ph);
    }
    /** The smallest pictures that need no stretching for this many pixels for each dot, or the largest. */
    private static String atLeast(JSONObject all, float dots) throws JSONException {
        String use = null;
        double best = 0;
        for (Iterator<String> i = all.keys(); i.hasNext(); ) {
            String k = i.next();
            double p = all.getJSONObject(k).getJSONObject("screen").getDouble("pixel");
            boolean enough = p >= dots * 0.98, had = best >= dots * 0.98;
            if (use == null || (enough ? !had || p < best : !had && p > best)) { use = k; best = p; }
        }
        return use;
    }
    private static Rect rect(JSONObject o) throws JSONException {
        int x = o.getInt("x"), y = o.getInt("y");
        return new Rect(x, y, x + o.getInt("w"), y + o.getInt("h"));
    }
    private void load(String name, JSONObject s) throws IOException, JSONException {
        long t = System.currentTimeMillis();
        pictures.clear();
        places.clear();
        JSONObject l = s.getJSONObject("layers");
        if (!plain) for (String k : new String[] {"shadow", "body", "switch", "switch_hold", "switch_power", "glare"}) {
            pictures.put(k, picture(name + "/" + k + ".png", Bitmap.Config.HARDWARE));
            places.put(k, rect(l.getJSONObject(k + ".png")));
        }
        screen.set(rect(s.getJSONObject("screen")));
        Bitmap m = picture(name + "/button_map.png", Bitmap.Config.ARGB_8888);
        mapW = m.getWidth();
        map = new byte[mapW * m.getHeight()];
        int[] row = new int[mapW];
        for (int y = 0; y < m.getHeight(); y++) {
            m.getPixels(row, 0, mapW, 0, y, mapW, 1);
            for (int x = 0; x < mapW; x++) map[y * mapW + x] = (byte) row[x];
        }
        m.recycle();
        cutLights(picture(name + "/keys.png", Bitmap.Config.ARGB_8888), rect(l.getJSONObject("keys.png")));
        scale = name;
        Log.i("t10emu", "pictures " + name + " loaded in " + (System.currentTimeMillis() - t) + " ms");
    }
    private void cutLights(Bitmap keys, Rect at) {
        Rect[] box = new Rect[7];
        for (int y = at.top; y < at.bottom; y++) for (int x = at.left; x < at.right; x++) {
            int k = index(map[y * mapW + x] & 0xFF);
            if (k < 0) continue;
            if (box[k] == null) box[k] = new Rect(x, y, x + 1, y + 1); else box[k].union(x, y, x + 1, y + 1);
        }
        for (int k = 0; k < 7; k++) {
            Rect b = box[k];
            spots[k] = b;
            lights[k] = null;
            if (b == null) continue;
            int[] p = new int[b.width() * b.height()];
            keys.getPixels(p, 0, b.width(), b.left - at.left, b.top - at.top, b.width(), b.height());
            for (int i = 0; i < p.length; i++) if (index(map[(b.top + i / b.width()) * mapW + b.left + i % b.width()] & 0xFF) != k) p[i] = 0;
            lights[k] = Bitmap.createBitmap(p, b.width(), b.height(), Bitmap.Config.ARGB_8888);
        }
        keys.recycle();
    }
    private static int index(int button) {
        for (int k = 0; k < 7; k++) if (Native.KEYS[k] == button) return k;
        return -1;
    }
    private Bitmap picture(String path, Bitmap.Config c) throws IOException {
        BitmapFactory.Options o = new BitmapFactory.Options();
        o.inScaled = false;
        o.inPreferredConfig = c;
        try (InputStream in = getContext().getAssets().open(path)) {
            Bitmap b = BitmapFactory.decodeStream(in, null, o);
            if (b == null) throw new IOException(path);
            return b;
        }
    }

    @Override public Rect glass() {
        return new Rect(glass);
    }
    @Override public void refresh(Native.Status s) {
        boolean o = s.power == Native.OFF || s.power == Native.INSTALLING, changed = lcd.refresh() || o != off || s.held != hold || !Arrays.equals(light, s.light);
        off = o; hold = s.held;
        System.arraycopy(s.light, 0, light, 0, 7);
        if (changed) invalidate();
    }

    @Override protected void onDraw(Canvas c) {
        if (scale.isEmpty()) return;
        c.save();
        c.translate(left, top);
        c.scale(zoom, zoom);
        if (!plain) {
            draw(c, "shadow");
            draw(c, "body");
            draw(c, held == Native.POWER ? "switch_power" : hold ? "switch_hold" : "switch");
        }
        for (int k = 0; k < 7; k++) if (light[k] > 0 && lights[k] != null) { glow.setAlpha(light[k]); c.drawBitmap(lights[k], null, spots[k], glow); }
        c.restore();
        // the dots are never blended, only a display smaller than the real one is
        if (!off) c.drawBitmap(lcd.bitmap, null, glass, glass.width() >= Lcd.W ? sharp : smooth); else if (plain) c.drawRect(glass, dark);
        if (plain) return;
        if (!off) c.clipOutRect(glass);                   // no glare over the picture: it would look hazy
        c.translate(left, top);
        c.scale(zoom, zoom);
        draw(c, "glare");
    }
    private void draw(Canvas c, String n) { c.drawBitmap(pictures.get(n), null, places.get(n), smooth); }

    /** The button at a point. The switch is narrow, so it also takes touches a little beside it. */
    private int buttonAt(float x, float y) {
        int b = at(x, y);
        float d = 14 * getResources().getDisplayMetrics().density;
        for (int i = 1; b == 0 && i <= 4; i++) for (int s = -1; s <= 1 && b == 0; s += 2) {
            int n = at(x + s * d * i / 4, y);
            if (n == Native.POWER || n == Native.HOLD) b = n;
        }
        return b;
    }
    private int at(float x, float y) {
        int u = (int) Math.floor((x - left) / zoom), v = (int) Math.floor((y - top) / zoom);
        int b = u < 0 || u >= mapW || v < 0 || v * mapW + u >= map.length ? 0 : map[v * mapW + u] & 0xFF;
        return !plain && (b == Native.POWER || b == Native.HOLD) || index(b) >= 0 ? b : 0;
    }
    private void press(int b) {
        if (b == held) return;
        if (held != 0) Native.button(held, false);
        held = b;
        if (b != 0) { Native.button(b, true); performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY); }
        invalidate();
    }

    /** One finger, as on the real pad: sliding goes on to the next key. The switch is held until the finger is lifted. */
    @SuppressLint("ClickableViewAccessibility")
    @Override public boolean onTouchEvent(MotionEvent e) {
        int a = e.getActionMasked(), i = e.getActionIndex();
        if (a == MotionEvent.ACTION_DOWN && large && glass.contains((int) e.getX(), (int) e.getY())) { tap = true; return true; }
        if (tap) {                                        // began on the enlarged display: it presses no key
            if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL || a == MotionEvent.ACTION_POINTER_DOWN) tap = false;
            if (a == MotionEvent.ACTION_UP && glass.contains((int) e.getX(), (int) e.getY())) leave.run();
            return true;
        }
        if (a == MotionEvent.ACTION_CANCEL || a == MotionEvent.ACTION_UP || (a == MotionEvent.ACTION_POINTER_UP && e.getPointerId(i) == finger)) { finger = -1; press(0); }
        else if (a == MotionEvent.ACTION_DOWN || (a == MotionEvent.ACTION_POINTER_DOWN && held == 0)) { finger = e.getPointerId(i); press(buttonAt(e.getX(i), e.getY(i))); }
        else if (a == MotionEvent.ACTION_MOVE && finger >= 0 && held != Native.POWER && held != Native.HOLD) {
            int p = e.findPointerIndex(finger), b = p < 0 ? 0 : at(e.getX(p), e.getY(p));
            press(b == Native.POWER || b == Native.HOLD ? 0 : b);
        }
        return true;
    }
    @Override protected void onDetachedFromWindow() { finger = -1; press(0); super.onDetachedFromWindow(); }
}
