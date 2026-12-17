/**
 * @file test_biquad.c
 * @brief Unit tests for the Q15 biquad cascade (direct form I).
 */
#include "biquad.h"
#include "test_harness.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#define MAX_STAGES 8u
#define RANDOM_SAMPLES 20000
#define PI 3.14159265358979323846

static q15_t coeffs[BIQUAD_Q15_COEFF_LEN(MAX_STAGES)];
static q15_t state[BIQUAD_Q15_STATE_LEN(MAX_STAGES)];
static q15_t signal_hist[MAX_STAGES + 1u][RANDOM_SAMPLES];
static biquad_q15_t bq;

/** @brief Deterministic xorshift32 generator so failures are reproducible. */
static uint32_t rng_state = 0x6C078965u;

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

/** @brief Uniform random double in [lo, hi). */
static double rng_range(double lo, double hi)
{
    return lo + (hi - lo) * ((double)rng_next() / 4294967296.0);
}

/**
 * @brief Reference model of one stage at sample n, from full histories.
 *
 * x and y are the whole input and output sequences of the stage, so there
 * is no delay line to get wrong. The exact integer sum is rounded with
 * floating point, floor(sum / 2^(15 - s) + 0.5), which is exact because
 * |sum| < 2^53, and then clipped.
 */
static q15_t ref_stage(const q15_t *c, unsigned post_shift, const q15_t *x,
                       const q15_t *y, long n)
{
    long long sum = (long long)c[0] * x[n];
    double r;

    if (n >= 1) {
        sum += (long long)c[1] * x[n - 1] - (long long)c[3] * y[n - 1];
    }
    if (n >= 2) {
        sum += (long long)c[2] * x[n - 2] - (long long)c[4] * y[n - 2];
    }
    r = floor((double)sum / ldexp(1.0, 15 - (int)post_shift) + 0.5);
    if (r > 32767.0) {
        r = 32767.0;
    }
    if (r < -32768.0) {
        r = -32768.0;
    }
    return (q15_t)r;
}

/**
 * @brief Second-order Butterworth low-pass by the bilinear transform.
 *
 * @param c          Output, {b0, b1, b2, a1, a2} quantised for @p post_shift.
 * @param cutoff     -3 dB frequency as a fraction of the sample rate.
 * @param post_shift Coefficient scaling.
 */
static void design_butter_lowpass(q15_t *c, double cutoff, uint8_t post_shift)
{
    double k = tan(PI * cutoff);
    double norm = 1.0 / (1.0 + sqrt(2.0) * k + k * k);
    double b0 = k * k * norm;

    c[0] = biquad_q15_coeff_from_double(b0, post_shift);
    c[1] = biquad_q15_coeff_from_double(2.0 * b0, post_shift);
    c[2] = biquad_q15_coeff_from_double(b0, post_shift);
    c[3] = biquad_q15_coeff_from_double(2.0 * (k * k - 1.0) * norm, post_shift);
    c[4] = biquad_q15_coeff_from_double((1.0 - sqrt(2.0) * k + k * k) * norm, post_shift);
}

/** @brief Real value of a raw coefficient. */
static double coeff_value(q15_t raw, uint8_t post_shift)
{
    return ldexp((double)raw, (int)post_shift - 15);
}

/**
 * @brief Exact gain |H(f)| of one stage with the quantised coefficients.
 *
 * H(z) = (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2), z = e^(j2πf).
 */
static double analytic_gain(const q15_t *c, uint8_t post_shift, double freq)
{
    double w = 2.0 * PI * freq;
    double b0 = coeff_value(c[0], post_shift);
    double b1 = coeff_value(c[1], post_shift);
    double b2 = coeff_value(c[2], post_shift);
    double a1 = coeff_value(c[3], post_shift);
    double a2 = coeff_value(c[4], post_shift);
    double num_re = b0 + b1 * cos(w) + b2 * cos(2.0 * w);
    double num_im = -b1 * sin(w) - b2 * sin(2.0 * w);
    double den_re = 1.0 + a1 * cos(w) + a2 * cos(2.0 * w);
    double den_im = -a1 * sin(w) - a2 * sin(2.0 * w);

    return sqrt((num_re * num_re + num_im * num_im) /
                (den_re * den_re + den_im * den_im));
}

/**
 * @brief Measured gain for a sine at @p freq (fraction of fs).
 *
 * Feeds a 0.5-amplitude sine, skips the start-up transient, and returns the
 * output RMS divided by the input RMS over a whole number of periods.
 */
