/* t10session - see t10session.h */
#ifdef _MSC_VER
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "t10session.h"
#include "u5folder.h"
#include "u5plat.h"

#define TPS ((uint64_t)T10_TPS)
#define TMP ".u5tmp"
#define TRASH ".t10trash"
#define PATHMAX 2400
#define START_HOLD (TPS * 7 / 10)            /* how long the user must hold the power switch to switch on: as long as the firmware wants for off */
#define PRESS (TPS * 6 / 5)                  /* switching on: the switch is held this long */
#define MIN_TOUCH (TPS * 6 / 100)            /* a tap shorter than this is made longer */
#define SCREEN (T10S_W * T10S_H)
static const int KEY[7] = { T10_LEFT, T10_BACK, T10_UP, T10_OK, T10_MENU, T10_RIGHT, T10_DOWN };

typedef struct { uint32_t w, h, px, py, yuv; } layer;
typedef struct { layer l[3]; int W, H; uint32_t len; } scene;           /* what is on the display; the pixels follow each other in a buffer */
#define MAXPIX (3 * 1024 * T10S_H * 2)

struct t10s {
    t10sconf c; char *src, *data, *user, *uis;
    char ui[T10FW_NAME], next[T10FW_NAME], last[T10FW_NAME];          /* in use, wanted, the one before (in case installing fails) */
    t10 *m; u5f *fold; FILE *hidden; int st, resumed, quiet;
    uint64_t base, on_at;                    /* session time at machine time 0; machine time when the firmware may switch off */
    int press; uint64_t press_until;         /* the power switch is held for the user until then */
    uint64_t cycle, cycle_press; int locked, power, ignore; uint64_t starting;        /* starting: time left until the switch has been held long enough to switch the player on */
    uint32_t held; uint64_t down_at[7], rel_at[7];
    int media, mstep; uint64_t mat;          /* t10s_media: the key, half-taps still to do, when the next is due */
    int snapshot;                            /* resume.bin matches the storage */
    uint32_t writes, seen; uint64_t wrote_at; int dirty;
    char note[160]; int sticky;               /* sticky: a failed installation, shown until the next switch-on */
    uint32_t pix[SCREEN], raw[SCREEN]; uint32_t serial; uint64_t shown; int light; uint8_t dim[256];
    scene sc; uint8_t *lcd[2]; int which, drawn;                /* the display's memory when it was last drawn (lcd[which]) */
    int mic; int16_t pcm[8192 * 2];
    FILE *rf; char rpath[PATHMAX];           /* last user file read */
};

static char *dup(const char *s) { size_t n = strlen(s) + 1; char *d = malloc(n); if (d) memcpy(d, s, n); return d; }
static void say(t10s *s, const char *m) { if (s->c.log) s->c.log(s->c.ud, m); }
static int ends(const char *s, const char *e) { size_t a = strlen(s), b = strlen(e); return a >= b && !strcmp(s + a - b, e); }
static void where(const t10s *s, char *o, const char *file) { sprintf(o, "%s/%s", s->data, file); }

