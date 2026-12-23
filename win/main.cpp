/* t10emu for Windows: only the player itself on the desktop, without a frame. The pictures are design/assets (linked in). From u5emu.
 *
 * Everything lives next to the program: firmware\ (Samsung's update archives as downloaded, or T10.ROM + T10.RSC), data\ (installed
 * versions, settings, saved state), t10emu.ini. t10emu.exe --log writes the emulator's messages to t10emu.log. */
#define NOMINMAX
#include "player.h"
#include <windowsx.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <algorithm>
using std::min; using std::max;
#include <gdiplus.h>
#include <map>
#include <math.h>
#include <memory>
#include <vector>
#include "layout.h"                                     /* made from design/assets/layout.json by gen.py */
#include "resource.h"

using namespace Gdiplus;
typedef std::wstring wstr;
static const wchar_t *CLASS = L"t10emu", *NAME = L"t10emu";
enum { M_TOP = 100, M_FULL, M_MUSIC, M_CYCLE, M_KEYS, M_MIN, M_QUIT, M_MINI, M_RESUME, M_ADD, M_OPEN, M_SIZE = 200, M_FW = 300 };
static const struct { int percent; const wchar_t *name; } SIZES[] = { { 75, L"아주 작게" }, { 100, L"작게 (원래 점 크기)" }, { 125, L"보통" }, { 150, L"크게" }, { 200, L"아주 크게" } };
/* 100 = one pixel for each dot of the display at 96 dpi */
static const int W = T10S_W, H = T10S_H;
static const int KEYS[7] = { T10_LEFT, T10_BACK, T10_UP, T10_OK, T10_MENU, T10_RIGHT, T10_DOWN };         /* in the order of Info.light */

static HWND wnd; static wstr dir, ini, music; static bool top, fullvol, resume, logging, closing, mini, hover, playing, off; static int size_ = 100, dpi = 96;
static uint32_t pix[W * H]; static uint32_t serial; static bool dirty; static Info info;
static wstr title; static std::vector<t10fw> fws;

