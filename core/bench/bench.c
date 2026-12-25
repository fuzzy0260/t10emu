/* Replay a recorded case (made by make_cases.py) and print how fast it ran and a hash of everything the machine produced:
 * sound, registers, memory and time. A change that only makes the core faster must not change a hash.
 *   bench [-n repeats] case...                Cases hold firmware code: never commit them. */
#ifdef _MSC_VER
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "t10mach.h"
#ifdef _WIN32
#include <windows.h>
static double cpu_s(void) { FILETIME a, b, k, u; GetThreadTimes(GetCurrentThread(), &a, &b, &k, &u); return (((uint64_t)u.dwHighDateTime << 32 | u.dwLowDateTime) + ((uint64_t)k.dwHighDateTime << 32 | k.dwLowDateTime)) * 1e-7; }
#else
static double cpu_s(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
#endif

typedef struct { const uint8_t *p, *end; int bad; } disk;
static uint32_t u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t H;
static void mix(const void *d, size_t n) { const uint8_t *p = d; uint64_t v; for (; n >= 8; n -= 8, p += 8) { memcpy(&v, p, 8); H = (H ^ v) * 0x100000001B3ULL; H ^= H >> 29; } while (n--) H = (H ^ *p++) * 0x100000001B3ULL; }
static int request(void *ud, int drive, int write, uint32_t lba, uint32_t n, uint8_t *b)       /* the same requests in the same order as recorded */
{
    disk *d = ud; uint32_t len = write ? 0 : n * 512;
    if (d->end - d->p < 16 || u32(d->p) != (uint32_t)(drive | write << 1) || u32(d->p + 4) != lba || u32(d->p + 8) != n) { d->bad = 1; return -1; }
    if (write) mix(b, n * 512); else memcpy(b, d->p + 16, len);
    d->p += 16 + len; return 0;
}
int main(int argc, char **argv)
{
    int reps = 1, bad = 0;
    for (int a = 1; a < argc; a++) {
        if (!strcmp(argv[a], "-n") && a + 1 < argc) { reps = atoi(argv[++a]); continue; }
        FILE *f = fopen(argv[a], "rb"); long len; uint8_t *c; double best = 1e9; uint64_t first = 0; const char *name = strrchr(argv[a], '/'); uint32_t h[6];
        if (!f) { printf("%s: cannot open\n", argv[a]); return 1; }
        fseek(f, 0, SEEK_END); len = ftell(f); rewind(f); c = malloc(len); if (fread(c, 1, len, f) != (size_t)len) return 1; fclose(f);
        memcpy(h, c + 8, 24);            /* rom, snapshot, events, disk (bytes), sectors, milliseconds */
        for (int r = 0; r < reps; r++) {
            const uint8_t *rom = c + 32, *snap = rom + h[0], *ev = snap + h[1], *evend = ev + h[2]; disk d = { evend, evend + h[3], 0 };
            static int16_t pcm[65536 * 2]; uint64_t t = 0, end = (uint64_t)h[5] * (T10_TPS / 1000), busy = 0; int why = 0; uint8_t *mem = malloc(0x2000000);
            t10 *m = t10_new(rom, h[0]); t10_set_disk(m, request, &d, h[4]); H = 0xCBF29CE484222325ULL;
            if (h[1] && t10_load(m, snap, h[1])) { printf("%s: old snapshot\n", argv[a]); return 1; }
            busy = u5_icount(t10_cpu(m)); double t0 = cpu_s();
            while (t < end && !why) {
                for (; ev < evend && u32(ev) * (uint64_t)(T10_TPS / 1000) <= t; ev += 16) { if (u32(ev + 4) == 9) t10_touch(m, u32(ev + 8)); else t10_pin(m, u32(ev + 4), u32(ev + 8), u32(ev + 12)); }
                why = t10_run(m, T10_TPS / 50); t += T10_TPS / 50;
                uint32_t n = t10_audio(m, pcm, 65536); mix(pcm, n * 4);
            }
            double s = cpu_s() - t0; if (s < best) best = s;
            busy = u5_icount(t10_cpu(m)) - busy;
            for (int i = 0; i < 16; i++) { uint32_t v = u5_get_reg(t10_cpu(m), i); mix(&v, 4); }
            { uint64_t v[2] = { t10_ticks(m), busy }; mix(v, 16); } { uint32_t v = u5_get_cpsr(t10_cpu(m)); mix(&v, 4); }
            t10_read(m, 0x20000000, mem, 0x2000000); mix(mem, 0x2000000); free(mem);
            if (d.bad || why) { printf("%s: stopped (%d), disk %s\n", argv[a], why, d.bad ? "differs" : "ok"); bad = 1; }
            if (r == 0) first = H; else if (H != first) { printf("%s: not repeatable\n", argv[a]); bad = 1; }
            t10_free(m);
            if (r == reps - 1) printf("%-12s %016llx %8.1f MIPS  load %5.1f%%  (%.0f%% busy, %.2fs)\n", name ? name + 1 : argv[a], (unsigned long long)first, busy / best / 1e6, best / (end / (double)T10_TPS) * 100, busy * 100.0 / end, best);
        }
        free(c); fflush(stdout);
    }
    return bad;
}
