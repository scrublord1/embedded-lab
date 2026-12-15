/**
 * @file moving_average.h
 * @brief Q15 moving-average (boxcar) filter with an exact running sum.
 *
 * Output y[n] is the mean of the last N inputs:
 *
 *     y[n] = (x[n] + x[n-1] + ... + x[n-N+1]) / N
 *
 * Inputs before the first call count as zero, which is the same start-up
 * behaviour as scipy.signal.lfilter() with zero initial state, so results
 * can be checked against Python test vectors sample for sample.
 *
 * Design choices:
 * - O(1) per sample: a running sum adds the new sample and subtracts the
 *   one leaving the window, instead of re-adding N samples.
 * - The running sum is an integer, so it is exact and never drifts. (A
 *   floating-point running sum collects a little rounding error on every
 *   add/subtract and slowly wanders away from the true window sum.)
 * - N is limited to 65535 so the sum always fits in 32 bits:
 *   65535 * 32768 < 2^31. No 64-bit maths is needed on a 32-bit MCU.
 * - When N is a power of two the division is a shift; otherwise it is one
 *   32-bit divide (hardware SDIV on Cortex-M3/M4/M33, a few cycles).
 * - The result is rounded to nearest with ties going up, matching
 *   q15_mul(). The mean of Q15 values is always inside the Q15 range, so no
 *   saturation is needed.
 * - Caller-owned history buffer: no heap.
 *
 * Group delay is (N - 1) / 2 samples, the price of the smoothing.
 */
#ifndef MOVING_AVERAGE_H
#define MOVING_AVERAGE_H

#include "dsp_status.h"
#include "q15.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Largest supported window length. */
#define MA_Q15_MAX_LENGTH 65535u

/**
 * @brief Moving-average filter state. Treat as opaque; use the functions.
 */
typedef struct {
    q15_t *history;  /**< Last @c length inputs, used as a circular buffer. */
    int32_t sum;     /**< Exact sum of every sample in @c history. */
    uint16_t length; /**< Window length N. */
    uint16_t pos;    /**< Slot holding the oldest sample (next to replace). */
    uint8_t shift;   /**< log2(N), valid when @c pow2 is true. */
    bool pow2;       /**< True when N is a power of two. */
} ma_q15_t;

/**
 * @brief Initialise a moving-average filter and clear its history.
 *
 * @param ma      Filter state to initialise.
 * @param history Caller-owned buffer of @p length samples. Must stay valid
 *                for the lifetime of the filter.
 * @param length  Window length N, 1 to MA_Q15_MAX_LENGTH. N = 1 passes the
 *                input through unchanged.
 * @return DSP_OK, or DSP_EINVAL if a pointer is NULL or @p length is 0.
 */
dsp_status_t ma_q15_init(ma_q15_t *ma, q15_t *history, uint16_t length);

/**
 * @brief Forget all past inputs, as if the filter had just been initialised.
 * @param ma Initialised filter.
 */
void ma_q15_reset(ma_q15_t *ma);

/**
 * @brief Filter one sample.
 * @param ma Initialised filter.
 * @param x  New input sample.
 * @return Mean of the last N inputs, rounded to nearest.
 */
q15_t ma_q15_step(ma_q15_t *ma, q15_t x);

/**
 * @brief Filter a block of samples.
 *
 * Equivalent to calling ma_q15_step() on each sample in order.
 * @p in and @p out may point to the same buffer (in-place filtering).
 *
 * @param ma  Initialised filter.
 * @param in  @p n input samples.
 * @param out @p n output samples.
 * @param n   Number of samples.
 */
void ma_q15_process(ma_q15_t *ma, const q15_t *in, q15_t *out, size_t n);

#ifdef __cplusplus
}
#endif

#endif /* MOVING_AVERAGE_H */
