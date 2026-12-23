/* t10m4v - see t10m4v.h. Tables are those of the standard (annex B). */
#include "t10m4v.h"
#include <stdlib.h>
#include <string.h>

typedef struct { uint16_t code; uint8_t len; } vlc;
#define VMAX 13
typedef struct { uint8_t sym[1 << VMAX], len[1 << VMAX]; } lut;
typedef struct { int16_t dc, h[7], v[7]; } pred;      /* reconstructed DC, first row and first column of quantised AC */
typedef struct { int16_t x, y; } mv;

struct t10m4v {
    int w, h, mbw, mbh, profile, have_vol;
    int time_bits, mpeg_quant, no_resync;
    uint8_t qm[2][64];                       /* intra, non-intra; raster order */
    int type, rounding, dc_thr, qp, fcode;
    int first;                               /* first macroblock of the current video packet */
    pred *pr; mv *mv; uint8_t *intra, *mbqp; int alloc;
    const uint8_t *p; uint32_t size, pos, end;     /* bit positions */
};

/* ---- tables ---- */
static const vlc TC[2][103] = {{         /* [0] inter, [1] intra */
{0x2,2},{0xf,4},{0x15,6},{0x17,7},{0x1f,8},{0x25,9},{0x24,9},{0x21,10},{0x20,10},{0x7,11},{0x6,11},{0x20,11},{0x6,3},{0x14,6},{0x1e,8},{0xf,10},
{0x21,11},{0x50,12},{0xe,4},{0x1d,8},{0xe,10},{0x51,12},{0xd,5},{0x23,9},{0xd,10},{0xc,5},{0x22,9},{0x52,12},{0xb,5},{0xc,10},{0x53,12},{0x13,6},
{0xb,10},{0x54,12},{0x12,6},{0xa,10},{0x11,6},{0x9,10},{0x10,6},{0x8,10},{0x16,7},{0x55,12},{0x15,7},{0x14,7},{0x1c,8},{0x1b,8},{0x21,9},{0x20,9},
{0x1f,9},{0x1e,9},{0x1d,9},{0x1c,9},{0x1b,9},{0x1a,9},{0x22,11},{0x23,11},{0x56,12},{0x57,12},{0x7,4},{0x19,9},{0x5,11},{0xf,6},{0x4,11},{0xe,6},
{0xd,6},{0xc,6},{0x13,7},{0x12,7},{0x11,7},{0x10,7},{0x1a,8},{0x19,8},{0x18,8},{0x17,8},{0x16,8},{0x15,8},{0x14,8},{0x13,8},{0x18,9},{0x17,9},
{0x16,9},{0x15,9},{0x14,9},{0x13,9},{0x12,9},{0x11,9},{0x7,10},{0x6,10},{0x5,10},{0x4,10},{0x24,11},{0x25,11},{0x26,11},{0x27,11},{0x58,12},{0x59,12},
{0x5a,12},{0x5b,12},{0x5c,12},{0x5d,12},{0x5e,12},{0x5f,12},{0x3,7}}, {
{0x2,2},{0x6,3},{0xf,4},{0xd,5},{0xc,5},{0x15,6},{0x13,6},{0x12,6},{0x17,7},{0x1f,8},{0x1e,8},{0x1d,8},{0x25,9},{0x24,9},{0x23,9},{0x21,9},
{0x21,10},{0x20,10},{0xf,10},{0xe,10},{0x7,11},{0x6,11},{0x20,11},{0x21,11},{0x50,12},{0x51,12},{0x52,12},{0xe,4},{0x14,6},{0x16,7},{0x1c,8},{0x20,9},
{0x1f,9},{0xd,10},{0x22,11},{0x53,12},{0x55,12},{0xb,5},{0x15,7},{0x1e,9},{0xc,10},{0x56,12},{0x11,6},{0x1b,8},{0x1d,9},{0xb,10},{0x10,6},{0x22,9},
{0xa,10},{0xd,6},{0x1c,9},{0x8,10},{0x12,7},{0x1b,9},{0x54,12},{0x14,7},{0x1a,9},{0x57,12},{0x19,8},{0x9,10},{0x18,8},{0x23,11},{0x17,8},{0x19,9},
{0x18,9},{0x7,10},{0x58,12},{0x7,4},{0xc,6},{0x16,8},{0x17,9},{0x6,10},{0x5,11},{0x4,11},{0x59,12},{0xf,6},{0x16,9},{0x5,10},{0xe,6},{0x4,10},
{0x11,7},{0x24,11},{0x10,7},{0x25,11},{0x13,7},{0x5a,12},{0x15,8},{0x5b,12},{0x14,8},{0x13,8},{0x1a,8},{0x15,9},{0x14,9},{0x13,9},{0x12,9},{0x11,9},
{0x26,11},{0x27,11},{0x5c,12},{0x5d,12},{0x5e,12},{0x5f,12},{0x3,7}}};
#define ESC 102
/* largest level for each run, last = 0 then last = 1: the order of the codes above */
static const uint8_t LMAX_INTER[2][64] = {{12,6,4,3,3,3,3,2,2,2,2,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},
    {3,2,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1}};
