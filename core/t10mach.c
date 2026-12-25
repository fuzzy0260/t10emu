/* t10mach - see t10mach.h. Register facts: NOTES.md section 3. */
#include "t10mach.h"
#include "t10bt.h"
#include "t10m4v.h"
#include "t10vc1.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define SDRAM_SIZE 0x2000000u
#define NTIMER 6
#define FRAME (T10_TPS / 60)               /* LCD refresh period in ticks */

struct region { uint32_t base, size; uint8_t *p; };

struct t10 {
    const struct fw *fw;                     /* known firmware version, or NULL: no idle skipping and no storage */
    u5cpu *cpu;
    uint8_t *sdram, itcm[0x1000], low[0x10000], sram[0x18000], dtcm[0x2000], sram2[0x10000], brom[0x2000], vmt[0xC000];
    struct region rg[8];
    uint64_t skipped;                       /* ticks added while waiting for an interrupt */
    /* register file for blocks without a model: 64 KiB per block */
    uint32_t *page[0x10000 >> 4];           /* index = (pa >> 12) & 0xFFFF compressed, see slot() */
    uint8_t *seen;
    /* interrupt controller */
    uint32_t ien, creq, sel, allmask, vctrl, lines; uint8_t prio[32]; uint32_t cnt[32];
    /* timers */
    struct { uint32_t cfg, ref; uint64_t t0; uint64_t next; } tm[NTIMER];
    uint32_t tireq, tc_en, tc_ldv, tc_cmp0, tc_cmp1, tc_irq; uint64_t tc_t0;
    uint32_t ext[5];                        /* levels driven into the GPIO pins from outside, ports A..E */
    uint16_t adc[8]; uint8_t adcq[8]; int nadc;   /* channel levels (10 bit), finished conversions */
    t10bt bt; uint32_t dll, ier, rxpos, thre; uint64_t txend;     /* UART0: divisor latch, interrupt enable, DMA write position, "transmitter empty" pending, end of transmission */
    struct { uint16_t reg[1024], ptr; uint8_t shift, addr, scl, sda, hi; int bit, nbyte, state; uint32_t lit; uint64_t turn[7]; } tp;     /* touch chip on I2C */
    struct { uint64_t edge; uint8_t pin, on, n, addr, reg[6]; } bl;          /* backlight driver */
    int64_t clock; uint32_t rtcset[7]; int rtcdirty;      /* seconds at tick 0; values being set */
    int idle;                               /* the scheduler found nothing to run */
    uint32_t dmapos; uint64_t dmanext;      /* GDMA channel 0 -> I2S: read position in the buffer, end of the current block */
    struct { uint8_t scl, sda, on, shift, byte[3]; int bit, n; uint8_t reg[256]; } wm;      /* codec on the I2C bus of port A */
    int16_t *mic; uint32_t micw, micr;      /* microphone samples waiting to be recorded: same kind of ring */
    int start_volume, started, gain_set; float gain[2];             /* t10_set_start_volume; gain t10_play has reached */
    int16_t *pcm; uint32_t pcmw, pcmr;      /* samples sent to the codec: ring of PCM_FRAMES stereo frames, counters */
    struct { t10m4v *m4v; t10vc1 *vc1; uint32_t base, tx, cmd, reply[8]; int ntx, nreply; uint64_t due; } sub;      /* second CPU: mailbox and what runs in its place */
    uint32_t watch[64]; int nwatch;
    t10_disk_fn disk; void *dud; uint32_t dsec;
    t10_trace_fn trace; void *tud;
};

static uint64_t now(const t10 *m) { return u5_icount(m->cpu) + m->skipped; }
uint64_t t10_ticks(const t10 *m) { return now(m); }

/* ---- plain register storage ---- */
static uint32_t *slot(t10 *m, uint32_t pa)
{
    uint32_t k = ((pa >> 16 & 0xF00) | (pa >> 12 & 0xFF)) & 0xFFF;     /* F0xxx.. F7xxx, 80xxx, B0xxx */
    k ^= (pa >> 28 & 8) ? 0 : 0x800;
    if (!m->page[k]) m->page[k] = calloc(1024, 4);
    return &m->page[k][(pa & 0xFFF) >> 2];
}
static uint8_t *phys(t10 *m, uint32_t pa, uint32_t n);
/* the CPU keeps decoded instructions: whatever writes to its memory from outside must say so */
static void wrote(t10 *m, const void *p, uint32_t n) { u5_ram_written(m->cpu, p, n); }
uint32_t t10_reg(t10 *m, uint32_t pa) { return *slot(m, pa); }
void t10_set_reg(t10 *m, uint32_t pa, uint32_t v) { *slot(m, pa) = v; }

/* ---- virtual MMU table: 8 region registers expand to 1 MiB sections ---- */
static void vmt_build(t10 *m)
{
    uint32_t *reg = (uint32_t *)m->vmt, *tab = (uint32_t *)(m->vmt + 0x8000);
    memset(tab, 0, 0x4000);
    for (int i = 0; i < 8; i++) {           /* later regions override earlier ones */
        uint32_t r = reg[i], log2sz = (r >> 12 & 31) + 1, n, first;
        if (!(r & 0x200) || log2sz < 20) continue;
        n = 1u << (log2sz - 20);
        first = (r >> 20) & ~(n - 1);
        for (uint32_t k = first; k < first + n && k < 4096; k++)
            tab[k] = k << 20 | (r & 0xC00) | (r & 0x1E0) | 0x12 | (r & 0xC);
    }
    u5_tlb_flush(m->cpu);
}

/* ---- interrupts ---- */
static void irq_update(t10 *m)
{
    uint32_t p = (m->lines | m->creq) & m->ien;
    u5_irq(m->cpu, p != 0 && (m->allmask & 1));
}
static void irq_line(t10 *m, int n, int level)
{
    if (level) m->lines |= 1u << n; else m->lines &= ~(1u << n);
    irq_update(m);
}
static uint32_t irq_best(t10 *m)
{
    uint32_t p = (m->lines | m->creq) & m->ien;
    for (int i = 0; i < 32; i++) { int n = m->prio[i] & 31; if (p >> n & 1) return (uint32_t)n; }
    return 0x80000000u;
}

