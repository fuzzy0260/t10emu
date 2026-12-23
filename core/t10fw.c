/* t10fw - see t10fw.h */
#ifdef _MSC_VER
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "t10fw.h"
#include "t10zip.h"
#include "u5folder.h"
#include "u5plat.h"

#define PATHMAX 2400
static int digit(char c) { return c >= '0' && c <= '9'; }
static char up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }
static int ends(const char *s, const char *e)                    /* ignores case; e in capitals */
{
    size_t a = strlen(s), b = strlen(e), i;
    if (a < b) return 0;
    for (i = 0; i < b; i++) if (up(s[a - b + i]) != e[i]) return 0;
    return 1;
}
/* finds T10V###MSC or T10V###MTP, with _Name after it, in a file name */
static int name_in(const char *s, char *out)
{
    for (; *s; s++) if (!strncmp(s, "T10V", 4) && digit(s[4]) && digit(s[5]) && digit(s[6]) && (!strncmp(s + 7, "MSC", 3) || !strncmp(s + 7, "MTP", 3))) {
        size_t n = 10;
        if (s[10] == '_') for (n = 11; (s[n] >= '0' && s[n] <= '9') || (up(s[n]) >= 'A' && up(s[n]) <= 'Z'); n++) ;
        if (n == 11) n = 10;
        if (n >= T10FW_NAME) return 0;
        memcpy(out, s, n); out[n] = 0; return 1;
    }
    return 0;
}
void t10fw_split(const char *name, char *version, char *ui)
{
    char n[T10FW_NAME];
    ui[0] = 0;
    if (!name_in(name, n) || strcmp(n, name)) { strncpy(version, name, 47); version[47] = 0; return; }
    sprintf(version, "V%c.%c%c %.3s", n[4], n[5], n[6], n + 7);
    if (n[10] == '_') strcpy(ui, n + 11);
}
static int rom_name(const uint8_t *rom, uint32_t len, char *out)         /* by the contents */
{
    t10 *m = rom ? t10_new(rom, len) : 0; const char *f = m ? t10_firmware(m) : 0; int ok = f != 0;
    if (ok) sprintf(out, "T10V%c%c%c%.3s", f[1], f[3], f[4], f + 6);
    t10_free(m); return ok;
}

