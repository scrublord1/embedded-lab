/**
 * @file test_rx_sim.c
 * @brief Tests for the UART RX buffer sizing simulator.
 *
 * The simulator is checked against an independent oracle that counts byte
 * arrivals per service window with floor division, without running a ring
 * buffer at all. Agreement on received, dropped and peak fill across a grid
 * of baud rates, service intervals and buffer sizes shows that the real
 * ring buffer drops exactly the bytes that do not fit, and nothing else.
 */
#include "rx_sim.h"
#include "test_harness.h"

#include <stdint.h>

#define BITS_8N1 10u

static uint8_t storage[4096];

/** Expected outcome computed by counting, not by simulating. */
typedef struct {
    uint64_t received;
    uint64_t dropped;
    uint64_t peak;
} oracle_t;

/**
 * Byte i arrives at A_i = (i + 1) * p, with p = bits * 1e6 (time scaled by
 * baud). The drain at S_k = k * T empties the buffer before any byte that
 * arrives at the same instant, so the bytes that share the buffer are those
 * with A_i in [S_k, S_k+1). The buffer keeps min(n_k, capacity) of them.
 */
static oracle_t oracle(const rx_sim_config_t *cfg, uint64_t capacity)
{
    const uint64_t p = (uint64_t)cfg->bits_per_byte * 1000000u;
    const uint64_t t = (uint64_t)cfg->service_interval_us * cfg->baud;
    const uint64_t end = (uint64_t)cfg->duration_us * cfg->baud;
    oracle_t o = { 0u, 0u, 0u };
    uint64_t start;

    for (start = 0u; start <= end; start += t) {
        const uint64_t last = (start + t - 1u < end) ? start + t - 1u : end;
        const uint64_t before = (start == 0u) ? 0u : (start - 1u) / p;
        const uint64_t n = last / p - before;  /* arrivals in [start, last] */

        o.received += n;
        if (n > capacity) {
            o.dropped += n - capacity;
        }
        if (((n < capacity) ? n : capacity) > o.peak) {
            o.peak = (n < capacity) ? n : capacity;
        }
    }
    return o;
}

static rx_sim_config_t config(uint32_t baud, uint32_t interval_us, uint32_t duration_us)
{
    rx_sim_config_t cfg;

    cfg.baud = baud;
    cfg.bits_per_byte = BITS_8N1;
    cfg.service_interval_us = interval_us;
    cfg.duration_us = duration_us;
    return cfg;
}

static int run(const rx_sim_config_t *cfg, uint32_t capacity, rx_sim_result_t *res)
{
    ring_buffer_t rb;

    if (rb_init(&rb, storage, capacity) != RB_OK) {
        return -1;
    }
    return rx_sim_run(cfg, &rb, res);
}

static void test_rejects_invalid_arguments(void)
{
    rx_sim_config_t cfg = config(115200u, 1000u, 10000u);
    ring_buffer_t rb;
    rx_sim_result_t res;

    TEST_ASSERT_EQ(RB_OK, rb_init(&rb, storage, 64u));
    TEST_ASSERT_EQ(-1, rx_sim_run(NULL, &rb, &res));
    TEST_ASSERT_EQ(-1, rx_sim_run(&cfg, NULL, &res));
    TEST_ASSERT_EQ(-1, rx_sim_run(&cfg, &rb, NULL));

    cfg.baud = 0u;
    TEST_ASSERT_EQ(-1, rx_sim_run(&cfg, &rb, &res));
    TEST_ASSERT_EQ(0, rx_sim_worst_case_bytes(&cfg));
    cfg = config(115200u, 0u, 10000u);
    TEST_ASSERT_EQ(-1, rx_sim_run(&cfg, &rb, &res));
    TEST_ASSERT_EQ(0, rx_sim_worst_case_bytes(&cfg));
    cfg = config(115200u, 1000u, 0u);
    TEST_ASSERT_EQ(-1, rx_sim_run(&cfg, &rb, &res));
    cfg.bits_per_byte = 0u;
    TEST_ASSERT_EQ(0, rx_sim_worst_case_bytes(&cfg));
    TEST_ASSERT_EQ(0, rx_sim_worst_case_bytes(NULL));
}

static void test_pow2_ceil(void)
{
    TEST_ASSERT_EQ(1, rx_sim_pow2_ceil(0u));
    TEST_ASSERT_EQ(1, rx_sim_pow2_ceil(1u));
    TEST_ASSERT_EQ(2, rx_sim_pow2_ceil(2u));
    TEST_ASSERT_EQ(4, rx_sim_pow2_ceil(3u));
    TEST_ASSERT_EQ(128, rx_sim_pow2_ceil(116u));
    TEST_ASSERT_EQ(128, rx_sim_pow2_ceil(128u));
    TEST_ASSERT_EQ(256, rx_sim_pow2_ceil(129u));
}

