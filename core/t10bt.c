/* t10bt - see t10bt.h. Packet formats: Bluetooth Core specification 2.0, volume 4 part A (H4) and volume 2 part E (HCI). */
#include "t10bt.h"
#include <string.h>

#define OP(ogf, ocf) ((ogf) << 10 | (ocf))

void t10bt_init(t10bt *b, uint32_t delay)
{
    static const uint8_t addr[6] = {0x01, 0x00, 0x10, 0x7E, 0x16, 0x00};     /* low byte first; made up */
    memset(b, 0, sizeof *b); b->delay = delay; memcpy(b->addr, addr, 6);
}
static void push(t10bt *b, const uint8_t *p, uint32_t n, uint64_t now)
{
    if (b->head == b->tail) { b->head = b->tail = 0; b->ready = now + b->delay; }
    if (n > sizeof b->out - b->tail) return;
    memcpy(b->out + b->tail, p, n); b->tail += n;
}
uint32_t t10bt_recv(t10bt *b, uint8_t *dst, uint32_t max, uint64_t now)
{
    uint32_t n = b->tail - b->head;
    if (!n || now < b->ready) return 0;
    if (n > max) n = max;
    memcpy(dst, b->out + b->head, n); b->head += n;
    return n;
}
static void event(t10bt *b, int code, const uint8_t *p, uint32_t n, uint64_t now)
{
    uint8_t e[3 + 255] = {4};
    e[1] = (uint8_t)code; e[2] = (uint8_t)n; memcpy(e + 3, p, n); push(b, e, n + 3, now);
}
static void complete(t10bt *b, uint32_t op, const uint8_t *ret, uint32_t n, uint64_t now)     /* ret[0] = status */
{
    uint8_t p[255] = {1, (uint8_t)op, (uint8_t)(op >> 8)};
    memcpy(p + 3, ret, n); event(b, 0x0E, p, n + 3, now);
}
static void started(t10bt *b, uint32_t op, int status, uint64_t now)
{
    uint8_t p[4] = {(uint8_t)status, 1, (uint8_t)op, (uint8_t)(op >> 8)};
    event(b, 0x0F, p, 4, now);
}
static void command(t10bt *b, uint64_t now)
{
    uint32_t op = b->in[1] | (uint32_t)b->in[2] << 8, len = b->in[3];
    const uint8_t *a = b->in + 4; uint8_t r[252] = {0}, done = 0;
    if (b->log) b->log(b->ud, op, len);
    switch (op) {
    case OP(1, 0x01): started(b, op, 0, now); event(b, 0x01, &done, 1, now); return;       /* inquiry: nobody there */
    case OP(1, 0x02): case OP(1, 0x04): complete(b, op, r, 1, now); return;
    case OP(3, 0x13): if (len <= 248) memcpy(b->name, a, len); break;
    case OP(3, 0x14): memcpy(r + 1, b->name, 248); complete(b, op, r, 249, now); return;
    case OP(3, 0x1A): b->scan = a[0]; break;
    case OP(3, 0x19): r[1] = b->scan; complete(b, op, r, 2, now); return;
    case OP(3, 0x24): memcpy(b->cod, a, 3); break;
    case OP(3, 0x23): memcpy(r + 1, b->cod, 3); complete(b, op, r, 4, now); return;
    case OP(4, 0x01): r[1] = 3; r[4] = 3; r[5] = 15; complete(b, op, r, 9, now); return;    /* version 2.0, Broadcom */
    case OP(4, 0x02): memset(r + 1, 0xFF, 64); complete(b, op, r, 65, now); return;
    case OP(4, 0x03): memcpy(r + 1, "\xFF\xFF\x8F\xFE\x9B\xF9\x00\x80", 8); complete(b, op, r, 9, now); return;
    case OP(4, 0x05): r[1] = 0xFD; r[2] = 3; r[3] = 64; r[4] = 8; complete(b, op, r, 8, now); return;    /* ACL 1021 x 8, SCO 64 x 0 */
    case OP(4, 0x09): memcpy(r + 1, b->addr, 6); complete(b, op, r, 7, now); return;
    case 0xFC01: if (len == 6) memcpy(b->addr, a, 6); break;                 /* Broadcom: write BD_ADDR */
    }
    if (op >> 10 == 1 || op >> 10 == 2) { started(b, op, 0x02, now); return; }          /* links: no such connection */
    complete(b, op, r, 1, now);
}
void t10bt_send(t10bt *b, uint8_t v, uint64_t now)
{
    uint32_t need, n;
    if (!b->nin && (v < 1 || v > 3)) return;                 /* not a packet start (wake-up byte) */
    b->in[b->nin++] = v; n = b->nin;
    switch (b->in[0]) {
    case 1: need = n < 4 ? 4 : 4u + b->in[3]; break;
    case 2: need = n < 5 ? 5 : 5u + (b->in[3] | (uint32_t)b->in[4] << 8); break;
    default: need = n < 4 ? 4 : 4u + b->in[3];
    }
    if (need > sizeof b->in) { b->nin = 0; return; }
    if (n < need) return;
    if (b->in[0] == 1) command(b, now);
    b->nin = 0;
}
