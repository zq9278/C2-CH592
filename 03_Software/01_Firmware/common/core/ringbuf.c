#include "core/ringbuf.h"

void c2_rb_init(c2_ringbuf_t *rb, uint8_t *storage, uint16_t size_pow2) {
    rb->buf  = storage;
    rb->mask = (uint16_t)(size_pow2 - 1u);
    rb->head = 0;
    rb->tail = 0;
}

bool c2_rb_push(c2_ringbuf_t *rb, uint8_t byte) {
    uint16_t next = (uint16_t)((rb->head + 1u) & rb->mask);
    if (next == rb->tail) return false;
    rb->buf[rb->head] = byte;
    __asm__ volatile("" ::: "memory");
    rb->head = next;
    return true;
}

bool c2_rb_pop(c2_ringbuf_t *rb, uint8_t *out) {
    if (rb->tail == rb->head) return false;
    *out = rb->buf[rb->tail];
    __asm__ volatile("" ::: "memory");
    rb->tail = (uint16_t)((rb->tail + 1u) & rb->mask);
    return true;
}

uint16_t c2_rb_count(const c2_ringbuf_t *rb) {
    return (uint16_t)((rb->head - rb->tail) & rb->mask);
}

void c2_rb_clear(c2_ringbuf_t *rb) {
    rb->tail = rb->head;
}
