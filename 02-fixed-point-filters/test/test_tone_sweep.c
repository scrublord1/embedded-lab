/**
 * @file test_tone_sweep.c
 * @brief Tests for the sine-sweep frequency-response measurement.
 *
 * First the measurement itself is checked on filters whose answer is known
 * exactly (a wire, a pure delay, a gain of one half), and the exact-response
 * formulas against independent calculations. Then every scipy test-vector
 * filter is swept and its measured response compared with the exact
 * response of its quantised coefficients.
 */
#include "fir.h"
#include "test_harness.h"
#include "tone_sweep.h"
#include "vector_filter.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>

/** @brief Measurement length used by most tests. */
#define LEN 1024u

/** @brief Settling samples used by most tests. */
#define SETTLE 4096u

/** @brief Amplitude the sweep tool uses: -12 dBFS. */
#define AMPLITUDE 0.25

/** @brief Impulse-response length for the independent biquad check. */
#define IMPULSE_LEN 8192u

/** @brief 2 pi. */
#define TWO_PI 6.283185307179586476925286766559

/** @brief Sample-for-sample copy: the ideal "filter". */
static q15_t wire_step(void *ctx, q15_t x)
{
    (void)ctx;
    return x;
}

/** @brief Delay line of DELAY samples. */
#define DELAY 5u

/** @brief State of delay_step(). */
typedef struct {
    q15_t line[DELAY]; /**< Last DELAY inputs, oldest at pos. */
    size_t pos;        /**< Index of the oldest input. */
} delay_t;

/** @brief Output the input from DELAY samples ago. */
static q15_t delay_step(void *ctx, q15_t x)
{
    delay_t *d = (delay_t *)ctx;
    q15_t y = d->line[d->pos];

    d->line[d->pos] = x;
    d->pos = (d->pos + 1u) % DELAY;
    return y;
}

/** @brief Adapter so a plain FIR can be swept. */
static q15_t fir_step(void *ctx, q15_t x)
{
    return fir_q15_step((fir_q15_t *)ctx, x);
}

/** @brief |a - b| for two phasors. */
static double distance(tone_phasor_t a, tone_phasor_t b)
{
    tone_phasor_t d;

    d.re = a.re - b.re;
    d.im = a.im - b.im;
    return tone_abs(d);
}

/**
 * @brief Impulse response of the first @p num_stages stages of a biquad
 *        test-vector filter, by running the difference equation in double.
 * @param tv         Biquad filter description.
 * @param num_stages Stages to include, 1 to tv->length.
 * @param h          Receives IMPULSE_LEN samples.
 */
static void impulse_response(const tv_filter_t *tv, uint16_t num_stages, double *h)
{
    static double next[IMPULSE_LEN];
    double unit = ldexp(1.0, 15 - (int)tv->post_shift);
    uint16_t s;
    size_t n;

    for (n = 0; n < IMPULSE_LEN; n++) {
        h[n] = (n == 0u) ? 1.0 : 0.0;
    }
    for (s = 0; s < num_stages; s++) {
        const q15_t *c = &tv->coeffs[(size_t)s * BIQUAD_Q15_COEFFS_PER_STAGE];
        double b0 = (double)c[0] / unit;
        double b1 = (double)c[1] / unit;
        double b2 = (double)c[2] / unit;
        double a1 = (double)c[3] / unit;
        double a2 = (double)c[4] / unit;

        for (n = 0; n < IMPULSE_LEN; n++) {
            double acc = b0 * h[n];
            if (n >= 1u) {
                acc += (b1 * h[n - 1u]) - (a1 * next[n - 1u]);
            }
            if (n >= 2u) {
                acc += (b2 * h[n - 2u]) - (a2 * next[n - 2u]);
            }
            next[n] = acc;
        }
        for (n = 0; n < IMPULSE_LEN; n++) {
            h[n] = next[n];
        }
    }
}

