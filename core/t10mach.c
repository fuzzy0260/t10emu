/* t10mach - see t10mach.h. Register facts: NOTES.md section 3. */
#include "t10mach.h"
#include "t10bt.h"
#include <stdlib.h>
#include <string.h>

#define SDRAM_SIZE 0x2000000u
#define NTIMER 6
#define FRAME (T10_TPS / 60)               /* LCD refresh period in ticks */

struct region { uint32_t base, size; uint8_t *p; };

struct t10 {
    u5cpu *cpu;
    uint8_t *sdram, itcm[0x1000], low[0x10000], sram[0x18000], dtcm[0x2000], brom[0x2000], vmt[0xC000];
    struct region rg[6];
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
/* ---- UART0 with the Bluetooth chip; the player receives through GDMA channel 1 into a 4 KiB ring ---- */
static void bt_poll(t10 *m)
{
    uint32_t ctl = t10_reg(m, 0xF0040124), size = t10_reg(m, 0xF0040120), dst = t10_reg(m, 0xF0040110); uint8_t *ring, b;
    if (!(ctl & 1) || !size || t10_reg(m, 0xF0040100) != 0xF0055000 || !(ring = phys(m, dst, size))) return;
    while (t10bt_recv(&m->bt, &b, 1, now(m))) { ring[m->rxpos] = b; m->rxpos = (m->rxpos + 1) % size; }
}
static void uart_irq(t10 *m) { irq_line(m, 18, m->thre && (m->ier & 2)); }
static uint64_t next_event(t10 *m)
{
    uint64_t e = m->txend ? m->txend : UINT64_MAX;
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

static void wr32(t10 *m, uint32_t pa, uint32_t v)
{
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
    case 0xF0040110: case 0xF0040124: if (!(v & 1)) m->rxpos = 0; break;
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
}

static int is_io(uint32_t pa) { return pa >= 0xF0000000u || (pa >= 0x80000000u && pa < 0x80100000u) || (pa >= 0xB0000000u && pa < 0xB0010000u); }

static uint32_t mmio_rd(void *ud, uint32_t pa, int size, int *fail)
{
    t10 *m = ud; uint32_t v; int known;
    if (pa >= 0xF7000000 && pa < 0xF700C000) { v = 0; memcpy(&v, m->vmt + (pa - 0xF7000000), size); return v; }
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
static int on_watch(u5cpu *c, uint32_t pc, void *ud)
{
    t10 *m = ud;
    for (int i = 0; i < m->nwatch; i++)
        if (m->watch[i] == pc) { if (m->trace) m->trace(m->tud, 'H', pc, u5_get_reg(c, 0), u5_get_reg(c, 14), now(m)); break; }
    return m->disk ? disk_hle(m, pc) : 0;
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

/* ---- storage: NAND driver entry points of firmware V3.06 (NOTES.md 2-4) ---- */
enum { NAND_INIT = 0x20039F10, NAND_READ = 0x20039FBC, NAND_WRITE = 0x2003A0B4, NAND_HDREAD = 0x2003A1F0, NAND_HDWRITE = 0x2003A28C,
       NAND_IOCTL = 0x2003A324, NAND_SERIAL = 0x2003A728, NAND_DRV = 0x2042E768, HIDDEN_SECTORS = 0x2A20A };

static void put(t10 *m, uint32_t a, uint32_t v, int n) { uint8_t *p = phys(m, a, n); if (p) memcpy(p, &v, n); }

static void nand_mount(t10 *m)               /* the driver's record: state, total, cylinders, heads, sectors */
{
    put(m, NAND_DRV, 1, 2); put(m, NAND_DRV + 4, m->dsec, 4);
    put(m, NAND_DRV + 8, m->dsec >> 14, 2); put(m, NAND_DRV + 10, 256, 2); put(m, NAND_DRV + 12, 64, 1);
}
static uint32_t transfer(t10 *m, int drive, int write, uint32_t lba, uint32_t n, uint32_t va)
{
    uint32_t end = drive == T10_USER ? m->dsec : HIDDEN_SECTORS; uint8_t *p;
    if (lba > end || n > end - lba || n > SDRAM_SIZE / 512 || !(p = phys(m, va, n * 512))) { note(m, 'D', lba, n); return 0xFFFFFFFFu; }
    return m->disk(m->dud, drive, write, lba, n, p) ? 0xFFFFFFFFu : 0;
}
static uint32_t nand_ioctl(t10 *m, uint32_t fn, uint32_t arg)
{
    switch (fn) {
    case 0:  nand_mount(m); return 0;
    case 1:  put(m, 0x2035A599, 0, 1); put(m, arg, 256, 2); put(m, arg + 2, m->dsec >> 14, 2); put(m, arg + 4, 64, 2); put(m, arg + 6, 512, 2); return 0;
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
    switch (pc) {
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
    if (!m->disk) for (int i = 0; i < 7; i++) u5_hle_add(m->cpu, entry[i]);
    m->disk = fn; m->dud = ud; m->dsec = user_sectors & ~0x3FFFu;
}

void t10_adc(t10 *m, int ch, int value) { m->adc[ch & 7] = (uint16_t)(value & 0x3FF); }

/* ---- life cycle ---- */
static void bt_log(void *ud, uint32_t op, uint32_t len) { t10 *m = ud; if (m->trace) m->trace(m->tud, 'B', op, len, u5_get_reg(m->cpu, 15), now(m)); }
t10 *t10_new(const uint8_t *rom, uint32_t size)
{
    t10 *m = calloc(1, sizeof *m);
    if (!m || size > SDRAM_SIZE) { free(m); return NULL; }
    m->sdram = calloc(1, SDRAM_SIZE); m->seen = calloc(1, 0x100000); m->cpu = u5_new();
    memcpy(m->sdram, rom, size);
    u5_set_mmio(m->cpu, mmio_rd, mmio_wr, m);
    u5_set_hle(m->cpu, on_watch, m);
    m->rg[0] = (struct region){0x00000000, sizeof m->itcm, m->itcm};
    m->rg[1] = (struct region){0x00100000, sizeof m->low, m->low};
    m->rg[2] = (struct region){0x10000000, sizeof m->sram, m->sram};
    m->rg[3] = (struct region){0xA0000000, sizeof m->dtcm, m->dtcm};
    m->rg[4] = (struct region){0xE0000000, sizeof m->brom, m->brom};
    m->rg[5] = (struct region){0xF7008000, 0x4000, m->vmt + 0x8000};
    for (int i = 0; i < 6; i++) u5_map_ram(m->cpu, m->rg[i].base, m->rg[i].size, m->rg[i].p);
    for (uint32_t a = 0x20000000; a < 0x30000000; a += SDRAM_SIZE) u5_map_ram(m->cpu, a, SDRAM_SIZE, m->sdram);  /* mirrored */
    for (int i = 0; i < NTIMER; i++) m->tm[i].next = UINT64_MAX;
    for (int i = 0; i < 32; i++) m->prio[i] = (uint8_t)i;
    for (int i = 0; i < 8; i++) m->adc[i] = 0x3FF;
    t10bt_init(&m->bt, T10_TPS / 1000); m->bt.log = bt_log; m->bt.ud = m;
    u5_reset(m->cpu);
    u5_branch(m->cpu, 0x20000000);
    return m;
}
void t10_free(t10 *m)
{
    if (!m) return;
    for (int i = 0; i < (int)(sizeof m->page / sizeof *m->page); i++) free(m->page[i]);
    u5_free(m->cpu); free(m->sdram); free(m->seen); free(m);
}
u5cpu *t10_cpu(t10 *m) { return m->cpu; }
void t10_set_trace(t10 *m, t10_trace_fn fn, void *ud) { m->trace = fn; m->tud = ud; }
uint32_t t10_irq_count(const t10 *m, int n) { return m->cnt[n & 31]; }

int t10_run(t10 *m, uint64_t ticks)
{
    uint64_t end = now(m) + ticks; int r = U5_STOP_COUNT;
    while (now(m) < end) {
        uint64_t e = next_event(m), stop = e < end ? e : end, t = now(m);
        if (stop > t) r = u5_run(m->cpu, stop - t);
        if (r == U5_STOP_BUSERR || r == U5_STOP_PC) return r;
        if (r == U5_STOP_WFI && !((m->lines | m->creq) & m->ien)) {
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
    for (int i = 0; i < 6; i++) if (pa >= m->rg[i].base && pa - m->rg[i].base < m->rg[i].size && n <= m->rg[i].size - (pa - m->rg[i].base)) return m->rg[i].p + (pa - m->rg[i].base);
    return NULL;
}
int t10_read(t10 *m, uint32_t pa, void *dst, uint32_t n) { uint8_t *p = phys(m, pa, n); if (!p) return -1; memcpy(dst, p, n); return 0; }
int t10_write(t10 *m, uint32_t pa, const void *src, uint32_t n) { uint8_t *p = phys(m, pa, n); if (!p) return -1; memcpy(p, src, n); return 0; }
