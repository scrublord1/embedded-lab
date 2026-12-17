/**
 * @file biquad.h
 * @brief Q15 IIR filter as a cascade of biquads in direct form I.
 *
 * A biquad is a second-order IIR (infinite impulse response) section:
 *
 *     y[n] = b0*x[n] + b1*x[n-1] + b2*x[n-2] - a1*y[n-1] - a2*y[n-2]
 *
 * It feeds its own past outputs back in, so a handful of coefficients gives
 * a sharp response that an FIR would need dozens of taps for. Higher-order
 * IIR filters are built as a cascade of biquads: the output of stage k is
 * the input of stage k + 1. This is the same "second-order sections" form
 * as scipy.signal.butter(..., output='sos') and sosfilt(), and the
 * coefficients use scipy's sign convention (the a terms are subtracted),
 * so a scipy design can be copied in directly.
 *
 * Coefficient format: biquad coefficients do not fit in [-1, 1). For a pole
 * pair at radius r and angle w, a1 = -2*r*cos(w), which approaches -2 for a
 * low-frequency filter, and a high-pass has b1 = -2*b0. Every coefficient is
 * therefore stored as a Q15 integer scaled down by 2^post_shift:
 *
 *     real coefficient = raw / 2^(15 - post_shift)
 *
 * post_shift = 1 (Q14, range [-2, 2)) covers low-pass, high-pass, band-pass
 * and notch designs; post_shift = 2 (Q13, range [-4, 4)) leaves room for
 * peaking and shelving EQ sections that boost. Each extra bit of range costs
 * one bit of coefficient precision.
 *
 * Design choices:
 * - Direct form I: the stage stores its last two inputs and last two
 *   outputs, all of them ordinary Q15 samples. Every multiply-accumulate is
 *   summed exactly and the result is rounded once per stage, so the stage
 *   has a single quantisation point and no internal node that can overflow.
 *   (Direct form II stores an internal signal w[n] = x[n] / A(z), which can
 *   be far larger than the input for a sharp filter and needs extra
 *   headroom to avoid clipping inside the filter.)
 * - 64-bit accumulator: five Q15 x Q(15 - s) products can reach 5 * 2^30 in
 *   magnitude, more than a 32-bit integer holds. The sum is exact in 64
 *   bits; on Cortex-M4/M7/M33 this is the SMLALD dual multiply-accumulate.
 * - Round to nearest (ties up) and saturate, once per stage: the same rule
 *   as q15_mul(). Saturation keeps an overloaded filter clipping rather
 *   than wrapping, which in a recursive filter would feed a full-scale
 *   wrong-sign sample back into the next outputs.
 * - Caller-owned coefficient and state arrays: no heap. Coefficients are
 *   read-only and can live in flash.
 *
 * Fixed-point caveats the caller must respect:
 * - Quantising coefficients moves the poles slightly. A pole pair designed
 *   very close to the unit circle (very low cut-off or very high Q) can end
 *   up on or outside it after rounding. Check the quantised a1, a2: the
 *   section is stable only if |a2| < 1 and |a1| < 1 + a2.
 * - Rounding inside the feedback loop can leave a self-sustaining output
 *   (a "limit cycle") after the input goes to zero: a constant offset for
 *   low-frequency poles, an oscillation otherwise. With zero input each
 *   output is the previous outputs fed back plus a rounding error of at
 *   most 0.5 LSB, so the limit cycle can never exceed 0.5 LSB times the sum
 *   of |h[n]|, where h is the impulse response of 1 / (1 + a1 z^-1 + a2 z^-2).
 *   For mid-band poles that is a few LSB; for a pole pair at radius 0.995
 *   and 0.01 rad/sample the unit tests measure a stuck offset of 4015 LSB
 *   (12 % of full scale). Keep Q15 biquads away from very low cut-offs, or
 *   decimate first.
 */
#ifndef BIQUAD_H
#define BIQUAD_H

#include "dsp_status.h"
#include "q15.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Coefficients per stage, stored in the order b0, b1, b2, a1, a2. */
#define BIQUAD_Q15_COEFFS_PER_STAGE 5u

