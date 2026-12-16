/**
 * @file test_fir.c
 * @brief Unit tests for the Q15 FIR filter.
 */
#include "fir.h"
#include "test_harness.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#define MAX_TAPS FIR_Q15_MAX_TAPS
#define RANDOM_SAMPLES 20000
#define PI 3.14159265358979323846

static q15_t coeffs[MAX_TAPS];
static q15_t state[FIR_Q15_STATE_LEN(MAX_TAPS)];
static q15_t inputs[RANDOM_SAMPLES];
static fir_q15_t fir;

/** @brief Deterministic xorshift32 generator so failures are reproducible. */
static uint32_t rng_state = 0x2545F491u;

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
 * @brief Reference model: direct convolution from the full input history,
 *        exact integer sum, rounded with floating point and clipped.
 *
 * Shares no code with the filter: no circular buffer, and the rounding is
 * floor(sum / 2^15 + 0.5) in double, which is exact because |sum| < 2^53.
 */
static long ref_fir(const q15_t *h, long taps, const q15_t *x, long n)
{
    long long sum = 0;
    long k;
    long y;

    for (k = 0; k < taps; k++) {
        if (n - k >= 0) {
            sum += (long long)h[k] * (long long)x[n - k];
        }
    }
    y = (long)floor((double)sum / 32768.0 + 0.5);
    if (y > 32767) {
        y = 32767;
    }
    if (y < -32768) {
        y = -32768;
    }
    return y;
}

/**
 * @brief Hamming-windowed sinc low-pass design, quantised to Q15.
 *
 * @param h      Output, @p taps coefficients (odd count gives a symmetric
 *               filter with a centre tap).
 * @param taps   Number of taps.
 * @param cutoff Cut-off frequency as a fraction of the sample rate (0..0.5).
 */
static void design_lowpass(q15_t *h, int taps, double cutoff)
{
    double ideal[255];
    double sum = 0.0;
    double mid = (double)(taps - 1) / 2.0;
    int k;

    for (k = 0; k < taps; k++) {
        double t = (double)k - mid;
        double sinc = (t == 0.0) ? 2.0 * cutoff
                                 : sin(2.0 * PI * cutoff * t) / (PI * t);
        /* Hamming window written around the centre (cos is even), so the
         * table is bit-exactly symmetric before and after quantisation. */
        double window = 0.54 + 0.46 * cos(2.0 * PI * t / (double)(taps - 1));
        ideal[k] = sinc * window;
        sum += ideal[k];
    }
    for (k = 0; k < taps; k++) {
        h[k] = q15_from_double(ideal[k] / sum); /* normalise to unity DC gain */
    }
}

/**
 * @brief Gain of the filter for a sine at @p freq (fraction of fs).
 *
 * Feeds a 0.5-amplitude sine, skips the start-up transient, and returns the
 * output RMS divided by the input RMS.
 */
static double measure_gain(fir_q15_t *f, double freq)
{
    const int settle = 200;
    const int measure = 4000;
    double in_sq = 0.0;
    double out_sq = 0.0;
    int n;

    fir_q15_reset(f);
    for (n = 0; n < settle + measure; n++) {
        q15_t x = q15_from_double(0.5 * sin(2.0 * PI * freq * (double)n));
        q15_t y = fir_q15_step(f, x);
        if (n >= settle) {
            in_sq += q15_to_double(x) * q15_to_double(x);
            out_sq += q15_to_double(y) * q15_to_double(y);
        }
    }
    return sqrt(out_sq / in_sq);
}

static void test_init_rejects_invalid_arguments(void)
{
    TEST_ASSERT_EQ(DSP_EINVAL, fir_q15_init(NULL, coeffs, state, 4));
    TEST_ASSERT_EQ(DSP_EINVAL, fir_q15_init(&fir, NULL, state, 4));
    TEST_ASSERT_EQ(DSP_EINVAL, fir_q15_init(&fir, coeffs, NULL, 4));
    TEST_ASSERT_EQ(DSP_EINVAL, fir_q15_init(&fir, coeffs, state, 0));
    TEST_ASSERT_EQ(DSP_EINVAL, fir_q15_init(&fir, coeffs, state, MAX_TAPS + 1u));
    TEST_ASSERT_EQ(DSP_OK, fir_q15_init(&fir, coeffs, state, 1));
    TEST_ASSERT_EQ(DSP_OK, fir_q15_init(&fir, coeffs, state, MAX_TAPS));
}

static void test_impulse_response_is_the_coefficient_table(void)
{
    /* An impulse of -1.0 (exactly representable) outputs -h[k] exactly,
     * one coefficient per sample, then silence: the definition of FIR. */
    static const q15_t h[] = {1000, -2000, 32767, -32767, 5, -1, 12345};
    const uint16_t taps = (uint16_t)(sizeof(h) / sizeof(h[0]));
    uint16_t k;

    TEST_ASSERT_EQ(DSP_OK, fir_q15_init(&fir, h, state, taps));
    TEST_ASSERT_EQ(-h[0], fir_q15_step(&fir, Q15_MIN));
    for (k = 1; k < taps; k++) {
        TEST_ASSERT_EQ(-h[k], fir_q15_step(&fir, 0));
    }
    for (k = 0; k < 3u * taps; k++) {
        TEST_ASSERT_EQ(0, fir_q15_step(&fir, 0));
    }
}

