/**
 * @file test_q15.c
 * @brief Unit tests for Q15 arithmetic and conversions.
 */
#include "q15.h"
#include "test_harness.h"

#include <math.h>
#include <stdint.h>

/** @brief Deterministic xorshift32 generator so failures are reproducible. */
static uint32_t rng_state = 0x12345678u;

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

/** @brief Reference product: exact real product rounded half up, clamped. */
static long ref_mul(q15_t a, q15_t b)
{
    double r = floor(((double)a * (double)b) / 32768.0 + 0.5);

    if (r > 32767.0) {
        r = 32767.0;
    }
    return (long)r;
}

static void test_sat_clamps_to_range(void)
{
    TEST_ASSERT_EQ(0, q15_sat(0));
    TEST_ASSERT_EQ(32767, q15_sat(32767));
    TEST_ASSERT_EQ(32767, q15_sat(32768));
    TEST_ASSERT_EQ(32767, q15_sat(INT32_MAX));
    TEST_ASSERT_EQ(-32768, q15_sat(-32768));
    TEST_ASSERT_EQ(-32768, q15_sat(-32769));
    TEST_ASSERT_EQ(-32768, q15_sat(INT32_MIN));
}

static void test_add_sub_saturate_instead_of_wrapping(void)
{
    TEST_ASSERT_EQ(24576, q15_add(16384, 8192));           /* 0.5 + 0.25 */
    TEST_ASSERT_EQ(32767, q15_add(Q15_MAX, 1));            /* would wrap to -1.0 */
    TEST_ASSERT_EQ(32767, q15_add(24576, 24576));          /* 0.75 + 0.75 */
    TEST_ASSERT_EQ(-32768, q15_add(Q15_MIN, -1));
    TEST_ASSERT_EQ(-32768, q15_add(Q15_MIN, Q15_MIN));
    TEST_ASSERT_EQ(-1, q15_add(Q15_MAX, Q15_MIN));
    TEST_ASSERT_EQ(-8192, q15_sub(8192, 16384));
    TEST_ASSERT_EQ(32767, q15_sub(0, Q15_MIN));            /* 0 - (-1.0) */
    TEST_ASSERT_EQ(-32768, q15_sub(Q15_MIN, 1));
    TEST_ASSERT_EQ(32767, q15_sub(Q15_MAX, -1));
}

static void test_neg_abs_saturate_at_minus_one(void)
{
    TEST_ASSERT_EQ(-16384, q15_neg(16384));
    TEST_ASSERT_EQ(32767, q15_neg(-32767));
    TEST_ASSERT_EQ(32767, q15_neg(Q15_MIN));
    TEST_ASSERT_EQ(0, q15_neg(0));
    TEST_ASSERT_EQ(5, q15_abs(-5));
    TEST_ASSERT_EQ(5, q15_abs(5));
    TEST_ASSERT_EQ(32767, q15_abs(Q15_MIN));
}

static void test_mul_known_values(void)
{
    TEST_ASSERT_EQ(8192, q15_mul(16384, 16384));    /* 0.5 * 0.5 = 0.25 */
    TEST_ASSERT_EQ(-8192, q15_mul(-16384, 16384));
    TEST_ASSERT_EQ(32766, q15_mul(Q15_MAX, Q15_MAX)); /* (1 - 2^-15)^2 */
    TEST_ASSERT_EQ(-32767, q15_mul(Q15_MIN, Q15_MAX));
    TEST_ASSERT_EQ(32767, q15_mul(Q15_MIN, Q15_MIN)); /* +1.0 saturates */
    TEST_ASSERT_EQ(0, q15_mul(12345, 0));
    TEST_ASSERT_EQ(1, q15_mul(1, 16384));            /* 0.5 LSB ties up */
    TEST_ASSERT_EQ(0, q15_mul(-1, 16384));           /* -0.5 LSB ties up */
    TEST_ASSERT_EQ(0, q15_mul(1, 16383));            /* just under 0.5 LSB */
}

static void test_mul_by_minus_one_is_negation_for_all_inputs(void)
{
    int32_t x;

    for (x = -32768; x <= 32767; x++) {
        TEST_ASSERT_EQ(q15_neg((q15_t)x), q15_mul((q15_t)x, Q15_MIN));
        TEST_ASSERT_EQ(q15_neg((q15_t)x), q15_mul(Q15_MIN, (q15_t)x));
    }
}