static void test_rejects_bad_configuration(void)
{
    tone_config_t good = {10u, LEN, 0u, AMPLITUDE};
    tone_config_t cfg;
    tone_result_t res;

    TEST_ASSERT_EQ(DSP_OK, tone_measure(&good, wire_step, NULL, &res));
    TEST_ASSERT_EQ(DSP_EINVAL, tone_measure(NULL, wire_step, NULL, &res));
    TEST_ASSERT_EQ(DSP_EINVAL, tone_measure(&good, NULL, NULL, &res));
    TEST_ASSERT_EQ(DSP_EINVAL, tone_measure(&good, wire_step, NULL, NULL));

    cfg = good;
    cfg.bin = 0u; /* DC */
    TEST_ASSERT_EQ(DSP_EINVAL, tone_measure(&cfg, wire_step, NULL, &res));
    cfg.bin = LEN / 2u; /* Nyquist: sin(pi n) is zero for every n */
    TEST_ASSERT_EQ(DSP_EINVAL, tone_measure(&cfg, wire_step, NULL, &res));
    cfg.bin = LEN / 2u - 1u;
    TEST_ASSERT_EQ(DSP_OK, tone_measure(&cfg, wire_step, NULL, &res));

    cfg = good;
    cfg.length = 3u;
    TEST_ASSERT_EQ(DSP_EINVAL, tone_measure(&cfg, wire_step, NULL, &res));
    cfg.length = TONE_MAX_LENGTH + 1u;
    TEST_ASSERT_EQ(DSP_EINVAL, tone_measure(&cfg, wire_step, NULL, &res));

    cfg = good;
    cfg.amplitude = 0.0;
    TEST_ASSERT_EQ(DSP_EINVAL, tone_measure(&cfg, wire_step, NULL, &res));
    cfg.amplitude = 1.5;
    TEST_ASSERT_EQ(DSP_EINVAL, tone_measure(&cfg, wire_step, NULL, &res));
    cfg.amplitude = NAN;
    TEST_ASSERT_EQ(DSP_EINVAL, tone_measure(&cfg, wire_step, NULL, &res));
}

static void test_input_phasor_is_amplitude_with_sine_phase(void)
{
    tone_config_t cfg = {37u, LEN, 0u, AMPLITUDE};
    tone_result_t res;

    /* A sin(w n) = A cos(w n - 90 deg), so X = -j A, A = 8192 LSB. Rounding
     * the sine to integers moves X by far less than 1 LSB. */
    TEST_ASSERT_EQ(DSP_OK, tone_measure(&cfg, wire_step, NULL, &res));
    TEST_ASSERT(fabs(res.freq - 37.0 / 1024.0) < 1e-15);
    TEST_ASSERT(fabs(res.input.re) < 0.05);
    TEST_ASSERT(fabs(res.input.im + 8192.0) < 0.05);
}

static void test_wire_measures_exactly_unity_gain(void)
{
    uint32_t bin;

    for (bin = 1u; bin < LEN / 2u; bin += 7u) {
        tone_config_t cfg = {bin, LEN, 100u, AMPLITUDE};
        tone_result_t res;
        tone_phasor_t h;

        TEST_ASSERT_EQ(DSP_OK, tone_measure(&cfg, wire_step, NULL, &res));
        h = tone_transfer(&res);
        /* Output and input sums are the same numbers, so Y / X is exactly 1. */
        TEST_ASSERT(h.re == 1.0);
        TEST_ASSERT(h.im == 0.0);
    }
}

static void test_delay_measures_linear_phase(void)
{
    uint32_t bin;

    for (bin = 1u; bin < LEN / 2u; bin += 11u) {
        tone_config_t cfg = {bin, LEN, 64u, AMPLITUDE};
        tone_result_t res;
        delay_t d = {{0}, 0u};
        tone_phasor_t want;
        double w = TWO_PI * (double)bin / (double)LEN;

        /* A delay of D samples is H = e^(-j w D): gain 1, phase -w D. */
        want.re = cos(w * (double)DELAY);
        want.im = -sin(w * (double)DELAY);
        TEST_ASSERT_EQ(DSP_OK, tone_measure(&cfg, delay_step, &d, &res));
        TEST_ASSERT(distance(tone_transfer(&res), want) < 1e-9);
    }
}