/* ---- walking through the sources ---- */
typedef struct { const char *want; t10fw *out; int n, max; uint8_t *rom, *rsc; uint32_t nrom, nrsc; } search;
static int same(const char *a, const char *b) { return !strcmp(a, b); }
static void found(search *s, const char *name, int installed)
{
    int i;
    for (i = 0; i < s->n && i < s->max; i++) if (same(s->out[i].name, name)) break;
    if (i == s->max) { s->n++; return; }
    if (i == s->n) { memset(&s->out[i], 0, sizeof s->out[i]); strcpy(s->out[i].name, name); s->n++; }
    if (installed) s->out[i].installed = 1; else s->out[i].available = 1;
}
static void pair(t10zip *z, const char *file, search *s)         /* an archive with one ROM and one RSC */
{
    int i, rom = -1, rsc = -1; char name[T10FW_NAME]; uint8_t *b = 0; uint32_t n;
    for (i = 0; i < t10zip_count(z); i++) { if (ends(t10zip_name(z, i), ".ROM")) rom = i; if (ends(t10zip_name(z, i), ".RSC")) rsc = i; }
    if (rom < 0 || rsc < 0) return;
    if (!name_in(file, name)) { b = t10zip_read(z, rom, &n); i = rom_name(b, n, name); if (!i) { free(b); return; } }
    if (!s->want) found(s, name, 0);
    else if (same(s->want, name) && !s->rom) { s->rom = b ? b : t10zip_read(z, rom, &n); b = 0; if (s->rom) s->nrom = t10zip_size(z, rom); s->rsc = t10zip_read(z, rsc, &s->nrsc); }
    free(b);
}
static void archive(const char *path, const char *file, search *s)
{
    t10zip *z = t10zip_open(path); int i, inner = 0; char name[T10FW_NAME]; uint32_t n; uint8_t *b;
    if (!z) return;
    for (i = 0; i < t10zip_count(z); i++) {
        const char *e = t10zip_name(z, i);
        if (!ends(e, ".ZIP")) continue;
        inner = 1; if (!name_in(e, name)) continue;
        if (!s->want) found(s, name, 0);
        else if (same(s->want, name) && !s->rom && (b = t10zip_read(z, i, &n)) != 0) { t10zip *k = t10zip_open_mem(b, n); if (k) { pair(k, e, s); t10zip_close(k); } }
    }
    if (!inner) pair(z, file, s);
    t10zip_close(z);
}
static uint8_t *whole(const char *path, uint32_t *len)
{
    uint64_t n; FILE *f; uint8_t *b;
    *len = 0;
    if (pl_stat(path, 0, &n, 0) || !n || n > (64u << 20) || !(f = pl_open(path, "rb"))) return 0;
    b = malloc((size_t)n); if (b && fread(b, 1, (size_t)n, f) != n) { free(b); b = 0; }
    fclose(f); if (b) *len = (uint32_t)n;
    return b;
}
typedef struct { search *s; const char *dir; int installed; } walk;
static void each(void *ud, const char *file)
{
    walk *w = ud; char p[PATHMAX], q[PATHMAX], name[T10FW_NAME]; size_t k; uint8_t *b; uint32_t n;
    if (strlen(w->dir) + strlen(file) + 16 > PATHMAX) return;
    sprintf(p, "%s/%s", w->dir, file);
    if (w->installed) { if (!ends(file, ".TMP") && t10fw_installed(w->dir, file) && strlen(file) < T10FW_NAME) found(w->s, file, 1); return; }
    if (ends(file, ".ZIP")) { archive(p, file, w->s); return; }
    if (!ends(file, ".ROM")) return;
    strcpy(q, p); k = strlen(q); memcpy(q + k - 3, "RSC", 3);
    if (pl_stat(q, 0, 0, 0)) return;
    if (!(b = whole(p, &n))) return;
    if (rom_name(b, n, name)) {
        if (!w->s->want) found(w->s, name, 0);
        else if (same(w->s->want, name) && !w->s->rom) { w->s->rom = b; w->s->nrom = n; b = 0; w->s->rsc = whole(q, &w->s->nrsc); }
    }
    free(b);
}
static int order(const void *a, const void *b)                   /* newest version first, then by name */
{
    const char *x = ((const t10fw *)a)->name, *y = ((const t10fw *)b)->name; int c = strncmp(y, x, 7);
    return c ? c : strcmp(x, y);
}
int t10fw_list(const char *sources, const char *installed, t10fw *out, int max)
{
    search s; walk w; memset(&s, 0, sizeof s); s.out = out; s.max = max; w.s = &s;
    w.dir = installed; w.installed = 1; pl_list(installed, each, &w);
    w.dir = sources; w.installed = 0; pl_list(sources, each, &w);
    if (s.n > max) s.n = max;
    qsort(out, (size_t)s.n, sizeof *out, order); return s.n;
}
int t10fw_installed(const char *installed, const char *name)
{
    char p[PATHMAX]; uint64_t n = 0;
    if (!*name || strlen(installed) + strlen(name) + 16 > PATHMAX) return 0;
    sprintf(p, "%s/%s/hidden.img", installed, name); if (pl_stat(p, 0, &n, 0) || n < T10_HIDDEN_BYTES) return 0;
    sprintf(p, "%s/%s/rom", installed, name); return !pl_stat(p, 0, 0, 0);
}