static double measure_gain(biquad_q15_t *f, double freq)
{
    const int settle = 1000;
    const int measure = 4000;
    double in_sq = 0.0;
    double out_sq = 0.0;
    int n;

    biquad_q15_reset(f);
    for (n = 0; n < settle + measure; n++) {
        q15_t x = q15_from_double(0.5 * sin(2.0 * PI * freq * (double)n));
        q15_t y = biquad_q15_step(f, x);
        if (n >= settle) {
            in_sq += q15_to_double(x) * q15_to_double(x);
            out_sq += q15_to_double(y) * q15_to_double(y);
        }
    }
    return sqrt(out_sq / in_sq);
}

/**
 * @brief Sum of |h[n]| for the feedback part 1 / (1 + a1 z^-1 + a2 z^-2).
 *
 * Rounding adds an error e[n] of at most 0.5 LSB each sample, and with zero
 * input the output is exactly that error filtered by 1 / A(z). So no output
 * after the transient can exceed 0.5 * sum|h[n]| LSB: a hard bound on the
 * size of any zero-input limit cycle.
 */
static double feedback_l1_norm(double a1, double a2)
{
    double h1 = 0.0;
    double h2 = 0.0;
    double sum = 0.0;
    long n;

    for (n = 0; n < 200000; n++) {
        double h = ((n == 0) ? 1.0 : 0.0) - a1 * h1 - a2 * h2;
        sum += fabs(h);
        h2 = h1;
        h1 = h;
    }
    return sum;
}

static void test_init_rejects_invalid_arguments(void)
{
    TEST_ASSERT_EQ(DSP_EINVAL, biquad_q15_init(NULL, coeffs, state, 1, 1));
    TEST_ASSERT_EQ(DSP_EINVAL, biquad_q15_init(&bq, NULL, state, 1, 1));
    TEST_ASSERT_EQ(DSP_EINVAL, biquad_q15_init(&bq, coeffs, NULL, 1, 1));
    TEST_ASSERT_EQ(DSP_EINVAL, biquad_q15_init(&bq, coeffs, state, 0, 1));
    TEST_ASSERT_EQ(DSP_EINVAL,
                   biquad_q15_init(&bq, coeffs, state, 1, BIQUAD_Q15_MAX_POST_SHIFT + 1u));
    TEST_ASSERT_EQ(DSP_OK, biquad_q15_init(&bq, coeffs, state, 1, 0));
    TEST_ASSERT_EQ(DSP_OK,
                   biquad_q15_init(&bq, coeffs, state, MAX_STAGES, BIQUAD_Q15_MAX_POST_SHIFT));
}

static void test_coeff_quantisation_follows_post_shift(void)
{
    TEST_ASSERT_EQ(16384, biquad_q15_coeff_from_double(0.5, 0));
    TEST_ASSERT_EQ(16384, biquad_q15_coeff_from_double(1.0, 1));    /* Q14 */
    TEST_ASSERT_EQ(-32768, biquad_q15_coeff_from_double(-2.0, 1));
    TEST_ASSERT_EQ(32767, biquad_q15_coeff_from_double(2.0, 1));    /* clipped */
    TEST_ASSERT_EQ(12288, biquad_q15_coeff_from_double(1.5, 2));    /* Q13 */
    TEST_ASSERT_EQ(-24576, biquad_q15_coeff_from_double(-3.0, 2));
    TEST_ASSERT_EQ(1, biquad_q15_coeff_from_double(0.5 / 16384.0, 1)); /* tie: away from 0 */
    TEST_ASSERT_EQ(-1, biquad_q15_coeff_from_double(-0.5 / 16384.0, 1));
}

static void test_unity_stage_passes_every_input_unchanged(void)
{
    /* b0 = 1.0 needs post_shift >= 1: 16384 in Q14. */
    static const q15_t unity[5] = {16384, 0, 0, 0, 0};
    int32_t x;

    TEST_ASSERT_EQ(DSP_OK, biquad_q15_init(&bq, unity, state, 1, 1));
    for (x = -32768; x <= 32767; x++) {
        TEST_ASSERT_EQ(x, biquad_q15_step(&bq, (q15_t)x));
    }
}