static void test_half_gain_tap_stays_within_rounding_limit(void)
{
    static const q15_t half[1] = {16384};
    q15_t state[FIR_Q15_STATE_LEN(1u)];
    fir_q15_t fir;
    uint32_t bin;

    TEST_ASSERT_EQ(DSP_OK, fir_q15_init(&fir, half, state, 1u));
    for (bin = 3u; bin < LEN / 2u; bin += 29u) {
        tone_config_t cfg = {bin, LEN, 0u, AMPLITUDE};
        tone_result_t res;
        tone_phasor_t want;

        /* Each output is x / 2 rounded, at most 0.5 LSB off, so the measured
         * phasor is at most 2 x 0.5 = 1 LSB away from X / 2. */
        TEST_ASSERT_EQ(DSP_OK, tone_measure(&cfg, fir_step, &fir, &res));
        want.re = res.input.re * 0.5;
        want.im = res.input.im * 0.5;
        TEST_ASSERT(distance(res.output, want) <= 1.0);
        TEST_ASSERT(fabs(tone_db(tone_transfer(&res)) - 20.0 * log10(0.5)) < 0.002);
    }
}

static void test_moving_average_response_matches_closed_form(void)
{
    static const uint16_t lengths[] = {1u, 2u, 8u, 10u, 33u};
    size_t i;
    uint32_t bin;

    for (i = 0; i < sizeof(lengths) / sizeof(lengths[0]); i++) {
        double n = (double)lengths[i];

        for (bin = 1u; bin < LEN / 2u; bin += 13u) {
            double f = (double)bin / (double)LEN;
            double pf = 0.5 * TWO_PI * f;
            /* Dirichlet kernel: |H| = |sin(pi f N) / (N sin(pi f))|, and a
             * window of N samples delays by (N - 1) / 2. */
            double mag = fabs(sin(pf * n) / (n * sin(pf)));
            tone_phasor_t h = tone_response_moving_average(lengths[i], f);

            TEST_ASSERT(fabs(tone_abs(h) - mag) < 1e-12);
            if (mag > 1e-6) {
                double sign = (sin(pf * n) / sin(pf) < 0.0) ? -1.0 : 1.0;
                tone_phasor_t want;

                want.re = sign * mag * cos(pf * (n - 1.0));
                want.im = -sign * mag * sin(pf * (n - 1.0));
                TEST_ASSERT(distance(h, want) < 1e-12);
            }
        }
    }
}

static void test_biquad_response_matches_dft_of_impulse_response(void)
{
    static double h[IMPULSE_LEN];
    size_t k;

    for (k = 0; k < TV_NUM_FILTERS; k++) {
        const tv_filter_t *tv = &tv_filters[k];
        uint32_t bin;

        if (tv->kind != TV_BIQUAD) {
            continue;
        }
        impulse_response(tv, tv->length, h);
        /* H(f) is the DTFT of h; the poles are inside radius 0.96, so the
         * response has decayed to nothing long before IMPULSE_LEN. */
        for (bin = 5u; bin < LEN / 2u; bin += 31u) {
            double f = (double)bin / (double)LEN;
            tone_phasor_t want = {0.0, 0.0};
            tone_phasor_t got = tone_response_biquad(tv->coeffs, tv->length,
                                                     tv->post_shift, f);
            size_t n;

            for (n = 0; n < IMPULSE_LEN; n++) {
                double a = TWO_PI * f * (double)n;
                want.re += h[n] * cos(a);
                want.im -= h[n] * sin(a);
            }
            if (distance(got, want) >= 1e-9) {
                printf("  %s: f = %.4f, |H - DFT| = %g\n", tv->name, f, distance(got, want));
            }
            TEST_ASSERT(distance(got, want) < 1e-9);
        }
    }
}

