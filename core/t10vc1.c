/* t10vc1 - see t10vc1.h. Follows SMPTE 421M, Simple Profile only: no loop filter, B pictures, intensity compensation or DQUANT. */
#include "t10vc1.h"
#include <stdlib.h>
#include <string.h>

typedef struct { int16_t x, y; } mv;
typedef struct { uint16_t idx, ent; } vlc;   /* offsets in the firmware's table block */
enum { M_1MV, M_MIXED, M_HPEL, M_BILIN };
enum { T8X8, T8X4, T4X8, T4X4 };

struct t10vc1 {
    int w, h, mbw, mbh, ready, have_ref;
    int multires, vstransform, overlap, finterp, res_rtm, quantizer, rangered;
    int pq, pqindex, halfqp, uniform, smooth, type, rnd, mode, hpel;
    int mvtab, cbptab, ttmbf, ttfrm, ttidx, dctab, acy, acc, esc_level, esc_run, dcscale;
    int raw4, rawskip;
    uint8_t *p4, *pskip;                     /* one per macroblock */
    mv *mv; uint8_t *intra[3]; int16_t *dc[3], *ac[3];   /* one per 8x8 block; ac: 8 of the first column, 8 of the first row */
    uint8_t *cbf;                            /* coded flags of luma blocks (I pictures) */
    uint8_t *cur[3], *ref[3]; int16_t *res[3];           /* res: intra samples before smoothing */
    const uint8_t *t, *p; uint32_t end, pos; int bad;
};

/* ---- table block (NOTES.md 2-11) ---- */
#define SCAN_INTER 0x00
#define SCAN_INTRA 0x41
#define SCAN_HORIZ 0x82
#define SCAN_VERT 0xC2
#define SCAN_8X4 0x102
#define SCAN_4X8 0x123
#define SCAN_4X4 0x144
static const vlc V_CBP_I = {0x42E, 0x44C}, V_CBP_P[4] = {{0x590, 0x5A8}, {0x684, 0x696}, {0x78E, 0x7A0}, {0x894, 0x8A8}};
static const vlc V_AC[8] = {{0x940, 0x978}, {0xBB4, 0xBE6}, {0x1286, 0x12DA}, {0x16CA, 0x16EE}, {0x180E, 0x184E}, {0x1B76, 0x1BA4}, {0x2540, 0x257C}, {0x291C, 0x2940}};
static const uint16_t DELTA[8] = {0x1B8, 0x24D, 0x155, 0x201, 0x313, 0x375, 0x2AE, 0x3D6};
static const vlc V_DC[4] = {{0x2A60, 0x2A6C}, {0x3C8E, 0x3C9C}, {0x30F8, 0x3106}, {0x41D4, 0x41DE}};
static const vlc V_MV[4] = {{0x4A5E, 0x4A76}, {0x4C12, 0x4C2A}, {0x4D4E, 0x4D62}, {0x4E32, 0x4E4C}};
static const vlc V_SUB[3] = {{0x5018, 0x501A}, {0x4FD6, 0x4FD8}, {0x4F94, 0x4F96}};      /* this one is stored in the opposite order */
static const vlc V_TTBLK[3] = {{0x509A, 0x509C}, {0x50DC, 0x50DE}, {0x50FE, 0x5100}};
static const vlc V_TTMB[3] = {{0x5120, 0x5124}, {0x5224, 0x5226}, {0x5426, 0x542A}};