static void test_worst_case_bound_closed_form(void)
{
    rx_sim_config_t cfg = config(115200u, 10000u, 1u);

    /* 11,520 bytes/s * 10 ms = 115.2 bytes -> 116. */
    TEST_ASSERT_EQ(116, rx_sim_worst_case_bytes(&cfg));
    /* 960 bytes/s * 10 ms = 9.6 bytes -> 10. */
    cfg = config(9600u, 10000u, 1u);
    TEST_ASSERT_EQ(10, rx_sim_worst_case_bytes(&cfg));
    /* Exact multiple: 100,000 bytes/s * 1 ms = 100 bytes. */
    cfg = config(1000000u, 1000u, 1u);
    TEST_ASSERT_EQ(100, rx_sim_worst_case_bytes(&cfg));
}

static void test_115200_10ms_fits_in_128_bytes(void)
{
    const rx_sim_config_t cfg = config(115200u, 10000u, 1000000u);
    rx_sim_result_t res;

    TEST_ASSERT_EQ(0, run(&cfg, 128u, &res));
    TEST_ASSERT_EQ(11520, res.received);   /* one second of 8N1 at 115200 */
    TEST_ASSERT_EQ(0, res.dropped);
    TEST_ASSERT_EQ(116, res.peak_fill);    /* reaches the closed-form bound */
}

static void test_115200_10ms_overflows_64_bytes(void)
{
    const rx_sim_config_t cfg = config(115200u, 10000u, 1000000u);
    const oracle_t o = oracle(&cfg, 64u);
    rx_sim_result_t res;

    TEST_ASSERT_EQ(0, run(&cfg, 64u, &res));
    TEST_ASSERT_EQ(o.received, res.received);
    TEST_ASSERT_EQ(o.dropped, res.dropped);
    TEST_ASSERT_EQ(64, res.peak_fill);
    /* 100 full 10 ms windows hold 11,519 bytes and keep 64 each; byte
     * 11,520 lands exactly at t = 1 s, right after the drain, and fits. */
    TEST_ASSERT_EQ(11519 - 100 * 64, res.dropped);
}

static void test_arrival_at_drain_instant_is_drained_first(void)
{
    /* 1 Mbaud 8N1: one byte every 10 us; drain every 100 us -> exactly 10. */
    const rx_sim_config_t cfg = config(1000000u, 100u, 10000u);
    rx_sim_result_t res;

    TEST_ASSERT_EQ(0, run(&cfg, 16u, &res));
    TEST_ASSERT_EQ(1000, res.received);
    TEST_ASSERT_EQ(0, res.dropped);
    TEST_ASSERT_EQ(10, res.peak_fill);
    TEST_ASSERT_EQ(10, rx_sim_worst_case_bytes(&cfg));
}

static void test_matches_oracle_across_grid(void)
{
    static const uint32_t bauds[] = { 9600u, 57600u, 115200u, 460800u, 1000000u };
    static const uint32_t intervals[] = { 100u, 730u, 1000u, 2500u, 10000u, 33333u };
    static const uint32_t capacities[] = { 1u, 8u, 64u, 256u, 4096u };
    size_t b;
    size_t i;
    size_t c;

    for (b = 0u; b < sizeof(bauds) / sizeof(bauds[0]); b++) {
        for (i = 0u; i < sizeof(intervals) / sizeof(intervals[0]); i++) {
            for (c = 0u; c < sizeof(capacities) / sizeof(capacities[0]); c++) {
                const rx_sim_config_t cfg = config(bauds[b], intervals[i], 200000u);
                const oracle_t o = oracle(&cfg, capacities[c]);
                rx_sim_result_t res;

                TEST_ASSERT_EQ(0, run(&cfg, capacities[c], &res));
                TEST_ASSERT_EQ(o.received, res.received);
                TEST_ASSERT_EQ(o.dropped, res.dropped);
                TEST_ASSERT_EQ(o.peak, res.peak_fill);
                TEST_ASSERT(res.peak_fill <= rx_sim_worst_case_bytes(&cfg));
            }
        }
    }
}

static void test_pow2_of_peak_is_smallest_safe_size(void)
{
    static const uint32_t intervals[] = { 500u, 2000u, 5000u, 10000u, 20000u };
    size_t i;

    for (i = 0u; i < sizeof(intervals) / sizeof(intervals[0]); i++) {
        const rx_sim_config_t cfg = config(115200u, intervals[i], 1000000u);
        rx_sim_result_t res;
        uint32_t safe;

        TEST_ASSERT_EQ(0, run(&cfg, 4096u, &res));
        TEST_ASSERT_EQ(0, res.dropped);
        safe = rx_sim_pow2_ceil(res.peak_fill);

        TEST_ASSERT_EQ(0, run(&cfg, safe, &res));
        TEST_ASSERT_EQ(0, res.dropped);
        TEST_ASSERT_EQ(0, run(&cfg, safe / 2u, &res));
        TEST_ASSERT(res.dropped > 0u);
    }
}

int main(void)
{
    RUN_TEST(test_rejects_invalid_arguments);
    RUN_TEST(test_pow2_ceil);
    RUN_TEST(test_worst_case_bound_closed_form);
    RUN_TEST(test_115200_10ms_fits_in_128_bytes);
    RUN_TEST(test_115200_10ms_overflows_64_bytes);
    RUN_TEST(test_arrival_at_drain_instant_is_drained_first);
    RUN_TEST(test_matches_oracle_across_grid);
    RUN_TEST(test_pow2_of_peak_is_smallest_safe_size);
    return TEST_REPORT();
}