static void test_feedforward_stage_impulse_response_is_b_coefficients(void)
{
    /* With a1 = a2 = 0 the stage is a 3-tap FIR. An impulse of -1.0
     * (exactly representable) outputs -b0, -b1, -b2 exactly, then 0. */
    static const q15_t c[5] = {12345, -32767, 777, 0, 0};
    int n;

    TEST_ASSERT_EQ(DSP_OK, biquad_q15_init(&bq, c, state, 1, 0));
    TEST_ASSERT_EQ(-12345, biquad_q15_step(&bq, Q15_MIN));
    TEST_ASSERT_EQ(32767, biquad_q15_step(&bq, 0));
    TEST_ASSERT_EQ(-777, biquad_q15_step(&bq, 0));
    for (n = 0; n < 10; n++) {
        TEST_ASSERT_EQ(0, biquad_q15_step(&bq, 0));
    }
}

static void test_matches_reference_model_for_random_stable_cascades(void)
{
    static const uint16_t stage_counts[] = {1, 2, 3, 4, 8};
    static const uint8_t shifts[] = {0, 1, 2, 3};
    size_t si;
    size_t hi;
    long n;

    for (si = 0; si < sizeof(stage_counts) / sizeof(stage_counts[0]); si++) {
        for (hi = 0; hi < sizeof(shifts) / sizeof(shifts[0]); hi++) {
            uint16_t stages = stage_counts[si];
            uint8_t s = shifts[hi];
            /* Every other configuration uses large b gains, so outputs clip
             * often and saturation inside the feedback loop is exercised. */
            double b_max = ((si + hi) % 2u == 0u) ? 0.25 : 4.0;
            uint16_t k;

            for (k = 0; k < stages; k++) {
                /* Random pole pair inside the unit circle: radius r, angle w. */
                double r = rng_range(0.3, 0.97);
                double w = rng_range(0.05, 3.0);
                q15_t *c = &coeffs[BIQUAD_Q15_COEFFS_PER_STAGE * k];

                c[0] = biquad_q15_coeff_from_double(rng_range(-b_max, b_max), s);
                c[1] = biquad_q15_coeff_from_double(rng_range(-b_max, b_max), s);
                c[2] = biquad_q15_coeff_from_double(rng_range(-b_max, b_max), s);
                c[3] = biquad_q15_coeff_from_double(-2.0 * r * cos(w), s);
                c[4] = biquad_q15_coeff_from_double(r * r, s);
            }
            for (n = 0; n < RANDOM_SAMPLES; n++) {
                signal_hist[0][n] = rng_q15();
            }

            TEST_ASSERT_EQ(DSP_OK, biquad_q15_init(&bq, coeffs, state, stages, s));
            for (n = 0; n < RANDOM_SAMPLES; n++) {
                q15_t y = biquad_q15_step(&bq, signal_hist[0][n]);
                /* signal_hist[k + 1] is the output of stage k. */
                for (k = 0; k < stages; k++) {
                    signal_hist[k + 1u][n] =
                        ref_stage(&coeffs[BIQUAD_Q15_COEFFS_PER_STAGE * k], s,
                                  signal_hist[k], signal_hist[k + 1u], n);
                }
                TEST_ASSERT_EQ(signal_hist[stages][n], y);
            }
        }
    }
}

static void test_rounds_once_per_stage_with_ties_up(void)
{
    static const q15_t c[5] = {16384, 16384, 0, 0, 0}; /* 0.5, 0.5 at s = 0 */

    TEST_ASSERT_EQ(DSP_OK, biquad_q15_init(&bq, c, state, 1, 0));
    TEST_ASSERT_EQ(1, biquad_q15_step(&bq, 1));   /* 0.5 LSB -> 1 */
    TEST_ASSERT_EQ(1, biquad_q15_step(&bq, 1));   /* 0.5 + 0.5 = 1 exactly, not 2 */
    TEST_ASSERT_EQ(0, biquad_q15_step(&bq, -1));  /* 0.5 - 0.5 = 0 */
    TEST_ASSERT_EQ(0, biquad_q15_step(&bq, 0));   /* -0.5 LSB -> 0 */
    TEST_ASSERT_EQ(-1, biquad_q15_step(&bq, -3)); /* -1.5 LSB -> -1 */
}