static uint32_t peek(const t10vc1 *d, int n)
{
    uint64_t v = 0; uint32_t b = d->pos >> 3;
    for (int i = 0; i < 5; i++) v = v << 8 | (b + i < d->end ? d->p[b + i] : 0);
    return (uint32_t)(v >> (40 - (d->pos & 7) - n)) & ((1u << n) - 1);
}
static uint32_t get(t10vc1 *d, int n)
{
    uint32_t v = n ? peek(d, n) : 0;
    d->pos += n; if (d->pos > d->end * 8 + 64) d->bad = 1;
    return v;
}
static unsigned u16(const t10vc1 *d, uint32_t a) { return a + 1 < T10VC1_TABLES ? d->t[a] | d->t[a + 1] << 8 : 0; }
/* the first level gives a value and a length, or the number of the table for the next bits */
static int sym(t10vc1 *d, vlc v, int ac)
{
    unsigned k = 0; int used = 0;
    for (int step = 0; step < 8; step++) {
        unsigned ix = u16(d, v.idx + 2 * k), n = ix >> 12;
        if (!n || used + n > 30) break;        /* the longest codes have 26 bits */
        unsigned e = u16(d, v.ent + 2 * ((ix & 0xFFF) + (peek(d, used + n) & ((1u << n) - 1))));
        if (ac ? e & 7 : e & 0xFF) { get(d, ac ? used + (e & 7) : e & 0xFF); return ac ? e >> 3 : e >> 8; }
        used += n; k = ac ? e >> 3 : e >> 8;
        if (!k) break;
    }
    d->bad = 1; return 0;
}
static int get012(t10vc1 *d) { return get(d, 1) ? 1 + get(d, 1) : 0; }
static uint8_t clip(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
static int iabs(int v) { return v < 0 ? -v : v; }

/* ---- bit planes ---- */
static void rowskip(t10vc1 *d, uint8_t *p, int w, int h)
{ for (int y = 0; y < h; y++, p += d->mbw) if (get(d, 1)) for (int x = 0; x < w; x++) p[x] = (uint8_t)get(d, 1); }
static void colskip(t10vc1 *d, uint8_t *p, int w, int h)
{ for (int x = 0; x < w; x++) if (get(d, 1)) for (int y = 0; y < h; y++) p[x + y * d->mbw] = (uint8_t)get(d, 1); }
static int norm6(t10vc1 *d)
{
    static const uint8_t two[16] = {3, 5, 6, 9, 10, 12, 17, 18, 20, 24, 33, 34, 36, 40, 48, 0};
    int inv = 0;
    for (;;) {
        int v, n = 0;
        if (get(d, 1)) return inv ? 63 : 0;
        v = get(d, 3);
        if (v >= 2) return (1 << (v - 2)) ^ (inv ? 63 : 0);
        if (!v) { v = two[get(d, 4)]; if (!v) d->bad = 1; return v ^ (inv ? 63 : 0); }
        if (get(d, 1)) { if (inv) { d->bad = 1; return 0; } inv = 1; continue; }
        v = get(d, 5); for (int i = 0; i < 5; i++) n += v >> i & 1;
        if (n == 2) v |= 32; else if (n != 3) d->bad = 1;
        return v ^ (inv ? 63 : 0);
    }
}
static int bitplane(t10vc1 *d, uint8_t *p)   /* 1 = raw: the flags are in the macroblocks */
{
    int w = d->mbw, h = d->mbh, inv = get(d, 1), k = get(d, 2), diff = 0, n = w * h;
    memset(p, 0, n);
    if (k == 1) { if (get(d, 1)) colskip(d, p, w, h); else rowskip(d, p, w, h); }
    else {
        if (!k) { diff = 1; if (get(d, 1)) k = 2; else if (get(d, 1)) k = 3; else return 1; }
        if (k == 2) {
            int i = n & 1; if (i) p[0] = (uint8_t)get(d, 1);
            for (; i < n; i += 2) if (get(d, 1)) {
                if (get(d, 1)) p[i] = p[i + 1] = 1; else if (get(d, 1)) p[i + 1] = 1; else p[i] = 1;
            }
        } else if (!(h % 3) && w % 3) {
            for (int y = 0; y < h; y += 3) for (int x = w & 1; x < w; x += 2) { int v = norm6(d); for (int i = 0; i < 6; i++) p[(y + i / 2) * w + x + i % 2] = v >> i & 1; }
            if (w & 1) colskip(d, p, 1, h);
        } else {
            for (int y = h & 1; y < h; y += 2) for (int x = w % 3; x < w; x += 3) { int v = norm6(d); for (int i = 0; i < 6; i++) p[(y + i / 3) * w + x + i % 3] = v >> i & 1; }
            if (w % 3) colskip(d, p, w % 3, h);
            if (h & 1) rowskip(d, p + w % 3, w - w % 3, 1);
        }
    }
    if (diff) {
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            int i = y * w + x, l = x ? p[i - 1] : 0, u = y ? p[i - w] : 0, q = x && y ? (l != u ? inv : l) : x ? l : y ? u : inv;
            p[i] ^= q;
        }
    } else if (inv) for (int i = 0; i < n; i++) p[i] ^= 1;
    return 0;
}

/* ---- picture header ---- */
static int header(t10vc1 *d)
{
    static const uint8_t imp[32] = {0,1,2,3,4,5,6,7,8,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,27,29,31};
    if (d->finterp) get(d, 1);
    get(d, 2);
    if (d->rangered && get(d, 1)) return -1;
    d->type = get(d, 1);
    if (!d->type) get(d, 7);
    d->pqindex = get(d, 5); if (!d->pqindex) return -1;
    d->pq = d->quantizer ? d->pqindex : imp[d->pqindex];
    d->halfqp = d->pqindex <= 8 ? get(d, 1) : 0;
    d->uniform = d->quantizer == 0 ? d->pqindex <= 8 : d->quantizer == 1 ? get(d, 1) : d->quantizer == 3;
    if (d->multires && get(d, 2)) return -1;
    d->smooth = d->overlap && d->pq >= 9;
    d->ttidx = d->pq < 5 ? 0 : d->pq < 13 ? 1 : 2;
    d->dcscale = d->pq <= 2 ? 2 * d->pq : d->pq <= 4 ? 8 : d->pq / 2 + 6;
    d->esc_level = 0;
    if (!d->type) {
        d->rnd = 1; d->acc = get012(d); d->acy = get012(d);
    } else {
        int n = 0; while (n < 4 && !get(d, 1)) n++;
        static const uint8_t low[5] = {M_BILIN, M_1MV, M_HPEL, 9, M_MIXED}, high[5] = {M_1MV, M_MIXED, M_HPEL, 9, M_BILIN};
        d->rnd ^= 1; d->mode = d->pq > 12 ? low[n] : high[n]; if (d->mode == 9) return -1;
        d->hpel = d->mode == M_HPEL || d->mode == M_BILIN;
        d->raw4 = 0; if (d->mode == M_MIXED) d->raw4 = bitplane(d, d->p4); else memset(d->p4, 0, d->mbw * d->mbh);
        d->rawskip = bitplane(d, d->pskip);
        d->mvtab = get(d, 2); d->cbptab = get(d, 2);
        d->ttmbf = 1; d->ttfrm = 0;
        if (d->vstransform && (d->ttmbf = get(d, 1))) d->ttfrm = get(d, 2);
        d->acc = d->acy = get012(d);
    }
    d->dctab = get(d, 1);
    return d->bad ? -1 : 0;
}