static void test_one_tap_equals_q15_mul_for_every_input(void)
{
    static const q15_t gains[] = {Q15_MIN, -16384, -3, 1, 16384, 23170, Q15_MAX};
    size_t g;
    int32_t x;

    for (g = 0; g < sizeof(gains) / sizeof(gains[0]); g++) {
        TEST_ASSERT_EQ(DSP_OK, fir_q15_init(&fir, &gains[g], state, 1));
        for (x = -32768; x <= 32767; x++) {
            TEST_ASSERT_EQ(q15_mul(gains[g], (q15_t)x), fir_q15_step(&fir, (q15_t)x));
        }
    }
}

static void test_matches_reference_model_for_many_tap_counts(void)
{
    static const uint16_t tap_counts[] = {1, 2, 3, 4, 5, 8, 16, 31, 64, 127, 256};
    size_t ti;
    long n;
    uint16_t k;

    for (n = 0; n < RANDOM_SAMPLES; n++) {
        inputs[n] = rng_q15();
    }
    for (ti = 0; ti < sizeof(tap_counts) / sizeof(tap_counts[0]); ti++) {
        uint16_t taps = tap_counts[ti];

        /* Small coefficients mostly stay in range; full-scale ones also
         * exercise saturation. Alternate between the two per tap count. */
        for (k = 0; k < taps; k++) {
            q15_t c = rng_q15();
            coeffs[k] = (ti % 2u == 0u) ? (q15_t)(c / (int)(4 * taps)) : c;
        }
        TEST_ASSERT_EQ(DSP_OK, fir_q15_init(&fir, coeffs, state, taps));
        for (n = 0; n < RANDOM_SAMPLES; n++) {
            long expected = ref_fir(coeffs, (long)taps, inputs, n);
            TEST_ASSERT_EQ(expected, fir_q15_step(&fir, inputs[n]));
        }
    }
}

static void test_ties_round_up_for_both_signs(void)
{
    static const q15_t half[] = {16384}; /* 0.5 */
    static const q15_t two_halves[] = {16384, 16384};

    TEST_ASSERT_EQ(DSP_OK, fir_q15_init(&fir, half, state, 1));
    TEST_ASSERT_EQ(1, fir_q15_step(&fir, 1));   /* 0.5 LSB -> 1 */
    TEST_ASSERT_EQ(0, fir_q15_step(&fir, -1));  /* -0.5 LSB -> 0 */
    TEST_ASSERT_EQ(2, fir_q15_step(&fir, 3));   /* 1.5 LSB -> 2 */
    TEST_ASSERT_EQ(-1, fir_q15_step(&fir, -3)); /* -1.5 LSB -> -1 */

    /* Rounding happens once on the sum, not per product: 0.5 + 0.5 LSB is
     * exactly 1, where rounding each product first would give 1 + 1 = 2. */
    TEST_ASSERT_EQ(DSP_OK, fir_q15_init(&fir, two_halves, state, 2));
    TEST_ASSERT_EQ(1, fir_q15_step(&fir, 1));
    TEST_ASSERT_EQ(1, fir_q15_step(&fir, 1));
}

static void test_intermediate_overflow_is_harmless_and_output_saturates(void)
{
    /* Taps 0.9, 0.9, -0.9: with a full-scale input the partial sum reaches
     * 1.8 before the third tap brings it back to 0.9. A 16-bit running sum
     * would have clipped or wrapped at 1.8; the 64-bit one gets it exact. */
    static const q15_t h[] = {29491, 29491, -29491};
    q15_t y;

    TEST_ASSERT_EQ(DSP_OK, fir_q15_init(&fir, h, state, 3));
    (void)fir_q15_step(&fir, Q15_MAX);
    y = fir_q15_step(&fir, Q15_MAX);          /* 0.9 + 0.9 = 1.8: clips */
    TEST_ASSERT_EQ(Q15_MAX, y);
    y = fir_q15_step(&fir, Q15_MAX);          /* 1.8 - 0.9 = 0.9: exact */
    TEST_ASSERT_EQ(ref_fir(h, 3, (const q15_t[]){Q15_MAX, Q15_MAX, Q15_MAX}, 2), y);
    TEST_ASSERT(y > 29000 && y < 29500);

    /* Negative overload clips to -1.0 and never wraps to a positive value. */
    fir_q15_reset(&fir);
    (void)fir_q15_step(&fir, Q15_MIN);
    TEST_ASSERT_EQ(Q15_MIN, fir_q15_step(&fir, Q15_MIN));
}

