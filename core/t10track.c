/* t10track - see t10track.h. Addresses of V3.06, in its two builds; V3.03 and V3.07 have the same variables, moved by a fixed distance (NOTES.md 2-12). */
#include "t10track.h"
#include <string.h>

/* Names are UTF-16LE, 256 characters each. */
static const struct vars { uint32_t title, artist, album, file, kbps, elapsed, total, state, index, count; }
    MSC = {0x203AD751, 0x203AD951, 0x203ADB51, 0x20BD3335, 0x203B1048, 0x203B104C, 0x2052B210, 0x2095618B, 0x209561E4, 0x209561E8},
    MTP = {0x208AFB79, 0x208AFD79, 0x20BDDD8D, 0x20BDD33D, 0x203B1048, 0x203B104C, 0x20535218, 0x20960193, 0x209601EC, 0x209601F0};
static const struct { const char *version; int32_t move; } MOVE[] = { {"V3.03", -0x120}, {"V3.06", 0}, {"V3.07", 0x20} };

static uint32_t word(t10 *m, uint32_t a) { uint8_t b[4] = {0}; t10_read(m, a, b, 4); return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }

static void text(t10 *m, uint32_t a, char *out)                 /* 255 UTF-16 units become at most 765 bytes */
{
    uint8_t b[512] = {0}; char *p = out;
    t10_read(m, a, b, sizeof b);
    for (int i = 0; i < 510; i += 2) {
        uint32_t c = b[i] | b[i + 1] << 8, d = b[i + 2] | b[i + 3] << 8;
        if (!c) break;
        if (c >= 0xD800 && c < 0xDC00 && d >= 0xDC00 && d < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00); i += 2; }
        else if (c >= 0xD800 && c < 0xE000) c = 0xFFFD;
        if (c < 0x80) *p++ = (char)c;
        else if (c < 0x800) { *p++ = (char)(0xC0 | c >> 6); *p++ = (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { *p++ = (char)(0xE0 | c >> 12); *p++ = (char)(0x80 | (c >> 6 & 63)); *p++ = (char)(0x80 | (c & 63)); }
        else { *p++ = (char)(0xF0 | c >> 18); *p++ = (char)(0x80 | (c >> 12 & 63)); *p++ = (char)(0x80 | (c >> 6 & 63)); *p++ = (char)(0x80 | (c & 63)); }
    }
    *p = 0;
}

int t10_track(t10 *m, t10track *t)
{
    const char *fw = t10_firmware(m); int32_t d = 0; uint8_t s = 0; int known = 0; const struct vars *v = fw && strstr(fw, "MTP") ? &MTP : &MSC;
    memset(t, 0, sizeof *t);
    for (int i = 0; fw && i < (int)(sizeof MOVE / sizeof *MOVE); i++) if (!strncmp(fw, MOVE[i].version, 5)) { d = MOVE[i].move; known = 1; }
    if (!known || t10_read(m, v->state + d, &s, 1) || !s || t10_screen(m) == T10_SCREEN_GOODBYE) return 0;       /* the goodbye picture is a film too, "prg" */
    t->state = s;
    t->elapsed_ms = word(m, v->elapsed + d); t->total_ms = word(m, v->total + d);
    t->index = word(m, v->index + d); t->count = word(m, v->count + d);
    t->rate = t10_audio_hz(m);
    t->kbps = word(m, v->kbps + d); if (t->kbps > 5000) t->kbps = (t->kbps + 500) / 1000;           /* AAC: bits per second */
    text(m, v->title + d, t->title); text(m, v->artist + d, t->artist); text(m, v->album + d, t->album); text(m, v->file + d, t->file);
    return 1;
}

int t10_screen(t10 *m)
{
    static const struct { const char *version; uint32_t msc, mtp; } AT[] = { {"V3.03", 0x203378CC, 0x2033790C}, {"V3.06", 0x203379E4, 0x20337A2C}, {"V3.07", 0x20337A04, 0x20337A4C} };
    const char *fw = t10_firmware(m);
    for (int i = 0; fw && i < (int)(sizeof AT / sizeof *AT); i++) if (!strncmp(fw, AT[i].version, 5)) return (int)word(m, strstr(fw, "MTP") ? AT[i].mtp : AT[i].msc);
    return -1;
}