/* ------------------------------------------------------------------ user folder: file access for u5folder (as in u5session) */
static int full(const t10s *s, char *o, const char *rel, const char *suffix)
{
    size_t a = strlen(s->user), b = strlen(rel), c = strlen(suffix);
    if (a + b + c + 2 > PATHMAX) return 1;
    memcpy(o, s->user, a); o[a] = '/'; memcpy(o + a + 1, rel, b); memcpy(o + a + 1 + b, suffix, c + 1); return 0;
}
static void unread(t10s *s) { if (s->rf) fclose(s->rf); s->rf = 0; s->rpath[0] = 0; }
static int h_read(void *ud, const char *path, uint64_t off, uint8_t *b, uint32_t n)
{
    t10s *s = ud; char p[PATHMAX];
    if (full(s, p, path, "")) return -1;
    if (!s->rf || strcmp(p, s->rpath)) { unread(s); s->rf = pl_open(p, "rb"); if (!s->rf) return -1; strcpy(s->rpath, p); }
    if (pl_seek(s->rf, off)) return -1;
    return (int)fread(b, 1, n, s->rf);
}
static int h_write(void *ud, const char *path, uint64_t off, const uint8_t *b, uint32_t n)
{
    char p[PATHMAX]; FILE *f; int bad;
    if (full(ud, p, path, TMP) || !(f = pl_open(p, off ? "r+b" : "wb"))) return 1;
    bad = pl_seek(f, off) || (n && fwrite(b, 1, n, f) != n); return fclose(f) || bad;
}
static int h_finish(void *ud, const char *path, int64_t *mt)
{
    t10s *s = ud; char a[PATHMAX], b[PATHMAX];
    unread(s); if (full(s, a, path, TMP) || full(s, b, path, "") || pl_replace(a, b)) return 1;
    return pl_stat(b, 0, 0, mt);
}
static int h_rename(void *ud, const char *from, const char *to)
{
    char a[PATHMAX], b[PATHMAX];
    unread(ud); return full(ud, a, from, "") || full(ud, b, to, "") || pl_rename(a, b);
}
static int h_mkdir(void *ud, const char *path) { char a[PATHMAX]; return full(ud, a, path, "") || pl_mkdir(a); }
static int h_discard(void *ud, const char *path, int is_dir)
{
    t10s *s = ud; char a[PATHMAX], b[PATHMAX]; size_t k, base; int i;
    unread(s); if (full(s, a, path, "")) return 1;
    if (is_dir) { pl_rmdir(a); return 0; }
    if (pl_stat(a, 0, 0, 0)) return 0;                       /* gone already */
    base = strlen(s->user) + 1; k = strlen(TRASH);
    if (base + k + strlen(path) + 32 > PATHMAX) return 1;
    memcpy(b, s->user, base); b[base - 1] = '/'; memcpy(b + base, TRASH, k + 1); if (pl_mkdir(b)) return 1;
    sprintf(b + base + k, "/%lld-", (long long)time(0)); k = strlen(b);
    strcpy(b + k, path); for (; b[k]; k++) if (b[k] == '/') b[k] = '_';           /* one flat folder: time-Music_Album_Song.mp3 */
    for (i = 0; i < 100; i++) { if (!pl_rename(a, b)) return 0; sprintf(b + k, ".%d", i); }
    return 1;
}
typedef struct { char **v; int n, cap, bad; } names;
static void add_name(void *ud, const char *n)
{
    names *l = ud;
    if (n[0] == '.' || ends(n, TMP) || !strcmp(n, "System Volume Information") || !strcmp(n, "$RECYCLE.BIN") || strlen(n) > 1000) return;
    if (l->n == l->cap) { int c = l->cap ? l->cap * 2 : 64; char **v = realloc(l->v, (size_t)c * sizeof *v); if (!v) { l->bad = 1; return; } l->v = v; l->cap = c; }
    l->v[l->n] = dup(n); if (l->v[l->n]) l->n++; else l->bad = 1;
}
static int by_name(const void *x, const void *y)
{
    const uint8_t *a = *(const uint8_t *const *)x, *b = *(const uint8_t *const *)y; int p, q;
    for (;; a++, b++) { p = *a; q = *b; if (p >= 'A' && p <= 'Z') p += 32; if (q >= 'A' && q <= 'Z') q += 32; if (p != q) return p - q; if (!p) return strcmp(*(char *const *)x, *(char *const *)y); }
}
/* everything in the folder, parents first: into the drive, or only its size into total. 0 = all of it was read */
static int scan(t10s *s, const char *rel, int depth, uint64_t *total)
{
    char p[PATHMAX], r[PATHMAX]; names l; int i, bad, isdir; uint64_t size; int64_t mt; size_t k = strlen(rel);
    memset(&l, 0, sizeof l); if (depth > 20 || full(s, p, rel, "")) return 0;
    if (!k) p[strlen(p) - 1] = 0;
    bad = pl_list(p, add_name, &l) || l.bad; if (l.n) qsort(l.v, (size_t)l.n, sizeof *l.v, by_name);
    for (i = 0; i < l.n; i++) {
        if (!bad && k + strlen(l.v[i]) + 2 < PATHMAX) {
            memcpy(r, rel, k); if (k) r[k] = '/'; strcpy(r + k + (k != 0), l.v[i]);
            if (!full(s, p, r, "") && !pl_stat(p, &isdir, &size, &mt) && (isdir || size < 0xFFFFFFFFu)) {
                if (total) *total += isdir ? 32768 : size + 32768; else if (u5f_sync_item(s->fold, r, isdir, (uint32_t)size, mt, 0)) bad = 1;
                if (isdir) bad |= scan(s, r, depth + 1, total);
            }
        }
        free(l.v[i]);
    }
    free(l.v); return bad;
}
static int sync_folder(t10s *s, int dry) { u5f_sync_begin(s->fold, dry); if (scan(s, "", 0, 0)) return -2; return u5f_sync_end(s->fold); }
static int new_folder(t10s *s, const uint8_t *data, uint32_t len)        /* 0 = opened from data, 1 = new and empty, -1 = failed */
{
    u5fhost h = { 0, h_read, h_write, h_finish, h_rename, h_mkdir, h_discard }; uint64_t t = 0; uint32_t mb = 4096; int fresh = 0;
    h.ud = s; if (s->fold) u5f_free(s->fold);
    s->fold = data ? u5f_load(&h, data, len) : 0;
    if (!s->fold) {
        scan(s, "", 0, &t); t += t / 20; while (mb < 131072 && (t >> 20) + 256 > mb) mb *= 2;       /* 4 GB like the real player, or more */
        s->fold = u5f_new(&h, mb); if (!s->fold) return -1;
        fresh = 1;
    }
    u5f_set_timezone(s->fold, s->c.seconds_east); return fresh;
}
static uint8_t *whole(const char *path, uint32_t *len, uint64_t most)
{
    uint64_t n; FILE *f; uint8_t *b;
    if (pl_stat(path, 0, &n, 0) || !n || n > most || !(f = pl_open(path, "rb"))) return 0;
    b = malloc((size_t)n); if (b && fread(b, 1, (size_t)n, f) != n) { free(b); b = 0; }
    fclose(f); if (b) *len = (uint32_t)n;
    return b;
}
static int keep_folder(t10s *s, int sure)                    /* drive.state. sure: wait until it is on the disk, which can take seconds; if it is lost the drive is made anew from the folder */
{
    char p[PATHMAX], t[PATHMAX]; uint32_t n; uint8_t *b = u5f_save(s->fold, &n); FILE *f; int bad;
    if (!b) return 1;
    where(s, p, "drive.state"); where(s, t, "drive.tmp"); f = pl_open(t, "wb"); bad = !f;
    if (f) { bad = fwrite(b, 1, n, f) != n || (sure && pl_sync(f)); bad |= fclose(f) != 0; }
    u5f_buf_free(b); return bad || pl_replace(t, p);
}
static void commit(t10s *s, int sure)
{
    int r; char t[64];
    if (pl_stat(s->user, 0, 0, 0)) return;
    r = u5f_commit(s->fold, 0); unread(s); if (!s->sticky) s->note[0] = 0;
    if (r > 0) { sprintf(t, "[folder] %d change(s) written", r); say(s, t); }
    if (r == -2) strcpy(s->note, "사용자 폴더에 쓸 수 없습니다");
    if (r == -3) strcpy(s->note, "기기가 드라이브를 지웠지만 사용자 폴더는 그대로 두었습니다");
    if (r >= 0) keep_folder(s, sure);
}
static int refresh_folder(t10s *s)                           /* before a cold start: the player's changes go out, the folder's come in */
{
    int r = u5f_commit(s->fold, 0), n;
    s->note[0] = 0; s->sticky = 0;
    if ((r == -1 || r == -3) && new_folder(s, 0, 0) < 0) return 1;
    n = sync_folder(s, 0);
    if (n == -1) { if (new_folder(s, 0, 0) < 0) return 1; n = sync_folder(s, 0); if (n == -1) strcpy(s->note, "사용자 폴더가 너무 큽니다"); }
    if (n == -2) strcpy(s->note, "사용자 폴더를 읽을 수 없습니다");
    unread(s); return 0;
}