static wstr wide(const char *s, UINT cp = CP_UTF8) { int n = MultiByteToWideChar(cp, 0, s, -1, 0, 0); wstr w(n > 0 ? n : 1, 0); MultiByteToWideChar(cp, 0, s, -1, &w[0], n); w.resize(wcslen(w.c_str())); return w; }
static std::string utf8(const wstr &w) { int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, 0, 0, 0, 0); std::string s(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, 0, 0); s.resize(strlen(s.c_str())); return s; }
static bool is_dir(const wstr &p) { DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }
static bool is_file(const wstr &p) { DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
static void put(const wchar_t *k, const wstr &v) { WritePrivateProfileStringW(L"player", k, v.c_str(), ini.c_str()); }
static int get(const wchar_t *k, int d) { return GetPrivateProfileIntW(L"player", k, d, ini.c_str()); }

/* ------------------------------------------------------------------ picture */
struct Pics { std::map<int, std::unique_ptr<Bitmap>> p; const Scale *s = 0; } static pics;
static double zoom;                                     /* window pixels per asset pixel */
static double dot;                                      /* window pixels per dot of the display */
static SIZE win; static RECT body;                      /* the window; the player's outline in it */
static HDC memdc; static HBITMAP dib; static uint32_t *bits;
static std::vector<uint32_t> base, keys, glare; static std::vector<uint8_t> btn, lamp; static int btnw, btnh;       /* lamp: which key's light a window pixel belongs to, 0 = none */
static int sw = L_SWITCH, drawn = -1;                   /* the switch as it is, and in 'base' */

static Bitmap *picture(int res)
{
    auto &b = pics.p[res]; if (b) return b.get();
    HRSRC r = FindResourceW(0, MAKEINTRESOURCEW(res), RT_RCDATA); if (!r) return 0;
    DWORD n = SizeofResource(0, r); HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n); IStream *st = 0;
    memcpy(GlobalLock(g), LockResource(LoadResource(0, r)), n); GlobalUnlock(g); CreateStreamOnHGlobal(g, TRUE, &st);
    { Bitmap raw(st); b.reset(new Bitmap(raw.GetWidth(), raw.GetHeight(), PixelFormat32bppPARGB)); Graphics q(b.get()); q.DrawImage(&raw, 0, 0, raw.GetWidth(), raw.GetHeight()); }
    st->Release(); return b.get();
}
static void layer(Graphics &g, int i) { const Layer &l = pics.s->layer[i]; g.DrawImage(picture(pics.s->res + i), l.x, l.y, l.w, l.h); }
/* a full-size asset canvas shrunk to the window */
static std::vector<uint32_t> shrink(Bitmap &c)
{
    Bitmap o(win.cx, win.cy, PixelFormat32bppPARGB);
    { Graphics g(&o); ImageAttributes a; a.SetWrapMode(WrapModeTileFlipXY); g.SetInterpolationMode(InterpolationModeHighQualityBicubic); g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
      g.SetCompositingMode(CompositingModeSourceCopy); g.DrawImage(&c, Rect(0, 0, win.cx, win.cy), 0, 0, c.GetWidth(), c.GetHeight(), UnitPixel, &a); }
    std::vector<uint32_t> v((size_t)win.cx * win.cy); BitmapData d; d.Width = win.cx; d.Height = win.cy; d.Stride = win.cx * 4; d.PixelFormat = PixelFormat32bppPARGB; d.Scan0 = v.data(); d.Reserved = 0;
    Rect r(0, 0, win.cx, win.cy); o.LockBits(&r, ImageLockModeRead | ImageLockModeUserInputBuf, PixelFormat32bppPARGB, &d); o.UnlockBits(&d); return v;
}
static void compose()                                   /* everything that does not change by itself */
{
    Bitmap c(pics.s->w, pics.s->h, PixelFormat32bppPARGB);
    { Graphics g(&c); layer(g, L_SHADOW); layer(g, L_BODY); layer(g, sw); }
    base = shrink(c); drawn = sw;
}
static std::vector<uint32_t> single(int i) { Bitmap c(pics.s->w, pics.s->h, PixelFormat32bppPARGB); { Graphics g(&c); layer(g, i); } return shrink(c); }
static bool canvas()                                    /* a picture of the window's size to draw in */
{
    if (dib) DeleteObject(dib);
    BITMAPINFO bi = {}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = win.cx; bi.bmiHeader.biHeight = -win.cy; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    dib = CreateDIBSection(memdc, &bi, DIB_RGB_COLORS, (void **)&bits, 0, 0); SelectObject(memdc, dib); return dib != 0;
}
enum { EDGE = 4, BAR = 60 };                            /* mini mode: the display alone, one pixel for each dot whatever the dpi; BAR: height of the keys on it */
struct Cover { int dot; float part; };                  /* how much of each window pixel every dot covers, along one axis */
static std::vector<std::vector<Cover>> cx, cy; static int sx0, sy0;
static std::vector<std::vector<Cover>> covers(double at, int n, int from, int len)
{
    std::vector<std::vector<Cover>> v(len);
    for (int i = 0; i < n; i++) { double a = at + i * dot - from, b = a + dot; for (int p = max(0, (int)floor(a)); p < len && p < b; p++) { double q = min(b, p + 1.0) - max(a, (double)p); if (q > 0.001) v[p].push_back({ i, (float)q }); } }
    return v;
}
static void set_size()
{
    if (mini) { win = { W + 2 * EDGE, H + 2 * EDGE }; body = { 0, 0, win.cx, win.cy }; canvas(); return; }
    dot = size_ / 100.0 * dpi / 96; const Scale *s = SCALES; while (s->dot < dot - 0.001 && s + 1 < SCALES + NSCALES) s++;
    if (pics.s != s) { pics.p.clear(); pics.s = s; }
    zoom = dot / s->dot; win.cx = (int)ceil(s->w * zoom); win.cy = (int)ceil(s->h * zoom);
    body = { lround(s->body.x * zoom), lround(s->body.y * zoom), lround((s->body.x + s->body.w) * zoom), lround((s->body.y + s->body.h) * zoom) };
    canvas(); glare = single(L_GLARE); keys = single(L_KEYS);
    Bitmap *m = picture(s->res + L_MAP); btnw = m->GetWidth(); btnh = m->GetHeight(); btn.resize((size_t)btnw * btnh);
    BitmapData d; Rect r(0, 0, btnw, btnh); m->LockBits(&r, ImageLockModeRead, PixelFormat32bppPARGB, &d);
    for (int y = 0; y < btnh; y++) for (int x = 0; x < btnw; x++) btn[(size_t)y * btnw + x] = ((uint8_t *)d.Scan0)[y * d.Stride + x * 4];
    m->UnlockBits(&d);
    lamp.assign((size_t)win.cx * win.cy, 0);
    for (int y = 0; y < win.cy; y++) for (int x = 0; x < win.cx; x++) {
        size_t i = (size_t)y * win.cx + x; if (!keys[i]) continue;
        int b = btn[(size_t)min(btnh - 1, (int)((y + 0.5) / zoom)) * btnw + min(btnw - 1, (int)((x + 0.5) / zoom))]; for (int k = 0; k < 7; k++) if (KEYS[k] == b) lamp[i] = (uint8_t)(k + 1);
    }
    double sx = s->screen.x * zoom, sy = s->screen.y * zoom; if (dot == floor(dot)) { sx = floor(sx + 0.5); sy = floor(sy + 0.5); }
    sx0 = (int)floor(sx); sy0 = (int)floor(sy);
    cx = covers(sx, W, sx0, min((int)win.cx - sx0, (int)ceil(sx + W * dot - sx0 - 0.001))); cy = covers(sy, H, sy0, min((int)win.cy - sy0, (int)ceil(sy + H * dot - sy0 - 0.001)));
    compose();
}
static uint32_t over(uint32_t under, uint32_t p)        /* premultiplied */
{
    uint32_t k = 255 - (p >> 24), o = 0; for (int i = 0; i < 32; i += 8) o |= min(255u, (p >> i & 255) + ((under >> i & 255) * k + 127) / 255) << i; return o;
}
static uint32_t fade(uint32_t p, uint32_t k) { uint32_t o = 0; for (int i = 0; i < 32; i += 8) o |= ((p >> i & 255) * k + 127) / 255 << i; return o; }
static void show()
{
    SIZE s = win; POINT z = { 0, 0 }; BLENDFUNCTION f = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA }; GdiFlush();
    UpdateLayeredWindow(wnd, 0, 0, &s, memdc, &z, 0, &f, ULW_ALPHA); dirty = false;
}
static void render_mini()
{
    for (int y = 0; y < win.cy; y++) for (int x = 0; x < win.cx; x++) {
        int u = x - EDGE, v = y - EDGE; bool rim = !x || !y || x == win.cx - 1 || y == win.cy - 1;
        uint32_t c = (unsigned)u < W && (unsigned)v < H && !off ? pix[v * W + u] : 0xFF000000;
        if (hover && (v >= H - BAR || (u >= W - 40 && v < 36))) c = 0xFF000000 | (fade(c, 70) & 0xFFFFFF);
        bits[y * win.cx + x] = rim ? 0xFF4A4E55 : c;
    }
    if (hover) {                                        /* the keys: previous, play, next; back to the whole player */
        const int mid = H - BAR / 2;
        auto dot1 = [](int x, int y) { bits[(y + EDGE) * win.cx + x + EDGE] = 0xFFFFFFFF; };
        auto arrow = [&](int x, int d) { for (int i = 0; i < 11; i++) for (int j = -(10 - i); j <= 10 - i; j++) dot1(x + d * i, mid + j); };
        auto bar = [&](int x, int w) { for (int i = 0; i < w; i++) for (int j = -10; j <= 10; j++) dot1(x + i, mid + j); };
        bar(32, 3); arrow(47, -1); arrow(192, 1); bar(204, 3);
        if (off) { for (int y = -12; y <= 12; y++) for (int x = -12; x <= 12; x++) { int r = x * x + y * y; if ((r >= 90 && r <= 145 && (y > 0 || abs(x) > 4)) || (abs(x) < 2 && y < 1)) dot1(120 + x, mid + y); } }
        else if (playing) { bar(112, 6); bar(123, 6); } else arrow(115, 1);
        for (int i = 0; i < 16; i++) for (int j = 0; j < 13; j++) if (!i || i == 15 || j < 3 || j == 12) dot1(W - 28 + i, 11 + j);
    }
    show();
}
static void render()
{
    if (mini) { render_mini(); return; }
    if (drawn != sw) compose();
    memcpy(bits, base.data(), base.size() * 4);
    if (!off) for (size_t y = 0; y < cy.size(); y++) {
        uint32_t *o = bits + (sy0 + y) * win.cx + sx0;
        if (cy[y].size() == 1) for (size_t x = 0; x < cx.size(); x++) if (cx[x].size() == 1 && cx[x][0].part * cy[y][0].part > 0.999f) o[x] = pix[cy[y][0].dot * W + cx[x][0].dot];
        for (size_t x = 0; x < cx.size(); x++) {
            if (cy[y].size() == 1 && cx[x].size() == 1 && cx[x][0].part * cy[y][0].part > 0.999f) continue;
            float c[3] = {}, k = 0;
            for (auto &b : cy[y]) for (auto &a : cx[x]) { uint32_t p = pix[b.dot * W + a.dot]; float q = a.part * b.part; k += q; for (int i = 0; i < 3; i++) c[i] += (p >> 8 * i & 255) * q; }
            uint32_t p = min(255u, (uint32_t)(k * 255 + 0.5f)) << 24; for (int i = 0; i < 3; i++) p |= min(255u, (uint32_t)(c[i] + 0.5f)) << 8 * i;
            o[x] = over(o[x], p);
        }
    }
    for (size_t i = 0; i < lamp.size(); i++) if (lamp[i] && info.light[lamp[i] - 1]) bits[i] = over(bits[i], fade(keys[i], info.light[lamp[i] - 1]));
    for (size_t i = 0; i < glare.size(); i++) if (glare[i]) bits[i] = over(bits[i], glare[i]);
    show();
}

