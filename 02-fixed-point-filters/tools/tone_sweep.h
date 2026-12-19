/**
 * @file tone_sweep.h
 * @brief Measure a Q15 filter's frequency response by feeding it sine waves.
 *
 * Host-only analysis code (uses double and libm); it is not part of the
 * firmware library. It answers one question: what does the real fixed-point
 * code do to a sine wave at frequency f? That is the frequency response a
 * scope or a spectrum analyser would show on the target, including every
 * rounding the integer code does.
 *
 * Method for one frequency (a "single-bin DFT"):
 *
 * 1. Pick the test frequency f = k / N cycles per sample, where N is the
 *    measurement length. Then exactly k periods fit in N samples, and the
 *    measurement has no spectral leakage: other frequencies, such as
 *    harmonics made by rounding, contribute exactly zero to bin k.
 * 2. Run x[n] = round(A * sin(2 pi f n)) through the filter for `settle`
 *    samples and discard the output, so the start-up transient dies away.
 * 3. Run N more samples and correlate both input and output with
 *    e^(-j 2 pi f m):
 *
 *        X = (2 / N) * sum x[m] * e^(-j 2 pi f m)      (same for Y)
 *
 *    For x = A cos(2 pi f m + phi) this gives X = A e^(j phi): the length
 *    of the phasor is the amplitude, its angle the phase.
 * 4. The measured transfer function at f is Y / X. Dividing by the measured
 *    X, not the ideal A, cancels the rounding of the input sine itself.
 *
 * The tone_response_*() functions compute the exact transfer function H(f)
 * of the same integer coefficients in double precision. If the fixed-point
 * output differs from the exact filter's output by at most B LSB in every
 * sample, the single-bin DFT of that difference is at most 2B in magnitude,
 * so |Y - H X| <= 2B. The unit tests check exactly that.
 */
#ifndef TONE_SWEEP_H
#define TONE_SWEEP_H

#include "dsp_status.h"
#include "q15.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Largest supported measurement length N, in samples. */
#define TONE_MAX_LENGTH 65536u

/** @brief A complex number: amplitude and phase of one frequency. */
typedef struct {
    double re; /**< Real part. */
    double im; /**< Imaginary part. */
} tone_phasor_t;

/**
 * @brief Filter under test: process one Q15 sample, return one Q15 sample.
 * @param ctx The filter object passed to tone_measure().
 * @param x   Input sample.
 * @return Output sample.
 */
typedef q15_t (*tone_step_fn)(void *ctx, q15_t x);

/** @brief One frequency to measure. */
typedef struct {
    uint32_t bin;     /**< k: test frequency is k / length cycles per sample, 1 to length/2 - 1. */
    uint32_t length;  /**< N: samples measured after settling, 4 to TONE_MAX_LENGTH. */
    uint32_t settle;  /**< Samples run first and discarded (start-up transient). */
    double amplitude; /**< Peak of the input sine as a fraction of full scale, (0, 1]. */
} tone_config_t;

/** @brief Result of one measurement, both phasors in LSB (1 LSB = 2^-15). */
typedef struct {
    double freq;          /**< Test frequency k / N, cycles per sample. */
    tone_phasor_t input;  /**< Input sine at the test frequency. */
    tone_phasor_t output; /**< Filter output at the test frequency. */
} tone_result_t;

/**
 * @brief Measure one frequency.
 *
 * Runs settle + length samples through @p step. The filter is not reset:
 * the caller resets it first if each frequency must start from silence.
 *
 * @param cfg  Frequency, lengths and amplitude.
 * @param step Filter function.
 * @param ctx  Filter object, passed to @p step unchanged.
 * @param res  Receives the input and output phasors.
 * @return DSP_OK, or DSP_EINVAL if a pointer is NULL, @p cfg->length is
 *         outside [4, TONE_MAX_LENGTH], @p cfg->bin is not between 1 and
 *         length/2 - 1 (DC and fs/2 cannot be measured with a sine), or
 *         the amplitude is outside (0, 1].
 */
dsp_status_t tone_measure(const tone_config_t *cfg, tone_step_fn step, void *ctx,
                          tone_result_t *res);

/**
 * @brief Measured transfer function Y / X at the test frequency.
 * @param res Result of tone_measure().
 * @return Complex gain: magnitude 1 and angle 0 mean "passed unchanged".
 */
tone_phasor_t tone_transfer(const tone_result_t *res);

/** @brief Complex product a * b. */
tone_phasor_t tone_mul(tone_phasor_t a, tone_phasor_t b);

/** @brief Magnitude |p|. */
double tone_abs(tone_phasor_t p);

/**
 * @brief Magnitude in decibels, 20 * log10(|p|).
 * @return -HUGE_VAL for p = 0.
 */
double tone_db(tone_phasor_t p);

/**
 * @brief Exact response of FIR coefficients: sum of (h[k] / 2^15) e^(-j w k).
 * @param coeffs   Q15 taps, as passed to fir_q15_init().
 * @param num_taps Number of taps.
 * @param freq     Frequency in cycles per sample (w = 2 pi freq).
 */
tone_phasor_t tone_response_fir(const q15_t *coeffs, uint16_t num_taps, double freq);

/**
 * @brief Exact response of an N-sample moving average: (1/N) sum e^(-j w k).
 * @param length Window length N, at least 1.
 * @param freq   Frequency in cycles per sample.
 */
tone_phasor_t tone_response_moving_average(uint16_t length, double freq);

/**
 * @brief Exact response of a biquad cascade: product of B_k(z) / A_k(z).
 * @param coeffs     Raw coefficients as passed to biquad_q15_init().
 * @param num_stages Number of stages.
 * @param post_shift Coefficient post-shift: raw c means c / 2^(15 - post_shift).
 * @param freq       Frequency in cycles per sample.
 */
tone_phasor_t tone_response_biquad(const q15_t *coeffs, uint16_t num_stages,
                                   uint8_t post_shift, double freq);

#ifdef __cplusplus
}
#endif

#endif /* TONE_SWEEP_H */