/* ------------------------------------------------------------------ storage */
static void spoil(t10s *s)                                   /* the storage moves on: the saved machine no longer fits */
{
    char p[PATHMAX]; if (!s->snapshot) return;
    s->snapshot = 0; where(s, p, "resume.bin"); pl_remove(p);
}
static int m_disk(void *ud, int drive, int write, uint32_t lba, uint32_t n, uint8_t *b)
{
    t10s *s = ud;
    if (write) spoil(s);
    if (drive == T10_HIDDEN) {
        if (!s->hidden || pl_seek(s->hidden, (uint64_t)lba * 512)) return -1;
        return (write ? fwrite(b, 512, n, s->hidden) : fread(b, 512, n, s->hidden)) != n ? -1 : 0;
    }
    if (write) s->writes++;
    for (; n; n--, lba++, b += 512) if (write ? u5f_write(s->fold, lba, b) : u5f_read(s->fold, lba, b)) return -1;
    return 0;
}

/* ------------------------------------------------------------------ picture */
static uint32_t rd(t10 *m, uint32_t o) { return t10_reg(m, 0xF0000000u + o); }
static uint8_t clip(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
/* the LCD controller's three layers, laid over each other; magenta (565 F81F) is transparent except in the lowest */
static int fetch(t10 *m, scene *c, uint8_t *b)               /* collect the registers and the pixels of the lines that are visible */
{
    static const uint32_t BASE[3] = { 0x68, 0x8C, 0xB0 }; uint32_t size = rd(m, 0x5C), on = rd(m, 0), i, y;
    memset(c, 0, sizeof *c); c->W = size & 0xFFFF; c->H = size >> 16;
    if (c->W < 1 || c->H < 1) return 0;
    if (c->W > T10S_W) c->W = T10S_W;
    if (c->H > T10S_H) c->H = T10S_H;
    for (i = 0; i < 3; i++) if (on >> (i + 1) & 1) {
        uint32_t r = BASE[i], pos = rd(m, r + 4), sz = rd(m, r + 8), at = rd(m, r + 12), w = sz & 0xFFFF, h = sz >> 16; layer *l = &c->l[i];
        if (w < 1 || h < 1 || w > 1024 || h > 1024 || at >> 28 != 2 || (pos & 0xFFFF) >= (uint32_t)c->W || pos >> 16 >= (uint32_t)c->H) continue;
        l->px = pos & 0xFFFF; l->py = pos >> 16; l->w = w; l->h = h < c->H - l->py ? h : c->H - l->py; l->yuv = (rd(m, r) & 0x1F) == 0x13;
        for (y = 0; y < l->h; y++) {
            uint8_t *o = b + c->len;
            if (l->yuv) {
                if (t10_read(m, at + y * w, o, w) || t10_read(m, rd(m, r + 0x14) + y / 2 * (w / 2), o + w, w / 2) || t10_read(m, rd(m, r + 0x18) + y / 2 * (w / 2), o + w + w / 2, w / 2)) break;
            } else if (t10_read(m, at + y * w * 2, o, w * 2)) break;
            c->len += w * 2;
        }
        l->h = y;
    }
    return 1;
}
static void compose(const scene *c, const uint8_t *b, uint32_t *out)
{
    uint32_t i, y; int x;
    for (i = 0; i < SCREEN; i++) out[i] = 0xFF000000u;
    for (i = 0; i < 3; i++) {
        const layer *l = &c->l[i]; int n = (int)l->w < c->W - (int)l->px ? (int)l->w : c->W - (int)l->px;
        for (y = 0; y < l->h; y++, b += l->w * 2) {
            uint32_t *o = out + (l->py + y) * T10S_W + l->px;
            if (l->yuv) {
                const uint8_t *uu = b + l->w, *vv = uu + l->w / 2; int gu = 0, rv = 0, bu = 0;
                for (x = 0; x < n; x++) {
                    int a = (b[x] - 16) * 298 + 128; uint32_t p;
                    if (!(x & 1)) { int u = uu[x / 2] - 128, v = vv[x / 2] - 128; rv = 409 * v; gu = -100 * u - 208 * v; bu = 516 * u; }
                    p = 0xFF000000u | (uint32_t)clip((a + rv) >> 8) << 16 | (uint32_t)clip((a + gu) >> 8) << 8 | clip((a + bu) >> 8);
                    if (!i || (p & 0xFFFFFF) != 0xF800F8) o[x] = p;
                }
            } else for (x = 0; x < n; x++) {
                uint32_t p = b[2 * x] | (uint32_t)b[2 * x + 1] << 8, q = 0xFF000000u | (p >> 11) << 19 | (p >> 5 & 63) << 10 | (p & 31) << 3;
                o[x] = i && p == 0xF81F ? o[x] : q;
            }
        }
    }
}
static double gamma(double v) { return pow(v, 1 / 2.2); }     /* light to pixel values */
static void picture(t10s *s)
{
    uint32_t n[SCREEN]; int light = s->m ? t10_backlight(s->m) : 0, i;
    if (light && s->m) {                                     /* most of the time nothing has moved: then there is nothing to draw */
        scene c; int k = !s->which, same;
        fetch(s->m, &c, s->lcd[k]); same = s->drawn && !memcmp(&c, &s->sc, sizeof c) && !memcmp(s->lcd[k], s->lcd[!k], c.len);
        if (same && light == s->light) return;
        s->sc = c; s->which = k; s->drawn = 1;
        if (same) memcpy(n, s->raw, sizeof n); else compose(&c, s->lcd[k], n);
    } else { s->drawn = 0; for (i = 0; i < SCREEN; i++) n[i] = 0xFF000000u; }
    if (light == s->light && !memcmp(n, s->raw, sizeof n)) return;
    if (light != s->light) { double k = light >= 26700 ? 1 : gamma(light / 26700.0); for (i = 0; i < 256; i++) s->dim[i] = (uint8_t)(i * k); s->light = light; }
    memcpy(s->raw, n, sizeof n); s->serial++;
    for (i = 0; i < SCREEN; i++) s->pix[i] = 0xFF000000u | (uint32_t)s->dim[n[i] >> 16 & 255] << 16 | (uint32_t)s->dim[n[i] >> 8 & 255] << 8 | s->dim[n[i] & 255];
}
int t10s_lights(t10s *s, uint8_t out[7])
{
    static uint8_t A[257]; int i, any = 0;                  /* finer than the 16 steps of the chip: a fade must not end with a jump */
    if (!A[256]) for (i = 1; i < 257; i++) A[i] = (uint8_t)(255 * gamma(i / 256.0) + 0.5);
    for (i = 0; i < 7; i++) { int v = s->m ? (t10_light(s->m, (uint32_t)KEY[i]) + 8) >> 4 : 0; out[i] = A[v > 256 ? 256 : v]; any |= out[i]; }
    return any;
}

/* ------------------------------------------------------------------ machine and power */
static void stop_machine(t10s *s)
{
    if (s->m) { s->base += t10_ticks(s->m); t10_free(s->m); s->m = 0; }
    if (s->hidden) { fclose(s->hidden); s->hidden = 0; }
}
static void fail(t10s *s, const char *why) { s->st = T10S_FAILED; strncpy(s->note, why, sizeof s->note - 1); say(s, why); }
static int64_t local(const t10s *s) { return (int64_t)time(0) + s->c.seconds_east; }
static int new_machine(t10s *s)                              /* of the version s->ui */
{
    char p[PATHMAX]; uint32_t n = 0; uint8_t *rom;
    stop_machine(s);
    sprintf(p, "%s/%s/rom", s->uis, s->ui); rom = whole(p, &n, 32u << 20);
    sprintf(p, "%s/%s/hidden.img", s->uis, s->ui); s->hidden = pl_open(p, "r+b");
    if (rom && s->hidden) s->m = t10_new(rom, n);
    free(rom); if (!s->m) return 1;
    if (!t10_firmware(s->m)) { stop_machine(s); return 1; }
    t10_set_disk(s->m, m_disk, s, u5f_sectors(s->fold)); t10_set_start_volume(s->m, s->c.start_volume);
    s->mstep = 0; s->held = 0; memset(s->rel_at, 0, sizeof s->rel_at); s->cycle = 0; s->locked = s->power = s->press = 0; s->mic = 0; s->resumed = 0;
    s->seen = s->writes; s->dirty = 0; return 0;
}
static void power_pin(t10s *s) { if (s->m) t10_pin(s->m, 1, 28, s->power || s->press); }
static void power_on(t10s *s)
{
    s->starting = 0;
    if (!t10fw_installed(s->uis, s->ui)) {
        if (!*s->ui) { fail(s, "펌웨어가 없습니다"); return; }
        s->st = T10S_INSTALLING; return;
    }
    spoil(s);
    if (refresh_folder(s) || new_machine(s)) { fail(s, "펌웨어를 켤 수 없습니다"); return; }
    keep_folder(s, 0);
    t10_set_clock(s->m, local(s)); t10_pin(s->m, 1, 27, 1); t10_pin(s->m, 0, 20, 1);        /* hold off, as the switches are */
    s->press = 1; s->press_until = PRESS; s->on_at = 3 * TPS; power_pin(s); s->st = T10S_BOOTING; s->last[0] = 0;
}
static void install(t10s *s)
{
    char t[160]; const char *e;
    sprintf(t, "[install] %s", s->ui); say(s, t);
    e = t10fw_install(s->src, s->uis, s->ui);
    if (!e) { power_on(s); return; }
    if (*s->last) {                                          /* go back to the one that worked */
        strcpy(s->ui, s->last); s->last[0] = 0; power_on(s); strncpy(s->note, e, sizeof s->note - 1); s->sticky = 1;
    } else fail(s, e);
}
static void begin_cycle(t10s *s)                             /* hold the power switch as a user would; what happens then: switched_off */
{
    uint64_t t = t10_ticks(s->m); int i;
    for (i = 0; i < 7; i++) s->rel_at[i] = 0;
    s->held = 0; t10_touch(s->m, 0); s->power = 0;
    if (s->locked) { s->locked = 0; t10_pin(s->m, 1, 27, 1); }
    s->cycle_press = t + TPS / 5; if (s->cycle_press < 6 * TPS && !s->resumed) s->cycle_press = 6 * TPS;     /* it must have started and seen the switch released */
    s->press = s->press && t < s->press_until; power_pin(s); s->cycle = s->cycle_press + 12 * TPS;
}
static void change(t10s *s) { if (*s->next) { strcpy(s->last, s->ui); strcpy(s->ui, s->next); s->next[0] = 0; } }
static void switched_off(t10s *s)
{
    int again = s->cycle != 0;
    commit(s, 1); stop_machine(s); s->st = T10S_OFF; s->cycle = 0; s->mic = 0; s->held = 0; s->locked = s->power = 0;
    s->snapshot = 1; spoil(s); picture(s);
    change(s);
    if (again) power_on(s);
}

/* ------------------------------------------------------------------ resume.bin: "T10SESS1", version name, clock, folder state, machine, checksum */
typedef struct { FILE *f; uint64_t sum; int bad; } io;
static void sum(io *o, const uint8_t *p, size_t n)
{
    uint64_t h = o->sum, v; while (n >= 8) { memcpy(&v, p, 8); h = (h ^ v) * 0x100000001B3ULL; h ^= h >> 29; p += 8; n -= 8; }
    while (n--) h = (h ^ *p++) * 0x100000001B3ULL;
    o->sum = h;
}
static void out(io *o, const void *p, size_t n) { if (o->bad) return; sum(o, p, n); if (n && fwrite(p, 1, n, o->f) != n) o->bad = 1; }
static void in(io *o, void *p, size_t n) { if (o->bad || (n && fread(p, 1, n, o->f) != n)) { o->bad = 1; memset(p, 0, n); return; } sum(o, p, n); }
static uint8_t *in_block(io *o, uint32_t *n)
{
    uint8_t *p; in(o, n, 4); if (o->bad || *n > (1u << 28) || !(p = malloc((size_t)*n + 1))) { o->bad = 1; return 0; }
    in(o, p, *n); if (o->bad) { free(p); return 0; }
    return p;
}
int t10s_save(t10s *s, int snapshot)
{
    char p[PATHMAX], t[PATHMAX]; io o; uint32_t n = 0, k = 0; uint8_t *f, *m; uint64_t chk; int32_t extra[4];
    if (!s->m || (s->st != T10S_ON && s->st != T10S_BOOTING)) return 0;
    commit(s, snapshot); if (s->hidden && (snapshot ? pl_sync(s->hidden) : fflush(s->hidden))) return 1;
    if (!snapshot || s->cycle) return 0;
    where(s, p, "resume.bin"); where(s, t, "resume.tmp"); f = u5f_save(s->fold, &n); m = t10_save(s->m, &k);
    o.f = f && m ? pl_open(t, "wb") : 0; o.sum = 0xCBF29CE484222325ULL; o.bad = !o.f;
    if (o.f) {
        extra[0] = s->st; extra[1] = s->locked; extra[2] = s->press; extra[3] = 0;
        out(&o, "T10SESS1", 8); out(&o, s->ui, sizeof s->ui); out(&o, extra, sizeof extra); out(&o, &s->press_until, 8); out(&o, &s->on_at, 8);
        out(&o, &n, 4); out(&o, f, n); out(&o, &k, 4); out(&o, m, k);
        chk = o.sum; if (!o.bad && fwrite(&chk, 1, 8, o.f) != 8) o.bad = 1;
        if (!o.bad && pl_sync(o.f)) o.bad = 1;
        if (fclose(o.f)) o.bad = 1;
        if (!o.bad && pl_replace(t, p)) o.bad = 1;
        if (o.bad) { pl_remove(t); strcpy(s->note, "기기 상태를 저장할 수 없습니다"); } else s->snapshot = 1;
    }
    u5f_buf_free(f); t10_buf_free(m); return o.bad;
}
static int load_state(t10s *s)                               /* 1 = continued from resume.bin; else the folder drive is ready for a cold start; -1 = failed */
{
    io o; char p[PATHMAX], id[8], ui[T10FW_NAME]; int32_t extra[4]; uint32_t n = 0, k = 0; uint8_t *f = 0, *m = 0; uint64_t chk = 0, want, until, on_at; int ok = 0;
    where(s, p, "resume.bin"); o.f = pl_open(p, "rb");
    if (o.f) {
        o.sum = 0xCBF29CE484222325ULL; o.bad = 0;
        in(&o, id, 8); if (memcmp(id, "T10SESS1", 8)) o.bad = 1;
        in(&o, ui, sizeof ui); in(&o, extra, sizeof extra); in(&o, &until, 8); in(&o, &on_at, 8); f = in_block(&o, &n); if (f) m = in_block(&o, &k);
        want = o.sum; ok = !o.bad && fread(&chk, 1, 8, o.f) == 8 && chk == want; fclose(o.f);
        ui[T10FW_NAME - 1] = 0; ok = ok && t10fw_installed(s->uis, ui);
        if (ok && new_folder(s, f, n) == 0) {
            strcpy(s->ui, ui);
            if (!new_machine(s) && !t10_load(s->m, m, k)) {
                s->st = extra[0]; s->locked = extra[1]; s->press = extra[2]; s->press_until = until; s->on_at = on_at; s->resumed = 1; s->snapshot = 1; t10_set_clock(s->m, local(s));
                t10_pin(s->m, 1, 27, !s->locked); t10_touch(s->m, 0); power_pin(s); free(f); free(m); return 1;
            }
        }
        say(s, "the saved state cannot be used; starting the player"); stop_machine(s); s->snapshot = 1; spoil(s);
    }
    free(f); free(m);
    where(s, p, "drive.state"); f = whole(p, &n, 1u << 28); ok = new_folder(s, f, n); free(f); return ok < 0 ? -1 : 0;
}

/* ------------------------------------------------------------------ interface */
static void choose(t10s *s)                                  /* the wanted version; else an installed one; else the plain one of the newest version, or anything */
{
    t10fw l[64]; int i, best = -1, score = -1, n;
    n = t10fw_list(s->src, s->uis, l, 64);
    for (i = 0; i < n; i++) {
        int v = (!strcmp(l[i].name, s->ui) ? 1000 : 0) + (l[i].installed ? 100 : 0) + (strchr(l[i].name, '_') ? 0 : 10) + (strstr(l[i].name, "MSC") ? 1 : 0);
        if (v > score) { score = v; best = i; }              /* the list has the newest first */
    }
    if (best >= 0) strcpy(s->ui, l[best].name); else s->ui[0] = 0;
}
t10s *t10s_open(const t10sconf *c)
{
    t10s *s = calloc(1, sizeof *s); int r, dir = 0;
    if (!s) return 0;
    s->c = *c; s->src = dup(c->sources_dir); s->data = dup(c->data_dir); s->user = dup(c->user_dir); s->light = -1;
    s->lcd[0] = malloc(MAXPIX); s->lcd[1] = malloc(MAXPIX);
    if (!s->lcd[0] || !s->lcd[1] || !s->src || !s->data || !s->user || strlen(s->data) + 80 > PATHMAX || strlen(s->src) + 80 > PATHMAX) goto bad;
    if (!(s->uis = malloc(strlen(s->data) + 4))) goto bad;
    sprintf(s->uis, "%s/ui", s->data); if (pl_mkdir(s->data) || pl_mkdir(s->uis)) goto bad;
    while (strlen(s->user) > 1 && ends(s->user, "/")) s->user[strlen(s->user) - 1] = 0;
    if (pl_stat(s->user, &dir, 0, 0) || !dir) goto bad;
    if (c->ui) { strncpy(s->ui, c->ui, sizeof s->ui - 1); }
    if (!t10fw_installed(s->uis, s->ui)) choose(s);
    { char asked[T10FW_NAME]; strcpy(asked, s->ui); r = load_state(s); if (r == 1 && *asked && strcmp(asked, s->ui)) strcpy(s->next, asked); else if (r != 1) strcpy(s->ui, asked); }
    if (r < 0) goto bad;
    if (r == 1 && (!s->c.resume || *s->next)) {              /* the firmware saves its settings when it is switched off: let it, unseen and as fast as possible */
        uint64_t end = t10s_time(s) + 30 * TPS;
        s->quiet = 1; begin_cycle(s); while ((s->st == T10S_ON || s->st == T10S_BOOTING) && s->cycle && t10s_time(s) < end) t10s_run(s, TPS / 50);
        s->quiet = 0;
    } else if (r == 1) { r = sync_folder(s, 1); unread(s); if (r > 0) { char t[240]; snprintf(t, sizeof t, "the folder has changed, starting afresh: %s", u5f_sync_why(s->fold)); say(s, t); begin_cycle(s); } }      /* new files: let the firmware save its settings, then start afresh */
    else power_on(s);
    picture(s); return s;
bad:
    stop_machine(s); if (s->fold) u5f_free(s->fold);
    free(s->src); free(s->data); free(s->user); free(s->uis); free(s->lcd[0]); free(s->lcd[1]); free(s); return 0;
}
void t10s_close(t10s *s)
{
    if (!s) return;
    t10s_save(s, 1); stop_machine(s); unread(s); if (s->fold) u5f_free(s->fold);
    free(s->src); free(s->data); free(s->user); free(s->uis); free(s->lcd[0]); free(s->lcd[1]); free(s);
}
static uint32_t usual(uint32_t hz)                           /* the clock divider only comes close to the usual rates */
{
    static const uint32_t R[9] = { 8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000 }; int i, b = 0;
    for (i = 1; i < 9; i++) if (abs((int)R[i] - (int)hz) < abs((int)R[b] - (int)hz)) b = i;
    return R[b];
}
static void sound(t10s *s, uint64_t ticks)
{
    uint32_t n, hz = usual(t10_audio_hz(s->m)); int rec = t10_recording(s->m) != 0;
    while ((n = t10_play(s->m, s->pcm, 8192)) != 0) if (s->c.audio && !s->quiet) s->c.audio(s->c.ud, s->pcm, n, hz);
    if (rec) {
        n = (uint32_t)(ticks * hz / TPS) + (s->mic ? 0 : hz / 10); if (n > 8192) n = 8192;                   /* a little in hand, so that it never runs dry */
        memset(s->pcm, 0, (size_t)n * 4); if (s->mic && s->c.audio_in && !s->quiet) s->c.audio_in(s->c.ud, s->pcm, n, hz);
        t10_mic(s->m, s->pcm, n);
    }
    s->mic = rec;
}
int t10s_starting(const t10s *s) { return s->starting != 0; }
int t10s_run(t10s *s, uint64_t ticks)
{
    if (s->st == T10S_INSTALLING) { install(s); picture(s); return s->st; }
    if (s->starting) {                                       /* off, with the switch held; time passes without a machine */
        uint64_t n = ticks < s->starting ? ticks : s->starting; s->base += n; s->starting -= n;
        if (!s->starting) { s->ignore = 1; power_on(s); picture(s); }
        return s->st;
    }
    while (ticks && s->m && (s->st == T10S_ON || s->st == T10S_BOOTING)) {
        uint64_t step = ticks < TPS / 50 ? ticks : TPS / 50, t; int i, r;
        r = t10_run(s->m, step); ticks -= step; t = t10_ticks(s->m); sound(s, step);
        if (r != U5_STOP_COUNT) { char b[160]; sprintf(b, "펌웨어가 멈췄습니다 (%d, pc %08X)", r, u5_get_reg(t10_cpu(s->m), 15)); commit(s, 1); fail(s, b); break; }
        if (s->press && !s->cycle_press && t >= s->press_until) { s->press = 0; power_pin(s); }
        if (s->cycle) {
            if (s->cycle_press && t >= s->cycle_press) { s->cycle_press = 0; s->press = 1; s->press_until = s->cycle; power_pin(s); if (s->on_at < t) s->on_at = t; }
            else if (s->cycle_press && s->press && t >= s->press_until) { s->press = 0; power_pin(s); }
            if (t > s->cycle) { say(s, "it did not switch off by itself"); switched_off(s); break; }
        }
        if (t > s->on_at && !(t10_reg(s->m, 0xF005A020) & 4)) { switched_off(s); break; }        /* the firmware let go of its power supply */
        if (s->st == T10S_BOOTING && t > 8 * TPS) s->st = T10S_ON;
        for (i = 0; i < 7; i++) if (s->rel_at[i] && t >= s->rel_at[i]) { s->rel_at[i] = 0; s->held &= ~(uint32_t)KEY[i]; t10_touch(s->m, s->held); }
        if (s->mstep && t >= s->mat) { t10s_button(s, s->media, s->mstep-- % 2 == 0); s->mat = t + TPS / (s->mstep % 2 ? 8 : 3); }
        if (s->writes != s->seen) { s->seen = s->writes; s->wrote_at = t; s->dirty = 1; }
        else if (s->dirty && t > s->wrote_at + 2 * TPS) { s->dirty = 0; commit(s, 0); }
    }
    if (!s->m || t10s_time(s) >= s->shown + TPS / 60) { s->shown = t10s_time(s); picture(s); }         /* the LCD is refreshed 60 times a second */
    return s->st;
}
void t10s_button(t10s *s, int b, int down)
{
    uint64_t t; int i;
    if (s->ignore && b == T10S_POWER) { if (!down) s->ignore = 0; return; }      /* still the press that switched the player on */
    if (s->st == T10S_OFF || s->st == T10S_FAILED) { if (b == T10S_POWER) s->starting = down ? (s->starting ? s->starting : START_HOLD) : 0; return; }
    if (!s->m || s->cycle) return;
    t = t10_ticks(s->m);
    if (b == T10S_POWER) { s->power = down != 0; power_pin(s); return; }
    if (b == T10S_HOLD) { if (down) { s->locked = !s->locked; t10_pin(s->m, 1, 27, !s->locked); } return; }
    for (i = 0; i < 7 && KEY[i] != b; i++) ;
    if (i == 7) return;
    if (down) {
        int k; for (k = 0; k < 7; k++) if (s->rel_at[k]) { s->rel_at[k] = 0; s->held &= ~(uint32_t)KEY[k]; }
        s->held |= (uint32_t)b; s->down_at[i] = t;
    } else if (t >= s->down_at[i] + MIN_TOUCH) s->held &= ~(uint32_t)b;
    else if (s->held & (uint32_t)b) s->rel_at[i] = s->down_at[i] + MIN_TOUCH;
    t10_touch(s->m, s->held);
}
int t10s_media(t10s *s, int b)
{
    t10track t;
    if (s->mstep) return 1;                              /* the last one is still being done */
    if (s->st != T10S_ON || !s->m || s->cycle || s->locked || s->held || t10_screen(s->m) != T10_SCREEN_MUSIC || !t10_track(s->m, &t)) return 0;
    s->media = b; s->mstep = t10_lights(s->m) ? 2 : 4; s->mat = 0; return 1;            /* with the lights out the first touch only wakes the player */
}
void t10s_power_cycle(t10s *s)
{
    if (s->st == T10S_OFF || s->st == T10S_FAILED) power_on(s); else if (s->m && !s->cycle) begin_cycle(s);
}
void t10s_select(t10s *s, const char *name)
{
    if (!strcmp(name, s->ui) || !*name || strlen(name) >= T10FW_NAME || s->st == T10S_INSTALLING) return;
    strcpy(s->next, name);
    if (s->m && s->st != T10S_FAILED) { if (!s->cycle) begin_cycle(s); return; }
    change(s); power_on(s);
}
int t10s_held(const t10s *s) { return s->locked; }
void t10s_set_start_volume(t10s *s, int v) { s->c.start_volume = v; }
t10 *t10s_machine(t10s *s) { return s->m; }
uint64_t t10s_time(const t10s *s) { return s->base + (s->m ? t10_ticks(s->m) : 0); }
int t10s_state(const t10s *s) { return s->st; }
const char *t10s_note(const t10s *s) { return s->note; }
const char *t10s_ui(const t10s *s) { return s->ui; }
const uint32_t *t10s_screen(t10s *s, uint32_t *serial) { if (serial) *serial = s->serial; return s->pix; }
int t10s_lit(t10s *s) { return s->light > 0; }
int t10s_track(t10s *s, t10track *t) { if (s->m && s->st == T10S_ON) { int r = t10_track(s->m, t); if (r) t->rate = usual(t->rate); return r; } memset(t, 0, sizeof *t); return 0; }
int t10s_recording(const t10s *s) { return s->mic; }
