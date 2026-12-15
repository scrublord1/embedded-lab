/**
 * @file test_moving_average.c
 * @brief Unit tests for the Q15 moving-average filter.
 */
#include "moving_average.h"
#include "test_harness.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#define MAX_N MA_Q15_MAX_LENGTH
#define RANDOM_SAMPLES 20000

static q15_t history[MAX_N];
static q15_t inputs[RANDOM_SAMPLES];
static ma_q15_t ma;

/** @brief Deterministic xorshift32 generator so failures are reproducible. */
static uint32_t rng_state = 0x9E3779B9u;

static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static q15_t rng_q15(void)
{
    return (q15_t)(int32_t)((rng_next() & 0xFFFFu) - 0x8000u);
}

/**
 * @brief Reference model: recompute the window sum from scratch and round
 *        with floating point, independently of the filter's integer maths.
 */
static long ref_average(const q15_t *x, long n, long len)
{
    long long sum = 0;
    long k;

    for (k = 0; k < len; k++) {
        if (n - k >= 0) {
            sum += x[n - k];
        }
    }
    return (long)floor((double)sum / (double)len + 0.5);
}

static void test_init_rejects_invalid_arguments(void)
{
    TEST_ASSERT_EQ(DSP_EINVAL, ma_q15_init(NULL, history, 4));
    TEST_ASSERT_EQ(DSP_EINVAL, ma_q15_init(&ma, NULL, 4));
    TEST_ASSERT_EQ(DSP_EINVAL, ma_q15_init(&ma, history, 0));
    TEST_ASSERT_EQ(DSP_OK, ma_q15_init(&ma, history, 1));
    TEST_ASSERT_EQ(DSP_OK, ma_q15_init(&ma, history, 7));
    TEST_ASSERT_EQ(DSP_OK, ma_q15_init(&ma, history, MAX_N));
}

static void test_length_one_passes_every_value_through(void)
{
    int32_t x;

    TEST_ASSERT_EQ(DSP_OK, ma_q15_init(&ma, history, 1));
    for (x = -32768; x <= 32767; x++) {
        TEST_ASSERT_EQ(x, ma_q15_step(&ma, (q15_t)x));
    }
}

static void test_step_response_ramps_over_n_samples(void)
{
    /* Step of 0.5 (16384) into N = 4: 0.125, 0.25, 0.375, then 0.5. */
    static const q15_t expected[] = {4096, 8192, 12288, 16384, 16384, 16384};
    size_t i;

    TEST_ASSERT_EQ(DSP_OK, ma_q15_init(&ma, history, 4));
    for (i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
        TEST_ASSERT_EQ(expected[i], ma_q15_step(&ma, 16384));
    }
}

static void test_ties_round_up_for_both_signs(void)
{
    TEST_ASSERT_EQ(DSP_OK, ma_q15_init(&ma, history, 2));
    TEST_ASSERT_EQ(1, ma_q15_step(&ma, 1));   /* (0 + 1) / 2 = 0.5 -> 1 */
    TEST_ASSERT_EQ(0, ma_q15_step(&ma, -1));  /* (1 - 1) / 2 = 0 */
    TEST_ASSERT_EQ(-1, ma_q15_step(&ma, -1)); /* -2 / 2 = -1 */
    TEST_ASSERT_EQ(0, ma_q15_step(&ma, 0));   /* -1 / 2 = -0.5 -> 0 */

    TEST_ASSERT_EQ(DSP_OK, ma_q15_init(&ma, history, 3));
    TEST_ASSERT_EQ(0, ma_q15_step(&ma, -1));  /* -1/3 -> 0 */
    TEST_ASSERT_EQ(-1, ma_q15_step(&ma, -1)); /* -2/3 -> -1 */
}

