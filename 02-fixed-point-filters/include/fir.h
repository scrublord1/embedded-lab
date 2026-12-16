/**
 * @file fir.h
 * @brief Q15 FIR (finite impulse response) filter with a 64-bit accumulator.
 *
 * Output y[n] is a weighted sum of the last N inputs:
 *
 *     y[n] = h[0]*x[n] + h[1]*x[n-1] + ... + h[N-1]*x[n-N+1]
 *
 * where h[0..N-1] are the N coefficients ("taps"), in the same order as the
 * b array of scipy.signal.lfilter(b, 1, x). Inputs before the first call
 * count as zero, so results can be checked against Python test vectors
 * sample for sample.
 *
 * Design choices:
 * - Wide accumulator: each Q15 x Q15 product is a Q30 value of up to 2^30,
 *   so a 32-bit accumulator can overflow after only two products. The sum is
 *   kept in 64 bits instead (Q33.30 for the largest N), which holds every
 *   possible sum of FIR_Q15_MAX_TAPS full-scale products: 32767 * 2^30 is
 *   below 2^45. Only the final result is rounded and saturated, once, so
 *   intermediate sums may go above 1.0 and come back without any error.
 *   On Cortex-M4/M7/M33 this maps onto the SMLAL/SMLALD multiply-accumulate
 *   instructions.
 * - One rounding per output: round to nearest with ties going up, the same
 *   rule as q15_mul(), so a 1-tap filter equals q15_mul() exactly.
 * - Double-write circular buffer: every new sample is stored twice, at
 *   positions p and p + N of a 2N-sample state array. The last N samples
 *   are then always the contiguous run state[p .. p + N - 1], newest first,
 *   so the inner loop is a plain dot product with no index wrap-around and
 *   no modulo, and each sample costs O(1) writes instead of shifting the
 *   whole delay line. The price is N extra samples of RAM.
 * - Caller-owned coefficient and state arrays: no heap. Coefficients are
 *   read-only and can live in flash; several filters can share one table.
 *
 * A symmetric coefficient table (h[k] == h[N-1-k]) gives linear phase: every
 * frequency is delayed by the same (N - 1) / 2 samples, so waveform shapes
 * are preserved.
 */
#ifndef FIR_H
#define FIR_H

#include "dsp_status.h"
#include "q15.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Largest supported number of taps (state array is 2N samples). */
#define FIR_Q15_MAX_TAPS 32767u

/**
 * @brief Number of state samples a filter with @p num_taps taps needs.
 * @param num_taps Number of taps N.
 */
#define FIR_Q15_STATE_LEN(num_taps) (2u * (num_taps))

/**
 * @brief FIR filter state. Treat as opaque; use the functions.
 */
typedef struct {
    const q15_t *coeffs; /**< N coefficients h[0..N-1], caller-owned. */
    q15_t *state;        /**< 2N past inputs, every sample stored twice. */
    uint16_t num_taps;   /**< Number of taps N. */
    uint16_t pos;        /**< Index of the newest sample, 0 to N-1. */
} fir_q15_t;

/**
 * @brief Initialise an FIR filter and clear its history.
 *
 * @param fir      Filter state to initialise.
 * @param coeffs   @p num_taps coefficients h[0..N-1]. Not copied: must stay
 *                 valid and unchanged for the lifetime of the filter.
 * @param state    Caller-owned buffer of FIR_Q15_STATE_LEN(num_taps)
 *                 samples. Must stay valid for the lifetime of the filter.
 * @param num_taps Number of taps N, 1 to FIR_Q15_MAX_TAPS.
 * @return DSP_OK, or DSP_EINVAL if a pointer is NULL or @p num_taps is 0 or
 *         larger than FIR_Q15_MAX_TAPS.
 */
dsp_status_t fir_q15_init(fir_q15_t *fir, const q15_t *coeffs, q15_t *state,
                          uint16_t num_taps);

/**
 * @brief Forget all past inputs, as if the filter had just been initialised.
 * @param fir Initialised filter.
 */
void fir_q15_reset(fir_q15_t *fir);

/**
 * @brief Filter one sample.
 * @param fir Initialised filter.
 * @param x   New input sample.
 * @return round(sum of h[k] * x[n-k]) in Q15, clipped to the Q15 range.
 */
q15_t fir_q15_step(fir_q15_t *fir, q15_t x);

/**
 * @brief Filter a block of samples.
 *
 * Equivalent to calling fir_q15_step() on each sample in order.
 * @p in and @p out may point to the same buffer (in-place filtering).
 *
 * @param fir Initialised filter.
 * @param in  @p n input samples.
 * @param out @p n output samples.
 * @param n   Number of samples.
 */
void fir_q15_process(fir_q15_t *fir, const q15_t *in, q15_t *out, size_t n);

#ifdef __cplusplus
}
#endif

#endif /* FIR_H */