/* ------------------------------------------------------------------ position */
static void monitor(POINT p, RECT *work, RECT *all) { MONITORINFO i = { sizeof i }; GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &i); *work = i.rcWork; *all = i.rcMonitor; }
static int stick(int lo, int len, int a, int b, int c, int d, int near_)       /* lo..lo+len against the edges a|b (work area) and c|d (screen) */
{
    int best = near_ + 1, to = lo; for (int e : { a, b - len, c, d - len }) if (abs(e - lo) < best) { best = abs(e - lo); to = e; } return to;
}
static POINT snapped(int x, int y, POINT at)            /* window position; it is the player's outline that sticks, not the shadow */
{
    RECT w, a; monitor(at, &w, &a); int n = MulDiv(16, dpi, 96);
    POINT p = { stick(x + body.left, body.right - body.left, w.left, w.right, a.left, a.right, n) - body.left, stick(y + body.top, body.bottom - body.top, w.top, w.bottom, a.top, a.bottom, n) - body.top }; return p;
}
static void move(int x, int y) { SetWindowPos(wnd, 0, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); }
static POINT outline() { RECT r; GetWindowRect(wnd, &r); POINT p = { r.left + body.left, r.top + body.top }; return p; }
static void keep_visible()                              /* e.g. after a screen was taken away */
{
    POINT o = outline(); int bw = body.right - body.left, bh = body.bottom - body.top; POINT c = { o.x + bw / 2, o.y + bh / 2 }; RECT w, a; monitor(c, &w, &a);
    int x = max<int>(a.left - bw / 2, min<int>(o.x, a.right - bw / 2)), y = max<int>(a.top, min<int>(o.y, a.bottom - bh / 2)); if (x != o.x || y != o.y) move(x - body.left, y - body.top);
}
static void resize(int pct, int d)                      /* an edge that touches the border of the screen stays there */
{
    POINT o = outline(); int bw = body.right - body.left, bh = body.bottom - body.top; POINT c = { o.x + bw / 2, o.y + bh / 2 }; RECT w, a; monitor(c, &w, &a);
    bool r = o.x + bw == w.right || o.x + bw == a.right, b = o.y + bh == w.bottom || o.y + bh == a.bottom;
    size_ = pct; dpi = d; set_size(); int nw = body.right - body.left, nh = body.bottom - body.top;
    move((r ? o.x + bw - nw : o.x) - body.left, (b ? o.y + bh - nh : o.y) - body.top); render(); keep_visible();
}
static void remember()                                  /* each mode has its own place */
{
    if (IsIconic(wnd)) return;
    POINT o = outline(); put(mini ? L"mini_x" : L"x", std::to_wstring(o.x)); put(mini ? L"mini_y" : L"y", std::to_wstring(o.y));
}
static bool place()                                     /* false: this mode has not been anywhere yet */
{
    int x = get(mini ? L"mini_x" : L"x", 0x7FFFFFFF), y = get(mini ? L"mini_y" : L"y", 0x7FFFFFFF); if (x == 0x7FFFFFFF || y == 0x7FFFFFFF) return false;
    move(x - body.left, y - body.top); return true;
}
static void corner(POINT at) { RECT w, a; monitor(at, &w, &a); int n = MulDiv(16, dpi, 96); move(w.right - win.cx - n, w.bottom - win.cy - n); }
static void on_top() { SetWindowPos(wnd, top || mini ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); }
static void set_mini(bool v)
{
    if (v == mini) return;
    POINT o = outline(); o.x += (body.right - body.left) / 2; o.y += (body.bottom - body.top) / 2;
    remember(); mini = v; hover = false; put(L"mini", v ? L"1" : L"0"); set_size(); if (!place() && mini) corner(o);
    render(); int d = GetDpiForWindow(wnd); if (!mini && d != dpi) resize(size_, d); keep_visible(); on_top();
}