static void test_worst_case_accumulator_at_max_taps(void)
{
    uint32_t i;

    /* 32767 taps of -1.0 times a window of -1.0: the sum is
     * 32767 * 2^30 (about 2^45). UBSan aborts on any signed overflow, so
     * reaching the asserts proves the 64-bit accumulator holds it. The
     * state is filled directly so the test needs one step, not 32767. */
    for (i = 0; i < MAX_TAPS; i++) {
        coeffs[i] = Q15_MIN;
    }
    TEST_ASSERT_EQ(DSP_OK, fir_q15_init(&fir, coeffs, state, MAX_TAPS));
    for (i = 0; i < FIR_Q15_STATE_LEN(MAX_TAPS); i++) {
        state[i] = Q15_MIN;
    }
    TEST_ASSERT_EQ(Q15_MAX, fir_q15_step(&fir, Q15_MIN));

    for (i = 0; i < FIR_Q15_STATE_LEN(MAX_TAPS); i++) {
        state[i] = Q15_MAX;
    }
    TEST_ASSERT_EQ(Q15_MIN, fir_q15_step(&fir, Q15_MAX));
}

static void test_lowpass_passes_low_and_rejects_high_frequencies(void)
{
    double pass_gain;
    double stop_gain;

    /* 63-tap Hamming low-pass, cut-off 0.1 fs (100 Hz at fs = 1 kHz). */
    design_lowpass(coeffs, 63, 0.1);
    TEST_ASSERT_EQ(DSP_OK, fir_q15_init(&fir, coeffs, state, 63));

    pass_gain = measure_gain(&fir, 0.02);  /* 20 Hz */
    stop_gain = measure_gain(&fir, 0.25);  /* 250 Hz */

    TEST_ASSERT(fabs(20.0 * log10(pass_gain)) < 0.05); /* flat within 0.05 dB */
    TEST_ASSERT(20.0 * log10(stop_gain) < -60.0);      /* at least 60 dB down */
}

static void test_symmetric_filter_has_linear_phase_delay(void)
{
    q15_t out[200];
    int n;
    int peak_at = 0;

    /* A symmetric 31-tap filter delays everything by (31 - 1) / 2 = 15
     * samples, so an impulse comes out peaking at sample 15, and the
     * response is mirror-symmetric around that sample. */
    design_lowpass(coeffs, 31, 0.1);
    TEST_ASSERT_EQ(DSP_OK, fir_q15_init(&fir, coeffs, state, 31));
    for (n = 0; n < 200; n++) {
        out[n] = fir_q15_step(&fir, (n == 0) ? Q15_MIN : 0);
        if (q15_abs(out[n]) > q15_abs(out[peak_at])) {
            peak_at = n;
        }
    }
    TEST_ASSERT_EQ(15, peak_at);
    for (n = 0; n <= 15; n++) {
        TEST_ASSERT_EQ(out[15 - n], out[15 + n]);
    }
}

static void test_reset_forgets_history(void)
{
    static const q15_t h[] = {8192, 8192, 8192, 8192};

    TEST_ASSERT_EQ(DSP_OK, fir_q15_init(&fir, h, state, 4));
    (void)fir_q15_step(&fir, Q15_MAX);
    (void)fir_q15_step(&fir, Q15_MAX);
    fir_q15_reset(&fir);
    TEST_ASSERT_EQ(4096, fir_q15_step(&fir, 16384)); /* as if freshly started */
    TEST_ASSERT_EQ(8192, fir_q15_step(&fir, 16384));
}

static void test_block_processing_in_place_matches_single_steps(void)
{
    static q15_t block[1000];
    static q15_t expected[1000];
    size_t i;
    uint16_t k;

    for (k = 0; k < 21u; k++) {
        coeffs[k] = (q15_t)(rng_q15() / 32);
    }
    for (i = 0; i < 1000u; i++) {
        block[i] = rng_q15();
    }
    TEST_ASSERT_EQ(DSP_OK, fir_q15_init(&fir, coeffs, state, 21));
    for (i = 0; i < 1000u; i++) {
        expected[i] = fir_q15_step(&fir, block[i]);
    }

    fir_q15_reset(&fir);
    fir_q15_process(&fir, block, block, 600);        /* in place, two blocks */
    fir_q15_process(&fir, block + 600, block + 600, 400);
    TEST_ASSERT(memcmp(block, expected, sizeof(block)) == 0);
}

int main(void)
{
    RUN_TEST(test_init_rejects_invalid_arguments);
    RUN_TEST(test_impulse_response_is_the_coefficient_table);
    RUN_TEST(test_one_tap_equals_q15_mul_for_every_input);
    RUN_TEST(test_matches_reference_model_for_many_tap_counts);
    RUN_TEST(test_ties_round_up_for_both_signs);
    RUN_TEST(test_intermediate_overflow_is_harmless_and_output_saturates);
    RUN_TEST(test_worst_case_accumulator_at_max_taps);
    RUN_TEST(test_lowpass_passes_low_and_rejects_high_frequencies);
    RUN_TEST(test_symmetric_filter_has_linear_phase_delay);
    RUN_TEST(test_reset_forgets_history);
    RUN_TEST(test_block_processing_in_place_matches_single_steps);
    return TEST_REPORT();
}