/* ---- coefficients ---- */
static int ac_set(const t10vc1 *d, int chroma)
{
    int k = chroma ? d->acc : d->acy;
    return chroma * 4 + (k ? k + 1 : d->pqindex <= 8);
}
static int coef(t10vc1 *d, int set, int *run, int *level)       /* returns "last" */
{
    int v = sym(d, V_AC[set], 1), last, neg;
    if (v == 255) {
        const uint8_t *t = d->t + DELTA[set]; int m = get(d, 1) ? 1 : get(d, 1) ? 2 : 3;
        if (m == 3) {
            last = get(d, 1);
            if (!d->esc_level) {
                if (d->pq < 8) { d->esc_level = get(d, 3); if (!d->esc_level) d->esc_level = 8 + get(d, 2); }
                else { int n = 0; while (n < 6 && !get(d, 1)) n++; d->esc_level = n + 2; }
                d->esc_run = 3 + get(d, 2);
            }
            *run = get(d, d->esc_run); neg = get(d, 1); *level = get(d, d->esc_level);
            if (neg) *level = -*level;
            return last;
        }
        v = sym(d, V_AC[set], 1); last = v & 1; *level = v >> 1 & 63; *run = v >> 7 & 63;
        if (m == 1) *level += last ? t[t[0] + *run] : t[3 + *run]; else *run += (last ? t[t[2] + *level] : t[t[1] + *level]) + 1;
    } else { last = v & 1; *level = v >> 1 & 63; *run = v >> 7 & 63; }
    if (get(d, 1)) *level = -*level;
    return last;
}
static int scale(const t10vc1 *d, int v)
{
    if (!v) return 0;
    v *= 2 * d->pq + d->halfqp;
    return d->uniform ? v : v < 0 ? v - d->pq : v + d->pq;
}
static void coefs(t10vc1 *d, int set, int i, int n, const uint8_t *scan, int32_t *out, int raw)
{
    for (int last = 0; !last && !d->bad;) {
        int run, level; last = coef(d, set, &run, &level);
        i += run; if (i >= n) break;
        out[scan[i++] & 63] = raw ? level : scale(d, level);
    }
}

/* ---- transforms ---- */
static void t8(int32_t *s, int st, int add, int sh, int up)
{
    int a = 12 * (s[0] + s[4 * st]) + add, b = 12 * (s[0] - s[4 * st]) + add, c = 16 * s[2 * st] + 6 * s[6 * st], e = 6 * s[2 * st] - 16 * s[6 * st];
    int p = s[st], q = s[3 * st], r = s[5 * st], u = s[7 * st], e0 = a + c, e1 = b + e, e2 = b - e, e3 = a - c;
    int o0 = 16 * p + 15 * q + 9 * r + 4 * u, o1 = 15 * p - 4 * q - 16 * r - 9 * u, o2 = 9 * p - 16 * q + 4 * r + 15 * u, o3 = 4 * p - 9 * q + 15 * r - 16 * u;
    s[0] = (e0 + o0) >> sh; s[st] = (e1 + o1) >> sh; s[2 * st] = (e2 + o2) >> sh; s[3 * st] = (e3 + o3) >> sh;
    s[4 * st] = (e3 - o3 + up) >> sh; s[5 * st] = (e2 - o2 + up) >> sh; s[6 * st] = (e1 - o1 + up) >> sh; s[7 * st] = (e0 - o0 + up) >> sh;
}
static void t4(int32_t *s, int st, int add, int sh)
{
    int a = 17 * (s[0] + s[2 * st]) + add, b = 17 * (s[0] - s[2 * st]) + add, c = 22 * s[st] + 10 * s[3 * st], e = 22 * s[3 * st] - 10 * s[st];
    s[0] = (a + c) >> sh; s[st] = (b - e) >> sh; s[2 * st] = (b + e) >> sh; s[3 * st] = (a - c) >> sh;
}
static void inverse(int32_t *b, int w, int h)            /* rows, then columns */
{
    for (int y = 0; y < h; y++) if (w == 8) t8(b + 8 * y, 1, 4, 3, 0); else t4(b + 8 * y, 1, 4, 3);
    for (int x = 0; x < w; x++) if (h == 8) t8(b + x, 8, 64, 7, 1); else t4(b + x, 8, 64, 7);
}

