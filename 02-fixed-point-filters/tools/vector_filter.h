/**
 * @file vector_filter.h
 * @brief Run any filter from the scipy test-vector set through the library.
 *
 * test/vectors/filter_vectors.h describes seven filters of three kinds
 * (moving average, FIR, biquad cascade). This wrapper hides the kind so the
 * sweep tool and its tests can treat them all as "a Q15 filter with a step
 * function and an exact frequency response".
 */
#ifndef VECTOR_FILTER_H
#define VECTOR_FILTER_H

#include "biquad.h"
#include "fir.h"
#include "moving_average.h"
#include "tone_sweep.h"
#include "vectors/filter_vectors.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief State samples that are enough for every filter in the vector set. */
#define VECTOR_FILTER_MAX_STATE 256u

/** @brief One library filter of any kind, with its own state buffer. */
typedef struct {
    const tv_filter_t *tv;                  /**< Description and coefficients. */
    ma_q15_t ma;                            /**< Used when kind is TV_MOVING_AVERAGE. */
    fir_q15_t fir;                          /**< Used when kind is TV_FIR. */
    biquad_q15_t bq;                        /**< Used when kind is TV_BIQUAD. */
    q15_t state[VECTOR_FILTER_MAX_STATE];   /**< History for whichever is used. */
} vector_filter_t;

/**
 * @brief Initialise the library filter that @p tv describes.
 * @return DSP_OK, or DSP_EINVAL for a NULL pointer, an unknown kind or a
 *         filter that needs more than VECTOR_FILTER_MAX_STATE state samples.
 */
dsp_status_t vector_filter_init(vector_filter_t *f, const tv_filter_t *tv);

/** @brief Clear the filter's history, as if just initialised. */
void vector_filter_reset(vector_filter_t *f);

/**
 * @brief Filter one sample. Matches tone_step_fn, so it can be swept.
 * @param ctx A vector_filter_t initialised with vector_filter_init().
 * @param x   Input sample.
 * @return Output sample.
 */
q15_t vector_filter_step(void *ctx, q15_t x);

/**
 * @brief Exact frequency response of the filter's quantised coefficients.
 * @param tv   Filter description.
 * @param freq Frequency in cycles per sample.
 */
tone_phasor_t vector_filter_response(const tv_filter_t *tv, double freq);

#ifdef __cplusplus
}
#endif

#endif /* VECTOR_FILTER_H */