static void test_matches_reference_model_for_many_lengths(void)
{
    static const uint16_t lengths[] = {1, 2, 3, 4, 5, 7, 8, 16, 31, 64, 100, 1000};
    size_t li;
    long n;

    for (n = 0; n < RANDOM_SAMPLES; n++) {
        inputs[n] = rng_q15();
    }
    for (li = 0; li < sizeof(lengths) / sizeof(lengths[0]); li++) {
        TEST_ASSERT_EQ(DSP_OK, ma_q15_init(&ma, history, lengths[li]));
        for (n = 0; n < RANDOM_SAMPLES; n++) {
            long expected = ref_average(inputs, n, (long)lengths[li]);
            TEST_ASSERT_EQ(expected, ma_q15_step(&ma, inputs[n]));
        }
    }
}

static void test_full_scale_at_max_length_does_not_overflow(void)
{
    long n;

    /* N = 65535 holding all +32767 or all -32768 is the worst case for the
     * 32-bit sum; UBSan would flag any signed overflow here. */
    TEST_ASSERT_EQ(DSP_OK, ma_q15_init(&ma, history, MAX_N));
    for (n = 0; n < (long)MAX_N; n++) {
        (void)ma_q15_step(&ma, Q15_MAX);
    }
    TEST_ASSERT_EQ(Q15_MAX, ma_q15_step(&ma, Q15_MAX));
    for (n = 0; n < (long)MAX_N; n++) {
        (void)ma_q15_step(&ma, Q15_MIN);
    }
    TEST_ASSERT_EQ(Q15_MIN, ma_q15_step(&ma, Q15_MIN));
}

static void test_running_sum_never_drifts(void)
{
    long n;
    uint16_t k;

    /* A million random samples, then a window of zeros: the output must be
     * exactly zero again. A floating-point running sum would not be. */
    TEST_ASSERT_EQ(DSP_OK, ma_q15_init(&ma, history, 37));
    for (n = 0; n < 1000000L; n++) {
        (void)ma_q15_step(&ma, rng_q15());
    }
    for (k = 0; k < 37u; k++) {
        (void)ma_q15_step(&ma, 0);
    }
    TEST_ASSERT_EQ(0, ma.sum);
    TEST_ASSERT_EQ(0, ma_q15_step(&ma, 0));
}

static void test_reset_forgets_history(void)
{
    TEST_ASSERT_EQ(DSP_OK, ma_q15_init(&ma, history, 4));
    (void)ma_q15_step(&ma, Q15_MAX);
    (void)ma_q15_step(&ma, Q15_MAX);
    ma_q15_reset(&ma);
    TEST_ASSERT_EQ(0, ma.sum);
    TEST_ASSERT_EQ(4096, ma_q15_step(&ma, 16384)); /* as if freshly started */
}

static void test_block_processing_in_place_matches_single_steps(void)
{
    static q15_t block[1000];
    static q15_t expected[1000];
    size_t i;

    for (i = 0; i < 1000u; i++) {
        block[i] = rng_q15();
    }
    TEST_ASSERT_EQ(DSP_OK, ma_q15_init(&ma, history, 10));
    for (i = 0; i < 1000u; i++) {
        expected[i] = ma_q15_step(&ma, block[i]);
    }

    ma_q15_reset(&ma);
    ma_q15_process(&ma, block, block, 600);        /* in place, two blocks */
    ma_q15_process(&ma, block + 600, block + 600, 400);
    TEST_ASSERT(memcmp(block, expected, sizeof(block)) == 0);
}

int main(void)
{
    RUN_TEST(test_init_rejects_invalid_arguments);
    RUN_TEST(test_length_one_passes_every_value_through);
    RUN_TEST(test_step_response_ramps_over_n_samples);
    RUN_TEST(test_ties_round_up_for_both_signs);
    RUN_TEST(test_matches_reference_model_for_many_lengths);
    RUN_TEST(test_full_scale_at_max_length_does_not_overflow);
    RUN_TEST(test_running_sum_never_drifts);
    RUN_TEST(test_reset_forgets_history);
    RUN_TEST(test_block_processing_in_place_matches_single_steps);
    return TEST_REPORT();
}