/* ---- blocks. bx, by: position in 8x8 blocks of plane pl ---- */
static int stride(const t10vc1 *d, int pl) { return pl ? d->mbw : d->mbw * 2; }
static void intra_block(t10vc1 *d, int pl, int bx, int by, int coded, int acpred)
{
    int st = stride(d, pl), i = by * st + bx, left, a, b, c, pred, v, up_ok, left_ok, use = acpred; int32_t q[64] = {0};
    int16_t *dc = d->dc[pl], *ac = d->ac[pl] + 16 * i; static const int16_t none[16];
    v = sym(d, V_DC[2 * d->dctab + !!pl], 0);
    if (v) {
        int m = d->pq <= 2 ? 3 - d->pq : 0;
        if (v == 119) v = get(d, 8 + m); else if (m) v = (v << m) + (int)get(d, m) - ((1 << m) - 1);
        if (get(d, 1)) v = -v;
    }
    up_ok = by > 0 && d->intra[pl][i - st]; left_ok = bx > 0 && d->intra[pl][i - 1];
    if (!d->type) {
        int def = d->smooth ? 0 : (1024 + d->dcscale / 2) / d->dcscale;
        c = bx ? dc[i - 1] : def; a = by ? dc[i - st] : def; b = bx && by ? dc[i - st - 1] : def;
        left = iabs(a - b) <= iabs(b - c); pred = left ? c : a;
    } else {
        c = left_ok ? dc[i - 1] : 0; a = up_ok ? dc[i - st] : 0; b = bx && by ? dc[i - st - 1] : 0;
        if (up_ok && left_ok) { left = iabs(a - b) <= iabs(b - c); pred = left ? c : a; }
        else if (up_ok) { left = 0; pred = a; } else if (left_ok) { left = 1; pred = c; }
        else { left = 1; pred = 0; use = 0; }
    }
    dc[i] = (int16_t)(v += pred);
    if (coded) coefs(d, ac_set(d, !!pl), 1, 64, d->t + (d->type ? SCAN_INTER : !acpred ? SCAN_INTRA : left ? SCAN_VERT : SCAN_HORIZ), q, 1);
    if (use) {
        const int16_t *n = left ? (bx ? ac - 16 : none) : (by ? ac - 16 * st + 8 : none);
        for (int k = 1; k < 8; k++) q[left ? 8 * k : k] += n[k];
    }
    for (int k = 1; k < 8; k++) { ac[k] = (int16_t)q[8 * k]; ac[8 + k] = (int16_t)q[k]; }
    for (int k = 1; k < 64; k++) q[k] = scale(d, q[k]);
    q[0] = v * d->dcscale; inverse(q, 8, 8);
    int16_t *o = d->res[pl] + (by * 8 * st + bx) * 8;
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) o[y * st * 8 + x] = (int16_t)q[8 * y + x];
    d->intra[pl][i] = 1;
}
/* tt: symbol 0-7 = one transform choice per block, +8 = for the whole macroblock, -1 = read it here */
static void inter_block(t10vc1 *d, int pl, int bx, int by, int tt, int first)
{
    static const uint8_t type[8] = {T8X8, T8X4, T8X4, T8X4, T4X8, T4X8, T4X8, T4X4}, part[8] = {3, 1, 2, 3, 1, 2, 3, 3};
    static const uint8_t frm[4] = {T8X8, T8X4, T4X8, T4X4};
    int st = stride(d, pl) * 8, set = ac_set(d, 1), k, pat; int32_t q[64] = {0};
    const uint8_t *t = d->t; uint8_t *o = d->cur[pl] + by * 8 * st + bx * 8;
    if (d->ttmbf) { k = frm[d->ttfrm]; pat = 3; }
    else { int s = tt < 0 ? sym(d, V_TTBLK[d->ttidx], 0) & 7 : tt & 7; k = type[s]; pat = part[s]; }
    if ((k == T8X4 || k == T4X8) && (d->ttmbf || (tt >= 8 && !first) || (!d->res_rtm && !first)))
        pat = get(d, 1) ? (get(d, 1) ? 2 : 1) : 3;       /* bit 1: first half coded, bit 0: second */
    if (k == T8X8) { coefs(d, set, 0, 64, t + SCAN_INTER, q, 0); inverse(q, 8, 8); }
    else if (k == T4X4) {
        pat = sym(d, V_SUB[d->ttidx], 0) + 1;
        for (int j = 0; j < 4; j++) if (pat >> (3 - j) & 1) {
            int32_t s[64] = {0}; coefs(d, set, 0, 16, t + SCAN_4X4, s, 0);
            int32_t r[64] = {0}; for (int i = 0; i < 16; i++) r[i / 4 * 8 + i % 4] = s[i];
            inverse(r, 4, 4); for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) q[(y + j / 2 * 4) * 8 + x + j % 2 * 4] = r[8 * y + x];
        }
    } else for (int j = 0; j < 2; j++) if (pat >> (1 - j) & 1) {
        int w = k == T8X4 ? 8 : 4, h = 12 - w; int32_t s[64] = {0}, r[64] = {0};
        coefs(d, set, 0, 32, t + (w == 8 ? SCAN_8X4 : SCAN_4X8), s, 0);
        for (int i = 0; i < 32; i++) r[i / w * 8 + i % w] = s[i];
        inverse(r, w, h);
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) q[(y + (w == 8) * j * 4) * 8 + x + (w == 4) * j * 4] = r[8 * y + x];
    }
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) o[y * st + x] = clip(o[y * st + x] + q[8 * y + x]);
}

