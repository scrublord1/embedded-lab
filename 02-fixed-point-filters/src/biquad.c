/**
 * @file biquad.c
 * @brief Q15 biquad cascade (direct form I) implementation.
 */
#include "biquad.h"

#include <math.h>

/** @cond INTERNAL */
/* Fails to compile (negative array size) if >> on a negative 64-bit value
 * is not an arithmetic shift; the rounding step relies on it. */
typedef char biquad_requires_arithmetic_shift_64[((-(int64_t)8 >> 1) == -4) ? 1 : -1];
/** @endcond */

/** @brief Index of each past sample inside a stage's 4-sample state. */
enum {
    BQ_X1 = 0, /**< x[n-1] */
    BQ_X2 = 1, /**< x[n-2] */
    BQ_Y1 = 2, /**< y[n-1] */
    BQ_Y2 = 3  /**< y[n-2] */
};

/**
 * @brief Round a Q(30 - s) accumulator to Q15 (nearest, ties up), saturate.
 *
 * @param acc   Exact sum of products, scaled by 2^(30 - s).
 * @param shift 15 - s, between 1 and 15.
 *
 * |acc| <= 5 * 2^30, so adding half an LSB cannot overflow 64 bits. The
 * shift is arithmetic, i.e. floor, so this is floor(acc / 2^shift + 0.5),
 * the same round-half-up rule as q15_mul().
 */
static q15_t biquad_round(int64_t acc, unsigned shift)
{
    int64_t y = (acc + ((int64_t)1 << (shift - 1u))) >> shift;

    if (y > (int64_t)Q15_MAX) {
        return Q15_MAX;
    }
    if (y < (int64_t)Q15_MIN) {
        return Q15_MIN;
    }
    return (q15_t)y;
}

dsp_status_t biquad_q15_init(biquad_q15_t *bq, const q15_t *coeffs, q15_t *state,
                             uint16_t num_stages, uint8_t post_shift)
{
    if ((bq == NULL) || (coeffs == NULL) || (state == NULL) ||
        (num_stages == 0u) || (post_shift > BIQUAD_Q15_MAX_POST_SHIFT)) {
        return DSP_EINVAL;
    }

    bq->coeffs = coeffs;
    bq->state = state;
    bq->num_stages = num_stages;
    bq->post_shift = post_shift;
    biquad_q15_reset(bq);
    return DSP_OK;
}

void biquad_q15_reset(biquad_q15_t *bq)
{
    uint32_t i;
    uint32_t len = BIQUAD_Q15_STATE_LEN((uint32_t)bq->num_stages);

    for (i = 0; i < len; i++) {
        bq->state[i] = 0;
    }
}

q15_t biquad_q15_step(biquad_q15_t *bq, q15_t x)
{
    const q15_t *c = bq->coeffs;
    q15_t *s = bq->state;
    unsigned shift = (unsigned)Q15_FRAC_BITS - (unsigned)bq->post_shift;
    uint16_t stage;

    for (stage = 0; stage < bq->num_stages; stage++) {
        int64_t acc;
        q15_t y;

        /* Five products, each Q15 x Q(15 - s) = Q(30 - s), summed exactly.
         * The a terms are subtracted (scipy convention). */
        acc = (int64_t)((int32_t)c[0] * (int32_t)x);
        acc += (int64_t)((int32_t)c[1] * (int32_t)s[BQ_X1]);
        acc += (int64_t)((int32_t)c[2] * (int32_t)s[BQ_X2]);
        acc -= (int64_t)((int32_t)c[3] * (int32_t)s[BQ_Y1]);
        acc -= (int64_t)((int32_t)c[4] * (int32_t)s[BQ_Y2]);

        /* The single quantisation point of the stage. */
        y = biquad_round(acc, shift);

        /* Shift the delay lines by one sample. */
        s[BQ_X2] = s[BQ_X1];
        s[BQ_X1] = x;
        s[BQ_Y2] = s[BQ_Y1];
        s[BQ_Y1] = y;

        /* This stage's output is the next stage's input. */
        x = y;
        c += BIQUAD_Q15_COEFFS_PER_STAGE;
        s += BIQUAD_Q15_STATE_PER_STAGE;
    }
    return x;
}

void biquad_q15_process(biquad_q15_t *bq, const q15_t *in, q15_t *out, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        out[i] = biquad_q15_step(bq, in[i]);
    }
}

q15_t biquad_q15_coeff_from_double(double value, uint8_t post_shift)
{
    /* Scaling by a power of two is exact in double, so the only rounding is
     * the one inside q15_from_double(). */
    return q15_from_double(ldexp(value, -(int)post_shift));
}
