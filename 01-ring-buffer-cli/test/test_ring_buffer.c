/**
 * @file test_ring_buffer.c
 * @brief Unit tests for the SPSC ring buffer.
 */
#include "ring_buffer.h"
#include "test_harness.h"

#include <stdint.h>
#include <string.h>

#define CAP 16u

static uint8_t storage[CAP];
static ring_buffer_t rb;

static void setup(void)
{
    memset(storage, 0, sizeof(storage));
    (void)rb_init(&rb, storage, CAP);
}

static void test_init_rejects_invalid_arguments(void)
{
    uint8_t buf[12];

    TEST_ASSERT_EQ(RB_EINVAL, rb_init(NULL, buf, 8));
    TEST_ASSERT_EQ(RB_EINVAL, rb_init(&rb, NULL, 8));
    TEST_ASSERT_EQ(RB_EINVAL, rb_init(&rb, buf, 0));
    TEST_ASSERT_EQ(RB_EINVAL, rb_init(&rb, buf, 12));
    TEST_ASSERT_EQ(RB_OK, rb_init(&rb, buf, 1));
    TEST_ASSERT_EQ(RB_OK, rb_init(&rb, buf, 8));
}

static void test_new_buffer_is_empty(void)
{
    uint8_t b;

    setup();
    TEST_ASSERT(rb_is_empty(&rb));
    TEST_ASSERT(!rb_is_full(&rb));
    TEST_ASSERT_EQ(CAP, rb_capacity(&rb));
    TEST_ASSERT_EQ(0, rb_count(&rb));
    TEST_ASSERT_EQ(CAP, rb_space(&rb));
    TEST_ASSERT(!rb_get(&rb, &b));
    TEST_ASSERT(!rb_peek(&rb, &b));
}

static void test_put_get_is_fifo(void)
{
    uint8_t b;

    setup();
    TEST_ASSERT(rb_put(&rb, 'a'));
    TEST_ASSERT(rb_put(&rb, 'b'));
    TEST_ASSERT(rb_put(&rb, 'c'));
    TEST_ASSERT_EQ(3, rb_count(&rb));
    TEST_ASSERT(rb_get(&rb, &b));
    TEST_ASSERT_EQ('a', b);
    TEST_ASSERT(rb_get(&rb, &b));
    TEST_ASSERT_EQ('b', b);
    TEST_ASSERT(rb_get(&rb, &b));
    TEST_ASSERT_EQ('c', b);
    TEST_ASSERT(rb_is_empty(&rb));
}

static void test_uses_every_slot_and_rejects_when_full(void)
{
    unsigned i;
    uint8_t b;

    setup();
    for (i = 0; i < CAP; i++) {
        TEST_ASSERT(rb_put(&rb, (uint8_t)i));
    }
    TEST_ASSERT(rb_is_full(&rb));
    TEST_ASSERT_EQ(0, rb_space(&rb));
    TEST_ASSERT(!rb_put(&rb, 0xFF));
    TEST_ASSERT_EQ(CAP, rb_count(&rb));
    TEST_ASSERT(rb_get(&rb, &b));
    TEST_ASSERT_EQ(0, b);
    TEST_ASSERT(rb_put(&rb, 0xFF));
    TEST_ASSERT(rb_is_full(&rb));
}

static void test_peek_does_not_consume(void)
{
    uint8_t b = 0;

    setup();
    TEST_ASSERT(rb_put(&rb, 0x42));
    TEST_ASSERT(rb_peek(&rb, &b));
    TEST_ASSERT_EQ(0x42, b);
    TEST_ASSERT_EQ(1, rb_count(&rb));
    TEST_ASSERT(rb_get(&rb, &b));
    TEST_ASSERT_EQ(0x42, b);
    TEST_ASSERT(rb_is_empty(&rb));
}

static void test_bulk_write_is_truncated_to_free_space(void)
{
    uint8_t src[CAP + 4];
    uint8_t dst[CAP + 4];
    unsigned i;

    setup();
    for (i = 0; i < sizeof(src); i++) {
        src[i] = (uint8_t)(i * 7u);
    }
    TEST_ASSERT_EQ(CAP, rb_write(&rb, src, sizeof(src)));
    TEST_ASSERT(rb_is_full(&rb));
    TEST_ASSERT_EQ(0, rb_write(&rb, src, 1));
    TEST_ASSERT_EQ(CAP, rb_read(&rb, dst, sizeof(dst)));
    TEST_ASSERT(memcmp(src, dst, CAP) == 0);
    TEST_ASSERT_EQ(0, rb_read(&rb, dst, sizeof(dst)));
}