static const uint8_t LMAX_INTRA[2][64] = {{27,10,5,4,3,3,3,3,2,2,1,1,1,1,1}, {8,3,2,2,2,2,2,1,1,1,1,1,1,1,1,1,1,1,1,1,1}};
static const vlc MCBPC_I[9] = {{1,1},{1,3},{2,3},{3,3},{1,4},{1,6},{2,6},{3,6},{1,9}};
/* type * 4 + cbpc; types: inter, inter+q, inter4v, intra, intra+q; 20 = stuffing */
static const vlc MCBPC_P[21] = {{1,1},{3,4},{2,4},{5,6},{3,3},{7,7},{6,7},{5,9},{2,3},{5,7},{4,7},{5,8},{3,5},{4,8},{3,8},{3,7},{4,6},{4,9},{3,9},{2,9},{1,9}};
static const vlc CBPY[16] = {{3,4},{5,5},{4,5},{9,4},{3,5},{7,4},{2,6},{11,4},{2,5},{3,6},{5,4},{10,4},{4,4},{8,4},{6,4},{3,2}};
static const vlc MVD[33] = {{1,1},{1,2},{1,3},{1,4},{3,6},{5,7},{4,7},{3,7},{11,9},{10,9},{9,9},{17,10},{16,10},{15,10},{14,10},{13,10},{12,10},
    {11,10},{10,10},{9,10},{8,10},{7,10},{6,10},{5,10},{4,10},{7,11},{6,11},{5,11},{4,11},{3,11},{2,11},{3,12},{2,12}};
static const vlc DCY[13] = {{3,3},{3,2},{2,2},{2,3},{1,3},{1,4},{1,5},{1,6},{1,7},{1,8},{1,9},{1,10},{1,11}};
static const vlc DCC[13] = {{3,2},{2,2},{1,2},{1,3},{1,4},{1,5},{1,6},{1,7},{1,8},{1,9},{1,10},{1,11},{1,12}};
static const uint8_t SCAN[3][64] = {{        /* zigzag, alternate horizontal, alternate vertical */
0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63}, {
0,1,2,3,8,9,16,17,10,11,4,5,6,7,15,14,13,12,19,18,24,25,32,33,26,27,20,21,22,23,28,29,30,31,34,35,40,41,48,49,42,43,36,37,38,39,44,45,46,47,50,51,56,57,58,59,52,53,54,55,60,61,62,63}, {
0,8,16,24,1,9,2,10,17,25,32,40,48,56,57,49,41,33,26,18,3,11,4,12,19,27,34,42,50,58,35,43,51,59,20,28,5,13,6,14,21,29,36,44,52,60,37,45,53,61,22,30,7,15,23,31,38,46,54,62,39,47,55,63}};
static const uint8_t QM_INTRA[64] = {8,17,18,19,21,23,25,27,17,18,19,21,23,25,27,28,20,21,22,23,24,26,28,30,21,22,23,24,26,28,30,32,
    22,23,24,26,28,30,32,35,23,24,26,28,30,32,35,38,25,26,28,30,32,35,38,41,27,28,30,32,35,38,41,45};
static const uint8_t QM_INTER[64] = {16,17,18,19,20,21,22,23,17,18,19,20,21,22,23,24,18,19,20,21,22,23,24,25,19,20,21,22,23,24,26,27,
    20,21,22,23,25,26,27,28,21,22,23,24,26,27,28,30,22,23,24,26,27,28,30,31,23,24,25,27,28,30,31,33};
static const uint8_t DC_THR[8] = {99, 13, 15, 17, 19, 21, 23, 0};