/* ---- timers ---- */
static double tct_hz(t10 *m)
{
    uint32_t c = t10_reg(m, 0xF3000044), s = c >> 24 & 7;
    double src = s == 0 ? 192e6 : s == 1 ? 216e6 : 12e6;
    if (!(c >> 28 & 1)) return 0;
    return src / ((c & 0xFFF) + 1);
}
static double tm_ticks(t10 *m, int i)       /* CPU ticks per timer count */
{
    static const uint8_t sh[8] = {1, 2, 3, 4, 5, 10, 12, 0};
    double hz = tct_hz(m);
    return hz > 0 ? T10_TPS * (double)(1u << sh[m->tm[i].cfg >> 4 & 7]) / hz : 0;
}
static void tm_arm(t10 *m, int i)
{
    double t = tm_ticks(m, i); uint32_t ref = m->tm[i].ref & (i < 4 ? 0xFFFF : 0xFFFFF);
    m->tm[i].next = (m->tm[i].cfg & 1) && t > 0 && ref ? m->tm[i].t0 + (uint64_t)(ref * t) + 1 : UINT64_MAX;
}
static void tm_irq(t10 *m) { irq_line(m, 6, (m->tireq & 0x3F) != 0); }
/* ---- real-time clock 0xF3002000: BCD second, minute, hour, date, weekday, month, year from +0x28 ---- */
int64_t t10_clock(const t10 *m) { return m->clock + (int64_t)(now(m) / T10_TPS); }
void t10_set_clock(t10 *m, int64_t s) { m->clock = s - (int64_t)(now(m) / T10_TPS); }
static uint32_t bcd(uint32_t v) { return v % 10 | v / 10 % 10 << 4 | v / 100 % 10 << 8 | v / 1000 % 10 << 12; }
static int unbcd(uint32_t v) { return (int)((v & 15) + (v >> 4 & 15) * 10 + (v >> 8 & 15) * 100 + (v >> 12 & 15) * 1000); }
static int64_t days(int y, int mo, int d)    /* since 1970-01-01 */
{
    y -= mo <= 2;
    return 365LL * y + y / 4 - y / 100 + y / 400 + (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1 - 719468;
}
static uint32_t rtc_read(t10 *m, int i)
{
    int64_t t = t10_clock(m), d = t / 86400; int y = 1970, mo = 1; uint32_t s = (uint32_t)(t % 86400);
    if (i == 0) return bcd(s % 60);
    if (i == 1) return bcd(s / 60 % 60);
    if (i == 2) return bcd(s / 3600);
    if (i == 4) return (uint32_t)((d + 4) % 7);              /* 0 = Sunday [guess] */
    while (days(y + 1, 1, 1) <= d) y++;
    while (mo < 12 && days(y, mo + 1, 1) <= d) mo++;
    return bcd(i == 3 ? (uint32_t)(d - days(y, mo, 1) + 1) : i == 5 ? (uint32_t)mo : (uint32_t)y);
}
static void rtc_commit(t10 *m)
{
    uint32_t v[7];
    for (int i = 0; i < 7; i++) v[i] = m->rtcdirty >> i & 1 ? m->rtcset[i] : rtc_read(m, i);
    m->rtcdirty = 0;
    t10_set_clock(m, days(unbcd(v[6]), unbcd(v[5]), unbcd(v[3])) * 86400 + unbcd(v[2]) * 3600 + unbcd(v[1]) * 60 + unbcd(v[0]));
}

/* ---- touch chip: I2C slave 0x2C on port 0xF005A060, 16-bit registers, big endian ---- */
enum { TP_SCL = 1u << 20, TP_ATTN = 1u << 21, TP_SDA = 1u << 31, TP_PORT = 2, TP_BUTTONS = 0x109 };
enum { TP_IDLE, TP_RX, TP_RXACK, TP_TX, TP_TXACK };

static void tp_drive(t10 *m, uint32_t pin, int level) { if (level) m->ext[TP_PORT] |= pin; else m->ext[TP_PORT] &= ~pin; }
static void tp_load(t10 *m)                  /* next byte to send */
{
    uint16_t v = m->tp.reg[m->tp.ptr & 1023];
    m->tp.shift = (uint8_t)(m->tp.nbyte & 1 ? v : v >> 8);
    if (m->tp.nbyte & 1) { if (m->tp.ptr == TP_BUTTONS) tp_drive(m, TP_ATTN, 1); m->tp.ptr++; }
    m->tp.nbyte++; m->tp.bit = 0;
}
static uint32_t led_mask(const t10 *m) { return m->tp.reg[0x0E] & m->tp.reg[0x0E] >> 8 & m->tp.reg[0x22] & 0x7F; }
/* How the chip lights its LEDs. Registers 0x24..0x27 hold one byte per LED, low byte first: brightness in bits 0..4, effect in bits 5..7.
 * Register 0x23 holds two times in units of 12.5 ms, A in the high byte and B in the low one. The names of the effects and the unit are
 * from Sony's driver for the SO340010 (include/linux/so340010.h in their U8500 kernel). It does not say which time is which: that A is for
 * getting brighter and B for getting darker is an assumption, and so is the exact shape of the triangle. */
enum { RAMP_UP_DN = 0, RAMP_UP = 2, RAMP_DN = 4, CLIPPED_TRIANGLE = 6, SQUARE_WAVE = 7 };
static uint32_t led_byte(const t10 *m, int i) { return m->tp.reg[0x24 + i / 2] >> (i & 1 ? 8 : 0) & 0xFF; }
static uint64_t led_time(const t10 *m, int up) { return (m->tp.reg[0x23] >> (up ? 8 : 0) & 0xFF) * (uint64_t)(T10_TPS / 80); }
static uint64_t led_ramp(const t10 *m, int i, int up)            /* how long this LED takes to go all the way up or down */
{
    uint32_t fx = led_byte(m, i) >> 5;
    return fx == RAMP_UP_DN || fx == (up ? RAMP_UP : RAMP_DN) ? led_time(m, up) : 0;
}
static uint32_t led_level(const t10 *m, int i)                   /* 0..256 */
{
    uint32_t on = m->tp.lit >> i & 1, fx = led_byte(m, i) >> 5; uint64_t t = now(m) - m->tp.turn[i], a, b;
    if (on && fx >= CLIPPED_TRIANGLE) {
        a = led_time(m, 1); b = led_time(m, 0); if (!(a + b)) return 256;
        t %= a + b;
        if (fx == SQUARE_WAVE) return t < a ? 256 : 0;
        t = (t < a ? t * 512 / a : (a + b - t) * 512 / b); return t > 256 ? 256 : (uint32_t)t;
    }
    a = led_ramp(m, i, (int)on); if (t >= a) return on ? 256 : 0;
    t = t * 256 / a; return (uint32_t)(on ? t : 256 - t);
}
static void led_turn(t10 *m)                 /* note when each LED was switched; one that is still changing goes on from where it is */
{
    uint32_t v = led_mask(m), k[7], i;
    for (i = 0; i < 7; i++) k[i] = led_level(m, (int)i);
    for (i = 0; i < 7; i++) if ((v ^ m->tp.lit) >> i & 1) {
        uint32_t on = v >> i & 1; m->tp.turn[i] = now(m);
        if (led_byte(m, (int)i) >> 5 < CLIPPED_TRIANGLE) m->tp.turn[i] -= led_ramp(m, (int)i, (int)on) * (on ? k[i] : 256 - k[i]) / 256;
    }
    m->tp.lit = v;
}
static int tp_byte(t10 *m, uint8_t v)        /* received one; 1 = acknowledge */
{
    int n = m->tp.nbyte++;
    if (n == 0) { m->tp.addr = v; return v >> 1 == 0x2C; }
    if (n == 1) m->tp.ptr = (uint16_t)(v << 8);
    else if (n == 2) m->tp.ptr |= v;
    else if (n & 1) m->tp.hi = v;           /* takes effect with the low byte */
    else {
        m->tp.reg[m->tp.ptr & 1023] = (uint16_t)(m->tp.hi << 8 | v);
        if (m->trace) m->trace(m->tud, 'T', m->tp.ptr, m->tp.reg[m->tp.ptr & 1023], u5_get_reg(m->cpu, 14), now(m));
        if (m->tp.ptr == 0x0E || m->tp.ptr == 0x22) led_turn(m);
        m->tp.ptr++;
    }
    return 1;
}
static void tp_pins(t10 *m)                  /* after every change of the port's data or direction */
{
    uint32_t dat = *slot(m, 0xF005A060), dir = *slot(m, 0xF005A064), lv = dat | ~dir;      /* released lines are pulled up */
    uint8_t scl = (lv & TP_SCL) != 0, sda = (lv & TP_SDA) != 0, oscl = m->tp.scl, osda = m->tp.sda;
    m->tp.scl = scl; m->tp.sda = sda;
    if (scl && oscl && sda != osda) {        /* start or stop */
        m->tp.state = sda ? TP_IDLE : TP_RX; m->tp.bit = m->tp.nbyte = 0; m->tp.shift = 0;
        tp_drive(m, TP_SDA, 1);
    } else if (scl && !oscl) {               /* rising edge: sample */
        if (m->tp.state == TP_RX) { m->tp.shift = (uint8_t)(m->tp.shift << 1 | sda); m->tp.bit++; }
        else if (m->tp.state == TP_TXACK && m->tp.bit == 9) m->tp.bit = sda ? 11 : 10;
    } else if (!scl && oscl) {               /* falling edge: change the data line */
        switch (m->tp.state) {
        case TP_RX:
            if (m->tp.bit < 8) break;
            if (tp_byte(m, m->tp.shift)) { tp_drive(m, TP_SDA, 0); m->tp.state = TP_RXACK; } else m->tp.state = TP_IDLE;
            break;
        case TP_RXACK:
            tp_drive(m, TP_SDA, 1); m->tp.bit = 0; m->tp.shift = 0; m->tp.state = TP_RX;
            if (m->tp.nbyte == 1 && (m->tp.addr & 1)) { m->tp.nbyte = 0; m->tp.state = TP_TX; tp_load(m); tp_drive(m, TP_SDA, m->tp.shift >> 7); }
            break;
        case TP_TX:
            if (++m->tp.bit < 8) tp_drive(m, TP_SDA, m->tp.shift >> (7 - m->tp.bit) & 1);
            else { tp_drive(m, TP_SDA, 1); m->tp.bit = 9; m->tp.state = TP_TXACK; }
            break;
        case TP_TXACK:
            if (m->tp.bit == 10) { m->tp.state = TP_TX; tp_load(m); tp_drive(m, TP_SDA, m->tp.shift >> 7); } else m->tp.state = TP_IDLE;
            break;
        }
    }
}
uint32_t t10_lights(t10 *m)                 /* register 0x0E: outputs in the high byte, levels in the low byte; one LED per button */
{
    static const uint8_t button[7] = { 0x04, 0x02, 0x08, 0x10, 0x20, 0x40, 0x80 };          /* as in the firmware's tables at 0x2035A2B5 and 0x2035A2BC */
    uint32_t v = led_mask(m), on = 0;
    for (int i = 0; i < 7; i++) if (v >> i & 1) on |= button[i];
    return on;
}
int t10_light(t10 *m, uint32_t button)       /* 0..31 << 8; a ramp is even to the eye: light = level squared */
{
    static const uint8_t led[8] = { 0, 1, 0, 2, 3, 4, 5, 6 };                /* by bit number of the button */
    int b = 1; uint32_t k;
    while (b < 7 && !(button >> b & 1)) b++;
    k = led_level(m, led[b]);
    return (int)((led_byte(m, led[b]) & 31) * ((k * k + 128) >> 8));
}
/* ---- LCD backlight: AAT3151 on GPIO A26. Bursts of rising edges: 17..21 choose a register, 1..16 set it; a burst ends when the pin
 * stays high for 0.5 ms, and 0.5 ms low switches the driver off. Tables from the data sheet (AnalogicTech 3151.2007.03). ---- */
#define BL_LATCH (T10_TPS / 2000)
static void bl_settle(t10 *m)
{
    if (now(m) - m->bl.edge < BL_LATCH) return;
    if (!m->bl.pin) { m->bl.on = 0; m->bl.n = 0; m->bl.addr = 1; memset(m->bl.reg, 1, sizeof m->bl.reg); return; }
    if (m->bl.n > 16) { if (m->bl.n <= 21) m->bl.addr = m->bl.n - 16; }
    else if (m->bl.n) { if (m->bl.addr == 1) m->bl.reg[2] = m->bl.reg[3] = m->bl.n; else m->bl.reg[m->bl.addr] = m->bl.n; }
    m->bl.n = 0;
}
static void bl_pin(t10 *m)
{
    uint8_t v = (*slot(m, 0xF005A020) & *slot(m, 0xF005A024)) >> 26 & 1;
    if (v == m->bl.pin) return;
    bl_settle(m);
    m->bl.pin = v; m->bl.edge = now(m);
    if (v) { m->bl.on = 1; if (m->bl.n < 255) m->bl.n++; }
}
int t10_backlight(t10 *m)                    /* microamperes per LED */
{
    static const uint16_t ma20[17] = { 0, 20000, 17800, 15900, 14300, 12700, 11100, 10200, 8900, 7900, 7000, 6300, 5700, 5100, 4400, 4100, 0 };
    static const uint16_t low[4] = { 50, 500, 1000, 2000 };
    bl_settle(m);
    if (!m->bl.on) return 0;
    if (m->bl.reg[4] == 4) return m->bl.reg[5] > 8 ? low[(m->bl.reg[5] - 9) & 3] : 0;
    return ma20[m->bl.reg[2]] * (m->bl.reg[4] == 2 ? 6 : m->bl.reg[4] == 3 ? 3 : 4) / 4;
}
void t10_touch(t10 *m, uint32_t buttons)
{
    if (m->tp.reg[TP_BUTTONS] == (uint16_t)buttons) return;
    m->tp.reg[TP_BUTTONS] = (uint16_t)buttons;
    tp_drive(m, TP_ATTN, 0);                 /* until the player reads the state */
}

/* ---- UART0 with the Bluetooth chip; the player receives through GDMA channel 1 into a 4 KiB ring ---- */
static void bt_poll(t10 *m)
{
    uint32_t ctl = t10_reg(m, 0xF0040124), size = t10_reg(m, 0xF0040120), dst = t10_reg(m, 0xF0040110); uint8_t *ring, b;
    if (!(ctl & 1) || !size || t10_reg(m, 0xF0040100) != 0xF0055000 || !(ring = phys(m, dst, size))) return;
    while (t10bt_recv(&m->bt, &b, 1, now(m))) { ring[m->rxpos] = b; wrote(m, ring + m->rxpos, 1); m->rxpos = (m->rxpos + 1) % size; }
}
/* ---- GDMA channel 0 between a ring buffer and the I2S port: playing, or recording with source and destination swapped.
 * One interrupt per block; the position in the ring is dmapos. ---- */
#define PCM_FRAMES 65536u
static void pcm_put(t10 *m, uint32_t n)       /* the block just played */
{
    int16_t *src = (int16_t *)phys(m, *slot(m, 0xF0040000) + m->dmapos, n);
    if (!src) return;
    for (uint32_t i = 0; i < n / 4; i++, m->pcmw++) memcpy(m->pcm + (m->pcmw % PCM_FRAMES) * 2, src + i * 2, 4);
    if (m->pcmw - m->pcmr > PCM_FRAMES) m->pcmr = m->pcmw - PCM_FRAMES;       /* nobody listens: drop the oldest */
}
uint32_t t10_audio(t10 *m, int16_t *dst, uint32_t frames)
{
    uint32_t n = m->pcmw - m->pcmr; if (n > frames) n = frames;
    for (uint32_t i = 0; i < n; i++, m->pcmr++) if (dst) memcpy(dst + i * 2, m->pcm + (m->pcmr % PCM_FRAMES) * 2, 4);
    return n;
}
int t10_recording(t10 *m) { return m->dmanext && *slot(m, 0xF0040000) == 0xF0059000; }
void t10_mic(t10 *m, const int16_t *src, uint32_t frames)
{
    for (uint32_t i = 0; i < frames; i++, m->micw++) memcpy(m->mic + (m->micw % PCM_FRAMES) * 2, src + i * 2, 4);
    if (m->micw - m->micr > PCM_FRAMES) m->micr = m->micw - PCM_FRAMES;
}
static void mic_get(t10 *m, uint32_t n)       /* the block just recorded; silence if nothing was supplied */
{
    int16_t *dst = (int16_t *)phys(m, *slot(m, 0xF0040010) + m->dmapos, n);
    if (!dst) return;
    memset(dst, 0, n);
    for (uint32_t i = 0; i < n / 4 && m->micr != m->micw; i++, m->micr++) memcpy(dst + i * 2, m->mic + (m->micr % PCM_FRAMES) * 2, 4);
    wrote(m, dst, n);
}
/* PCK_DAI 0xF3000054: PLL0 * (65536 - K) / 65536 is the codec's master clock, 256 times the sample rate */
uint32_t t10_audio_hz(t10 *m)
{
    uint32_t c = *slot(m, 0xF3000054), p = *slot(m, 0xF3000004), k = 65536 - (c & 0xFFFF); double hz;
    if ((c >> 24 & 0x17) != 0x10) return 44100;      /* stopped, or from a source not seen yet */
    hz = 12e6 * ((p >> 8 & 0xFF) + 8) / ((p & 0x3F) + 2) * k / 65536 / 256;
    return hz >= 7000 && hz <= 100000 ? (uint32_t)(hz + 0.5) : 44100;
}
static uint32_t dma_block(t10 *m)            /* bytes per block */
{
    uint32_t c = *slot(m, 0xF0040024);
    return (*slot(m, 0xF0040020) & 0xFFFF) * (1u << (c >> 6 & 3)) * (1u << (c >> 4 & 3));
}
static void dma_irq(t10 *m) { irq_line(m, 23, (*slot(m, 0xF0040024) & 0xC) == 0xC); }
static void dma_arm(t10 *m, uint64_t from)
{
    uint32_t n = dma_block(m);
    int i2s = *slot(m, 0xF0040010) == 0xF0059020 || *slot(m, 0xF0040000) == 0xF0059000;
    m->dmanext = (*slot(m, 0xF0040024) & 1) && n && i2s ? from + (uint64_t)(n / 4) * T10_TPS / t10_audio_hz(m) : 0;
}
static void dma_done(t10 *m)
{
    int rec = *slot(m, 0xF0040000) == 0xF0059000;
    uint32_t *c = slot(m, 0xF0040024), wrap = (~(*slot(m, rec ? 0xF0040014 : 0xF0040004) >> 8 | 0xFF000000u) + 1) << 4;      /* mask of the ring in units of 16 bytes: buffer size */
    if (rec) mic_get(m, dma_block(m)); else pcm_put(m, dma_block(m));
    m->dmapos += dma_block(m); if (wrap && m->dmapos >= wrap) m->dmapos = 0;
    *c |= 8; if (!(*c & 2)) *c &= ~1u;       /* bit 3: finished, bit 1: go on */
    dma_irq(m); dma_arm(m, m->dmanext);
}
/* ---- second CPU (ARM946). Its program is not executed: the firmware loads an MPEG-4 or a WMV decoder into SRAM; they are
 * recognised and replaced by t10m4v and t10vc1. Commands arrive one word at a time through the mailbox at 0xF4000000, parameters and results in the
 * shared memory at 0xA0000000 (NOTES.md 2-11). ---- */
#define SUB_BASE 0x10008000u
#define WMV_BASE 0x10004000u
#define WMV_HELLO 0x100u
#define SUB_FRAME (T10_TPS / 125)            /* time per picture: 8 ms [guess] */
static uint32_t word(t10 *m, uint32_t a);
static void put(t10 *m, uint32_t a, uint32_t v, int n);
static void sub_irq(t10 *m) { irq_line(m, 8, m->sub.nreply > 0); }
static int sub_is_wmv(t10 *m) { return m->sub.base == WMV_BASE && word(m, WMV_BASE) == 0xEA000016 && word(m, WMV_BASE + 0x18) == 0xEA00099F; }
static void sub_reset(t10 *m, uint32_t start)
{
    m->sub.base = start; m->sub.ntx = m->sub.nreply = 0; m->sub.due = 0; t10m4v_reset(m->sub.m4v); t10vc1_reset(m->sub.vc1); sub_irq(m);
    if (start == WMV_BASE) { m->sub.cmd = WMV_HELLO; m->sub.due = now(m) + T10_TPS / 1000; }   /* this program reports that it is running */
}
static int sub_is_m4v(t10 *m)
{
    return word(m, SUB_BASE) == 0xEA000016 && word(m, SUB_BASE + 0x18) == 0xEA000E2E && word(m, SUB_BASE + 0x4BC) == 0xE59F1770;
}
static void sub_start(t10 *m)                /* a command is complete */
{
    if (!m->sub.ntx) return;
    m->sub.ntx = 0;
    int wmv = sub_is_wmv(m);
    if (!wmv && !sub_is_m4v(m)) return;      /* another program: no answer, the firmware gives up after a while */
    m->sub.cmd = m->sub.tx; m->sub.due = now(m) + (m->sub.cmd == (wmv ? 5u : 3u) ? SUB_FRAME : T10_TPS / 10000);
    u5_request_stop(m->cpu);
}
static void wmv_done(t10 *m)
{
    enum { ARG = 0xA0000038, STATE = ARG + 4 };
    uint32_t cmd = m->sub.cmd, hdr = word(m, ARG + 0x18); int r;
    if (cmd == WMV_HELLO) { put(m, STATE, 0x10, 2); m->sub.reply[0] = 1; m->sub.nreply = 1; }
    else if (cmd == 1) {                     /* sequence header */
        uint8_t sc[4]; int w = (int)word(m, hdr + 0xC), h = (int)word(m, hdr + 0x10);
        for (int i = 0; i < 4; i++) sc[i] = (uint8_t)(word(m, ARG + 0x10) >> 8 * i);
        r = t10vc1_start(m->sub.vc1, sc, w, h);
        if (!r) { put(m, hdr + 0xC, (uint32_t)(w + 15) & ~15u, 4); put(m, hdr + 0x10, (uint32_t)(h + 15) & ~15u, 4); }
        put(m, STATE, r ? 0xC : 0xB, 2); m->sub.reply[0] = 1; m->sub.nreply = 1;
        if (m->trace) m->trace(m->tud, 'V', cmd, (uint32_t)r, word(m, ARG + 0x10), now(m));
    } else if (cmd == 5) {                   /* one picture */
        uint32_t len = word(m, ARG + 0x20), n = word(m, hdr + 0xC) * word(m, hdr + 0x10);
        uint8_t *in = phys(m, word(m, ARG + 0x1C), len), *tab = phys(m, word(m, ARG + 0x40), T10VC1_TABLES), *cur[3];
        for (int i = 0; i < 3; i++) cur[i] = phys(m, word(m, ARG + 0x24 + i * 4), n >> (i ? 2 : 0));
        r = in && tab && cur[0] && cur[1] && cur[2] ? t10vc1_decode(m->sub.vc1, tab, in, len, cur) : -1;
        for (int i = 0; i < 3; i++) if (cur[i]) wrote(m, cur[i], n >> (i ? 2 : 0));
        put(m, STATE, r < 0 ? 0xE : 0xF, 2); if (r >= 0) put(m, ARG + 0x48, (uint32_t)r, 4);
        m->sub.reply[0] = 4; m->sub.reply[1] = r < 0 ? 0xFFFFFFFFu : 1; m->sub.nreply = 2;
        if (m->trace) m->trace(m->tud, 'V', cmd, (uint32_t)r, len, now(m));
    } else { put(m, STATE, cmd == 2 ? 0x11 : 0x13, 2); return; }
    sub_irq(m);
}
static void sub_done(t10 *m)
{
    if (sub_is_wmv(m)) { m->sub.due = 0; wmv_done(m); return; }
    if (m->sub.cmd == WMV_HELLO) { m->sub.due = now(m) + T10_TPS / 1000; return; }       /* still being copied */
    enum { IN = 0xA0000000, ARG = 0xA0000038, RES = 0xA0000074 };
    uint32_t cmd = m->sub.cmd, rep = cmd, used = 0, len = word(m, IN + 4); int w, h, prof, r;
    uint8_t *cur[3], *ref[3], *in = phys(m, word(m, IN), len);
    m->sub.due = 0;
    if (cmd == 1) t10m4v_reset(m->sub.m4v);
    else if (cmd == 2 || cmd == 3) {
        t10m4v_info(m->sub.m4v, &w, &h, &prof);
        for (int i = 0; i < 3; i++) {
            uint32_t n = cmd == 2 ? 0 : (uint32_t)(((w + 15) & ~15) * ((h + 15) & ~15)) >> (i ? 2 : 0);
            cur[i] = phys(m, word(m, ARG + 0x14 + i * 4), n); ref[i] = phys(m, word(m, ARG + 0x20 + i * 4), n);
            if (cmd == 3 && (!w || !cur[i])) in = NULL;
            if (!ref[i]) ref[i] = cur[i];    /* the first picture comes with a meaningless reference address */
        }
        r = in ? t10m4v_decode(m->sub.m4v, in, len, cmd == 2, cur, ref, &used) : M4V_END;
        t10m4v_info(m->sub.m4v, &w, &h, &prof);
        if (cmd == 3) for (int i = 0; i < 3; i++) if (cur[i]) wrote(m, cur[i], (uint32_t)(((w + 15) & ~15) * ((h + 15) & ~15)) >> (i ? 2 : 0));
        put(m, RES, r == M4V_VOL ? 0xFFFFFFFFu : r == M4V_I ? 1 : r == M4V_P ? 2 : r == M4V_SKIPPED ? 5 : 0, 4);
        put(m, RES + 4, r == M4V_VOL ? 0 : (uint32_t)r, 4); put(m, RES + 8, used, 4);
        put(m, RES + 0x10, (uint32_t)w, 4); put(m, RES + 0x14, (uint32_t)h, 4); put(m, RES + 0x44, (uint32_t)prof, 4);
        if (r == M4V_SKIPPED) for (int i = 0; i < 3; i++) memcpy(cur[i], ref[i], (size_t)(((w + 15) & ~15) * ((h + 15) & ~15)) >> (i ? 2 : 0));
        if (cmd == 2) rep = r == M4V_VOL ? 2 : 0xFFFFFFFEu; else if (r < 0) rep = 0xFFFFFFFDu;
        if (m->trace) m->trace(m->tud, 'V', cmd, (uint32_t)r, used, now(m));
    } else if (cmd != 9) return;
    put(m, 0xA0000034, rep, 4);
    m->sub.reply[0] = rep; m->sub.nreply = 1;
    sub_irq(m);
}
/* ---- 2D engine at 0xF6000000: copies a block of bytes, turned a quarter clockwise. The skips after each line are line length minus
 * block size. Only operation 3 has been seen (video, which is watched with the player on its side); others are traced as 'G'. ---- */
static void blit(t10 *m, uint32_t ctl)
{
    uint32_t w = *slot(m, 0xF6000050) & 0xFFFF, h = *slot(m, 0xF6000050) >> 16, sl = w + *slot(m, 0xF6000004), dl = h + *slot(m, 0xF6000020);
    uint8_t *s, *d;
    if (!w || !h || w > 1024 || h > 1024 || sl > 8192 || dl > 8192) return;
    s = phys(m, *slot(m, 0xF6000000), sl * (h - 1) + w); d = phys(m, *slot(m, 0xF600001C), dl * (w - 1) + h);
    if ((ctl >> 8 & 15) != 3 || !s || !d) { if (m->trace) m->trace(m->tud, 'G', ctl, *slot(m, 0xF6000000), u5_get_reg(m->cpu, 15), now(m)); return; }
    for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++) d[x * dl + h - 1 - y] = s[y * sl + x];
    wrote(m, d, dl * (w - 1) + h);
}
static void uart_irq(t10 *m) { irq_line(m, 18, m->thre && (m->ier & 2)); }
static uint64_t next_event(t10 *m)
{
    uint64_t e = m->txend ? m->txend : UINT64_MAX;
    if (m->dmanext && m->dmanext < e) e = m->dmanext;
    if (m->sub.due && m->sub.due < e) e = m->sub.due;
    for (int i = 0; i < NTIMER; i++) if (m->tm[i].next < e) e = m->tm[i].next;
    return e;
}
static void events(t10 *m)
{
    uint64_t n = now(m);
    for (int i = 0; i < NTIMER; i++) {
        while (m->tm[i].next <= n) {
            m->tireq |= 0x100u << i;
            if (m->tm[i].cfg & 8) m->tireq |= 1u << i;
            if (m->tm[i].cfg & 0x200) { m->tm[i].cfg &= ~1u; m->tm[i].next = UINT64_MAX; break; }
            m->tm[i].t0 = m->tm[i].next; tm_arm(m, i);
        }
    }
    tm_irq(m);
    if (m->txend && m->txend <= n) { m->txend = 0; m->thre = 1; uart_irq(m); }
    if (m->dmanext && m->dmanext <= n) dma_done(m);
    if (m->sub.due && m->sub.due <= n) sub_done(m);
    bt_poll(m);
}