/* ---- installing: the resource file lies alone on the user drive; the firmware copies it into the hidden area and deletes it ---- */
typedef struct { uint8_t *hidden; const uint8_t *rsc; uint32_t nrsc; int gone; u5f *f; } setup;
static int s_read(void *ud, const char *p, uint64_t off, uint8_t *b, uint32_t n) { setup *s = ud; (void)p; if (off >= s->nrsc) return 0; if (n > s->nrsc - off) n = (uint32_t)(s->nrsc - off); memcpy(b, s->rsc + off, n); return (int)n; }
static int s_write(void *ud, const char *p, uint64_t off, const uint8_t *b, uint32_t n) { (void)ud; (void)p; (void)off; (void)b; (void)n; return 0; }
static int s_finish(void *ud, const char *p, int64_t *t) { (void)ud; (void)p; *t = 0; return 0; }
static int s_rename(void *ud, const char *a, const char *b) { (void)ud; (void)a; (void)b; return 0; }
static int s_mkdir(void *ud, const char *p) { (void)ud; (void)p; return 0; }
static int s_discard(void *ud, const char *p, int dir) { setup *s = ud; if (!dir && ends(p, ".RSC")) s->gone = 1; return 0; }
static int s_disk(void *ud, int drive, int write, uint32_t lba, uint32_t n, uint8_t *b)
{
    setup *s = ud;
    if (drive == T10_HIDDEN) { uint8_t *h = s->hidden + (size_t)lba * 512; if (write) memcpy(h, b, (size_t)n * 512); else memcpy(b, h, (size_t)n * 512); return 0; }
    for (; n; n--, lba++, b += 512) if (write ? u5f_write(s->f, lba, b) : u5f_read(s->f, lba, b)) return -1;
    return 0;
}
static int store(const char *path, const uint8_t *b, size_t n)
{
    FILE *f = pl_open(path, "wb"); int bad;
    if (!f) return 1;
    bad = fwrite(b, 1, n, f) != n || pl_sync(f); return fclose(f) || bad;
}
const char *t10fw_install(const char *sources, const char *installed, const char *name)
{
    search s; walk w; setup u; const char *err = 0; t10 *m = 0; char dir[PATHMAX], p[PATHMAX]; u5fhost h = { 0, s_read, s_write, s_finish, s_rename, s_mkdir, s_discard };
    if (strlen(installed) + strlen(name) + 24 > PATHMAX) return "경로가 너무 깁니다";
    memset(&s, 0, sizeof s); memset(&u, 0, sizeof u); s.want = name; w.s = &s; w.dir = sources; w.installed = 0; pl_list(sources, each, &w);
    if (!s.rom || !s.rsc) { err = s.rom || s.rsc ? "업데이트 파일이 손상되었습니다" : "이 버전의 업데이트 파일이 없습니다"; goto out; }
    u.rsc = s.rsc; u.nrsc = s.nrsc; h.ud = &u; u.hidden = malloc(T10_HIDDEN_BYTES); u.f = u5f_new(&h, 1024); m = t10_new(s.rom, s.nrom);
    if (!u.hidden || !u.f || !m) { err = "메모리가 부족합니다"; goto out; }
    if (!t10_firmware(m)) { err = "모르는 펌웨어 버전입니다"; goto out; }
    memset(u.hidden, 0xFF, T10_HIDDEN_BYTES);                    /* erased flash */
    u5f_sync_begin(u.f, 0); u5f_sync_item(u.f, strstr(t10_firmware(m), "MTP") ? "T10J.RSC" : "T10.RSC", 0, s.nrsc, (int64_t)time(0), 0); u5f_sync_end(u.f);
    t10_set_disk(m, s_disk, &u, u5f_sectors(u.f)); t10_set_clock(m, (int64_t)time(0));
    t10_pin(m, 1, 28, 1); t10_pin(m, 1, 27, 1); t10_pin(m, 0, 20, 1);
    if (t10_run(m, 5ull * T10_TPS) != U5_STOP_COUNT) { err = "설치하다가 펌웨어가 멈췄습니다"; goto out; }
    u5f_commit(u.f, 1); if (!u.gone) { err = "펌웨어가 설치를 마치지 못했습니다"; goto out; }
    pl_mkdir(installed); sprintf(dir, "%s/%s", installed, name); pl_mkdir(dir);
    sprintf(p, "%s/rom", dir); if (store(p, s.rom, s.nrom)) { err = "저장할 수 없습니다. 남은 공간을 확인해 주세요"; pl_remove(p); goto out; }
    /* hidden.img last and by its final name only when complete: it marks the installation as done */
    { char t[PATHMAX]; sprintf(t, "%s/hidden.tmp", dir); sprintf(p, "%s/hidden.img", dir); if (store(t, u.hidden, T10_HIDDEN_BYTES) || pl_replace(t, p)) { err = "저장할 수 없습니다. 남은 공간을 확인해 주세요"; pl_remove(t); } }
out:
    t10_free(m); if (u.f) u5f_free(u.f);
    free(u.hidden); free(s.rom); free(s.rsc); return err;
}