static void test_worst_case_accumulator_and_saturation(void)
{
    /* Every product at +2^30: b = -1.0 times x = -1.0, and a = -1.0 times
     * y = +1.0 - 2^-15 (subtracted). The sum is about 5 * 2^30, which would
     * overflow 32 bits; UBSan aborts on signed overflow, so reaching the
     * asserts proves the 64-bit accumulator holds it. */
    static const q15_t c[5] = {Q15_MIN, Q15_MIN, Q15_MIN, Q15_MIN, Q15_MIN};
    static const q15_t gain_two[5] = {32767, 0, 0, 0, 0}; /* ~2.0 at s = 1 */

    TEST_ASSERT_EQ(DSP_OK, biquad_q15_init(&bq, c, state, 1, 0));
    state[0] = Q15_MIN;
    state[1] = Q15_MIN;
    state[2] = Q15_MAX;
    state[3] = Q15_MAX;
    TEST_ASSERT_EQ(Q15_MAX, biquad_q15_step(&bq, Q15_MIN));

    /* Overload clips to the rail of the right sign and never wraps. */
    TEST_ASSERT_EQ(DSP_OK, biquad_q15_init(&bq, gain_two, state, 1, 1));
    TEST_ASSERT_EQ(Q15_MAX, biquad_q15_step(&bq, 24576));  /* 2 * 0.75 */
    TEST_ASSERT_EQ(Q15_MIN, biquad_q15_step(&bq, -24576)); /* 2 * -0.75 */
    /* 1.99994 * 0.25 = 16383.5 LSB exactly: the tie rounds up. */
    TEST_ASSERT_EQ(16384, biquad_q15_step(&bq, 8192));
}

static void test_butterworth_lowpass_matches_analytic_response(void)
{
    /* 2nd-order Butterworth, -3 dB at 0.05 fs (50 Hz at fs = 1 kHz). The
     * frequencies are chosen so 4000 samples hold whole periods. */
    static const double pass_freqs[] = {0.005, 0.02, 0.05};
    size_t i;
    double stop_db;

    design_butter_lowpass(coeffs, 0.05, 1);
    TEST_ASSERT_EQ(DSP_OK, biquad_q15_init(&bq, coeffs, state, 1, 1));

    for (i = 0; i < sizeof(pass_freqs) / sizeof(pass_freqs[0]); i++) {
        double measured_db = 20.0 * log10(measure_gain(&bq, pass_freqs[i]));
        double expected_db = 20.0 * log10(analytic_gain(coeffs, 1, pass_freqs[i]));
        TEST_ASSERT(fabs(measured_db - expected_db) < 0.05);
    }
    /* The -3 dB point is where it was designed. */
    TEST_ASSERT(fabs(20.0 * log10(measure_gain(&bq, 0.05)) + 3.01) < 0.05);

    /* 0.2 fs is two octaves above cut-off: 12 dB/octave gives about -24 dB
     * from the slope alone; the bilinear transform adds more. */
    stop_db = 20.0 * log10(measure_gain(&bq, 0.2));
    TEST_ASSERT(fabs(stop_db - 20.0 * log10(analytic_gain(coeffs, 1, 0.2))) < 0.2);
    TEST_ASSERT(stop_db < -24.0);
}

static void test_cascade_equals_stages_run_one_after_another(void)
{
    static q15_t c1[5];
    static q15_t c2[5];
    static q15_t s1[BIQUAD_Q15_STATE_LEN(1)];
    static q15_t s2[BIQUAD_Q15_STATE_LEN(1)];
    biquad_q15_t f1;
    biquad_q15_t f2;
    long n;

    /* A 4th-order low-pass as two different sections. */
    design_butter_lowpass(c1, 0.1, 1);
    design_butter_lowpass(c2, 0.03, 1);
    memcpy(&coeffs[0], c1, sizeof(c1));
    memcpy(&coeffs[5], c2, sizeof(c2));

    TEST_ASSERT_EQ(DSP_OK, biquad_q15_init(&bq, coeffs, state, 2, 1));
    TEST_ASSERT_EQ(DSP_OK, biquad_q15_init(&f1, c1, s1, 1, 1));
    TEST_ASSERT_EQ(DSP_OK, biquad_q15_init(&f2, c2, s2, 1, 1));
    for (n = 0; n < RANDOM_SAMPLES; n++) {
        q15_t x = rng_q15();
        TEST_ASSERT_EQ(biquad_q15_step(&f2, biquad_q15_step(&f1, x)),
                       biquad_q15_step(&bq, x));
    }
}

