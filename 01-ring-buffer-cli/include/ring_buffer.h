/**
 * @file ring_buffer.h
 * @brief Lock-free single-producer/single-consumer byte ring buffer for MCUs.
 *
 * Designed for the classic embedded pattern where a UART RX interrupt
 * (producer) pushes bytes and the main loop (consumer) drains them, or the
 * reverse for TX.
 *
 * Design choices:
 * - Caller-owned storage: no heap, the buffer can live in a static array or a
 *   specific RAM section (e.g. DMA-capable memory).
 * - Capacity must be a power of two, so wrapping is a single AND with a mask
 *   instead of a division or a branch.
 * - Head and tail are free-running counters that are never wrapped. The fill
 *   level is simply (head - tail), which works across unsigned overflow and
 *   lets the buffer use every slot (no "one slot wasted" rule to tell full
 *   from empty).
 * - Only the producer writes @c head and only the consumer writes @c tail, so
 *   one ISR and one thread can share the buffer without disabling interrupts,
 *   provided index loads/stores are atomic on the target (true for aligned
 *   32-bit words on Cortex-M, RISC-V and Xtensa).
 *
 * Portability: plain C99, no OS or HAL dependency. Define RB_BARRIER() before
 * including this header to use a hardware barrier (e.g. __DMB() on
 * multi-core or DMA-coherent systems). The default is a compiler barrier,
 * which is sufficient on single-core MCUs.
 */
#ifndef RING_BUFFER_H
#define RING_BUFFER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Memory barrier used between data access and index publication.
 *
 * Ensures the payload byte is written before the producer publishes the new
 * head (and read before the consumer publishes the new tail).
 */
#ifndef RB_BARRIER
#if defined(__GNUC__) || defined(__clang__)
#define RB_BARRIER() __asm__ volatile("" ::: "memory")
#else
#define RB_BARRIER() ((void)0)
#endif
#endif

/** @brief Status codes returned by ring buffer functions. */
typedef enum {
    RB_OK = 0,      /**< Operation succeeded. */
    RB_EINVAL = -1  /**< Invalid argument (NULL pointer or bad size). */
} rb_status_t;

/**
 * @brief Ring buffer control block.
 *
 * Treat the fields as private; use the API below. The struct is public only
 * so instances can be statically allocated without malloc.
 */
typedef struct {
    uint8_t *buf;           /**< Caller-provided storage. */
    size_t mask;            /**< Capacity - 1 (capacity is a power of two). */
    volatile size_t head;   /**< Total bytes ever written (producer-owned). */
    volatile size_t tail;   /**< Total bytes ever read (consumer-owned). */
} ring_buffer_t;

/**
 * @brief Initialise a ring buffer over caller-provided storage.
 *
 * @param rb       Control block to initialise.
 * @param storage  Backing array, at least @p size bytes, must outlive @p rb.
 * @param size     Capacity in bytes; must be a non-zero power of two.
 * @return RB_OK on success, RB_EINVAL if an argument is invalid.
 */
rb_status_t rb_init(ring_buffer_t *rb, uint8_t *storage, size_t size);

/**
 * @brief Discard all content. Not safe while producer/consumer are active.
 * @param rb Ring buffer.
 */
void rb_reset(ring_buffer_t *rb);

/**
 * @brief Total capacity in bytes.
 * @param rb Ring buffer.
 * @return Number of bytes the buffer can hold.
 */
size_t rb_capacity(const ring_buffer_t *rb);

/**
 * @brief Number of bytes currently stored.
 * @param rb Ring buffer.
 * @return Bytes available to read.
 */
size_t rb_count(const ring_buffer_t *rb);

/**
 * @brief Number of free bytes.
 * @param rb Ring buffer.
 * @return Bytes that can be written before the buffer is full.
 */
size_t rb_space(const ring_buffer_t *rb);

/**
 * @brief Check whether the buffer holds no data.
 * @param rb Ring buffer.
 * @return true if empty.
 */
bool rb_is_empty(const ring_buffer_t *rb);

/**
 * @brief Check whether the buffer has no free space.
 * @param rb Ring buffer.
 * @return true if full.
 */
bool rb_is_full(const ring_buffer_t *rb);

/**
 * @brief Push one byte (producer side, ISR-safe).
 * @param rb   Ring buffer.
 * @param byte Byte to store.
 * @return true if stored, false if the buffer was full (byte dropped).
 */
bool rb_put(ring_buffer_t *rb, uint8_t byte);

/**
 * @brief Pop one byte (consumer side, ISR-safe).
 * @param rb  Ring buffer.
 * @param out Destination for the byte.
 * @return true if a byte was read, false if the buffer was empty.
 */
bool rb_get(ring_buffer_t *rb, uint8_t *out);

/**
 * @brief Read the oldest byte without removing it (consumer side).
 * @param rb  Ring buffer.
 * @param out Destination for the byte.
 * @return true if a byte was available, false if empty.
 */
bool rb_peek(const ring_buffer_t *rb, uint8_t *out);

/**
 * @brief Write up to @p len bytes (producer side).
 *
 * Copies as many bytes as fit and publishes them with a single head update,
 * so the consumer never observes a partially written block.
 *
 * @param rb   Ring buffer.
 * @param data Source bytes.
 * @param len  Number of bytes requested.
 * @return Number of bytes actually written (may be less than @p len).
 */
size_t rb_write(ring_buffer_t *rb, const uint8_t *data, size_t len);

/**
 * @brief Read up to @p len bytes (consumer side).
 * @param rb  Ring buffer.
 * @param out Destination buffer.
 * @param len Maximum number of bytes to read.
 * @return Number of bytes actually read (may be less than @p len).
 */
size_t rb_read(ring_buffer_t *rb, uint8_t *out, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* RING_BUFFER_H */