static void test_sweep_amplitude_cannot_clip_any_stage(void)
{
    static double h[IMPULSE_LEN];
    size_t k;

    /* A stage's output can reach the input amplitude times sum |h[n]| of the
     * cascade up to that stage, plus the rounding bound. If that stays below
     * full scale for every stage, no stage can clip during a sweep, and the
     * rounding bound the next test relies on holds. */
    for (k = 0; k < TV_NUM_FILTERS; k++) {
        const tv_filter_t *tv = &tv_filters[k];
        double headroom = 1.0 - tv->error_bound / 32768.0;
        double l1;
        uint16_t s;
        size_t n;

        switch (tv->kind) {
        case TV_FIR:
            l1 = 0.0;
            for (n = 0; n < tv->length; n++) {
                l1 += fabs((double)tv->coeffs[n] / 32768.0);
            }
            TEST_ASSERT(AMPLITUDE * l1 < headroom);
            break;
        case TV_BIQUAD:
            for (s = 1u; s <= tv->length; s++) {
                impulse_response(tv, s, h);
                l1 = 0.0;
                for (n = 0; n < IMPULSE_LEN; n++) {
                    l1 += fabs(h[n]);
                }
                TEST_ASSERT(AMPLITUDE * l1 < headroom);
            }
            break;
        default:
            break; /* An average never exceeds its largest input. */
        }
    }
}

static void test_every_vector_filter_stays_within_twice_its_bound(void)
{
    size_t k;

    for (k = 0; k < TV_NUM_FILTERS; k++) {
        const tv_filter_t *tv = &tv_filters[k];
        vector_filter_t f;
        uint32_t bin;
        double worst = 0.0;

        TEST_ASSERT_EQ(DSP_OK, vector_filter_init(&f, tv));
        for (bin = 3u; bin < LEN / 2u; bin += 8u) {
            tone_config_t cfg = {bin, LEN, SETTLE, AMPLITUDE};
            tone_result_t res;
            tone_phasor_t want;
            double dev;

            vector_filter_reset(&f);
            TEST_ASSERT_EQ(DSP_OK, tone_measure(&cfg, vector_filter_step, &f, &res));
            want = tone_mul(vector_filter_response(tv, res.freq), res.input);
            dev = distance(res.output, want);
            if (dev > worst) {
                worst = dev;
            }
        }
        /* Every output sample is within B of the exact filter's, so the
         * output phasor is within 2B of H X. */
        if (worst > 2.0 * tv->error_bound) {
            printf("  %s: deviation %.4f LSB, limit %.4f LSB\n", tv->name, worst,
                   2.0 * tv->error_bound);
        }
        TEST_ASSERT(worst <= 2.0 * tv->error_bound);
    }
}

static void test_measured_gain_tracks_exact_response_above_minus_20_db(void)
{
    size_t k;

    for (k = 0; k < TV_NUM_FILTERS; k++) {
        const tv_filter_t *tv = &tv_filters[k];
        vector_filter_t f;
        uint32_t bin;

        TEST_ASSERT_EQ(DSP_OK, vector_filter_init(&f, tv));
        for (bin = 1u; bin < LEN / 2u; bin += 3u) {
            tone_config_t cfg = {bin, LEN, SETTLE, AMPLITUDE};
            tone_result_t res;
            double exact_db;
            double gap;

            exact_db = tone_db(vector_filter_response(tv, (double)bin / (double)LEN));
            if (exact_db < -20.0) {
                continue;
            }
            vector_filter_reset(&f);
            TEST_ASSERT_EQ(DSP_OK, tone_measure(&cfg, vector_filter_step, &f, &res));
            gap = fabs(tone_db(tone_transfer(&res)) - exact_db);
            if (gap >= 0.01) {
                printf("  %s: f = %.4f, gap %.4f dB\n", tv->name, res.freq, gap);
            }
            TEST_ASSERT(gap < 0.01);
        }
    }
}

int main(void)
{
    RUN_TEST(test_rejects_bad_configuration);
    RUN_TEST(test_input_phasor_is_amplitude_with_sine_phase);
    RUN_TEST(test_wire_measures_exactly_unity_gain);
    RUN_TEST(test_delay_measures_linear_phase);
    RUN_TEST(test_half_gain_tap_stays_within_rounding_limit);
    RUN_TEST(test_moving_average_response_matches_closed_form);
    RUN_TEST(test_biquad_response_matches_dft_of_impulse_response);
    RUN_TEST(test_sweep_amplitude_cannot_clip_any_stage);
    RUN_TEST(test_every_vector_filter_stays_within_twice_its_bound);
    RUN_TEST(test_measured_gain_tracks_exact_response_above_minus_20_db);
    return TEST_REPORT();
}
