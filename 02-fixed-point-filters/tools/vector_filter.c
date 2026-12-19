/**
 * @file vector_filter.c
 * @brief Kind-independent wrapper around the test-vector filters.
 */
#include "vector_filter.h"

#include <stdint.h>

dsp_status_t vector_filter_init(vector_filter_t *f, const tv_filter_t *tv)
{
    uint32_t need;

    if ((f == NULL) || (tv == NULL)) {
        return DSP_EINVAL;
    }
    f->tv = tv;
    switch (tv->kind) {
    case TV_MOVING_AVERAGE:
        need = tv->length;
        break;
    case TV_FIR:
        need = FIR_Q15_STATE_LEN((uint32_t)tv->length);
        break;
    case TV_BIQUAD:
        need = BIQUAD_Q15_STATE_LEN((uint32_t)tv->length);
        break;
    default:
        return DSP_EINVAL;
    }
    if (need > VECTOR_FILTER_MAX_STATE) {
        return DSP_EINVAL;
    }

    switch (tv->kind) {
    case TV_MOVING_AVERAGE:
        return ma_q15_init(&f->ma, f->state, tv->length);
    case TV_FIR:
        return fir_q15_init(&f->fir, tv->coeffs, f->state, tv->length);
    default:
        return biquad_q15_init(&f->bq, tv->coeffs, f->state, tv->length, tv->post_shift);
    }
}

void vector_filter_reset(vector_filter_t *f)
{
    switch (f->tv->kind) {
    case TV_MOVING_AVERAGE:
        ma_q15_reset(&f->ma);
        break;
    case TV_FIR:
        fir_q15_reset(&f->fir);
        break;
    default:
        biquad_q15_reset(&f->bq);
        break;
    }
}

q15_t vector_filter_step(void *ctx, q15_t x)
{
    vector_filter_t *f = (vector_filter_t *)ctx;

    switch (f->tv->kind) {
    case TV_MOVING_AVERAGE:
        return ma_q15_step(&f->ma, x);
    case TV_FIR:
        return fir_q15_step(&f->fir, x);
    default:
        return biquad_q15_step(&f->bq, x);
    }
}

tone_phasor_t vector_filter_response(const tv_filter_t *tv, double freq)
{
    switch (tv->kind) {
    case TV_MOVING_AVERAGE:
        return tone_response_moving_average(tv->length, freq);
    case TV_FIR:
        return tone_response_fir(tv->coeffs, tv->length, freq);
    default:
        return tone_response_biquad(tv->coeffs, tv->length, tv->post_shift, freq);
    }
}