/* ---- motion ---- */
static int med(int a, int b, int c) { int lo = a < b ? a : b, hi = a < b ? b : a; return c < lo ? lo : c > hi ? hi : c; }
static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int mv_data(t10vc1 *d, mv *o, int *intra)         /* returns "has coefficients" */
{
    static const uint8_t size[6] = {0, 2, 3, 4, 5, 8}, off[6] = {0, 1, 3, 7, 15, 31};
    int k = 1 + sym(d, V_MV[d->mvtab], 0), more = k > 36, v[2] = {0, 0};
    if (more) k -= 37;
    *intra = 0;
    if (k == 35) { v[0] = get(d, 9 - d->hpel); v[1] = get(d, 8 - d->hpel); }
    else if (k == 36) *intra = 1;
    else if (k) for (int i = 0; i < 2; i++) {
        int j = i ? k / 6 : k % 6, n = size[j] - (d->hpel && j == 5), r = n > 0 ? (int)get(d, n) : 0;
        v[i] = (r >> 1) + off[j]; if (r & 1) v[i] = -v[i];
    }
    o->x = (int16_t)(v[0] << d->hpel); o->y = (int16_t)(v[1] << d->hpel);
    return more;
}
static mv mv_pred(t10vc1 *d, int mx, int my, int n, int four, mv dv)
{
    int st = d->mbw * 2, x = 2 * mx + (n & 1), y = 2 * my + (n >> 1), i = y * st + x, off, px, py, lo = four ? -28 : -60, qx = x * 32, qy = y * 32;
    const uint8_t *in = d->intra[0]; mv a = {0, 0}, b = a, c = a, r;
    off = !four ? (mx == d->mbw - 1 ? -1 : 2) : n == 0 ? (mx ? -1 : 1) : n == 1 ? (mx == d->mbw - 1 ? -1 : 1) : n == 2 ? 1 : -1;
    if (x) c = d->mv[i - 1];
    if (y) { a = d->mv[i - st]; b = d->mv[i - st + off]; }
    if (y && d->mbw == 1) { px = a.x; py = a.y; }
    else if (y) { px = med(a.x, b.x, c.x); py = med(a.y, b.y, c.y); } else { px = c.x; py = c.y; }
    if (qx + px < lo) px = lo - qx; if (qy + py < lo) py = lo - qy;
    if (qx + px > d->mbw * 64 - 4) px = d->mbw * 64 - 4 - qx; if (qy + py > d->mbh * 64 - 4) py = d->mbh * 64 - 4 - qy;
    if (x && y) {
        int s = in[i - st] ? iabs(px) + iabs(py) : iabs(px - a.x) + iabs(py - a.y);
        if (s <= 32) s = in[i - 1] ? iabs(px) + iabs(py) : iabs(px - c.x) + iabs(py - c.y);
        if (s > 32) { mv h = get(d, 1) ? a : c; px = h.x; py = h.y; }
    }
    r.x = (int16_t)(((px + dv.x + 256) & 511) - 256); r.y = (int16_t)(((py + dv.y + 128) & 255) - 128);
    return r;
}
static int tap(const int *s, int st, int m)
{
    return m == 1 ? -4 * s[-st] + 53 * s[0] + 18 * s[st] - 3 * s[2 * st] : m == 2 ? -s[-st] + 9 * s[0] + 9 * s[st] - s[2 * st] :
        -3 * s[-st] + 18 * s[0] + 53 * s[st] - 4 * s[2 * st];
}
static void luma(t10vc1 *d, int x, int y, int n, mv v)
{
    int W = d->mbw * 16, H = d->mbh * 16, sx = clamp(x + (v.x >> 2), -16, W), sy = clamp(y + (v.y >> 2), -16, H), fx = v.x & 3, fy = v.y & 3, r = d->rnd;
    int s[19 * 19], t[19 * 19]; uint8_t *o = d->cur[0] + y * W + x;
    for (int j = 0; j < n + 3; j++) { const uint8_t *p = d->ref[0] + clamp(sy + j - 1, 0, H - 1) * W; for (int i = 0; i < n + 3; i++) s[j * 19 + i] = p[clamp(sx + i - 1, 0, W - 1)]; }
    const int *p = s + 20;
    if (d->mode == M_BILIN) {
        int a = fx >> 1, b = fy >> 1;
        for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) {
            const int *q = p + 19 * j + i;
            o[j * W + i] = (uint8_t)(a && b ? (q[0] + q[1] + q[19] + q[20] + 2 - r) >> 2 : a ? (q[0] + q[1] + 1 - r) >> 1 : b ? (q[0] + q[19] + 1 - r) >> 1 : q[0]);
        }
    } else if (fx && fy) {
        static const uint8_t sv[4] = {0, 5, 1, 5}; int sh = (sv[fx] + sv[fy]) >> 1, a = (1 << (sh - 1)) + r - 1;
        for (int j = 0; j < n; j++) for (int i = 0; i < n + 3; i++) t[j * 19 + i] = (tap(s + (j + 1) * 19 + i, 19, fy) + a) >> sh;
        for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) o[j * W + i] = clip((tap(t + j * 19 + i + 1, 1, fx) + 64 - r) >> 7);
    } else for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) {
        const int *q = p + 19 * j + i; int m = fx | fy, e = fy ? 1 - r : r;
        o[j * W + i] = !m ? (uint8_t)q[0] : clip(m == 2 ? (tap(q, fx ? 1 : 19, 2) + 8 - e) >> 4 : (tap(q, fx ? 1 : 19, m) + 32 - e) >> 6);
    }
}
static void chroma(t10vc1 *d, int mx, int my, int vx, int vy)
{
    int W = d->mbw * 8, H = d->mbh * 8, sx, sy, fx, fy, k = d->rnd ? 28 : 32;
    vx = (vx + ((vx & 3) == 3)) >> 1; vy = (vy + ((vy & 3) == 3)) >> 1;
    if (vx & 1) vx += vx < 0 ? 1 : -1;       /* FASTUVMC: half samples only */
    if (vy & 1) vy += vy < 0 ? 1 : -1;
    sx = clamp(mx * 8 + (vx >> 2), -8, W); sy = clamp(my * 8 + (vy >> 2), -8, H); fx = (vx & 3) * 2; fy = (vy & 3) * 2;
    for (int pl = 1; pl < 3; pl++) for (int j = 0; j < 8; j++) {
        const uint8_t *a = d->ref[pl] + clamp(sy + j, 0, H - 1) * W, *b = d->ref[pl] + clamp(sy + j + 1, 0, H - 1) * W; uint8_t *o = d->cur[pl] + (my * 8 + j) * W + mx * 8;
        for (int i = 0; i < 8; i++) {
            int x0 = clamp(sx + i, 0, W - 1), x1 = clamp(sx + i + 1, 0, W - 1);
            o[i] = (uint8_t)(((8 - fy) * ((8 - fx) * a[x0] + fx * a[x1]) + fy * ((8 - fx) * b[x0] + fx * b[x1]) + k) >> 6);
        }
    }
}