static lut T_tc[2], T_mi, T_mp, T_cbpy, T_mvd, T_dcy, T_dcc;
static uint8_t tc_run[2][102], tc_lev[2][102], tc_last[2][102], rmax[2][2][64];
static int ready;
static void mk(lut *t, const vlc *v, int n)
{
    for (int i = 0; i < n; i++) {
        uint32_t a = (uint32_t)v[i].code << (VMAX - v[i].len), c = 1u << (VMAX - v[i].len);
        memset(t->sym + a, i, c); memset(t->len + a, v[i].len, c);
    }
}
static void tables(void)
{
    if (ready) return;
    for (int k = 0; k < 2; k++) {
        int i = 0;
        for (int last = 0; last < 2; last++) for (int run = 0; run < 64; run++) {
            int top = k ? LMAX_INTRA[last][run] : LMAX_INTER[last][run];
            for (int l = 1; l <= top; l++, i++) { tc_run[k][i] = (uint8_t)run; tc_lev[k][i] = (uint8_t)l; tc_last[k][i] = (uint8_t)last; rmax[k][last][l] = (uint8_t)run; }
        }
        mk(&T_tc[k], TC[k], 103);
    }
    mk(&T_mi, MCBPC_I, 9); mk(&T_mp, MCBPC_P, 21); mk(&T_cbpy, CBPY, 16); mk(&T_mvd, MVD, 33); mk(&T_dcy, DCY, 13); mk(&T_dcc, DCC, 13);
    ready = 1;
}

/* ---- bits; reading past the end gives zeros ---- */
static uint32_t peek(const t10m4v *d, int n)
{
    uint64_t v = 0; uint32_t b = d->pos >> 3;
    if (!n) return 0;
    for (int i = 0; i < 5; i++) v = v << 8 | (b + i < d->size ? d->p[b + i] : 0);
    return (uint32_t)(v >> (40 - (d->pos & 7) - n) & ((1ull << n) - 1));
}
static uint32_t get(t10m4v *d, int n) { uint32_t v = peek(d, n); d->pos += n; return v; }
static int sym(t10m4v *d, const lut *t)
{
    uint32_t v = peek(d, VMAX);
    if (!t->len[v] || d->pos >= d->end) return -1;
    d->pos += t->len[v];
    return t->sym[v];
}

/* ---- headers ---- */
static void matrix(t10m4v *d, uint8_t *m)
{
    int i = 0, v, last = 8;
    for (; i < 64 && (v = (int)get(d, 8)) != 0; i++) m[SCAN[0][i]] = (uint8_t)(last = v);
    for (; i < 64; i++) m[SCAN[0][i]] = (uint8_t)last;
}
static int alloc(t10m4v *d)
{
    int n = d->mbw * d->mbh;
    if (n <= d->alloc) return 0;
    free(d->pr); free(d->mv); free(d->intra); free(d->mbqp);
    d->pr = calloc(n * 6, sizeof *d->pr); d->mv = calloc(n * 4, sizeof *d->mv); d->intra = calloc(n, 1); d->mbqp = calloc(n, 1);
    d->alloc = d->pr && d->mv && d->intra && d->mbqp ? n : 0;
    return d->alloc ? 0 : -1;
}
static int vol(t10m4v *d)
{
    int ver = 1, res, sprite, w, h, fresh;
    get(d, 1); get(d, 8);
    if (get(d, 1)) { ver = (int)get(d, 4); get(d, 3); }
    if (get(d, 4) == 15) get(d, 16);
    if (get(d, 1)) { get(d, 3); if (get(d, 1)) { get(d, 32); get(d, 32); get(d, 15); } }     /* VBV: 79 bits */
    if (get(d, 2)) return -101;
    get(d, 1); res = (int)get(d, 16); get(d, 1);
    for (d->time_bits = 1; d->time_bits < 16 && (res - 1) >> d->time_bits; d->time_bits++) {}
    if (get(d, 1)) get(d, d->time_bits);
    get(d, 1); w = (int)get(d, 13); get(d, 1); h = (int)get(d, 13); get(d, 1);
    if (get(d, 1)) return -102;              /* interlaced */
    if (!get(d, 1)) return -103;             /* overlapped motion compensation */
    sprite = (int)get(d, ver == 1 ? 1 : 2);
    if (sprite == 1 || sprite == 2) return -104;
    if (get(d, 1)) get(d, 8);
    memcpy(d->qm[0], QM_INTRA, 64); memcpy(d->qm[1], QM_INTER, 64);
    d->mpeg_quant = (int)get(d, 1);
    if (d->mpeg_quant) { if (get(d, 1)) matrix(d, d->qm[0]); if (get(d, 1)) matrix(d, d->qm[1]); }
    if (ver != 1 && get(d, 1)) return -106;  /* quarter pel */
    if (!get(d, 1)) return -107;             /* complexity estimation */
    d->no_resync = (int)get(d, 1);
    if (get(d, 1)) return -108;              /* data partitioning */
    if (ver != 1 && get(d, 2)) return -109;  /* NEWPRED, reduced resolution */
    if (get(d, 1)) return -109;              /* scalability */
    if (w < 1 || h < 1 || w > 720 || h > 576) return -100;
    fresh = !d->have_vol || w != d->w || h != d->h;
    d->w = w; d->h = h; d->mbw = (w + 15) >> 4; d->mbh = (h + 15) >> 4; d->have_vol = 1;
    return alloc(d) ? -100 : fresh;
}
static void set_end(t10m4v *d)               /* the VOP's data ends at the next start code */
{
    uint32_t i = (d->pos + 7) >> 3;
    for (; i + 3 <= d->size; i++) if (!d->p[i] && !d->p[i + 1] && d->p[i + 2] == 1) break;
    d->end = i + 3 <= d->size ? i * 8 : d->size * 8;
}
static int vop(t10m4v *d)
{
    d->type = (int)get(d, 2);
    while (get(d, 1) && d->pos < d->end) {}
    get(d, 1); get(d, d->time_bits); get(d, 1);
    if (d->type > 1) return -110;            /* B or sprite */
    if (!get(d, 1)) return M4V_SKIPPED;
    d->rounding = d->type ? (int)get(d, 1) : 0;
    d->dc_thr = DC_THR[get(d, 3)];
    d->qp = (int)get(d, 5); if (!d->qp) d->qp = 1;
    d->fcode = d->type ? (int)get(d, 3) : 1; if (!d->fcode) d->fcode = 1;
    return d->type;
}

