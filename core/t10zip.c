/* t10zip - see t10zip.h */
#ifdef _MSC_VER
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <stdlib.h>
#include <string.h>
#include "t10zip.h"
#include "u5plat.h"

#define MAX_ENTRY (64u << 20)
typedef struct { char *name; uint32_t at, packed, size, crc; int method, flags; } entry;
struct t10zip { FILE *f; uint8_t *mem; uint64_t len; entry *e; int n; };

static uint32_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }
static int get(t10zip *z, uint64_t at, void *dst, uint32_t n)
{
    if (at > z->len || n > z->len - at) return 1;
    if (z->mem) { memcpy(dst, z->mem + at, n); return 0; }
    return pl_seek(z->f, at) || fread(dst, 1, n, z->f) != n;
}

/* ---- inflate (RFC 1951) into a buffer of known size ---- */
typedef struct { const uint8_t *in; uint32_t n, pos, bits; int nbits, bad; uint8_t *out; uint32_t cap, len; } inf;
typedef struct { uint16_t count[16], sym[288]; } huff;
static uint32_t bits(inf *s, int n)
{
    uint32_t v;
    while (s->nbits < n) { if (s->pos >= s->n) { s->bad = 1; return 0; } s->bits |= (uint32_t)s->in[s->pos++] << s->nbits; s->nbits += 8; }
    v = s->bits & ((1u << n) - 1); s->bits >>= n; s->nbits -= n; return v;
}
static int build(huff *h, const uint8_t *len, int n)             /* 1 = more codes than fit */
{
    uint16_t at[16]; int i, left = 1;
    memset(h->count, 0, sizeof h->count);
    for (i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    for (i = 1; i < 16; i++) { left = left * 2 - h->count[i]; if (left < 0) return 1; }
    at[1] = 0; for (i = 1; i < 15; i++) at[i + 1] = at[i] + h->count[i];
    for (i = 0; i < n; i++) if (len[i]) h->sym[at[len[i]]++] = (uint16_t)i;
    return 0;
}
static int code(inf *s, const huff *h)
{
    int c = 0, first = 0, index = 0, i;
    for (i = 1; i < 16 && !s->bad; i++) {
        c |= (int)bits(s, 1);
        if (c - h->count[i] < first) return h->sym[index + (c - first)];
        index += h->count[i]; first = (first + h->count[i]) << 1; c <<= 1;
    }
    s->bad = 1; return 0;
}
static void codes(inf *s, const huff *lit, const huff *dist)
{
    static const uint16_t LB[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const uint8_t LX[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const uint16_t DB[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const uint8_t DX[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    while (!s->bad) {
        int c = code(s, lit); uint32_t n, d;
        if (s->bad || c == 256) return;
        if (c < 256) { if (s->len >= s->cap) { s->bad = 1; return; } s->out[s->len++] = (uint8_t)c; continue; }
        if ((c -= 257) > 28) { s->bad = 1; return; }
        n = LB[c] + bits(s, LX[c]);
        c = code(s, dist); if (s->bad || c > 29) { s->bad = 1; return; }
        d = DB[c] + bits(s, DX[c]);
        if (d > s->len || n > s->cap - s->len) { s->bad = 1; return; }
        while (n--) { s->out[s->len] = s->out[s->len - d]; s->len++; }
    }
}
static int inflate(inf *s)
{
    static const uint8_t ORDER[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    huff *a = malloc(sizeof *a), *b = malloc(sizeof *b); int last = 0, i;
    if (!a || !b) s->bad = 1;
    while (!last && !s->bad) {
        uint8_t len[320]; int type;
        last = (int)bits(s, 1); type = (int)bits(s, 2); memset(len, 0, sizeof len);
        if (type == 0) {
            uint32_t n; s->bits = 0; s->nbits = 0;
            if (s->pos + 4 > s->n || (le16(s->in + s->pos) ^ le16(s->in + s->pos + 2)) != 0xFFFF) { s->bad = 1; break; }
            n = le16(s->in + s->pos); s->pos += 4;
            if (n > s->n - s->pos || n > s->cap - s->len) { s->bad = 1; break; }
            memcpy(s->out + s->len, s->in + s->pos, n); s->pos += n; s->len += n;
        } else if (type == 1) {
            for (i = 0; i < 288; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            build(a, len, 288); memset(len, 5, 30); build(b, len, 30); codes(s, a, b);
        } else if (type == 2) {
            int nl = (int)bits(s, 5) + 257, nd = (int)bits(s, 5) + 1, nc = (int)bits(s, 4) + 4, k = 0;
            for (i = 0; i < nc; i++) len[ORDER[i]] = (uint8_t)bits(s, 3);
            if (s->bad || nl > 286 || nd > 30 || build(a, len, 19)) { s->bad = 1; break; }
            memset(len, 0, sizeof len);
            while (k < nl + nd && !s->bad) {
                int c = code(s, a), r, v = 0;
                if (c < 16) { len[k++] = (uint8_t)c; continue; }
                if (c == 16) { if (!k) { s->bad = 1; break; } v = len[k - 1]; r = 3 + (int)bits(s, 2); } else r = c == 17 ? 3 + (int)bits(s, 3) : 11 + (int)bits(s, 7);
                if (k + r > nl + nd) { s->bad = 1; break; }
                while (r--) len[k++] = (uint8_t)v;
            }
            if (s->bad || build(a, len, nl) || build(b, len + nl, nd)) { s->bad = 1; break; }
            codes(s, a, b);
        } else s->bad = 1;
    }
    free(a); free(b); return s->bad || s->len != s->cap;
}
static uint32_t crc32(const uint8_t *p, uint32_t n)
{
    uint32_t t[256], c = 0xFFFFFFFFu, i, k;
    for (i = 0; i < 256; i++) { uint32_t v = i; for (k = 0; k < 8; k++) v = v & 1 ? v >> 1 ^ 0xEDB88320u : v >> 1; t[i] = v; }
    while (n--) c = t[(c ^ *p++) & 255] ^ c >> 8;
    return ~c;
}

/* ---- archive ---- */
static t10zip *directory(t10zip *z)
{
    uint8_t *t, h[46]; uint32_t tail = z->len < 65557 ? (uint32_t)z->len : 65557, i, at, n;
    if (tail < 22 || !(t = malloc(tail))) goto bad;
    if (get(z, z->len - tail, t, tail)) { free(t); goto bad; }
    for (i = tail - 22; le32(t + i) != 0x06054B50; i--) if (!i) { free(t); goto bad; }
    n = le16(t + i + 10); at = le32(t + i + 16); free(t);
    if (!(z->e = calloc(n + 1, sizeof *z->e))) goto bad;
    for (; n--; z->n++) {
        entry *e = &z->e[z->n]; uint32_t k;
        if (get(z, at, h, 46) || le32(h) != 0x02014B50) goto bad;
        e->flags = (int)le16(h + 8); e->method = (int)le16(h + 10); e->crc = le32(h + 16); e->packed = le32(h + 20); e->size = le32(h + 24); e->at = le32(h + 42);
        k = le16(h + 28); if (!(e->name = calloc(k + 1, 1))) goto bad;
        if (get(z, (uint64_t)at + 46, e->name, k)) { free(e->name); e->name = 0; goto bad; }
        at += 46 + k + le16(h + 30) + le16(h + 32);
    }
    return z;
bad:
    t10zip_close(z); return 0;
}
t10zip *t10zip_open(const char *path)
{
    t10zip *z = calloc(1, sizeof *z); if (!z) return 0;
    if (pl_stat(path, 0, &z->len, 0) || !(z->f = pl_open(path, "rb"))) { free(z); return 0; }
    return directory(z);
}
t10zip *t10zip_open_mem(uint8_t *data, uint32_t len)
{
    t10zip *z = calloc(1, sizeof *z); if (!z) { free(data); return 0; }
    z->mem = data; z->len = data ? len : 0; return directory(z);
}
void t10zip_close(t10zip *z)
{
    if (!z) return;
    for (int i = 0; i < z->n; i++) free(z->e[i].name);
    if (z->f) fclose(z->f);
    free(z->e); free(z->mem); free(z);
}
int t10zip_count(const t10zip *z) { return z->n; }
const char *t10zip_name(const t10zip *z, int i) { return z->e[i].name; }
uint32_t t10zip_size(const t10zip *z, int i) { return z->e[i].size; }
uint8_t *t10zip_read(t10zip *z, int i, uint32_t *len)
{
    entry *e = &z->e[i]; uint8_t h[30], *in = 0, *out = 0; uint64_t at; int bad = 1;
    *len = 0;
    if (e->flags & 1 || (e->method != 0 && e->method != 8) || e->size > MAX_ENTRY || e->packed > MAX_ENTRY) return 0;
    if (get(z, e->at, h, 30) || le32(h) != 0x04034B50) return 0;
    at = (uint64_t)e->at + 30 + le16(h + 26) + le16(h + 28);
    in = malloc((size_t)e->packed + 1); out = malloc((size_t)e->size + 1);
    if (in && out && !get(z, at, in, e->packed)) {
        if (e->method == 0) { if (e->packed == e->size) { memcpy(out, in, e->size); bad = 0; } }
        else { inf s; memset(&s, 0, sizeof s); s.in = in; s.n = e->packed; s.out = out; s.cap = e->size; bad = inflate(&s); }
        if (!bad) bad = crc32(out, e->size) != e->crc;
    }
    free(in); if (bad) { free(out); return 0; }
    *len = e->size; return out;
}
void t10zip_buf_free(void *p) { free(p); }