/* ---- macroblocks ---- */
#define BLK(i) ((i) < 4 ? 0 : (i) - 3), ((i) < 4 ? 2 * mx + ((i) & 1) : mx), ((i) < 4 ? 2 * my + ((i) >> 1) : my)
static void mb_i(t10vc1 *d, int mx, int my)
{
    int cbp = sym(d, V_CBP_I, 0), acpred = get(d, 1), st = d->mbw * 2; uint8_t *f = d->cbf;
    for (int i = 0; i < 6; i++) {
        int c = cbp >> (5 - i) & 1;
        if (i < 4) {
            int x = 2 * mx + (i & 1), y = 2 * my + (i >> 1), k = y * st + x, l = x ? f[k - 1] : 0, u = y ? f[k - st] : 0, ul = x && y ? f[k - st - 1] : 0;
            c ^= ul == u ? l : u; f[k] = (uint8_t)c;
        }
        intra_block(d, BLK(i), c, acpred);
    }
}
/* in the firmware's P table bit 0 is the first block; in the I table it is the last one */
static void mb_p(t10vc1 *d, int mx, int my)
{
    int n = my * d->mbw + mx, st = d->mbw * 2, k = my * 2 * st + mx * 2, four = d->raw4 ? (int)get(d, 1) : d->p4[n], skip = d->rawskip ? (int)get(d, 1) : d->pskip[n];
    int in[6] = {0}, coded[6] = {0}, cbp = 0, any = 0, nin = 0, acpred = 0, tt = -1, first = 1; mv v[4], dv = {0, 0};
    static const mv zero;
    for (int i = 0; i < 4; i++) { int b = k + (i >> 1) * st + (i & 1); d->intra[0][b] = 0; d->dc[0][b] = 0; }
    for (int p = 1; p < 3; p++) d->intra[p][n] = 0, d->dc[p][n] = 0;
    if (!four) {
        int more = skip ? 0 : mv_data(d, &dv, &in[0]);
        v[0] = in[0] ? zero : mv_pred(d, mx, my, 0, 0, dv);
        for (int i = 0; i < 4; i++) d->mv[k + (i >> 1) * st + (i & 1)] = v[i] = v[0];
        for (int i = 1; i < 6; i++) in[i] = in[0];
        if (in[0]) acpred = get(d, 1);
        if (more) cbp = sym(d, V_CBP_P[d->cbptab], 0);
        for (int i = 0; i < 6; i++) coded[i] = cbp >> i & 1;
        if (!d->ttmbf && more && !in[0]) tt = sym(d, V_TTMB[d->ttidx], 0);
        if (!in[0]) { luma(d, mx * 16, my * 16, 16, v[0]); chroma(d, mx, my, v[0].x, v[0].y); }
    } else {
        if (!skip) cbp = sym(d, V_CBP_P[d->cbptab], 0);
        for (int i = 0; i < 4; i++) {
            int b = k + (i >> 1) * st + (i & 1); dv = zero;
            if (cbp >> i & 1) coded[i] = mv_data(d, &dv, &in[i]);
            d->mv[b] = v[i] = in[i] ? zero : mv_pred(d, mx, my, i, 1, dv);
            d->intra[0][b] = (uint8_t)in[i]; nin += in[i]; any |= coded[i] && !in[i];
            if (!in[i]) luma(d, mx * 16 + (i & 1) * 8, my * 16 + (i >> 1) * 8, 8, v[i]);
        }
        in[4] = in[5] = nin >= 3; coded[4] = cbp >> 4 & 1; coded[5] = cbp >> 5 & 1; any |= !in[4] && (coded[4] || coded[5]);
        if (nin < 3) {
            int x[4], y[4], c = 0, vx, vy;
            for (int i = 0; i < 4; i++) if (!in[i]) { x[c] = v[i].x; y[c++] = v[i].y; }
            if (c == 2) { vx = (x[0] + x[1]) / 2; vy = (y[0] + y[1]) / 2; }
            else if (c == 3) { vx = med(x[0], x[1], x[2]); vy = med(y[0], y[1], y[2]); }
            else {
                int a = x[0], b = x[0], e = y[0], f = y[0]; vx = vy = 0;
                for (int i = 0; i < 4; i++) { vx += x[i]; vy += y[i]; if (x[i] < a) a = x[i]; if (x[i] > b) b = x[i]; if (y[i] < e) e = y[i]; if (y[i] > f) f = y[i]; }
                vx = (vx - a - b) / 2; vy = (vy - e - f) / 2;
            }
            chroma(d, mx, my, vx, vy);
        }
        if (!nin && !any) return;
        if (nin) {
            int near_ = 0;
            for (int i = 0; i < 6; i++) if (in[i]) {
                int pl = i < 4 ? 0 : i - 3, bx = i < 4 ? 2 * mx + (i & 1) : mx, by = i < 4 ? 2 * my + (i >> 1) : my, s = stride(d, pl), b = by * s + bx;
                near_ |= (by && d->intra[pl][b - s]) || (bx && d->intra[pl][b - 1]);
            }
            if (near_) acpred = get(d, 1);
        }
        if (!d->ttmbf && any) tt = sym(d, V_TTMB[d->ttidx], 0);
    }
    for (int i = 0; i < 6; i++) {
        if (in[i]) intra_block(d, BLK(i), coded[i], acpred);
        else if (coded[i]) { inter_block(d, BLK(i), tt, first); first = 0; if (tt < 8) tt = -1; }
    }
}

