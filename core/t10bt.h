/* t10bt - the Bluetooth chip (BCM2048) as seen through its UART: HCI over H4.
 * No radio: commands are answered, nobody is ever found. Unknown commands are answered with status 0. */
#ifndef T10BT_H
#define T10BT_H
#include <stdint.h>

typedef struct t10bt {
    uint8_t in[4 + 1024]; uint32_t nin;                      /* packet being received from the player */
    uint8_t out[8192]; uint32_t head, tail; uint64_t ready;  /* answers, delivered from 'ready' on */
    uint32_t delay;                                          /* answer time in ticks */
    uint8_t addr[6], scan, cod[3], name[248];
    void (*log)(void *ud, uint32_t opcode, uint32_t len); void *ud;
} t10bt;

void     t10bt_init(t10bt *b, uint32_t delay);
void     t10bt_send(t10bt *b, uint8_t byte, uint64_t now);          /* player -> chip */
uint32_t t10bt_recv(t10bt *b, uint8_t *dst, uint32_t max, uint64_t now);     /* chip -> player */
#endif
