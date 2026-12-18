/**
 * @file test_vectors.c
 * @brief Checks every filter against scipy-designed test vectors.
 *
 * The vectors in vectors/filter_vectors.h come from
 * tools/gen_test_vectors.py: filters designed with scipy.signal, the
 * bit-exact output of an integer model written from the library's documented
 * arithmetic, and scipy's own double-precision output with the same
 * quantised coefficients. Regenerate them with:
 *
 *     python3 tools/gen_test_vectors.py test/vectors/filter_vectors.h
 */
#include "biquad.h"
#include "fir.h"
#include "moving_average.h"
#include "test_harness.h"
#include "vectors/filter_vectors.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/** @brief Largest state any filter in the vector set needs, in samples. */
#define MAX_STATE 256u

/** @brief Chunk size for the block-processing test; deliberately odd. */
#define CHUNK 37u

static q15_t state[MAX_STATE];
static q15_t output[TV_MIX_LEN];

/** @brief Any one of the three filter types. */
typedef struct {
    tv_kind_t kind;
    ma_q15_t ma;
    fir_q15_t fir;
    biquad_q15_t bq;
} any_filter_t;

/** @brief Initialise the library filter described by @p tv. */
static dsp_status_t filter_init(any_filter_t *f, const tv_filter_t *tv)
{
    f->kind = tv->kind;
    switch (tv->kind) {
    case TV_MOVING_AVERAGE:
        if (tv->length > MAX_STATE) {
            return DSP_EINVAL;
        }
        return ma_q15_init(&f->ma, state, tv->length);
    case TV_FIR:
        if (FIR_Q15_STATE_LEN((uint32_t)tv->length) > MAX_STATE) {
            return DSP_EINVAL;
        }
        return fir_q15_init(&f->fir, tv->coeffs, state, tv->length);
    case TV_BIQUAD:
        if (BIQUAD_Q15_STATE_LEN((uint32_t)tv->length) > MAX_STATE) {
            return DSP_EINVAL;
        }
        return biquad_q15_init(&f->bq, tv->coeffs, state, tv->length, tv->post_shift);
    default:
        return DSP_EINVAL;
    }
}

/** @brief Run @p n samples through the filter with its block function. */
static void filter_process(any_filter_t *f, const q15_t *in, q15_t *out, size_t n)
{
    switch (f->kind) {
    case TV_MOVING_AVERAGE:
        ma_q15_process(&f->ma, in, out, n);
        break;
    case TV_FIR:
        fir_q15_process(&f->fir, in, out, n);
        break;
    case TV_BIQUAD:
        biquad_q15_process(&f->bq, in, out, n);
        break;
    default:
        break;
    }
}

/**
 * @brief Index of the first sample where @p got differs from @p want.
 * @return The index, or @p n if all samples are equal (and print the
 *         mismatch so a failure names the filter and the sample).
 */
static size_t first_mismatch(const char *name, const q15_t *want, const q15_t *got,
                             size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        if (want[i] != got[i]) {
            printf("  %s: sample %zu expected %d, got %d\n", name, i, want[i], got[i]);
            return i;
        }
    }
    return n;
}

static void test_every_filter_is_bit_exact_on_mix_input(void)
{
    size_t k;

    for (k = 0; k < TV_NUM_FILTERS; k++) {
        const tv_filter_t *tv = &tv_filters[k];
        any_filter_t f;

        TEST_ASSERT_EQ(DSP_OK, filter_init(&f, tv));
        filter_process(&f, tv_input_mix, output, TV_MIX_LEN);
        TEST_ASSERT_EQ(TV_MIX_LEN, first_mismatch(tv->name, tv->expected_mix, output,
                                                  TV_MIX_LEN));
    }
}

static void test_every_filter_is_bit_exact_when_overloaded(void)
{
    size_t k;

    for (k = 0; k < TV_NUM_FILTERS; k++) {
        const tv_filter_t *tv = &tv_filters[k];
        any_filter_t f;

        TEST_ASSERT_EQ(DSP_OK, filter_init(&f, tv));
        filter_process(&f, tv_input_overload, output, TV_OVERLOAD_LEN);
        TEST_ASSERT_EQ(TV_OVERLOAD_LEN,
                       first_mismatch(tv->name, tv->expected_overload, output,
                                      TV_OVERLOAD_LEN));
    }
}

static void test_error_against_scipy_stays_within_rounding_bound(void)
{
    size_t k;
    size_t i;

    for (k = 0; k < TV_NUM_FILTERS; k++) {
        const tv_filter_t *tv = &tv_filters[k];
        any_filter_t f;
        double worst = 0.0;

        TEST_ASSERT_EQ(DSP_OK, filter_init(&f, tv));
        filter_process(&f, tv_input_mix, output, TV_MIX_LEN);
        for (i = 0; i < TV_MIX_LEN; i++) {
            double err = fabs((double)output[i] - tv->reference_mix[i]);
            if (err > worst) {
                worst = err;
            }
        }
        if (worst > tv->error_bound) {
            printf("  %s: max error %.6f LSB, bound %.6f LSB\n", tv->name, worst,
                   tv->error_bound);
        }
        TEST_ASSERT(worst <= tv->error_bound);
        /* A non-zero error proves the reference is independent of the
         * expected outputs rather than a copy of them. */
        TEST_ASSERT(worst > 0.0);
    }
}

static void test_chunked_in_place_processing_matches_one_block(void)
{
    static q15_t buf[TV_MIX_LEN];
    size_t k;

    for (k = 0; k < TV_NUM_FILTERS; k++) {
        const tv_filter_t *tv = &tv_filters[k];
        any_filter_t f;
        size_t done;

        /* Like a DMA half-buffer callback: odd-sized chunks, filtered in
         * place, with the filter state carried from one call to the next. */
        memcpy(buf, tv_input_mix, sizeof(buf));
        TEST_ASSERT_EQ(DSP_OK, filter_init(&f, tv));
        for (done = 0; done < TV_MIX_LEN; done += CHUNK) {
            size_t n = (TV_MIX_LEN - done < CHUNK) ? (TV_MIX_LEN - done) : CHUNK;
            filter_process(&f, &buf[done], &buf[done], n);
        }
        TEST_ASSERT_EQ(TV_MIX_LEN, first_mismatch(tv->name, tv->expected_mix, buf,
                                                  TV_MIX_LEN));
    }
}

int main(void)
{
    RUN_TEST(test_every_filter_is_bit_exact_on_mix_input);
    RUN_TEST(test_every_filter_is_bit_exact_when_overloaded);
    RUN_TEST(test_error_against_scipy_stays_within_rounding_bound);
    RUN_TEST(test_chunked_in_place_processing_matches_one_block);
    return TEST_REPORT();
}