/* ---- MMIO ---- */
static void note(t10 *m, int kind, uint32_t pa, uint32_t v)
{
    uint32_t pc = u5_get_reg(m->cpu, 15), h;
    if (!m->trace) return;
    h = (pa * 2654435761u ^ pc * 40503u ^ (uint32_t)kind * 97u) & 0xFFFFF;
    if (m->seen[h]) return;
    m->seen[h] = 1;
    m->trace(m->tud, kind, pa, v, pc, now(m));
}

static uint32_t rd32(t10 *m, uint32_t pa, int *modelled)
{
    *modelled = 1;
    if (pa >= 0xF3003000 && pa < 0xF3003060) {
        int i = (pa >> 4) & 7;
        if ((pa & 15) == 0) return m->tm[i].cfg;
        if ((pa & 15) == 8) return m->tm[i].ref;
        if ((pa & 15) == 4) { double t = tm_ticks(m, i); return (m->tm[i].cfg & 1) && t > 0 ? (uint32_t)((now(m) - m->tm[i].t0) / t) : 0; }
    }
    switch (pa) {
    case 0xF3001000: return m->ien;
    case 0xF3001004: return m->creq | m->lines;
    case 0xF3001008: return m->lines | m->creq;
    case 0xF300100C: return m->sel;
    case 0xF3001014: return (m->lines | m->creq) & m->ien;
    case 0xF3001028: return m->allmask & 1 ? (m->lines | m->creq) & m->ien : 0;
    case 0xF3001044: return m->allmask;
    case 0xF3001080: case 0xF3001088: {
        uint32_t n = irq_best(m);
        if (n < 32) { m->cnt[n]++; m->creq &= ~(1u << n); irq_update(m); }
        return pa == 0xF3001080 && n < 32 ? n << 2 : n; }
    case 0xF3001084: case 0xF300108C: return 0x80000000u;
    case 0xF3001090: return m->vctrl;
    case 0xF3003060: return m->tireq;
    case 0xF3003080: return m->tc_en;
    case 0xF3003084: return m->tc_ldv;
    case 0xF3003094: {
        double hz = (m->tc_en >> 24 & 1) ? 12e6 / ((m->tc_en & 0xFFFFFF) + 1) : 0;
        return (uint32_t)((double)(now(m) - m->tc_t0) * hz / T10_TPS) + m->tc_ldv; }
    }
    if (pa >= 0xF005A020 && pa < 0xF005A0C0 && (pa & 0x1F) == 0) {     /* pin level: latch if output, outside if input */
        uint32_t dir = *slot(m, pa + 4);
        return (*slot(m, pa) & dir) | (m->ext[(pa - 0xF005A020) >> 5] & ~dir);
    }
    if (pa == 0xF3004084) {                  /* ADCSTATUS: count << 24 | channel << 16 | value, reading pops one */
        uint32_t v = 0;
        if (m->nadc) {
            v = (uint32_t)m->nadc << 24 | (uint32_t)m->adcq[0] << 16 | m->adc[m->adcq[0]];
            memmove(m->adcq, m->adcq + 1, --m->nadc);
        }
        return v;
    }
    switch (pa) {
    case 0xF0055000: return *slot(m, 0xF005500C) & 0x80 ? m->dll : 0;
    case 0xF0055004: return *slot(m, 0xF005500C) & 0x80 ? *slot(m, pa) : m->ier;
    case 0xF0055008: { uint32_t v = m->thre && (m->ier & 2) ? 2 : 1; if (v == 2) { m->thre = 0; uart_irq(m); } return v; }   /* IIR: reading it acknowledges */
    case 0xF0055014: return m->txend ? 0 : 0x60;                       /* LSR: transmitter empty */
    case 0xF0055018: return 0x10;                                     /* MSR: CTS */
    case 0xF0056014: return 0x60;                                     /* UART1 (log on the 24-pin connector) LSR: transmitter empty */
    case 0xF3002028: case 0xF300202C: case 0xF3002030: case 0xF3002034: case 0xF3002038: case 0xF300203C: case 0xF3002040:
        return rtc_read(m, (int)(pa - 0xF3002028) >> 2);
    case 0xF4000044: return 1u | (uint32_t)m->sub.nreply << 20;       /* mailbox: room to send, words received */
    case 0xF4000020: { uint32_t v = m->sub.reply[0]; if (m->sub.nreply) { memmove(m->sub.reply, m->sub.reply + 1, 7 * 4); m->sub.nreply--; sub_irq(m); } return v; }
    case 0xF004000C: return *slot(m, 0xF0040000) + (*slot(m, 0xF0040000) == 0xF0059000 ? 0 : m->dmapos);      /* current DMA source */
    case 0xF004001C: return *slot(m, 0xF0040010) + (*slot(m, 0xF0040000) == 0xF0059000 ? m->dmapos : 0);      /* and destination */
    case 0xF004011C: return *slot(m, 0xF0040110) + m->rxpos;           /* current DMA destination */
    }
    if (pa == 0xF300600C) return 8;          /* chip check: library id written to +0, every library expects 8 back */
    if (pa == 0xF3004004) return 1u | (uint32_t)m->adc[t10_reg(m, 0xF3004000) & 7] << 1;
    if (pa == 0xF0000060) {                  /* LSTATUS: bit 15 is high while a frame is being sent */
        int busy = (*slot(m, 0xF0000000) & 1) && now(m) % FRAME < FRAME / 10 * 9;
        return (*slot(m, pa) & ~0x8000u) | (busy ? 0x8000u : 0);
    }
    *modelled = 0;
    return *slot(m, pa);
}