static void test_mul_matches_reference_on_random_pairs(void)
{
    long i;

    for (i = 0; i < 2000000L; i++) {
        q15_t a = rng_q15();
        q15_t b = rng_q15();

        TEST_ASSERT_EQ(ref_mul(a, b), q15_mul(a, b));
        TEST_ASSERT_EQ(q15_mul(a, b), q15_mul(b, a));
    }
}

static void test_mul_rounding_has_no_dc_bias(void)
{
    /* Mean error of rounding vs. truncation, in LSB, over random products.
     * Truncation (plain >> 15) is biased by about -0.5 LSB; rounding is not. */
    double err_round = 0.0;
    double err_trunc = 0.0;
    const long n = 1000000L;
    long i;

    for (i = 0; i < n; i++) {
        q15_t a = rng_q15();
        q15_t b = rng_q15();
        double exact = ((double)a * (double)b) / 32768.0;
        int32_t trunc = ((int32_t)a * (int32_t)b) >> 15;

        if ((a == Q15_MIN) && (b == Q15_MIN)) {
            continue; /* saturated, not a rounding error */
        }
        err_round += (double)q15_mul(a, b) - exact;
        err_trunc += (double)trunc - exact;
    }
    err_round /= (double)n;
    err_trunc /= (double)n;

    TEST_ASSERT(fabs(err_round) < 0.01);
    TEST_ASSERT(fabs(err_trunc + 0.5) < 0.01);
}

static void test_from_double_rounds_and_saturates(void)
{
    const double lsb = 1.0 / 32768.0;

    TEST_ASSERT_EQ(0, q15_from_double(0.0));
    TEST_ASSERT_EQ(16384, q15_from_double(0.5));
    TEST_ASSERT_EQ(-16384, q15_from_double(-0.5));
    TEST_ASSERT_EQ(-32768, q15_from_double(-1.0));
    TEST_ASSERT_EQ(32767, q15_from_double(1.0));      /* +1.0 does not exist */
    TEST_ASSERT_EQ(32767, q15_from_double(1e9));
    TEST_ASSERT_EQ(-32768, q15_from_double(-1e9));
    TEST_ASSERT_EQ(32767, q15_from_double(INFINITY));
    TEST_ASSERT_EQ(-32768, q15_from_double(-INFINITY));
    TEST_ASSERT_EQ(0, q15_from_double(NAN));
    TEST_ASSERT_EQ(1, q15_from_double(0.5 * lsb));    /* ties away from 0 */
    TEST_ASSERT_EQ(-1, q15_from_double(-0.5 * lsb));
    TEST_ASSERT_EQ(3, q15_from_double(2.5 * lsb));
    /* Largest double below half an LSB: floor(x + 0.5) would give 1. */
    TEST_ASSERT_EQ(0, q15_from_double(nextafter(0.5, 0.0) * lsb));
    TEST_ASSERT_EQ(26214, q15_from_double(0.8));      /* 26214.4 */
    TEST_ASSERT_EQ(-26214, q15_from_double(-0.8));
}

static void test_double_round_trip_is_exact_for_all_values(void)
{
    int32_t x;

    for (x = -32768; x <= 32767; x++) {
        double d = q15_to_double((q15_t)x);

        TEST_ASSERT(d == (double)x / 32768.0);
        TEST_ASSERT_EQ(x, q15_from_double(d));
    }
    TEST_ASSERT(q15_to_double(Q15_MIN) == -1.0);
}

int main(void)
{
    RUN_TEST(test_sat_clamps_to_range);
    RUN_TEST(test_add_sub_saturate_instead_of_wrapping);
    RUN_TEST(test_neg_abs_saturate_at_minus_one);
    RUN_TEST(test_mul_known_values);
    RUN_TEST(test_mul_by_minus_one_is_negation_for_all_inputs);
    RUN_TEST(test_mul_matches_reference_on_random_pairs);
    RUN_TEST(test_mul_rounding_has_no_dc_bias);
    RUN_TEST(test_from_double_rounds_and_saturates);
    RUN_TEST(test_double_round_trip_is_exact_for_all_values);
    return TEST_REPORT();
}
