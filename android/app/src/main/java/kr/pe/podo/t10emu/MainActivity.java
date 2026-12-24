package kr.pe.podo.t10emu;

import android.Manifest;
import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.AlertDialog;
import android.app.PictureInPictureParams;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.InsetDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.SystemClock;
import android.provider.Settings;
import android.text.TextUtils;
import android.util.Log;
import android.util.Rational;
import android.util.TypedValue;
import android.view.Choreographer;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.ImageButton;
import android.widget.LinearLayout;
import android.widget.PopupMenu;
import android.widget.TextView;
import java.io.File;
import java.io.IOException;
import java.text.DecimalFormat;
import java.text.DecimalFormatSymbols;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import org.json.JSONException;

/** The player: its display and its buttons. Before that, the first-time setup. */
public final class MainActivity extends Activity implements Choreographer.FrameCallback {
    private static final int ZIP = 1, FOLDER = 2, MIC = 3, NOTIFY = 4, FILES = 5;
    interface Display {
        void refresh(Native.Status s);
        /** Where the display is inside this view. */
        Rect glass();
    }
    private static final int KEEP_ON = WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON;
    private boolean keeping;
    private Display lcd;
    private DeviceView device;                      // the same as lcd, except in the small window
    private View bar;
    private ImageButton lock;
    private TextView title, info;
    private boolean large, locked;                  // enlarged; the lock is drawn closed
    private boolean shown, askedMic, askedNotify, importing;
    private int tick;
    private long litAt;
    private boolean on, away, pipSet;               // the player is on; one of our own dialogs is in front; leaving opens the small window
    private final Rect pipFrom = new Rect();

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        // always upright, like the player: it shows videos on its side, so that they fill the display
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_PORTRAIT);
    }

    @Override protected void onStart() {
        super.onStart();
        shown = true;
        if (!importing) build();
    }
    @Override protected void onStop() {
        super.onStop();
        shown = false;
        PlayerService.visible = false;
        Native.setVisible(false);
        Choreographer.getInstance().removeFrameCallback(this);
    }

    // ---- the small window over other apps. The phone draws its own media keys on it, from the service's media session.
    private boolean wantPip() { return shown && on && !away && !importing && lcd != null && Setup.pip(this) && getPackageManager().hasSystemFeature(PackageManager.FEATURE_PICTURE_IN_PICTURE); }
    private void updatePip() {
        if (Build.VERSION.SDK_INT < 31 || isInPictureInPictureMode()) return;
        boolean want = wantPip();
        Rect r = want ? glass() : new Rect(pipFrom);
        if (want == pipSet && r.equals(pipFrom)) return;
        pipSet = want;
        pipFrom.set(r);
        setPictureInPictureParams(new PictureInPictureParams.Builder().setAspectRatio(new Rational(Lcd.W, Lcd.H)).setSourceRectHint(r).setAutoEnterEnabled(want).setSeamlessResizeEnabled(false).build());
    }
    private Rect glass() {
        Rect r = lcd.glass();
        int[] at = new int[2];
        ((View) lcd).getLocationInWindow(at);
        r.offset(at[0], at[1]);
        return r;
    }
    @Override protected void onUserLeaveHint() {
        super.onUserLeaveHint();
        if (Build.VERSION.SDK_INT >= 31 || !wantPip()) return;             // newer phones do it by themselves
        try { enterPictureInPictureMode(new PictureInPictureParams.Builder().setAspectRatio(new Rational(Lcd.W, Lcd.H)).setSourceRectHint(glass()).build()); }
        catch (IllegalStateException e) { Log.w("t10emu", "small window: " + e); }
    }
    @Override public void onPictureInPictureModeChanged(boolean in, Configuration c) {
        super.onPictureInPictureModeChanged(in, c);
        if (shown && !importing && Setup.ready(this)) showPlayer();
    }
    /** Our own file dialogs and permission questions are not "leaving". */
    private void stay() { away = true; updatePip(); }
    @Override public void startActivityForResult(Intent i, int req, Bundle b) {
        stay();
        try { super.startActivityForResult(i, req, b); }
        catch (ActivityNotFoundException e) { away = false; message(getString(R.string.no_picker)); }      // some players come without the system's file dialog
    }
    @Override protected void onResume() { super.onResume(); away = false; }

    private void build() {
        Choreographer.getInstance().removeFrameCallback(this);
        lcd = null; title = info = null;
        if (!Setup.ready(this)) { bars(true); setupScreen(); return; }
        File m = Setup.music(this);
        if (!m.isDirectory()) for (String d : new String[] {"Music", "Video", "Pictures", "Texts"}) new File(m, d).mkdirs();
        showPlayer();
        PlayerService.visible = true;
        Native.setVisible(true);
        PlayerService.start(this);
        if (Build.VERSION.SDK_INT >= 33 && !askedNotify && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            stay();
            askedNotify = true;                                  // the player works without it, only the notification is missing
            requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS}, NOTIFY);
        }
        Choreographer.getInstance().postFrameCallback(this);
    }

    private int dp(float v) { return Math.round(v * getResources().getDisplayMetrics().density); }
    private void bars(boolean show) {
        if (Build.VERSION.SDK_INT < 30) return;                  // never hidden there
        WindowInsetsController w = getWindow().getDecorView().getWindowInsetsController();
        if (w == null) return;
        w.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        if (show) w.show(WindowInsets.Type.systemBars()); else w.hide(WindowInsets.Type.systemBars());
    }
    /** Keeps the contents clear of the system's bars and the camera hole. */
    @SuppressWarnings("deprecation")
    private static void clear(View l, int margin) {
        l.setPadding(margin, margin, margin, margin);
        l.setOnApplyWindowInsetsListener((v, i) -> {
            if (Build.VERSION.SDK_INT >= 30) {
                android.graphics.Insets s = i.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                v.setPadding(s.left + margin, s.top + margin, s.right + margin, s.bottom + margin);
            } else v.setPadding(i.getSystemWindowInsetLeft() + margin, i.getSystemWindowInsetTop() + margin, i.getSystemWindowInsetRight() + margin, i.getSystemWindowInsetBottom() + margin);
            return i;
        });
    }
    private LinearLayout page() {
        LinearLayout l = new LinearLayout(this);
        l.setOrientation(LinearLayout.VERTICAL);
        l.setGravity(Gravity.CENTER);
        l.setBackgroundColor(0xFF17181A);
        clear(l, dp(16));
        setContentView(l);
        return l;
    }
    private TextView label(LinearLayout l, String t, int color, float size) {
        TextView v = new TextView(this);
        v.setText(t); v.setTextColor(color); v.setTextSize(size); v.setPadding(0, dp(6), 0, dp(6)); v.setGravity(Gravity.CENTER);
        l.addView(v, new LinearLayout.LayoutParams(-1, -2));
        return v;
    }
    private void step(LinearLayout l, int text, View.OnClickListener c) {
        Button b = new Button(this);
        b.setText(text); b.setAllCaps(false); b.setOnClickListener(c);
        l.addView(b, new LinearLayout.LayoutParams(-1, -2));
    }

    // ---- first-time setup
    private void setupScreen() {
        LinearLayout l = page();
        label(l, getString(R.string.app_name), Color.WHITE, 24);
        if (!Setup.files(this)) {
            label(l, getString(R.string.need_files, Setup.music(this).getPath()), 0xFFCCCCCC, 15);
            step(l, R.string.allow_files, v -> allowFiles());
        } else {
            label(l, getString(R.string.need_firmware), 0xFFCCCCCC, 15);
            step(l, R.string.pick_zip, v -> pickZip());
        }
    }
    private void allowFiles() {
        Uri app = Uri.parse("package:" + getPackageName());
        if (Build.VERSION.SDK_INT >= 30) startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, app));
        else requestPermissions(new String[] {Manifest.permission.READ_EXTERNAL_STORAGE, Manifest.permission.WRITE_EXTERNAL_STORAGE}, FILES);
    }
    private void pickZip() { startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*").putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true), ZIP); }

    @Override protected void onActivityResult(int req, int res, Intent d) {
        if (res != RESULT_OK || d == null) return;
        List<Uri> all = new ArrayList<>();
        if (d.getClipData() != null) for (int i = 0; i < d.getClipData().getItemCount(); i++) all.add(d.getClipData().getItemAt(i).getUri());
        else if (d.getData() != null) all.add(d.getData());
        if (all.isEmpty()) return;
        Uri u = all.get(0);
        if (req == FOLDER) {
            File f = Setup.path(u);
            if (f == null) { message(getString(R.string.bad_folder)); return; }
            PlayerService.halt(this);
            Setup.setMusic(this, f);
            if (shown) build();
        } else if (req == ZIP) {
            importing = true;
            Choreographer.getInstance().removeFrameCallback(this);
            lcd = null; title = info = null;
            label(page(), getString(R.string.importing), Color.WHITE, 18);
            Context app = getApplicationContext();
            new Thread(() -> {
                String e = null;
                try { for (Uri z : all) Setup.importFirmware(app, z); } catch (Exception x) { e = String.valueOf(x.getMessage()); }
                String err = e;
                runOnUiThread(() -> { importing = false; if (isDestroyed()) return; if (shown) build(); if (err != null) message(getString(R.string.import_failed, err)); });
            }).start();
        }
    }
    private void message(String t) { new AlertDialog.Builder(this).setMessage(t).setPositiveButton(android.R.string.ok, null).show(); }

    // ---- the player
    private void showPlayer() {
        lcd = device = null; bar = lock = null; title = info = null;
        if (isInPictureInPictureMode()) {
            Glass view = new Glass(this);
            setContentView(view);
            lcd = view;
            return;
        }
        try { playerScreen(Setup.large(this)); } catch (IOException | JSONException e) { throw new IllegalStateException("pictures of the player", e); }
        enlarge(large);
        bars(true);
    }
    /** Enlarged: without the app's bar. A touch on the display or the phone's back button ends it. */
    private void enlarge(boolean on) {
        large = on;
        if (device == null) return;
        device.enlarge(on);
        bar.setVisibility(on ? View.GONE : View.VISIBLE);
    }
    @SuppressLint("GestureBackNavigation")
    @SuppressWarnings("deprecation")
    @Override public void onBackPressed() { if (large && device != null) enlarge(false); else super.onBackPressed(); }
    private void change(View v) {
        Setup.setLarge(this, !Setup.large(this));
        showPlayer();
    }
    /** The app's own buttons, kept apart from the player's. */
    private LinearLayout tools() {
        LinearLayout l = new LinearLayout(this);
        tool(l, R.drawable.ic_enlarge, R.string.enlarge, v -> enlarge(true));
        tool(l, R.drawable.ic_view, R.string.view, this::change);
        tool(l, R.drawable.ic_menu, R.string.menu, this::menu);
        return l;
    }
    private void tool(LinearLayout l, int icon, int text, View.OnClickListener c) {
        ImageButton b = icon(icon, text);
        b.setOnClickListener(c);
        l.addView(b, new LinearLayout.LayoutParams(dp(52), dp(52)));
    }
    private ImageButton icon(int icon, int text) {
        ImageButton b = new ImageButton(this);
        b.setImageResource(icon);
        b.setContentDescription(getString(text));
        b.setBackground(ripple());
        b.setAlpha(0.8f);
        return b;
    }
    private Drawable ripple() {
        TypedValue t = new TypedValue();
        getTheme().resolveAttribute(android.R.attr.selectableItemBackgroundBorderless, t, true);
        return getDrawable(t.resourceId);
    }

    /** The app's bar, and below it the whole player, or only its display and keys. */
    private void playerScreen(boolean plain) throws IOException, JSONException {
        DeviceView d = new DeviceView(this, plain, () -> enlarge(false));
        LinearLayout l = new LinearLayout(this), top = new LinearLayout(this), text = new LinearLayout(this);
        l.setOrientation(LinearLayout.VERTICAL);
        l.setBackgroundColor(0xFF17181A);
        d.setBackgroundColor(plain ? 0xFF0C0C0E : 0xFF2A2C30);
        text.setOrientation(LinearLayout.VERTICAL);
        title = new TextView(this);
        title.setTextColor(0xFFE4E6EA); title.setTextSize(14); title.setSingleLine(); title.setEllipsize(TextUtils.TruncateAt.END);
        info = new TextView(this);
        info.setTextColor(0xFF9AA0A8); info.setTextSize(11); info.setMaxLines(2); info.setEllipsize(TextUtils.TruncateAt.END);
        text.addView(title); text.addView(info);
        top.setGravity(Gravity.CENTER_VERTICAL);
        top.addView(text, new LinearLayout.LayoutParams(0, -2, 1));
        top.addView(tools());
        top.setPadding(dp(16), 0, dp(4), 0);
        l.addView(top, new LinearLayout.LayoutParams(-1, -2));
        FrameLayout f = new FrameLayout(this);
        f.addView(d);
        if (plain) {                                                       // the switch on the side of the player
            lock = side(f, R.drawable.ic_unlocked, R.string.hold, Native.HOLD, 54);
            locked = false;
            side(f, R.drawable.ic_power, R.string.power, Native.POWER, 1);
        }
        l.addView(f, new LinearLayout.LayoutParams(-1, 0, 1));
        clear(l, 0);
        setContentView(l);
        bar = top;
        lcd = device = d;
    }
    /** Hold or power, in the corner below the menu button. Power works for as long as it is held, like the real one. */
    @SuppressLint("ClickableViewAccessibility")
    private ImageButton side(FrameLayout f, int icon, int text, int button, int up) {
        ImageButton b = icon(icon, text);
        b.setOnTouchListener((v, e) -> {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) { v.setPressed(true); v.performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY); Native.button(button, true); }
            else if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) { v.setPressed(false); Native.button(button, false); }
            return true;
        });
        FrameLayout.LayoutParams p = new FrameLayout.LayoutParams(dp(52), dp(52), Gravity.BOTTOM | Gravity.END);
        p.setMarginEnd(dp(4));
        p.bottomMargin = dp(up);
        f.addView(b, p);
        return b;
    }
    private void showLock(boolean held) {
        if (lock == null || held == locked) return;
        locked = held;
        lock.setImageResource(held ? R.drawable.ic_locked : R.drawable.ic_unlocked);
        lock.setAlpha(held ? 1 : 0.8f);
        if (!held) { lock.setBackground(ripple()); return; }
        GradientDrawable o = new GradientDrawable();
        o.setShape(GradientDrawable.OVAL);
        o.setColor(0xFF3E2E12);
        lock.setBackground(new InsetDrawable(o, dp(5)));
    }

    private void menu(View v) {
        PopupMenu m = new PopupMenu(this, v);
        Native.Status s = new Native.Status();
        boolean off = s.power == Native.OFF || s.power == Native.FAILED;
        m.getMenu().add(0, 8, 0, R.string.menu_version).setEnabled(s.power != Native.INSTALLING);
        m.getMenu().add(0, 9, 1, off ? R.string.menu_on : R.string.menu_off);
        if (!off) {
            m.getMenu().add(0, 1, 2, R.string.menu_rescan);
            m.getMenu().add(0, 10, 3, R.string.menu_hold).setCheckable(true).setChecked(s.held);
        }
        m.getMenu().add(0, 2, 4, R.string.menu_folder);
        m.getMenu().add(0, 5, 5, R.string.menu_volume).setCheckable(true).setChecked(Setup.fullVolume(this));
        m.getMenu().add(0, 6, 6, R.string.menu_pip).setCheckable(true).setChecked(Setup.pip(this));
        m.getMenu().add(0, 7, 7, R.string.menu_resume).setCheckable(true).setChecked(Setup.resume(this));
        m.getMenu().add(0, 4, 8, R.string.menu_quit);
        m.setOnMenuItemClickListener(i -> {
            switch (i.getItemId()) {
                case 1: Native.powerCycle(); break;
                case 2: startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), FOLDER); break;
                case 5:
                    Setup.setFullVolume(this, !Setup.fullVolume(this));
                    Native.startVolume(Setup.startVolume(this));
                    break;
                case 6: Setup.setPip(this, !Setup.pip(this)); updatePip(); break;
                case 7:
                    Setup.setResume(this, !Setup.resume(this));
                    break;
                case 8: chooseVersion(); break;
                case 9: if (off) Native.powerCycle(); else PlayerService.press(Native.POWER, 4000); break;
                case 10: PlayerService.press(Native.HOLD, 0); break;
                case 4: PlayerService.halt(this); finishAndRemoveTask(); break;
            }
            return true;
        });
        m.show();
    }
    private void chooseVersion() {
        List<Native.Version> l = Setup.versions(this);
        String now = new Native.Status().version;
        String[] names = new String[l.size()];
        int at = -1;
        for (int i = 0; i < names.length; i++) {
            Native.Version v = l.get(i);
            names[i] = v.installed ? v.toString() : getString(R.string.not_installed, v.toString());
            if (v.name.equals(now)) at = i;
        }
        new AlertDialog.Builder(this).setTitle(R.string.menu_version).setSingleChoiceItems(names, at, (d, i) -> {
            d.dismiss();
            Setup.setVersion(this, l.get(i).name);
            Native.select(l.get(i).name);
        }).setNeutralButton(R.string.add_zip, (d, w) -> pickZip()).setNegativeButton(android.R.string.cancel, null).show();
    }

    @Override public void doFrame(long t) {
        if (!shown || lcd == null) return;
        Choreographer.getInstance().postFrameCallback(this);
        boolean all = tick++ % 12 == 0;
        Native.Status s = new Native.Status(all);
        lcd.refresh(s);
        showLock(s.held);
        if (!all) return;
        // the phone's screen stays on as long as the player's does; short dark moments between two pictures do not count
        if (s.lit && s.power != Native.OFF) litAt = SystemClock.uptimeMillis();
        boolean keep = SystemClock.uptimeMillis() - litAt < 2000 && litAt != 0 && !isInPictureInPictureMode();
        if (keep != keeping) { keeping = keep; if (keep) getWindow().addFlags(KEEP_ON); else getWindow().clearFlags(KEEP_ON); }
        on = s.power == Native.ON || s.power == Native.BOOTING;
        updatePip();
        if (title == null) return;
        String a = new Native.Version(s.version, true).toString(), b;
        if (s.power == Native.OFF) b = getString(R.string.is_off);
        else if (s.power == Native.FAILED) b = getString(R.string.failed, s.note);
        else if (s.power == Native.INSTALLING) b = getString(R.string.installing);
        else if (s.power == Native.BOOTING) b = getString(R.string.booting);
        else {
            b = getString(R.string.speed, s.speed);
            if (s.loaded && s.kbps > 0) b = s.kbps + " kbps  " + b;
            if (s.loaded && s.rate > 0) b = new DecimalFormat("0.###", DecimalFormatSymbols.getInstance(Locale.ROOT)).format(s.rate / 1000.0) + " kHz  " + b;
            if (!s.note.isEmpty()) b += "   " + s.note;
        }
        if (!a.contentEquals(title.getText())) title.setText(a);
        if (!b.contentEquals(info.getText())) {
            info.setMaxLines(s.note.isEmpty() ? 1 : 2);             // one line, so that the player below never moves; messages may be longer
            info.setText(b);
        }
        if (s.recording && !askedMic && checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            askedMic = true;
            stay();
            requestPermissions(new String[] {Manifest.permission.RECORD_AUDIO}, MIC);
        }
    }
    @Override public void onRequestPermissionsResult(int req, String[] p, int[] r) {
        if (req == MIC && r.length > 0) Native.allowMic(r[0] == PackageManager.PERMISSION_GRANTED);
        if (req != FILES || r.length == 0) return;               // empty: the question was interrupted
        if (Setup.files(this)) { if (shown) build(); }
        else if (!shouldShowRequestPermissionRationale(Manifest.permission.WRITE_EXTERNAL_STORAGE))      // "don't ask again": only the settings are left
            startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:" + getPackageName())));
    }
    /** The display alone, for the small window. It has no border, whatever its size. */
    private static final class Glass extends View implements Display {
        private final Lcd lcd = new Lcd();
        private boolean off;
        private final Rect at = new Rect();
        private final Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG);

        Glass(Context c) { super(c); setBackgroundColor(Color.BLACK); }
        @Override public Rect glass() { return new Rect(at); }
        @Override public void refresh(Native.Status s) {
            boolean o = s.power == Native.OFF || s.power == Native.INSTALLING;
            if (lcd.refresh() || o != off) { off = o; invalidate(); }
        }
        @Override protected void onSizeChanged(int w, int h, int ow, int oh) {
            at.set(0, 0, w, h);
            paint.setFilterBitmap(w < Lcd.W || h < Lcd.H);
        }
        @Override protected void onDraw(Canvas c) {
            if (off) c.drawRect(at, BLACK); else c.drawBitmap(lcd.bitmap, null, at, paint);
        }
        private static final Paint BLACK = new Paint();
    }
}