static void wm_pins(t10 *m);
static void wr32(t10 *m, uint32_t pa, uint32_t v)
{
    if (pa == 0xF0040024) {                  /* writing bit 3 clears it */
        uint32_t old = *slot(m, pa);
        *slot(m, pa) = (v & ~8u) | (v & 8 ? 0 : old & 8);
        dma_irq(m);
        if ((v & 1) != (old & 1)) { m->dmapos = 0; dma_arm(m, now(m)); u5_request_stop(m->cpu); }
        return;
    }
    *slot(m, pa) = v;
    if (pa >= 0xF3003000 && pa < 0xF3003060) {
        int i = (pa >> 4) & 7;
        if ((pa & 15) == 0) {
            uint32_t old = m->tm[i].cfg;
            m->tm[i].cfg = v & ~0x100u;
            if ((v & 0x100) || !(old & 1)) m->tm[i].t0 = now(m);
            tm_arm(m, i);
        } else if ((pa & 15) == 8) { m->tm[i].ref = v; tm_arm(m, i); }
        u5_request_stop(m->cpu);
        return;
    }
    if (pa >= 0xF30010A0 && pa < 0xF30010C0) { memcpy(m->prio + (pa - 0xF30010A0), &v, 4); return; }
    switch (pa) {
    case 0xF0055000: if (*slot(m, 0xF005500C) & 0x80) m->dll = v; else {
        t10bt_send(&m->bt, (uint8_t)v, now(m));
        m->thre = 0; uart_irq(m);
        m->txend = (m->txend ? m->txend : now(m)) + (m->dll ? m->dll : 1) * 128u;      /* 10 bits at 119.8 MHz / 16 / dll */
        u5_request_stop(m->cpu); } break;
    case 0xF0055004: if (!(*slot(m, 0xF005500C) & 0x80)) { if ((v & 2) && !(m->ier & 2) && !m->txend) m->thre = 1; m->ier = v; uart_irq(m); } break;
    case 0xF6000070: if (v & 1) { blit(m, v); *slot(m, pa) = v & ~0x08200001u; } break;       /* done at once */
    case 0xF4000000: m->sub.tx = v; m->sub.ntx++; break;
    case 0xF4000040: if (v & 0x20) sub_start(m); break;                       /* the sender has finished writing */
    case 0xF3005004: sub_reset(m, v); break;                                    /* where the second CPU starts: set while it is in reset */
    case 0xF0040110: case 0xF0040124: if (!(v & 1)) m->rxpos = 0; break;
    case 0xF3002028: case 0xF300202C: case 0xF3002030: case 0xF3002034: case 0xF3002038: case 0xF300203C: case 0xF3002040:
        m->rtcset[(pa - 0xF3002028) >> 2] = v; m->rtcdirty |= 1 << ((pa - 0xF3002028) >> 2); break;
    case 0xF3002000: if (!(v & 3) && m->rtcdirty) rtc_commit(m); break;       /* write access ends */
    case 0xF3001000: m->ien = v; irq_update(m); break;
    case 0xF3001004: m->creq &= ~v; irq_update(m); break;
    case 0xF300100C: m->sel = v; break;
    case 0xF3001044: m->allmask = v; irq_update(m); break;
    case 0xF3001090: m->vctrl = v; break;
    case 0xF3004000: case 0xF3004080: if (!(v & 0x10) && m->nadc < 7) m->adcq[m->nadc++] = v & 7; break;
    case 0xF3003060: m->tireq &= ~v; tm_irq(m); break;
    case 0xF3003080: m->tc_en = v; m->tc_t0 = now(m); break;
    case 0xF3003084: m->tc_ldv = v; m->tc_t0 = now(m); break;
    case 0xF3000044: for (int i = 0; i < NTIMER; i++) tm_arm(m, i); u5_request_stop(m->cpu); break;
    }
    /* GPIO set / clear / toggle aliases */
    if (pa >= 0xF005A020 && pa < 0xF005A0C0 && (pa & 0x1F) >= 8) {
        uint32_t *d = slot(m, pa & ~0x1Fu), k = pa & 0x1F;
        if (k == 0x8) *d |= v; else if (k == 0xC) *d &= ~v; else if (k == 0x10) *d ^= v;
    }
    if ((pa & ~0x1Fu) == 0xF005A060) tp_pins(m);
    if ((pa & ~0x1Fu) == 0xF005A020) { bl_pin(m); wm_pins(m); }
}