static void test_bulk_copy_wraps_around_end_of_storage(void)
{
    const uint8_t msg[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    uint8_t out[10];
    uint8_t junk[12];

    setup();
    /* Advance indices to slot 12 so a 10-byte block must split 4 + 6. */
    TEST_ASSERT_EQ(12, rb_write(&rb, msg, 10) + rb_write(&rb, msg, 2));
    TEST_ASSERT_EQ(12, rb_read(&rb, junk, sizeof(junk)));
    TEST_ASSERT_EQ(10, rb_write(&rb, msg, sizeof(msg)));
    TEST_ASSERT_EQ(msg[4], storage[0]);
    TEST_ASSERT_EQ(10, rb_read(&rb, out, sizeof(out)));
    TEST_ASSERT(memcmp(msg, out, sizeof(msg)) == 0);
}

static void test_index_counter_overflow_is_harmless(void)
{
    const uint8_t msg[8] = {10, 20, 30, 40, 50, 60, 70, 80};
    uint8_t out[8];

    setup();
    /* White-box: place the free-running counters just below SIZE_MAX. */
    rb.head = SIZE_MAX - 3u;
    rb.tail = SIZE_MAX - 3u;
    TEST_ASSERT(rb_is_empty(&rb));
    TEST_ASSERT_EQ(8, rb_write(&rb, msg, sizeof(msg)));
    TEST_ASSERT(rb.head < rb.tail);     /* head has wrapped past zero */
    TEST_ASSERT_EQ(8, rb_count(&rb));
    TEST_ASSERT_EQ(CAP - 8u, rb_space(&rb));
    TEST_ASSERT_EQ(8, rb_read(&rb, out, sizeof(out)));
    TEST_ASSERT(memcmp(msg, out, sizeof(msg)) == 0);
    TEST_ASSERT(rb_is_empty(&rb));
}

static void test_reset_discards_content(void)
{
    setup();
    TEST_ASSERT(rb_put(&rb, 1));
    TEST_ASSERT(rb_put(&rb, 2));
    rb_reset(&rb);
    TEST_ASSERT(rb_is_empty(&rb));
    TEST_ASSERT_EQ(CAP, rb_space(&rb));
}

/** @brief Deterministic xorshift32 PRNG so failures are reproducible. */
static uint32_t prng_state = 0x12345678u;

static uint32_t prng(void)
{
    prng_state ^= prng_state << 13;
    prng_state ^= prng_state >> 17;
    prng_state ^= prng_state << 5;
    return prng_state;
}

/**
 * @brief Compare 200k random operations against a trivially correct model.
 *
 * The model is a linear array indexed by absolute counters, so it has no
 * wrap logic of its own that could share a bug with the code under test.
 */
static void test_random_ops_match_reference_model(void)
{
    static uint8_t model[1u << 21];
    size_t m_head = 0;
    size_t m_tail = 0;
    uint8_t next_byte = 0;
    uint8_t tmp[CAP + 3];
    unsigned op;

    setup();
    for (op = 0; op < 200000u; op++) {
        uint32_t r = prng();
        size_t len = (size_t)(r >> 8) % (CAP + 3u);
        size_t i;

        switch (r & 3u) {
        case 0: {
            bool ok = rb_put(&rb, next_byte);
            TEST_ASSERT_EQ(m_head - m_tail < CAP, ok);
            if (ok) {
                model[m_head++] = next_byte;
            }
            next_byte++;
            break;
        }
        case 1: {
            uint8_t b;
            bool ok = rb_get(&rb, &b);
            TEST_ASSERT_EQ(m_head != m_tail, ok);
            if (ok) {
                TEST_ASSERT_EQ(model[m_tail], b);
                m_tail++;
            }
            break;
        }
        case 2: {
            size_t expect = CAP - (m_head - m_tail);
            size_t n;
            if (expect > len) {
                expect = len;
            }
            for (i = 0; i < len; i++) {
                tmp[i] = (uint8_t)(next_byte + i);
            }
            n = rb_write(&rb, tmp, len);
            TEST_ASSERT_EQ(expect, n);
            for (i = 0; i < n; i++) {
                model[m_head++] = tmp[i];
            }
            next_byte = (uint8_t)(next_byte + len);
            break;
        }
        default: {
            size_t expect = m_head - m_tail;
            size_t n;
            if (expect > len) {
                expect = len;
            }
            n = rb_read(&rb, tmp, len);
            TEST_ASSERT_EQ(expect, n);
            for (i = 0; i < n; i++) {
                TEST_ASSERT_EQ(model[m_tail], tmp[i]);
                m_tail++;
            }
            break;
        }
        }
        TEST_ASSERT_EQ(m_head - m_tail, rb_count(&rb));
        TEST_ASSERT(m_head < sizeof(model));
    }
}

int main(void)
{
    RUN_TEST(test_init_rejects_invalid_arguments);
    RUN_TEST(test_new_buffer_is_empty);
    RUN_TEST(test_put_get_is_fifo);
    RUN_TEST(test_uses_every_slot_and_rejects_when_full);
    RUN_TEST(test_peek_does_not_consume);
    RUN_TEST(test_bulk_write_is_truncated_to_free_space);
    RUN_TEST(test_bulk_copy_wraps_around_end_of_storage);
    RUN_TEST(test_index_counter_overflow_is_harmless);
    RUN_TEST(test_reset_discards_content);
    RUN_TEST(test_random_ops_match_reference_model);
    return TEST_REPORT();
}