/* ---- overlap smoothing and output of intra blocks ---- */
static void smooth(int16_t *p, int across, int along)    /* p: first sample after the edge */
{
    for (int i = 0; i < 8; i++, p += along) {
        int a = p[-2 * across], b = p[-across], c = p[0], e = p[across], d1 = a - e, d2 = a - e + b - c, r = i & 1 ? 3 : 4, s = 7 - r;
        p[-2 * across] = (int16_t)((8 * a - d1 + r) >> 3); p[-across] = (int16_t)((8 * b - d2 + s) >> 3);
        p[0] = (int16_t)((8 * c + d2 + r) >> 3); p[across] = (int16_t)((8 * e + d1 + s) >> 3);
    }
}
static void finish(t10vc1 *d)
{
    int add = d->type || d->smooth ? 128 : 0;
    for (int pl = 0; pl < 3; pl++) {
        int st = stride(d, pl), h = pl ? d->mbh : d->mbh * 2; const uint8_t *in = d->intra[pl];
#define AT(x, y) (d->res[pl] + ((y) * 8 * st + (x)) * 8)
        if (d->smooth) {
            for (int y = 0; y < h; y++) for (int x = 1; x < st; x++) if (in[y * st + x] && in[y * st + x - 1]) smooth(AT(x, y), 1, st * 8);
            for (int y = 1; y < h; y++) for (int x = 0; x < st; x++) if (in[y * st + x] && in[y * st + x - st]) smooth(AT(x, y), st * 8, 1);
        }
        for (int y = 0; y < h; y++) for (int x = 0; x < st; x++) if (in[y * st + x]) {
            const int16_t *s = AT(x, y); uint8_t *o = d->cur[pl] + (s - d->res[pl]);
            for (int j = 0; j < 8; j++) for (int i = 0; i < 8; i++) o[j * st * 8 + i] = clip(s[j * st * 8 + i] + add);
        }
    }
}