/* ---- codec: write-only I2C slave on port A (SCL bit 0, SDA bit 1), address 0x34, register and value one byte each ---- */
uint32_t t10_codec(const t10 *m, uint32_t reg) { return m->wm.reg[reg & 255]; }
int t10_volume(const t10 *m, int ch)         /* headphone gain in dB; T10_MUTE = silent. Layout as in Wolfson's WM898x [guess] */
{
    uint8_t v = m->wm.reg[ch ? 0x6F : 0x6D];
    return (v & 0x40) || !(v & 0x3F) || (m->wm.reg[0x14] & 0x40) ? T10_MUTE : (v & 0x3F) - 57;
}
uint32_t t10_play(t10 *m, int16_t *dst, uint32_t frames)
{
    uint32_t n = t10_audio(m, dst, frames), ramp = n < 128 ? n : 128;
    for (int c = 0; c < 2 && n; c++) {
        int db = t10_volume(m, c);
        float to = db == T10_MUTE ? 0.f : db >= T10_LOUDEST ? 1.f : powf(10.f, (db - T10_LOUDEST) / 20.f), from = m->gain_set ? m->gain[c] : to;
        for (uint32_t i = 0; i < n; i++)                /* short ramp: a volume step must not click */
            dst[i * 2 + c] = (int16_t)floorf(dst[i * 2 + c] * (i < ramp ? from + (to - from) * (float)(i + 1) / (float)ramp : to) + .5f);
        m->gain[c] = to;
    }
    if (n) m->gain_set = 1;
    return n;
}
static void wm_pins(t10 *m)
{
    uint32_t dat = *slot(m, 0xF005A020), dir = *slot(m, 0xF005A024), lv = dat | ~dir;
    uint8_t scl = lv & 1, sda = lv >> 1 & 1, oscl = m->wm.scl, osda = m->wm.sda;
    m->wm.scl = scl; m->wm.sda = sda;
    if (scl && oscl && sda != osda) { m->wm.on = !sda; m->wm.bit = m->wm.n = 0; return; }
    if (!scl || oscl || !m->wm.on) return;
    if (m->wm.bit < 8) { m->wm.shift = (uint8_t)(m->wm.shift << 1 | sda); m->wm.bit++; return; }
    m->wm.bit = 0;                           /* ninth clock: the byte is complete */
    if (m->wm.n < 3) m->wm.byte[m->wm.n] = m->wm.shift;
    if (++m->wm.n != 3 || m->wm.byte[0] != 0x34) return;
    m->wm.reg[m->wm.byte[1]] = m->wm.byte[2];
    if (m->trace) m->trace(m->tud, 'I', m->wm.byte[1], m->wm.byte[2], u5_get_reg(m->cpu, 15), now(m));
}