/** @brief State samples per stage, stored as x[n-1], x[n-2], y[n-1], y[n-2]. */
#define BIQUAD_Q15_STATE_PER_STAGE 4u

/** @brief Largest supported post_shift (coefficient range [-2^14, 2^14)). */
#define BIQUAD_Q15_MAX_POST_SHIFT 14u

/**
 * @brief Number of coefficients a cascade of @p num_stages biquads needs.
 * @param num_stages Number of second-order stages.
 */
#define BIQUAD_Q15_COEFF_LEN(num_stages) (BIQUAD_Q15_COEFFS_PER_STAGE * (num_stages))

/**
 * @brief Number of state samples a cascade of @p num_stages biquads needs.
 * @param num_stages Number of second-order stages.
 */
#define BIQUAD_Q15_STATE_LEN(num_stages) (BIQUAD_Q15_STATE_PER_STAGE * (num_stages))

/**
 * @brief Biquad cascade state. Treat as opaque; use the functions.
 */
typedef struct {
    const q15_t *coeffs; /**< 5 coefficients per stage, caller-owned. */
    q15_t *state;        /**< 4 past samples per stage, caller-owned. */
    uint16_t num_stages; /**< Number of cascaded second-order stages. */
    uint8_t post_shift;  /**< Coefficients are scaled down by 2^post_shift. */
} biquad_q15_t;

/**
 * @brief Initialise a biquad cascade and clear its history.
 *
 * @param bq         Filter state to initialise.
 * @param coeffs     BIQUAD_Q15_COEFF_LEN(num_stages) coefficients, stage by
 *                   stage, each stage as {b0, b1, b2, a1, a2} in scipy's
 *                   sign convention, scaled as described for @p post_shift.
 *                   Not copied: must stay valid and unchanged for the
 *                   lifetime of the filter.
 * @param state      Caller-owned buffer of BIQUAD_Q15_STATE_LEN(num_stages)
 *                   samples. Must stay valid for the lifetime of the filter.
 * @param num_stages Number of stages, at least 1. A filter of order M needs
 *                   ceil(M / 2) stages.
 * @param post_shift Coefficient scaling, 0 to BIQUAD_Q15_MAX_POST_SHIFT: a
 *                   raw coefficient c means c / 2^(15 - post_shift).
 * @return DSP_OK, or DSP_EINVAL if a pointer is NULL, @p num_stages is 0 or
 *         @p post_shift is larger than BIQUAD_Q15_MAX_POST_SHIFT.
 */
dsp_status_t biquad_q15_init(biquad_q15_t *bq, const q15_t *coeffs, q15_t *state,
                             uint16_t num_stages, uint8_t post_shift);

/**
 * @brief Forget all past inputs and outputs, as if just initialised.
 * @param bq Initialised filter.
 */
void biquad_q15_reset(biquad_q15_t *bq);

/**
 * @brief Filter one sample through every stage.
 * @param bq Initialised filter.
 * @param x  New input sample.
 * @return Output of the last stage, in Q15.
 */
q15_t biquad_q15_step(biquad_q15_t *bq, q15_t x);

/**
 * @brief Filter a block of samples.
 *
 * Equivalent to calling biquad_q15_step() on each sample in order.
 * @p in and @p out may point to the same buffer (in-place filtering).
 *
 * @param bq  Initialised filter.
 * @param in  @p n input samples.
 * @param out @p n output samples.
 * @param n   Number of samples.
 */
void biquad_q15_process(biquad_q15_t *bq, const q15_t *in, q15_t *out, size_t n);

/**
 * @brief Quantise a real coefficient for a given post_shift.
 *
 * Returns round(value * 2^(15 - post_shift)), clipped to the Q15 range.
 * Uses double-precision maths, so it is meant for coefficient set-up and
 * test code, not for the per-sample path.
 *
 * @param value      Real coefficient, e.g. from scipy or a cookbook formula.
 * @param post_shift Coefficient scaling, 0 to BIQUAD_Q15_MAX_POST_SHIFT.
 * @return Raw Q15 coefficient.
 */
q15_t biquad_q15_coeff_from_double(double value, uint8_t post_shift);

#ifdef __cplusplus
}
#endif

#endif /* BIQUAD_H */