/* ---- interface ---- */
static void release(t10vc1 *d)
{
    for (int i = 0; i < 3; i++) { free(d->intra[i]); free(d->dc[i]); free(d->ac[i]); free(d->cur[i]); free(d->ref[i]); free(d->res[i]); }
    free(d->p4); free(d->pskip); free(d->mv); free(d->cbf); memset(d, 0, sizeof *d);
}
t10vc1 *t10vc1_new(void) { return calloc(1, sizeof(t10vc1)); }
void t10vc1_free(t10vc1 *d) { if (d) { release(d); free(d); } }
void t10vc1_reset(t10vc1 *d) { release(d); }
static int buffers(t10vc1 *d)
{
    d->mbw = (d->w + 15) / 16; d->mbh = (d->h + 15) / 16;
    int n = d->mbw * d->mbh, ok = 1;
    for (int i = 0; i < 3; i++) {
        int b = i ? n : 4 * n;
        ok &= !!(d->intra[i] = calloc(b, 1)) & !!(d->dc[i] = calloc(b, 2)) & !!(d->ac[i] = calloc(b, 32));
        ok &= !!(d->cur[i] = calloc(b, 64)) & !!(d->ref[i] = calloc(b, 64)) & !!(d->res[i] = calloc(b, 128));
    }
    ok &= !!(d->p4 = calloc(n + 1, 1)) & !!(d->pskip = calloc(n + 1, 1)) & !!(d->mv = calloc(4 * n, sizeof(mv))) & !!(d->cbf = calloc(4 * n, 1));
    if (!ok) { release(d); return -1; }
    return d->ready = 1, 0;
}
int t10vc1_start(t10vc1 *d, const uint8_t *c, int w, int h)
{
    release(d);
    if (w < 1 || h < 1 || w > 720 || h > 576) return -1;
    uint32_t v = (uint32_t)c[0] << 24 | c[1] << 16 | c[2] << 8 | c[3];
#define F(bit, n) (v >> (bit) & ((1u << (n)) - 1))
    if (F(28, 4) || F(18, 1) || !F(16, 1) || !F(15, 1) || F(14, 1) || F(12, 2) || F(19, 1) || F(8, 1) || F(4, 3)) return -1;
    d->multires = F(17, 1); d->vstransform = F(11, 1); d->overlap = F(9, 1); d->rangered = F(7, 1);
    d->quantizer = F(2, 2); d->finterp = F(1, 1); d->res_rtm = F(0, 1);
#undef F
    d->w = w; d->h = h;
    return buffers(d);
}
int t10vc1_state(t10vc1 *d, void (*io)(void *, void *, size_t), void *ctx, int loading)
{
    t10vc1 was;
    if (!loading) was = *d; else memset(&was, 0, sizeof was);
    io(ctx, &was, offsetof(t10vc1, p4));
    if (loading) {
        release(d);
        if (!was.ready) return 0;
        if (was.w < 1 || was.h < 1 || was.w > 720 || was.h > 576) return -1;
        d->w = was.w; d->h = was.h; if (buffers(d) || d->mbw != was.mbw || d->mbh != was.mbh) { release(d); return -1; }
        memcpy(d, &was, offsetof(t10vc1, p4));
    }
    if (!d->ready) return 0;
    size_t n = (size_t)d->mbw * d->mbh;
    for (int i = 0; i < 3; i++) {
        size_t b = i ? n : 4 * n;
        io(ctx, d->intra[i], b); io(ctx, d->dc[i], b * 2); io(ctx, d->ac[i], b * 32); io(ctx, d->cur[i], b * 64); io(ctx, d->ref[i], b * 64);
    }
    io(ctx, d->p4, n); io(ctx, d->pskip, n); io(ctx, d->mv, 4 * n * sizeof(mv)); io(ctx, d->cbf, 4 * n);
    return 0;
}
int t10vc1_decode(t10vc1 *d, const uint8_t *tables, const uint8_t *buf, uint32_t size, uint8_t *const cur[3])
{
    if (!d->ready) return -1;
    if (size) {                              /* an empty picture repeats the last one */
        d->t = tables; d->p = buf; d->end = size; d->pos = 0; d->bad = 0;
        if (header(d) || (d->type && !d->have_ref)) return -1;
        if (!d->type) for (int i = 0; i < 3; i++) memset(d->intra[i], 1, (size_t)stride(d, i) * (i ? d->mbh : d->mbh * 2));
        if (!d->type) memset(d->mv, 0, sizeof(mv) * 4 * d->mbw * d->mbh);
        for (int y = 0; y < d->mbh; y++) for (int x = 0; x < d->mbw; x++) {
            if (d->type) mb_p(d, x, y); else mb_i(d, x, y);
            if (d->bad) return -1;
        }
        finish(d);
        for (int i = 0; i < 3; i++) { uint8_t *t = d->ref[i]; d->ref[i] = d->cur[i]; d->cur[i] = t; }
        d->have_ref = 1;
    } else { if (!d->have_ref) return -1; d->type = 1; }
    for (int i = 0; i < 3; i++) memcpy(cur[i], d->ref[i], (size_t)d->mbw * d->mbh * (i ? 64 : 256));
    return d->type;
}