static int is_io(uint32_t pa) { return pa >= 0xF0000000u || (pa >= 0x80000000u && pa < 0x80100000u) || (pa >= 0xB0000000u && pa < 0xB0010000u); }

/* Below 0x10000000 and around the boot ROM nothing faults: the firmware frees constant strings and follows null pointers there (NOTES.md 2-7).
   What the chip really returns is unknown; 0 here, traced as 'N'. */
static int is_low(uint32_t pa) { return pa < 0x10000000u || pa >> 28 == 0xE; }

static uint32_t mmio_rd(void *ud, uint32_t pa, int size, int *fail)
{
    t10 *m = ud; uint32_t v; int known;
    if (pa >= 0xF7000000 && pa < 0xF700C000) { v = 0; memcpy(&v, m->vmt + (pa - 0xF7000000), size); return v; }
    if (is_low(pa)) { note(m, 'N', pa, 0); return 0; }
    if (!is_io(pa)) { note(m, 'X', pa, 0); *fail = 1; return 0; }
    v = rd32(m, pa & ~3u, &known);
    if (!known) note(m, 'R', pa, v);
    v >>= (pa & 3) * 8;
    return size == 4 ? v : v & ((1u << size * 8) - 1);
}
static void mmio_wr(void *ud, uint32_t pa, uint32_t v, int size, int *fail)
{
    t10 *m = ud;
    if (pa >= 0xF7000000 && pa < 0xF700C000) { memcpy(m->vmt + (pa - 0xF7000000), &v, size); if (pa < 0xF7000020) vmt_build(m); return; }
    if (is_low(pa)) { note(m, 'N', pa, v); return; }
    if (!is_io(pa)) { note(m, 'X', pa, v); *fail = 1; return; }
    note(m, 'W', pa, v);
    if (size < 4) {
        uint32_t sh = (pa & 3) * 8, mask = ((1u << size * 8) - 1) << sh;
        v = (*slot(m, pa & ~3u) & ~mask) | (v << sh & mask);
    }
    wr32(m, pa & ~3u, v);
}

/* ---- watch points: report and carry on ---- */
static int disk_hle(t10 *m, uint32_t pc);
/* Addresses that differ between firmware versions (NOTES.md 2-10).
 * idle: the scheduler's loop that spins until hisr or task changes, which only an interrupt can do.
 * nand: the NAND driver's first entry point; the others follow at fixed distances. drv, flag: its data.
 * limit: "ldrb r1,[r0,#0x72]; cmp r1,#15; movhi; strbhi", lowering the saved volume at power-on. chime: "mov r0,#12" before the start-up sound. */
