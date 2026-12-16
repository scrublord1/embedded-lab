/**
 * @file fir.c
 * @brief Q15 FIR filter implementation.
 */
#include "fir.h"

/** @cond INTERNAL */
/* Fails to compile (negative array size) if >> on a negative 64-bit value
 * is not an arithmetic shift; the final rounding step relies on it. */
typedef char fir_requires_arithmetic_shift_64[((-(int64_t)8 >> 1) == -4) ? 1 : -1];
/** @endcond */

/**
 * @brief Round a Q30 accumulator to Q15 (nearest, ties up) and saturate.
 *
 * |acc| <= FIR_Q15_MAX_TAPS * 2^30 < 2^45, so adding 2^14 cannot overflow.
 * The shift is arithmetic, i.e. floor, so floor(acc / 2^15 + 0.5) is the
 * same round-half-up rule that q15_mul() uses.
 */
static q15_t fir_round_q30(int64_t acc)
{
    int64_t y = (acc + (int64_t)Q15_ROUND_HALF) >> Q15_FRAC_BITS;

    if (y > (int64_t)Q15_MAX) {
        return Q15_MAX;
    }
    if (y < (int64_t)Q15_MIN) {
        return Q15_MIN;
    }
    return (q15_t)y;
}

dsp_status_t fir_q15_init(fir_q15_t *fir, const q15_t *coeffs, q15_t *state,
                          uint16_t num_taps)
{
    if ((fir == NULL) || (coeffs == NULL) || (state == NULL) ||
        (num_taps == 0u) || (num_taps > FIR_Q15_MAX_TAPS)) {
        return DSP_EINVAL;
    }

    fir->coeffs = coeffs;
    fir->state = state;
    fir->num_taps = num_taps;
    fir_q15_reset(fir);
    return DSP_OK;
}

void fir_q15_reset(fir_q15_t *fir)
{
    uint32_t i;
    uint32_t len = FIR_Q15_STATE_LEN((uint32_t)fir->num_taps);

    for (i = 0; i < len; i++) {
        fir->state[i] = 0;
    }
    fir->pos = 0;
}

q15_t fir_q15_step(fir_q15_t *fir, q15_t x)
{
    const q15_t *h = fir->coeffs;
    const q15_t *s;
    uint16_t n = fir->num_taps;
    uint16_t k;
    int64_t acc = 0;

    /* Move the newest-sample index one slot back (wrapping N-1 -> 0 -> N-1)
     * and store x twice. state[pos + k] is then x[n - k] for k = 0..N-1. */
    fir->pos = (fir->pos == 0u) ? (uint16_t)(n - 1u) : (uint16_t)(fir->pos - 1u);
    fir->state[fir->pos] = x;
    fir->state[fir->pos + n] = x;

    /* Plain dot product over a contiguous window: one multiply-accumulate
     * per tap, Q15 x Q15 = Q30, summed exactly in 64 bits. */
    s = &fir->state[fir->pos];
    for (k = 0; k < n; k++) {
        acc += (int32_t)h[k] * (int32_t)s[k];
    }
    return fir_round_q30(acc);
}

void fir_q15_process(fir_q15_t *fir, const q15_t *in, q15_t *out, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        out[i] = fir_q15_step(fir, in[i]);
    }
}