static void test_zero_input_limit_cycles_stay_within_rounding_bound(void)
{
    /* Pole pairs from moderate to very close to the unit circle, at low,
     * mid and high angles. After a short burst the input is zero, so an
     * ideal filter would decay to exactly 0. The rounded one may get stuck
     * in a small oscillation or a constant offset; its size must never
     * exceed 0.5 * sum|h| LSB (see feedback_l1_norm). */
    static const double radii[] = {0.9, 0.95, 0.99, 0.995};
    static const double angles[] = {0.01, 0.1, 0.6, 2.0, 3.0};
    size_t ri;
    size_t ai;
    long n;
    int low_freq_stuck = 0;

    for (ri = 0; ri < sizeof(radii) / sizeof(radii[0]); ri++) {
        for (ai = 0; ai < sizeof(angles) / sizeof(angles[0]); ai++) {
            double r = radii[ri];
            double w = angles[ai];
            double bound;
            int peak = 0;

            coeffs[0] = biquad_q15_coeff_from_double(1.0 - r, 1);
            coeffs[1] = 0;
            coeffs[2] = 0;
            coeffs[3] = biquad_q15_coeff_from_double(-2.0 * r * cos(w), 1);
            coeffs[4] = biquad_q15_coeff_from_double(r * r, 1);
            bound = 0.5 * feedback_l1_norm(coeff_value(coeffs[3], 1),
                                           coeff_value(coeffs[4], 1));

            TEST_ASSERT_EQ(DSP_OK, biquad_q15_init(&bq, coeffs, state, 1, 1));
            for (n = 0; n < 60000; n++) {
                q15_t y = biquad_q15_step(&bq, (n < 10) ? 16000 : 0);
                /* By n = 30000 the linear transient is below 2^-15 LSB
                 * even for r = 0.995 (0.995^30000 ~ 1e-65). */
                if ((n >= 30000) && (q15_abs(y) > peak)) {
                    peak = q15_abs(y);
                }
            }
            TEST_ASSERT((double)peak <= bound);
            if ((w == 0.01) && (r == 0.995) && (peak > 1000)) {
                low_freq_stuck = 1;
            }
        }
    }
    /* The hazard is real, not theoretical: a low-frequency pole pair at
     * r = 0.995 holds an output of more than 1000 LSB (3 % of full scale)
     * forever with no input at all. */
    TEST_ASSERT(low_freq_stuck);
}

static void test_reset_forgets_history(void)
{
    static q15_t first[200];
    int n;

    design_butter_lowpass(coeffs, 0.05, 1);
    TEST_ASSERT_EQ(DSP_OK, biquad_q15_init(&bq, coeffs, state, 1, 1));
    for (n = 0; n < 200; n++) {
        first[n] = biquad_q15_step(&bq, (n < 50) ? Q15_MAX : 0);
    }
    biquad_q15_reset(&bq);
    for (n = 0; n < 200; n++) {
        TEST_ASSERT_EQ(first[n], biquad_q15_step(&bq, (n < 50) ? Q15_MAX : 0));
    }
}

static void test_block_processing_in_place_matches_single_steps(void)
{
    static q15_t block[1000];
    static q15_t expected[1000];
    size_t i;

    design_butter_lowpass(&coeffs[0], 0.08, 2);
    design_butter_lowpass(&coeffs[5], 0.2, 2);
    for (i = 0; i < 1000u; i++) {
        block[i] = rng_q15();
    }
    TEST_ASSERT_EQ(DSP_OK, biquad_q15_init(&bq, coeffs, state, 2, 2));
    for (i = 0; i < 1000u; i++) {
        expected[i] = biquad_q15_step(&bq, block[i]);
    }

    biquad_q15_reset(&bq);
    biquad_q15_process(&bq, block, block, 600);        /* in place, two blocks */
    biquad_q15_process(&bq, block + 600, block + 600, 400);
    TEST_ASSERT(memcmp(block, expected, sizeof(block)) == 0);
}

int main(void)
{
    RUN_TEST(test_init_rejects_invalid_arguments);
    RUN_TEST(test_coeff_quantisation_follows_post_shift);
    RUN_TEST(test_unity_stage_passes_every_input_unchanged);
    RUN_TEST(test_feedforward_stage_impulse_response_is_b_coefficients);
    RUN_TEST(test_matches_reference_model_for_random_stable_cascades);
    RUN_TEST(test_rounds_once_per_stage_with_ties_up);
    RUN_TEST(test_worst_case_accumulator_and_saturation);
    RUN_TEST(test_butterworth_lowpass_matches_analytic_response);
    RUN_TEST(test_cascade_equals_stages_run_one_after_another);
    RUN_TEST(test_zero_input_limit_cycles_stay_within_rounding_bound);
    RUN_TEST(test_reset_forgets_history);
    RUN_TEST(test_block_processing_in_place_matches_single_steps);
    return TEST_REPORT();
}