static const struct fw { const char *name; uint32_t size, idle, hisr, task, nand, drv, flag, limit, chime; } FW[] = {
    {"V3.03 MSC", 3566248, 0x2028674C, 0x21165324, 0x21165300, 0x20039F00, 0x2042E648, 0x2035A481, 0x2006DC18, 0x200984D0},
    {"V3.03 MTP", 3566248, 0x20286748, 0x21165324, 0x21165300, 0x20039EF4, 0x2042E648, 0x2035A4C1, 0x2006F680, 0x20099F68},
    {"V3.06 MSC", 3566536, 0x20286864, 0x21165444, 0x21165420, 0x20039F10, 0x2042E768, 0x2035A599, 0x2006DC54, 0x200985A0},
    {"V3.06 MTP", 3566536, 0x20286864, 0x21165444, 0x21165420, 0x20039F04, 0x2042E768, 0x2035A5E1, 0x2006F6BC, 0x2009A03C},
    {"V3.07 MSC", 3566568, 0x20286888, 0x21165464, 0x21165440, 0x20039F10, 0x2042E788, 0x2035A5B9, 0x2006DC54, 0x200985B4},
    {"V3.07 MTP", 3566568, 0x20286888, 0x21165464, 0x21165440, 0x20039F04, 0x2042E788, 0x2035A601, 0x2006F6BC, 0x2009A050},
};
enum { IDLE_CODE = 0xE5920000, NAND_CODE = 0xE92D407C };
static uint32_t word(t10 *m, uint32_t a) { uint8_t *p = phys(m, a, 4); uint32_t v = 0; if (p) memcpy(&v, p, 4); return v; }
static void put(t10 *m, uint32_t a, uint32_t v, int n) { uint8_t *p = phys(m, a, n); if (p) { memcpy(p, &v, n); wrote(m, p, n); } }
enum { VOLUME = 0x72 };                       /* offset in the settings, r0 at fw.limit */
static int start_hle(t10 *m, uint32_t pc)
{
    if (pc == m->fw->chime && !m->started) { u5_set_reg(m->cpu, 0, (uint32_t)m->start_volume); u5_branch(m->cpu, pc + 4); return 1; }
    if (pc == m->fw->limit) { m->started = 1; put(m, u5_get_reg(m->cpu, 0) + VOLUME, (uint32_t)m->start_volume, 1); u5_branch(m->cpu, pc + 16); return 1; }
    return 0;
}
void t10_set_start_volume(t10 *m, int v)
{
    const struct fw *f = m->fw; int first = !m->start_volume;
    if (!f || word(m, f->limit) != 0xE5D01072 || word(m, f->limit + 4) != 0xE351000F || word(m, f->limit + 8) != 0x83A0100F
        || word(m, f->limit + 12) != 0x85C01072 || word(m, f->chime) != 0xE3A0000C) return;
    m->start_volume = v < 0 ? 0 : v > 30 ? 30 : v;
    if (first && m->start_volume) { u5_hle_add(m->cpu, f->limit); u5_hle_add(m->cpu, f->chime); }
}
static int on_watch(u5cpu *c, uint32_t pc, void *ud)
{
    t10 *m = ud;
    if (m->fw && pc == m->fw->idle) {
        if (!word(m, m->fw->hisr) && !word(m, m->fw->task)) { m->idle = 1; u5_request_stop(c); }
        return 0;
    }
    for (int i = 0; i < m->nwatch; i++)
        if (m->watch[i] == pc) { if (m->trace) m->trace(m->tud, 'H', pc, u5_get_reg(c, 0), u5_get_reg(c, 14), now(m)); break; }
    if (m->start_volume && start_hle(m, pc)) return 1;
    return m->disk && m->fw ? disk_hle(m, pc) : 0;
}
void t10_watch(t10 *m, uint32_t pc)
{
    if (m->nwatch == 64) return;
    m->watch[m->nwatch++] = pc; u5_hle_add(m->cpu, pc);
}
void t10_pin(t10 *m, int port, int bit, int level)
{
    if (level) m->ext[port] |= 1u << bit; else m->ext[port] &= ~(1u << bit);
}

/* ---- storage: the NAND driver's entry points as offsets from fw.nand (NOTES.md 2-4) ---- */
enum { NAND_INIT = 0, NAND_READ = 0xAC, NAND_WRITE = 0x1A4, NAND_HDREAD = 0x2E0, NAND_HDWRITE = 0x37C,
       NAND_IOCTL = 0x414, NAND_SERIAL = 0x818, HIDDEN_SECTORS = 0x2A20A };


static void nand_mount(t10 *m)               /* the driver's record: state, total, cylinders, heads, sectors */
{
    uint32_t d = m->fw->drv;
    put(m, d, 1, 2); put(m, d + 4, m->dsec, 4);
    put(m, d + 8, m->dsec >> 14, 2); put(m, d + 10, 256, 2); put(m, d + 12, 64, 1);
}
static uint32_t transfer(t10 *m, int drive, int write, uint32_t lba, uint32_t n, uint32_t va)
{
    uint32_t end = drive == T10_USER ? m->dsec : HIDDEN_SECTORS; uint8_t *p;
    if (lba > end || n > end - lba || n > SDRAM_SIZE / 512 || !(p = phys(m, va, n * 512))) { note(m, 'D', lba, n); return 0xFFFFFFFFu; }
    if (m->disk(m->dud, drive, write, lba, n, p)) return 0xFFFFFFFFu;
    if (!write) wrote(m, p, n * 512);
    return 0;
}
static uint32_t nand_ioctl(t10 *m, uint32_t fn, uint32_t arg)
{
    switch (fn) {
    case 0:  nand_mount(m); return 0;
    case 1:  put(m, m->fw->flag, 0, 1); put(m, arg, 256, 2); put(m, arg + 2, m->dsec >> 14, 2); put(m, arg + 4, 64, 2); put(m, arg + 6, 512, 2); return 0;
    case 2:  note(m, 'D', 0xF0000002, arg); return 0x80000011u;       /* low-level format: refused, the drive is a folder */
    case 14: put(m, arg, 64, 2); return 0;                            /* preferred transfer size in sectors */
    case 24: put(m, arg, HIDDEN_SECTORS, 4); return 0;
    case 3: case 4: case 5: case 6: case 7: case 17: case 22: case 23: return 0;
    case 15: case 16: case 20: return 1;
    }
    return 0x80000010u;
}
static int disk_hle(t10 *m, uint32_t pc)
{
    uint32_t a[4], r;
    for (int i = 0; i < 4; i++) a[i] = u5_get_reg(m->cpu, i);
    switch (pc - m->fw->nand) {
    case NAND_INIT:    nand_mount(m); r = 0; break;
    case NAND_READ:    r = transfer(m, T10_USER, 0, a[1], a[2], a[3]); break;
    case NAND_WRITE:   r = transfer(m, T10_USER, 1, a[1], a[2], a[3]); break;
    case NAND_HDREAD:  r = transfer(m, T10_HIDDEN, 0, a[0], a[1], a[2]); break;
    case NAND_HDWRITE: r = transfer(m, T10_HIDDEN, 1, a[0], a[1], a[2]); break;
    case NAND_IOCTL:   r = nand_ioctl(m, a[0], a[1]); break;
    case NAND_SERIAL:  r = 0; break;          /* serial number (buf, max): length 0 = none written at the factory */
    default: return 0;
    }
    u5_set_reg(m->cpu, 0, r);
    u5_branch(m->cpu, u5_get_reg(m->cpu, 14));
    return 1;
}
void t10_set_disk(t10 *m, t10_disk_fn fn, void *ud, uint32_t user_sectors)
{
    static const uint32_t entry[] = {NAND_INIT, NAND_READ, NAND_WRITE, NAND_HDREAD, NAND_HDWRITE, NAND_IOCTL, NAND_SERIAL};
    if (!m->disk && m->fw) for (int i = 0; i < 7; i++) u5_hle_add(m->cpu, m->fw->nand + entry[i]);
    m->disk = fn; m->dud = ud; m->dsec = user_sectors & ~0x3FFFu;
}

void t10_adc(t10 *m, int ch, int value) { m->adc[ch & 7] = (uint16_t)(value & 0x3FF); }