/* ------------------------------------------------------------------ player */
static int finger; static unsigned bykey[8];            /* what the mouse holds down; the keys that hold each button, by bit number */
static int bit(int b) { int i = 0; while (b >> (i + 1)) i++; return b == T10S_HOLD ? 0 : i; }
static void look() { int s = finger == T10S_POWER ? L_SWITCH_POWER : info.held ? L_SWITCH_HOLD : L_SWITCH; if (s != sw) { sw = s; dirty = true; } }
static void point(int b)                                /* like a finger: one button at a time */
{
    if (b == finger) return;
    int old = finger; finger = b; if (old) player_button(old, false);
    if (b) player_button(b, true);
    look();
}
static int power_key;
static void press_key(int b, bool down)
{
    if (b == T10S_POWER) { if (down != (power_key != 0)) { power_key = down; player_button(b, down); } return; }
    if (b == T10S_HOLD) { if (down) { player_button(b, true); player_button(b, false); } return; }
    unsigned &n = bykey[bit(b)]; if (down != (n != 0)) { n = down; player_button(b, down); }
}
static void release_keys() { press_key(T10S_POWER, false); for (int b : KEYS) press_key(b, false); }
static int button_mini(int x, int y)                    /* -1: back to the whole player */
{
    x -= EDGE; y -= EDGE; if (x >= W - 40 && y < 36) return -1;
    if (y < H - BAR || x < 4 || x >= W - 4) return 0;
    return x < W / 3 ? T10_LEFT : x >= W * 2 / 3 ? T10_RIGHT : off ? T10S_POWER : T10_OK;
}
static int button_at(int x, int y)
{
    int u = (int)floor((x + 0.5) / zoom), v = (int)floor((y + 0.5) / zoom), b = u < 0 || v < 0 || u >= btnw || v >= btnh ? 0 : btn[(size_t)v * btnw + u];
    if (b == T10S_POWER || b == T10S_HOLD) return b;
    for (int k : KEYS) if (k == b) return b;
    return 0;
}
static int key(WPARAM k)
{
    switch (k) {
    case VK_UP: return T10_UP; case VK_DOWN: return T10_DOWN; case VK_LEFT: return T10_LEFT; case VK_RIGHT: return T10_RIGHT; case VK_RETURN: case VK_SPACE: return T10_OK;
    case VK_ESCAPE: case VK_BACK: return T10_BACK; case 'M': case VK_TAB: return T10_MENU; case 'P': return T10S_POWER; case 'H': return T10S_HOLD; } return 0;
}
static bool start()
{
    wchar_t ui[T10FW_NAME]; GetPrivateProfileStringW(L"player", L"ui", L"", ui, T10FW_NAME, ini.c_str());
    return player_start(utf8(dir + L"firmware"), utf8(dir + L"data"), utf8(music), utf8(ui), fullvol ? 30 : 0, resume, logging);
}
static wstr song(const Info &s)
{
    if (!s.loaded || s.state != T10S_ON) return L"";
    wstr n = wide(s.track.title), a = wide(s.track.artist);
    if (n.empty()) { n = wide(s.track.file); size_t d = n.rfind(L'.'); if (d != wstr::npos && d > 0) n.resize(d); }
    return a.empty() ? n : a + L" - " + n;
}
static wstr version(const char *name) { char v[48], u[48]; t10fw_split(name, v, u); return wide(v) + (*u ? L" " + wide(u) : L""); }
static void find_firmware()
{
    fws.resize(64); fws.resize(t10fw_list(utf8(dir + L"firmware").c_str(), utf8(dir + L"data\\ui").c_str(), fws.data(), 64));
}
static bool pick(bool folder, const wchar_t *t, std::vector<wstr> &out)
{
    IFileOpenDialog *d = 0; IShellItem *i = 0; IShellItemArray *all = 0; PWSTR p = 0; DWORD o, n = 0; out.clear();
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, 0, CLSCTX_ALL, IID_PPV_ARGS(&d)))) return false;
    d->GetOptions(&o); d->SetOptions(o | (folder ? FOS_PICKFOLDERS : FOS_ALLOWMULTISELECT) | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST); d->SetTitle(t);
    COMDLG_FILTERSPEC f[] = { { L"삼성 업데이트 파일 (*.zip)", L"*.zip" } }; if (!folder) d->SetFileTypes(1, f);
    if (folder && !music.empty() && SUCCEEDED(SHCreateItemFromParsingName(music.c_str(), 0, IID_PPV_ARGS(&i)))) { d->SetFolder(i); i->Release(); i = 0; }
    if (SUCCEEDED(d->Show(wnd)) && SUCCEEDED(d->GetResults(&all))) {
        all->GetCount(&n); for (DWORD k = 0; k < n; k++) if (SUCCEEDED(all->GetItemAt(k, &i))) { if (SUCCEEDED(i->GetDisplayName(SIGDN_FILESYSPATH, &p))) { out.push_back(p); CoTaskMemFree(p); } i->Release(); }
        all->Release();
    }
    d->Release(); return !out.empty();
}
static bool add_firmware()                              /* copies the archives into firmware\ */
{
    std::vector<wstr> v; if (!pick(false, L"삼성 YP-T10 업데이트 zip 고르기 (여러 개 선택 가능)", v)) return false;
    size_t before = fws.size(); wstr to = dir + L"firmware"; CreateDirectoryW(to.c_str(), 0); SetCursor(LoadCursorW(0, (LPCWSTR)IDC_WAIT));
    for (auto &f : v) { wstr q = to + L"\\" + f.substr(f.rfind(L'\\') + 1); if (!is_file(q) && !CopyFileW(f.c_str(), q.c_str(), TRUE)) MessageBoxW(wnd, (L"복사하지 못했습니다.\n" + f).c_str(), NAME, MB_ICONERROR); }
    find_firmware(); if (fws.size() == before) MessageBoxW(wnd, L"고른 파일에서 새로운 YP-T10 펌웨어를 찾지 못했습니다.", NAME, MB_ICONINFORMATION);
    return !fws.empty();
}
static const wchar_t *ABOUT = L"기기가 이 폴더에 Playlists, Recorded Files 같은 폴더를 만들 수 있고, 기기에서 지운 파일은 .t10trash 폴더로 옮깁니다.";
static bool pick_music() { std::vector<wstr> v; if (!pick(true, L"기기의 드라이브로 쓸 폴더 (안에 Music, Video 폴더가 있는 곳)", v)) return false; music = v[0]; return true; }
static void change_music()
{
    wstr old = music; if (!pick_music() || music == old) return;
    if (MessageBoxW(wnd, (music + L"\n\n이 폴더를 기기의 드라이브로 씁니다. " + ABOUT).c_str(), NAME, MB_OKCANCEL | MB_ICONINFORMATION) != IDOK) { music = old; return; }
    player_stop(); put(L"music", music); start();
}
static wstr escaped(wstr n) { for (size_t i = 0; (i = n.find(L'&', i)) != wstr::npos; i += 2) n.insert(i, 1, L'&'); return n; }
static HMENU versions(const Info &s)                    /* versions with several user interfaces get a menu of their own */
{
    HMENU m = CreatePopupMenu(), sub = 0; wstr group; find_firmware();
    for (size_t i = 0; i < fws.size(); i++) {
        char v[48], u[48]; t10fw_split(fws[i].name, v, u); wstr w = wide(v); UINT f = strcmp(fws[i].name, s.ui) ? 0 : MF_CHECKED;
        if (!*u) { AppendMenuW(m, f, M_FW + i, (w + (fws[i].installed ? L"" : L"  (처음 고르면 설치)")).c_str()); continue; }
        if (w != group) { sub = CreatePopupMenu(); AppendMenuW(m, MF_POPUP, (UINT_PTR)sub, w.c_str()); group = w; }
        AppendMenuW(sub, f, M_FW + i, (escaped(wide(u)) + (fws[i].installed ? L"" : L"  (처음 고르면 설치)")).c_str());
    }
    if (!fws.empty()) AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, 0, M_ADD, L"업데이트 zip 추가…"); return m;
}
static void menu(int x, int y)
{
    Info s; player_status(&s); wstr n = song(s); wchar_t b[200]; HMENU m = CreatePopupMenu(), z = CreatePopupMenu();
    if (s.state == T10S_OFF) n = L"꺼짐: 전원 스위치를 누르면 켜집니다"; else if (s.state == T10S_BOOTING) n = L"켜는 중…"; else if (s.state == T10S_INSTALLING) n = L"설치하는 중…";
    else if (s.state == T10S_FAILED) n = L"멈춤: " + wide(s.note); else if (n.empty()) n = NAME;
    if (n.size() > 48) n = n.substr(0, 47) + L"…";
    AppendMenuW(m, MF_GRAYED, 0, escaped(n).c_str());
    if (s.state == T10S_ON) {
        if (s.loaded && s.track.rate) swprintf(b, 200, L"%g kHz   %u kbps   속도 %d%%", s.track.rate / 1000.0, s.track.kbps, s.speed); else swprintf(b, 200, L"속도 %d%%", s.speed);
        AppendMenuW(m, MF_GRAYED, 0, b);
    }
    if (s.state != T10S_FAILED && s.note[0]) AppendMenuW(m, MF_GRAYED, 0, escaped(wide(s.note)).c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, MF_POPUP | (s.state == T10S_INSTALLING ? MF_GRAYED : 0), (UINT_PTR)versions(s), L"버전/UI(&U)");
    AppendMenuW(m, mini ? MF_CHECKED : 0, M_MINI, L"미니 모드(&I)");
    AppendMenuW(m, mini ? MF_CHECKED | MF_GRAYED : top ? MF_CHECKED : 0, M_TOP, L"항상 위에 표시(&T)");
    for (int i = 0; i < (int)(sizeof SIZES / sizeof *SIZES); i++) AppendMenuW(z, !mini && size_ == SIZES[i].percent ? MF_CHECKED : 0, M_SIZE + i, SIZES[i].name);
    AppendMenuW(m, MF_POPUP, (UINT_PTR)z, L"크기(&S)");
    AppendMenuW(m, fullvol ? MF_CHECKED : 0, M_FULL, L"켤 때 볼륨 30으로 시작(&V)");
    AppendMenuW(m, resume ? MF_CHECKED : 0, M_RESUME, L"상태 저장: 다음에 이어서 시작(&E)");
    AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, 0, M_MUSIC, L"사용자 폴더 바꾸기(&F)…"); AppendMenuW(m, 0, M_OPEN, L"사용자 폴더 열기(&O)"); AppendMenuW(m, 0, M_CYCLE, L"껐다 켜기 (새 파일 찾기)(&R)"); AppendMenuW(m, 0, M_KEYS, L"사용 안내(&K)");
    AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, 0, M_MIN, L"최소화(&N)"); AppendMenuW(m, 0, M_QUIT, L"종료(&X)");
    SetForegroundWindow(wnd); TrackPopupMenu(m, TPM_RIGHTBUTTON, x, y, 0, wnd, 0); DestroyMenu(m);
}
static void quit()
{
    if (closing) return;
    closing = true; KillTimer(wnd, 1); remember();
    ShowWindow(wnd, SW_HIDE); player_stop();
}
static void command(int id)
{
    if (id >= M_SIZE && id < M_SIZE + (int)(sizeof SIZES / sizeof *SIZES)) { set_mini(false); resize(SIZES[id - M_SIZE].percent, dpi); put(L"size", std::to_wstring(size_)); return; }
    if (id >= M_FW && id < M_FW + (int)fws.size()) { put(L"ui", wide(fws[id - M_FW].name)); player_select(fws[id - M_FW].name); return; }
    switch (id) {
    case M_MINI: set_mini(!mini); break;
    case M_TOP: top = !top; on_top(); put(L"top", top ? L"1" : L"0"); break;
    case M_FULL: fullvol = !fullvol; put(L"full_volume", fullvol ? L"1" : L"0"); player_start_volume(fullvol ? 30 : 0); break;
    case M_RESUME: resume = !resume; put(L"resume", resume ? L"1" : L"0"); break;
    case M_MUSIC: change_music(); break;
    case M_OPEN: ShellExecuteW(wnd, L"open", music.c_str(), 0, 0, SW_SHOWNORMAL); break;
    case M_ADD: add_firmware(); break;
    case M_CYCLE: player_cycle(); break;
    case M_KEYS: MessageBoxW(wnd, L"방향키: 위 / 아래 / 왼쪽 / 오른쪽\nEnter, Space: 확인\nEsc, Backspace: 뒤로\nM, Tab: 메뉴\nP: 전원 (3초쯤 누르면 꺼지고, 꺼졌을 때 누르면 켜짐)\nH: 홀드\n\n오른쪽 옆 스위치의 아래쪽이 전원, 위쪽이 홀드입니다.\n버튼을 누른 채 끌면 손가락을 미끄러뜨린 것처럼 다음 버튼으로 옮겨 갑니다.\n버튼이 아닌 곳을 끌면 창이 움직이고, 두 번 누르면 미니 모드로 바뀝니다.\n켜져 있는 동안 폴더에 넣은 파일은 껐다 켜야 기기에 보입니다.", L"t10emu " VERSION, MB_OK); break;
    case M_MIN: ShowWindow(wnd, SW_MINIMIZE); break;
    case M_QUIT: DestroyWindow(wnd); break;
    }
}
static void tick()
{
    static int k; if (player_screen(pix, &serial)) dirty = true;
    Info s; player_status(&s); bool p = s.loaded && s.state == T10S_ON && s.track.state == T10_PLAY_PLAYING, o = s.state == T10S_OFF || s.state == T10S_INSTALLING;
    if (memcmp(s.light, info.light, sizeof s.light)) dirty = true;
    if (p != playing || o != off) { playing = p; off = o; dirty = true; }
    info = s; look(); if (dirty && !IsIconic(wnd)) render();
    if (k++ % 15) return;
    wstr n = song(s), v = version(s.ui);
    n = s.state == T10S_INSTALLING ? L"설치하는 중: " + v + L" - t10emu" : s.state == T10S_FAILED ? L"멈춤 - t10emu" : n.empty() ? wstr(NAME) + (v.empty() ? L"" : L" - " + v) : (p ? L"▶ " : L"Ⅱ ") + n + L" - t10emu";
    if (n != title) { title = n; SetWindowTextW(wnd, n.c_str()); }
}
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    static bool drag; static POINT grab;
    switch (m) {
    case WM_TIMER: tick(); return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        int b = mini ? button_mini(GET_X_LPARAM(l), GET_Y_LPARAM(l)) : button_at(GET_X_LPARAM(l), GET_Y_LPARAM(l));
        if (b < 0 || (!b && m == WM_LBUTTONDBLCLK)) { set_mini(!mini); return 0; }
        SetCapture(h);
        if (b) point(b); else { drag = true; grab = { GET_X_LPARAM(l), GET_Y_LPARAM(l) }; } return 0; }
    case WM_MOUSELEAVE: if (hover) { hover = false; dirty = true; } return 0;
    case WM_MOUSEMOVE:
        if (mini && hover == drag) { hover = !drag; dirty = true; TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 }; TrackMouseEvent(&t); }
        if (drag) { POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) }; ClientToScreen(h, &p); POINT q = snapped(p.x - grab.x, p.y - grab.y, p); move(q.x, q.y); }
        else if (!mini && GetCapture() == h && finger != T10S_POWER && finger != T10S_HOLD) { int b = button_at(GET_X_LPARAM(l), GET_Y_LPARAM(l)); point(b == T10S_POWER || b == T10S_HOLD ? 0 : b); }
        return 0;
    case WM_LBUTTONUP: ReleaseCapture(); return 0;
    case WM_CAPTURECHANGED: drag = false; point(0); return 0;
    case WM_KEYDOWN: { int b = key(w); if (b && !(l >> 30 & 1)) press_key(b, true); return 0; }
    case WM_KEYUP: { int b = key(w); if (b) press_key(b, false); return 0; }
    case WM_KILLFOCUS: release_keys(); return 0;
    case WM_CONTEXTMENU: {
        int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l); if (l == -1) { POINT o = outline(); x = o.x + 20; y = o.y + 20; } menu(x, y); return 0; }
    case WM_COMMAND: command(LOWORD(w)); return 0;
    case WM_DPICHANGED: if (mini) dpi = HIWORD(w); else if (HIWORD(w) != dpi) resize(size_, HIWORD(w)); return 0;
    case WM_DISPLAYCHANGE: if (!IsIconic(h)) keep_visible(); return 0;
    case WM_SIZE: if (w != SIZE_MINIMIZED) dirty = true; return 0;
    case WM_ENDSESSION: if (w) quit(); return 0;
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY: quit(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR args, int)
{
    wchar_t p[2048]; DWORD n = GetModuleFileNameW(0, p, 2048); dir.assign(p, n); dir.resize(dir.rfind(L'\\') + 1); ini = dir + L"t10emu.ini"; SetCurrentDirectoryW(dir.c_str());
    wstr id = L"t10emu " + dir; for (wchar_t &c : id) if (c == L'\\') c = L'/';
    CharLowerW(&id[0]); HANDLE only = CreateMutexW(0, FALSE, id.c_str());          /* two of them would overwrite each other's state */
    if (GetLastError() == ERROR_ALREADY_EXISTS) { HWND o = FindWindowW(CLASS, 0); if (o) { if (IsIconic(o)) ShowWindow(o, SW_RESTORE); SetForegroundWindow(o); } return 0; }
    CoInitializeEx(0, COINIT_APARTMENTTHREADED); GdiplusStartupInput gi; ULONG_PTR gt; GdiplusStartup(&gt, &gi, 0); logging = wcsstr(args, L"--log") != 0;
    if (!is_file(ini)) { FILE *f = _wfopen(ini.c_str(), L"wb"); if (f) { fwrite("\xFF\xFE", 1, 2, f); fclose(f); } }    /* UTF-16, for Korean folder names */
    GetPrivateProfileStringW(L"player", L"music", L"", p, 2048, ini.c_str()); music = p; size_ = get(L"size", 0);
    top = get(L"top", 0) != 0; mini = get(L"mini", 0) != 0; fullvol = get(L"full_volume", 1) != 0; resume = get(L"resume", 0) != 0;
    CreateDirectoryW((dir + L"firmware").c_str(), 0); CreateDirectoryW((dir + L"data").c_str(), 0); find_firmware();
    if (fws.empty() && (MessageBoxW(0, (L"YP-T10 펌웨어가 없습니다. 삼성이 배포한 업데이트 zip(예: T10V306MSC.zip)을 골라 주세요. 아래 폴더로 복사해 씁니다.\n" + dir + L"firmware").c_str(), NAME, MB_OKCANCEL | MB_ICONINFORMATION) != IDOK || !add_firmware())) return 0;

    WNDCLASSEXW c = { sizeof c }; c.style = CS_DBLCLKS; c.lpfnWndProc = proc; c.hInstance = inst; c.lpszClassName = CLASS; c.hCursor = LoadCursorW(0, (LPCWSTR)IDC_ARROW);
    c.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP)); c.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0); RegisterClassExW(&c);
    int x = get(mini ? L"mini_x" : L"x", 0), y = get(mini ? L"mini_y" : L"y", 0);      /* so that the window begins on the right screen */
    wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_APPWINDOW, CLASS, NAME, WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX, x, y, 10, 10, 0, 0, inst, 0); if (!wnd) return 1;
    if (music.empty() || !is_dir(music)) {
        wstr old = music;
        if (MessageBoxW(0, old.empty() ? (wstr(L"기기의 드라이브로 쓸 폴더를 골라 주세요. 기기를 USB로 연결했을 때 보이는 드라이브처럼 안에 Music, Video, Pictures 폴더가 있는 곳입니다.\n\n") + ABOUT).c_str()
                : (L"사용자 폴더를 찾을 수 없습니다. 다시 골라 주세요.\n" + old).c_str(), NAME, MB_OKCANCEL | MB_ICONINFORMATION) != IDOK || !pick_music()) return 0;
        put(L"music", music);
    }
    memdc = CreateCompatibleDC(0); dpi = GetDpiForWindow(wnd); RECT wa, sc; POINT at = { x, y }; monitor(at, &wa, &sc);
    if (size_ < 50 || size_ > 400) { size_ = 75; for (int k : { 100, 125, 150 }) if (756 * k / 100 * dpi / 96 <= wa.bottom - wa.top) size_ = k; }        /* first time: as large as fits */
    for (auto &q : pix) q = 0xFF000000;
    set_size();
    if (place()) ; else if (mini) corner(at); else move((wa.left + wa.right - win.cx) / 2, (wa.top + wa.bottom - win.cy) / 2);
    render(); keep_visible(); on_top(); ShowWindow(wnd, SW_SHOW); SetForegroundWindow(wnd);
    start(); SetTimer(wnd, 1, 16, 0); MSG msg; while (GetMessageW(&msg, 0, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    pics.p.clear(); GdiplusShutdown(gt); CoUninitialize(); CloseHandle(only); return 0;
}
