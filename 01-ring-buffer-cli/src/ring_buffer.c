/**
 * @file ring_buffer.c
 * @brief Lock-free SPSC byte ring buffer implementation.
 */
#include "ring_buffer.h"

#include <string.h>

/** @brief True if @p n is a non-zero power of two. */
static bool is_power_of_two(size_t n)
{
    return (n != 0u) && ((n & (n - 1u)) == 0u);
}

/** @brief Smaller of two sizes. */
static size_t min_size(size_t a, size_t b)
{
    return (a < b) ? a : b;
}

rb_status_t rb_init(ring_buffer_t *rb, uint8_t *storage, size_t size)
{
    if ((rb == NULL) || (storage == NULL) || !is_power_of_two(size)) {
        return RB_EINVAL;
    }
    rb->buf = storage;
    rb->mask = size - 1u;
    rb->head = 0u;
    rb->tail = 0u;
    return RB_OK;
}

void rb_reset(ring_buffer_t *rb)
{
    rb->head = 0u;
    rb->tail = 0u;
}

size_t rb_capacity(const ring_buffer_t *rb)
{
    return rb->mask + 1u;
}

size_t rb_count(const ring_buffer_t *rb)
{
    /* Unsigned subtraction stays correct when head has wrapped past SIZE_MAX. */
    return (size_t)(rb->head - rb->tail);
}

size_t rb_space(const ring_buffer_t *rb)
{
    return rb_capacity(rb) - rb_count(rb);
}

bool rb_is_empty(const ring_buffer_t *rb)
{
    return rb->head == rb->tail;
}

bool rb_is_full(const ring_buffer_t *rb)
{
    return rb_count(rb) == rb_capacity(rb);
}

bool rb_put(ring_buffer_t *rb, uint8_t byte)
{
    const size_t head = rb->head;

    if ((size_t)(head - rb->tail) == rb_capacity(rb)) {
        return false;
    }
    rb->buf[head & rb->mask] = byte;
    RB_BARRIER();           /* payload visible before head is published */
    rb->head = head + 1u;
    return true;
}

bool rb_get(ring_buffer_t *rb, uint8_t *out)
{
    const size_t tail = rb->tail;

    if (rb->head == tail) {
        return false;
    }
    *out = rb->buf[tail & rb->mask];
    RB_BARRIER();           /* payload consumed before slot is released */
    rb->tail = tail + 1u;
    return true;
}

bool rb_peek(const ring_buffer_t *rb, uint8_t *out)
{
    const size_t tail = rb->tail;

    if (rb->head == tail) {
        return false;
    }
    *out = rb->buf[tail & rb->mask];
    return true;
}

size_t rb_write(ring_buffer_t *rb, const uint8_t *data, size_t len)
{
    const size_t head = rb->head;
    const size_t free_bytes = rb_capacity(rb) - (size_t)(head - rb->tail);
    const size_t n = min_size(len, free_bytes);
    const size_t start = head & rb->mask;
    const size_t first = min_size(n, rb_capacity(rb) - start);

    if (n == 0u) {
        return 0u;
    }
    memcpy(&rb->buf[start], data, first);
    memcpy(&rb->buf[0], &data[first], n - first);
    RB_BARRIER();
    rb->head = head + n;
    return n;
}

size_t rb_read(ring_buffer_t *rb, uint8_t *out, size_t len)
{
    const size_t tail = rb->tail;
    const size_t used = (size_t)(rb->head - tail);
    const size_t n = min_size(len, used);
    const size_t start = tail & rb->mask;
    const size_t first = min_size(n, rb_capacity(rb) - start);

    if (n == 0u) {
        return 0u;
    }
    memcpy(out, &rb->buf[start], first);
    memcpy(&out[first], &rb->buf[0], n - first);
    RB_BARRIER();
    rb->tail = tail + n;
    return n;
}
