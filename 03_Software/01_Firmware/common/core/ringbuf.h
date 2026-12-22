#ifndef C2_RINGBUF_H
#define C2_RINGBUF_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Lock-free single-producer / single-consumer byte ring buffer (power-of-2 size) */
typedef struct {
    uint8_t          *buf;
    uint16_t          mask;
    volatile uint16_t head;
    volatile uint16_t tail;
} c2_ringbuf_t;

void     c2_rb_init(c2_ringbuf_t *rb, uint8_t *storage, uint16_t size_pow2);
bool     c2_rb_push(c2_ringbuf_t *rb, uint8_t byte);
bool     c2_rb_pop(c2_ringbuf_t *rb, uint8_t *out);
uint16_t c2_rb_count(const c2_ringbuf_t *rb);
void     c2_rb_clear(c2_ringbuf_t *rb);

#ifdef __cplusplus
}
#endif

#endif /* C2_RINGBUF_H */