/* ---- life cycle ---- */
static void bt_log(void *ud, uint32_t op, uint32_t len) { t10 *m = ud; if (m->trace) m->trace(m->tud, 'B', op, len, u5_get_reg(m->cpu, 15), now(m)); }
t10 *t10_new(const uint8_t *rom, uint32_t size)
{
    t10 *m = calloc(1, sizeof *m);
    if (!m || size > SDRAM_SIZE) { free(m); return NULL; }
    m->sdram = calloc(1, SDRAM_SIZE); m->seen = calloc(1, 0x100000); m->pcm = calloc(PCM_FRAMES, 4); m->mic = calloc(PCM_FRAMES, 4); m->sub.m4v = t10m4v_new(); m->sub.vc1 = t10vc1_new(); m->cpu = u5_new();
    memcpy(m->sdram, rom, size);
    u5_set_mmio(m->cpu, mmio_rd, mmio_wr, m);
    u5_set_hle(m->cpu, on_watch, m);
    m->rg[0] = (struct region){0x00000000, sizeof m->itcm, m->itcm};
    m->rg[1] = (struct region){0x00100000, sizeof m->low, m->low};
    m->rg[2] = (struct region){0x10000000, sizeof m->sram, m->sram};
    m->rg[3] = (struct region){0xA0000000, sizeof m->dtcm, m->dtcm};
    m->rg[4] = (struct region){0xE0000000, sizeof m->brom, m->brom};
    m->rg[5] = (struct region){0xF7008000, 0x4000, m->vmt + 0x8000};
    m->rg[6] = (struct region){0x10100000, sizeof m->sram2, m->sram2};       /* audio DMA buffers; the real wiring is unknown */
    m->rg[7] = (struct region){0x002A0000, 0x10000, m->sram};       /* the same SRAM under another address: the WMV program is written to 0x2A4000 and started at 0x10004000 */
    for (int i = 0; i < 8; i++) u5_map_ram(m->cpu, m->rg[i].base, m->rg[i].size, m->rg[i].p);
    for (uint32_t a = 0x20000000; a < 0x30000000; a += SDRAM_SIZE) u5_map_ram(m->cpu, a, SDRAM_SIZE, m->sdram);  /* mirrored */
    for (int i = 0; i < NTIMER; i++) m->tm[i].next = UINT64_MAX;
    for (int i = 0; i < 32; i++) m->prio[i] = (uint8_t)i;
    for (int i = 0; i < 8; i++) m->adc[i] = 0x3FF;
    m->bl.addr = 1; memset(m->bl.reg, 1, sizeof m->bl.reg);
    m->ext[TP_PORT] = TP_SCL | TP_SDA; m->tp.scl = m->tp.sda = 1;       /* ATTN low: the chip reports its power-up */
    m->clock = days(2008, 6, 1) * 86400;
    t10bt_init(&m->bt, T10_TPS / 1000); m->bt.log = bt_log; m->bt.ud = m;
    for (int i = 0; i < (int)(sizeof FW / sizeof *FW); i++)
        if (size == FW[i].size && word(m, FW[i].idle) == IDLE_CODE && word(m, FW[i].nand) == NAND_CODE) m->fw = &FW[i];
    if (m->fw) u5_hle_add(m->cpu, m->fw->idle);
    u5_reset(m->cpu);
    u5_branch(m->cpu, 0x20000000);
    return m;
}
void t10_free(t10 *m)
{
    if (!m) return;
    for (int i = 0; i < (int)(sizeof m->page / sizeof *m->page); i++) free(m->page[i]);
    u5_free(m->cpu); free(m->sdram); free(m->seen); free(m->pcm); free(m->mic); t10m4v_free(m->sub.m4v); t10vc1_free(m->sub.vc1); free(m);
}
u5cpu *t10_cpu(t10 *m) { return m->cpu; }
const char *t10_firmware(const t10 *m) { return m->fw ? m->fw->name : NULL; }
void t10_set_trace(t10 *m, t10_trace_fn fn, void *ud) { m->trace = fn; m->tud = ud; }
uint32_t t10_irq_count(const t10 *m, int n) { return m->cnt[n & 31]; }

int t10_run(t10 *m, uint64_t ticks)
{
    uint64_t end = now(m) + ticks; int r = U5_STOP_COUNT;
    while (now(m) < end) {
        uint64_t e = next_event(m), stop = e < end ? e : end, t = now(m);
        m->idle = 0;
        if (stop > t) r = u5_run(m->cpu, stop - t);
        if (r == U5_STOP_BUSERR || r == U5_STOP_PC) return r;
        if ((r == U5_STOP_WFI || m->idle) && !((m->lines | m->creq) & m->ien)) {
            e = next_event(m); stop = e < end ? e : end; t = now(m);
            if (stop > t) m->skipped += stop - t;
        }
        r = U5_STOP_COUNT;
        events(m);
    }
    return r;
}

static uint8_t *phys(t10 *m, uint32_t pa, uint32_t n)
{
    if (pa >= 0x20000000 && pa < 0x30000000) { pa &= SDRAM_SIZE - 1; return n <= SDRAM_SIZE - pa ? m->sdram + pa : NULL; }
    for (int i = 0; i < 8; i++) if (pa >= m->rg[i].base && pa - m->rg[i].base < m->rg[i].size && n <= m->rg[i].size - (pa - m->rg[i].base)) return m->rg[i].p + (pa - m->rg[i].base);
    return NULL;
}
int t10_read(t10 *m, uint32_t pa, void *dst, uint32_t n) { uint8_t *p = phys(m, pa, n); if (!p) return -1; memcpy(dst, p, n); return 0; }
int t10_write(t10 *m, uint32_t pa, const void *src, uint32_t n) { uint8_t *p = phys(m, pa, n); if (!p) return -1; memcpy(p, src, n); wrote(m, p, n); return 0; }

/* ---- saved state ---- */
typedef struct { uint8_t *p; size_t n, cap; int loading, bad; } snap;
static void snap_io(void *ctx, void *p, size_t n)
{
    snap *s = ctx;
    if (s->bad) { if (s->loading) memset(p, 0, n); return; }
    if (s->loading) { if (n > s->cap - s->n) { s->bad = 1; memset(p, 0, n); return; } memcpy(p, s->p + s->n, n); }
    else {
        if (n > s->cap - s->n) { size_t c = s->cap * 2 + n; uint8_t *q = realloc(s->p, c); if (!q) { s->bad = 1; return; } s->p = q; s->cap = c; }
        memcpy(s->p + s->n, p, n);
    }
    s->n += n;
}
static void snap_mem(snap *s, uint8_t *p, size_t size)      /* pages of zeros are left out */
{
    for (size_t o = 0; o < size; o += 4096) {
        size_t n = size - o < 4096 ? size - o : 4096; uint8_t full = 0;
        if (!s->loading) for (size_t i = 0; i < n && !full; i++) full = p[o + i] != 0;
        snap_io(s, &full, 1);
        if (full) snap_io(s, p + o, n); else if (s->loading) memset(p + o, 0, n);
    }
}
#define SPAN(from, to) snap_io(s, (uint8_t *)m + offsetof(t10, from), offsetof(t10, to) - offsetof(t10, from))
#define ONE(x) snap_io(s, &(x), sizeof(x))
static void snap_state(t10 *m, snap *s)
{
    uint32_t id[4] = {0x53303154, 1, (uint32_t)sizeof *m, m->fw ? (uint32_t)(m->fw - FW) : 99}, was[4], sectors = m->dsec;
    memcpy(was, id, sizeof id); ONE(id); ONE(sectors);
    if (memcmp(was, id, sizeof id) || sectors != m->dsec) { s->bad = 1; return; }
    u5_state_io(m->cpu, snap_io, s, s->loading);
    snap_mem(s, m->sdram, SDRAM_SIZE);
    snap_mem(s, m->itcm, sizeof m->itcm); snap_mem(s, m->low, sizeof m->low); snap_mem(s, m->sram, sizeof m->sram); snap_mem(s, m->dtcm, sizeof m->dtcm);
    snap_mem(s, m->sram2, sizeof m->sram2); snap_mem(s, m->brom, sizeof m->brom); snap_mem(s, m->vmt, sizeof m->vmt);
    ONE(m->skipped);
    for (int i = 0; i < (int)(sizeof m->page / sizeof *m->page); i++) {
        uint8_t used = m->page[i] != NULL; ONE(used);
        if (used && !m->page[i] && !(m->page[i] = calloc(1024, 4))) { s->bad = 1; return; }
        if (used) snap_mem(s, (uint8_t *)m->page[i], 4096); else if (m->page[i]) memset(m->page[i], 0, 4096);
    }
    SPAN(ien, bt);
    { t10bt b = m->bt; b.log = 0; b.ud = 0; ONE(b); b.log = m->bt.log; b.ud = m->bt.ud; m->bt = b; }
    SPAN(dll, mic);
    ONE(m->started);
    ONE(m->sub.base); ONE(m->sub.tx); ONE(m->sub.cmd); ONE(m->sub.reply); ONE(m->sub.ntx); ONE(m->sub.nreply); ONE(m->sub.due);
    if (t10m4v_state(m->sub.m4v, snap_io, s, s->loading) || t10vc1_state(m->sub.vc1, snap_io, s, s->loading)) s->bad = 1;
}
uint8_t *t10_save(t10 *m, uint32_t *len)
{
    snap s = {0}; s.cap = SDRAM_SIZE + 0x200000; s.p = malloc(s.cap); if (!s.p) s.bad = 1;
    snap_state(m, &s); *len = 0;
    if (s.bad || s.n > 0x7FFFFFFF) { free(s.p); return NULL; }
    *len = (uint32_t)s.n; return s.p;
}
void t10_buf_free(void *p) { free(p); }
int t10_load(t10 *m, const uint8_t *data, uint32_t len)
{
    snap s = {0}; s.p = (uint8_t *)data; s.cap = len; s.loading = 1;
    snap_state(m, &s); m->pcmr = m->pcmw; m->micr = m->micw; m->idle = 0;
    return s.bad || s.n != len ? -1 : 0;
}