/* ---- inverse DCT: wide fixed point, rounded once at the end ---- */
static void idct(int32_t *b)
{
    static const int32_t C[8] = {23170, 32138, 30274, 27246, 23170, 18205, 12540, 6393};      /* cos(k pi / 16) * 2^15; [0]: * sqrt(1/2) */
    int64_t t[64];
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i < 8; i++) {
        int64_t s[8], e0, e1, e2, e3, o0, o1, o2, o3;
        for (int k = 0; k < 8; k++) s[k] = pass ? t[k * 8 + i] : b[i * 8 + k];
        e0 = (s[0] + s[4]) * C[0]; e1 = (s[0] - s[4]) * C[0]; e2 = s[2] * C[2] + s[6] * C[6]; e3 = s[2] * C[6] - s[6] * C[2];
        o0 = s[1] * C[1] + s[3] * C[3] + s[5] * C[5] + s[7] * C[7];
        o1 = s[1] * C[3] - s[3] * C[7] - s[5] * C[1] - s[7] * C[5];
        o2 = s[1] * C[5] - s[3] * C[1] + s[5] * C[7] + s[7] * C[3];
        o3 = s[1] * C[7] - s[3] * C[5] + s[5] * C[3] - s[7] * C[1];
        int64_t r[8] = {e0 + e2 + o0, e1 + e3 + o1, e1 - e3 + o2, e0 - e2 + o3, e0 - e2 - o3, e1 - e3 - o2, e1 + e3 - o1, e0 + e2 - o0};
        for (int k = 0; k < 8; k++) if (pass) b[k * 8 + i] = (int32_t)((r[k] + ((int64_t)1 << 31)) >> 32); else t[i * 8 + k] = r[k];
    }
}
static uint8_t clip(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

/* ---- blocks ---- */
static int dc_scale(int qp, int chroma)
{
    if (qp < 5) return 8;
    if (chroma) return qp < 25 ? (qp + 13) / 2 : qp - 6;
    return qp < 9 ? 2 * qp : qp < 25 ? qp + 8 : 2 * qp - 16;
}
static int rdiv(int a, int b) { return a >= 0 ? (a + b / 2) / b : -((-a + b / 2) / b); }

static int coefs(t10m4v *d, int32_t *q, int i, int intra, const uint8_t *scan)
{
    for (;;) {
        int s = sym(d, &T_tc[intra]), run, lev, last, neg;
        if (s < 0) return -1;
        if (s != ESC) { run = tc_run[intra][s]; lev = tc_lev[intra][s]; last = tc_last[intra][s]; neg = (int)get(d, 1); }
        else if (!get(d, 1)) {               /* level offset */
            if ((s = sym(d, &T_tc[intra])) < 0 || s == ESC) return -1;
            run = tc_run[intra][s]; last = tc_last[intra][s];
            lev = tc_lev[intra][s] + (intra ? LMAX_INTRA : LMAX_INTER)[last][run]; neg = (int)get(d, 1);
        } else if (!get(d, 1)) {             /* run offset */
            if ((s = sym(d, &T_tc[intra])) < 0 || s == ESC) return -1;
            lev = tc_lev[intra][s]; last = tc_last[intra][s];
            run = tc_run[intra][s] + rmax[intra][last][lev] + 1; neg = (int)get(d, 1);
        } else {
            last = (int)get(d, 1); run = (int)get(d, 6); get(d, 1); lev = (int)get(d, 12); get(d, 1);
            neg = 0; if (lev & 0x800) lev -= 0x1000;
        }
        i += run;
        if (i > 63) return -1;
        q[scan[i++]] = neg ? -lev : lev;
        if (last) return 0;
    }
}
static void dequant(const t10m4v *d, int32_t *q, int intra)
{
    int sum = intra ? q[0] : 0, qp = d->qp;
    for (int i = intra; i < 64; i++) {
        int v = q[i], a = v < 0 ? -v : v;
        if (!v) continue;
        if (d->mpeg_quant) a = (2 * a + !intra) * d->qm[!intra][i] * qp / 16;
        else a = qp * (2 * a + 1) - !(qp & 1);
        v = v < 0 ? -a : a;
        q[i] = v = v < -2048 ? -2048 : v > 2047 ? 2047 : v; sum += v;
    }
    if (d->mpeg_quant && !(sum & 1)) q[63] ^= 1;
}

/* where block b of macroblock n finds its neighbour: dx = 1 left, dy = 1 above */
static const pred *near_pred(const t10m4v *d, int n, int b, int dx, int dy, int *mb)
{
    int m = n, k = b;
    if (b > 3) m -= dx + dy * d->mbw;
    else { if (dx) { if (b & 1) k--; else { k++; m--; } } if (dy) { if (k & 2) k -= 2; else { k += 2; m -= d->mbw; } } }
    if (m % d->mbw > n % d->mbw || (n % d->mbw == 0 && dx && (b > 3 || !(b & 1)))) return NULL;
    if (m < d->first || !d->intra[m]) return NULL;
    *mb = m;
    return &d->pr[m * 6 + k];
}
static int intra_block(t10m4v *d, int n, int b, int coded, int acpred, int use_dc, uint8_t *out, int stride)
{
    int32_t q[64] = {0}; int ml = 0, mt = 0, mx = 0, up, dcs = dc_scale(d->qp, b > 3), i = 0;
    const pred *l = near_pred(d, n, b, 1, 0, &ml), *t = near_pred(d, n, b, 0, 1, &mt), *x = near_pred(d, n, b, 1, 1, &mx);
    int A = l ? l->dc : 1024, B = x ? x->dc : 1024, C = t ? t->dc : 1024;
    pred *me = &d->pr[n * 6 + b];
    up = abs(A - B) < abs(B - C);
    if (use_dc) {
        int s = sym(d, b > 3 ? &T_dcc : &T_dcy), v = 0;
        if (s < 0) return -1;
        if (s) { v = (int)get(d, s); if (!(v >> (s - 1))) v -= (1 << s) - 1; if (s > 8) get(d, 1); }
        q[0] = v; i = 1;
    }
    if (coded && coefs(d, q, i, 1, SCAN[acpred ? (up ? 1 : 2) : 0])) return -1;
    q[0] += rdiv(up ? C : A, dcs);
    if (acpred) {
        const pred *s = up ? t : l; int qn = d->mbqp[up ? mt : ml];
        if (s) for (int k = 0; k < 7; k++) {
            int v = up ? s->h[k] : s->v[k];
            q[up ? k + 1 : (k + 1) * 8] += qn == d->qp ? v : rdiv(v * qn, d->qp);
        }
    }
    for (int k = 0; k < 7; k++) { me->h[k] = (int16_t)q[k + 1]; me->v[k] = (int16_t)q[(k + 1) * 8]; }
    q[0] *= dcs; q[0] = q[0] < 0 ? 0 : q[0] > 2047 ? 2047 : q[0]; me->dc = (int16_t)q[0];
    dequant(d, q, 1); idct(q);
    for (int y = 0; y < 8; y++) for (int c = 0; c < 8; c++) out[y * stride + c] = clip(q[y * 8 + c]);
    return 0;
}
static int inter_block(t10m4v *d, uint8_t *out, int stride)
{
    int32_t q[64] = {0};
    if (coefs(d, q, 0, 0, SCAN[0])) return -1;
    dequant(d, q, 0); idct(q);
    for (int y = 0; y < 8; y++) for (int c = 0; c < 8; c++) out[y * stride + c] = clip(out[y * stride + c] + q[y * 8 + c]);
    return 0;
}

/* ---- motion ---- */
static int med(int a, int b, int c) { int lo = a < b ? a : b, hi = a < b ? b : a; return c < lo ? lo : c > hi ? hi : c; }
static mv mv_pred(const t10m4v *d, int n, int b)
{
    static const int8_t N[4][3][3] = {   /* neighbour: macroblock dx, dy, block */
        {{-1,0,1},{0,-1,2},{1,-1,2}}, {{0,0,0},{0,-1,3},{1,-1,2}}, {{-1,0,3},{0,0,0},{0,0,1}}, {{0,0,2},{0,0,0},{0,0,1}}};
    mv c[3] = {{0, 0}, {0, 0}, {0, 0}}, r; int ok[3], num = 0, col = n % d->mbw;
    for (int i = 0; i < 3; i++) {
        int dx = N[b][i][0], m = n + dx + N[b][i][1] * d->mbw;
        ok[i] = col + dx >= 0 && col + dx < d->mbw && m >= d->first;
        if (ok[i]) { c[i] = d->mv[m * 4 + N[b][i][2]]; num++; }
    }
    if (num == 1) for (int i = 0; i < 3; i++) if (ok[i]) return c[i];
    r.x = (int16_t)med(c[0].x, c[1].x, c[2].x); r.y = (int16_t)med(c[0].y, c[1].y, c[2].y);
    return r;
}
static int mv_part(t10m4v *d, int p, int *bad)
{
    int s = sym(d, &T_mvd), sh = d->fcode - 1, span = 64 << sh, v, neg;
    if (s < 0) { *bad = 1; return 0; }
    v = s;
    if (s) { neg = (int)get(d, 1); if (sh) v = ((s - 1) << sh) + (int)get(d, sh) + 1; p += neg ? -v : v; }
    if (p < -span / 2) p += span; else if (p >= span / 2) p -= span;
    return p;
}
static void mc(const uint8_t *ref, int w, int h, int x, int y, int vx, int vy, int n, int rnd, uint8_t *out)     /* vectors in half samples */
{
    int fx = vx & 1, fy = vy & 1; uint8_t tmp[17 * 17]; const uint8_t *s; int st = w;
    x += vx >> 1; y += vy >> 1;
    if (x < 0 || y < 0 || x + n + 1 > w || y + n + 1 > h) {
        for (int j = 0; j <= n; j++) for (int i = 0; i <= n; i++) {
            int a = x + i, b = y + j;
            a = a < 0 ? 0 : a >= w ? w - 1 : a; b = b < 0 ? 0 : b >= h ? h - 1 : b;
            tmp[j * 17 + i] = ref[b * w + a];
        }
        s = tmp; st = 17;
    } else s = ref + y * w + x;
    for (int j = 0; j < n; j++, s += st, out += w) {
        if (fx && fy) for (int i = 0; i < n; i++) out[i] = (uint8_t)((s[i] + s[i + 1] + s[i + st] + s[i + st + 1] + 2 - rnd) >> 2);
        else if (fx) for (int i = 0; i < n; i++) out[i] = (uint8_t)((s[i] + s[i + 1] + 1 - rnd) >> 1);
        else if (fy) for (int i = 0; i < n; i++) out[i] = (uint8_t)((s[i] + s[i + st] + 1 - rnd) >> 1);
        else memcpy(out, s, n);
    }
}
static void predict(t10m4v *d, int n, int four, uint8_t *const cur[3], uint8_t *const ref[3])
{
    static const uint8_t RT[16] = {0,0,0,1,1,1,1,1,1,1,1,1,1,1,2,2};
    int bx = n % d->mbw, by = n / d->mbw, w = d->mbw * 16, h = d->mbh * 16, cx, cy; const mv *v = &d->mv[n * 4];
    if (four) {
        int sx = 0, sy = 0, ax, ay;
        for (int b = 0; b < 4; b++) {
            int x = bx * 16 + (b & 1) * 8, y = by * 16 + (b >> 1) * 8;
            mc(ref[0], w, h, x, y, v[b].x, v[b].y, 8, d->rounding, cur[0] + y * w + x);
            sx += v[b].x; sy += v[b].y;
        }
        ax = abs(sx); ay = abs(sy);
        cx = RT[ax & 15] + (ax >> 3 & ~1); cy = RT[ay & 15] + (ay >> 3 & ~1);
        if (sx < 0) cx = -cx;
        if (sy < 0) cy = -cy;
    } else {
        mc(ref[0], w, h, bx * 16, by * 16, v->x, v->y, 16, d->rounding, cur[0] + by * 16 * w + bx * 16);
        cx = v->x >> 1 | (v->x & 1); cy = v->y >> 1 | (v->y & 1);
    }
    for (int c = 1; c < 3; c++) mc(ref[c], w / 2, h / 2, bx * 8, by * 8, cx, cy, 8, d->rounding, cur[c] + by * 8 * (w / 2) + bx * 8);
}

/* ---- macroblocks ---- */
static int macroblock(t10m4v *d, int n, uint8_t *const cur[3], uint8_t *const ref[3])
{
    static const int8_t DQ[4] = {-1, -2, 1, 2};
    int s, type, cbpc, cbpy, acp = 0, use_dc, w = d->mbw * 16, bx = n % d->mbw, by = n / d->mbw;
    mv *v = &d->mv[n * 4];
    memset(v, 0, 4 * sizeof *v);
    if (d->type == M4V_P) {
        do {
            if (get(d, 1)) { d->intra[n] = 0; d->mbqp[n] = (uint8_t)d->qp; predict(d, n, 0, cur, ref); return 0; }
            s = sym(d, &T_mp);
        } while (s == 20);
        if (s < 0) return -1;
        type = s >> 2;
    } else {
        do s = sym(d, &T_mi); while (s == 8);
        if (s < 0) return -1;
        type = 3 + (s >> 2);
    }
    cbpc = s & 3;
    d->intra[n] = type >= 3;
    if (type >= 3) acp = (int)get(d, 1);
    if ((cbpy = sym(d, &T_cbpy)) < 0) return -1;
    if (type < 3) cbpy ^= 15;
    use_dc = d->qp < d->dc_thr;
    if (type == 1 || type == 4) { d->qp += DQ[get(d, 2)]; d->qp = d->qp < 1 ? 1 : d->qp > 31 ? 31 : d->qp; }
    d->mbqp[n] = (uint8_t)d->qp;
    if (type < 3) {
        int bad = 0;
        for (int b = 0; b < (type == 2 ? 4 : 1); b++) {
            mv p = mv_pred(d, n, b);
            v[b].x = (int16_t)mv_part(d, p.x, &bad); v[b].y = (int16_t)mv_part(d, p.y, &bad);
            if (bad) return -1;
        }
        if (type != 2) v[1] = v[2] = v[3] = v[0];
        predict(d, n, type == 2, cur, ref);
    }
    for (int b = 0; b < 6; b++) {
        int coded = b < 4 ? cbpy >> (3 - b) & 1 : cbpc >> (5 - b) & 1, st = b < 4 ? w : w / 2;
        uint8_t *o = b < 4 ? cur[0] + (by * 16 + (b >> 1) * 8) * w + bx * 16 + (b & 1) * 8 : cur[b - 3] + by * 8 * st + bx * 8;
        if (type >= 3 ? intra_block(d, n, b, coded, acp, use_dc, o, st) : coded && inter_block(d, o, st)) return -1;
    }
    return 0;
}
/* at a resync marker? zeros of its length and a one, after the stuffing 0 1 1 .. up to the byte boundary */
static int at_marker(const t10m4v *d)
{
    t10m4v t; int stuff = 8 - (d->pos & 7), len = d->type == M4V_P ? 16 + d->fcode : 17;
    if (d->no_resync || peek(d, stuff) != (1u << (stuff - 1)) - 1) return 0;
    t.p = d->p; t.size = d->size; t.pos = d->pos + stuff;
    return t.pos + len < d->end && peek(&t, len) == 1;
}
static void packet(t10m4v *d, int *n)
{
    int bits = 1, m;
    d->pos += 8 - (d->pos & 7); get(d, d->type == M4V_P ? 16 + d->fcode : 17);
    while ((d->mbw * d->mbh - 1) >> bits) bits++;
    m = (int)get(d, bits); d->qp = (int)get(d, 5); if (!d->qp) d->qp = 1;
    if (get(d, 1)) {                         /* header repeated */
        while (get(d, 1) && d->pos < d->end) {}
        get(d, 1); get(d, d->time_bits); get(d, 1); get(d, 2); d->dc_thr = DC_THR[get(d, 3)];
        if (d->type == M4V_P) { d->fcode = (int)get(d, 3); if (!d->fcode) d->fcode = 1; }
    }
    if (m >= *n && m < d->mbw * d->mbh) *n = m;
    d->first = *n;
}
static void keep(t10m4v *d, int from, int to, uint8_t *const cur[3], uint8_t *const ref[3])       /* lost macroblocks: as in the reference */
{
    int r = d->rounding; d->rounding = 0;
    for (; from < to; from++) { memset(&d->mv[from * 4], 0, 4 * sizeof(mv)); d->intra[from] = 0; predict(d, from, 0, cur, ref); }
    d->rounding = r;
}
static void picture(t10m4v *d, uint8_t *const cur[3], uint8_t *const ref[3])
{
    int total = d->mbw * d->mbh, n = 0;
    d->first = 0;
    while (n < total) {
        int bad = macroblock(d, n, cur, ref), was;
        if (!bad) n++;
        if (n >= total && !bad) break;
        if (bad) while (d->pos < d->end && !at_marker(d)) d->pos++;       /* look for the next packet */
        if (bad && d->pos >= d->end) break;
        if (at_marker(d)) { was = n; packet(d, &n); keep(d, was, n, cur, ref); }
    }
    keep(d, n, total, cur, ref);
}

t10m4v *t10m4v_new(void) { tables(); return calloc(1, sizeof(t10m4v)); }
void t10m4v_free(t10m4v *d) { if (d) { free(d->pr); free(d->mv); free(d->intra); free(d->mbqp); free(d); } }
void t10m4v_reset(t10m4v *d) { d->have_vol = d->w = d->h = d->profile = 0; }
void t10m4v_info(const t10m4v *d, int *w, int *h, int *profile) { *w = d->w; *h = d->h; *profile = d->profile; }

int t10m4v_decode(t10m4v *d, const uint8_t *buf, uint32_t size, int header_only, uint8_t *const cur[3], uint8_t *const ref[3], uint32_t *used)
{
    int r = M4V_END; uint32_t i = 0;
    d->p = buf; d->size = size;
    for (; i + 4 <= size; i++) {
        uint8_t c = buf[i + 3];
        if (buf[i] || buf[i + 1] || buf[i + 2] != 1) continue;
        d->pos = i * 8 + 32; set_end(d);
        if (c == 0xB0) d->profile = (int)get(d, 8);
        else if (c >= 0x20 && c < 0x30) {
            int v = vol(d);
            if (v < 0) { r = v; break; }
            if (header_only) { r = M4V_VOL; break; }
        } else if (c == 0xB6 && !header_only && d->have_vol) {
            r = vop(d);
            if (r == M4V_I || r == M4V_P) picture(d, cur, ref);
            break;
        }
        i += 3;
    }
    if (used) { *used = r == M4V_END ? size : (d->pos + 7) >> 3; if (*used > size) *used = size; }
    return r;
}

int t10m4v_state(t10m4v *d, void (*io)(void *, void *, size_t), void *ctx, int loading)
{
    int n = d->alloc;
    if (loading) { free(d->pr); free(d->mv); free(d->intra); free(d->mbqp); memset(d, 0, sizeof *d); }
    io(ctx, d, offsetof(t10m4v, pr)); io(ctx, &n, sizeof n);
    if (loading) { if (n < 0 || n > 0x10000 || d->mbw < 0 || d->mbh < 0 || d->mbw > 0x100 || d->mbh > 0x100 || (n && d->mbw * d->mbh > n) || (!n && d->have_vol)) { memset(d, 0, sizeof *d); return -1; }
        if (n) { int w = d->mbw, h = d->mbh; d->mbw = n; d->mbh = 1; if (alloc(d)) return -1; d->mbw = w; d->mbh = h; } }
    if (n) { io(ctx, d->pr, (size_t)n * 6 * sizeof *d->pr); io(ctx, d->mv, (size_t)n * 4 * sizeof *d->mv); io(ctx, d->intra, n); io(ctx, d->mbqp, n); }
    return 0;
}
