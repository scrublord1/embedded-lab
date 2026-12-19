/**
 * @file tone_sweep.c
 * @brief Single-bin DFT frequency-response measurement and exact responses.
 */
#include "tone_sweep.h"

#include "biquad.h"

#include <math.h>
#include <stddef.h>

/** @brief 2 pi, written out because M_PI is not part of C99. */
#define TONE_TWO_PI 6.283185307179586476925286766559

/** @brief e^(j * angle). */
static tone_phasor_t tone_unit(double angle)
{
    tone_phasor_t p;

    p.re = cos(angle);
    p.im = sin(angle);
    return p;
}

/** @brief Complex quotient a / b (b must not be zero). */
static tone_phasor_t tone_div(tone_phasor_t a, tone_phasor_t b)
{
    double den = (b.re * b.re) + (b.im * b.im);
    tone_phasor_t q;

    q.re = ((a.re * b.re) + (a.im * b.im)) / den;
    q.im = ((a.im * b.re) - (a.re * b.im)) / den;
    return q;
}

dsp_status_t tone_measure(const tone_config_t *cfg, tone_step_fn step, void *ctx,
                          tone_result_t *res)
{
    uint64_t total;
    uint64_t n;
    double xr = 0.0;
    double xi = 0.0;
    double yr = 0.0;
    double yi = 0.0;
    double scale;

    if ((cfg == NULL) || (step == NULL) || (res == NULL) ||
        (cfg->length < 4u) || (cfg->length > TONE_MAX_LENGTH) ||
        (cfg->bin < 1u) || (cfg->bin >= cfg->length / 2u) ||
        !(cfg->amplitude > 0.0) || (cfg->amplitude > 1.0)) {
        return DSP_EINVAL;
    }

    total = (uint64_t)cfg->settle + cfg->length;
    for (n = 0; n < total; n++) {
        /* The phase of sample n is 2 pi (k n mod N) / N. Reducing k n modulo N
         * in integers first keeps the angle small and exact, so sample n of a
         * long run is as accurate as sample 0. */
        uint64_t idx = ((uint64_t)cfg->bin * n) % cfg->length;
        double angle = TONE_TWO_PI * (double)idx / (double)cfg->length;
        double c = cos(angle);
        double s = sin(angle);
        q15_t x = q15_from_double(cfg->amplitude * s);
        q15_t y = step(ctx, x);

        if (n >= cfg->settle) {
            /* Accumulate x * e^(-j angle) = x * (cos - j sin). */
            xr += (double)x * c;
            xi -= (double)x * s;
            yr += (double)y * c;
            yi -= (double)y * s;
        }
    }

    scale = 2.0 / (double)cfg->length;
    res->freq = (double)cfg->bin / (double)cfg->length;
    res->input.re = xr * scale;
    res->input.im = xi * scale;
    res->output.re = yr * scale;
    res->output.im = yi * scale;
    return DSP_OK;
}

tone_phasor_t tone_transfer(const tone_result_t *res)
{
    return tone_div(res->output, res->input);
}

tone_phasor_t tone_mul(tone_phasor_t a, tone_phasor_t b)
{
    tone_phasor_t p;

    p.re = (a.re * b.re) - (a.im * b.im);
    p.im = (a.re * b.im) + (a.im * b.re);
    return p;
}

double tone_abs(tone_phasor_t p)
{
    return hypot(p.re, p.im);
}

double tone_db(tone_phasor_t p)
{
    double mag = tone_abs(p);

    return (mag > 0.0) ? 20.0 * log10(mag) : -HUGE_VAL;
}

tone_phasor_t tone_response_fir(const q15_t *coeffs, uint16_t num_taps, double freq)
{
    tone_phasor_t h = {0.0, 0.0};
    uint16_t k;

    for (k = 0; k < num_taps; k++) {
        tone_phasor_t e = tone_unit(-TONE_TWO_PI * freq * (double)k);
        double c = (double)coeffs[k] / 32768.0;

        h.re += c * e.re;
        h.im += c * e.im;
    }
    return h;
}

tone_phasor_t tone_response_moving_average(uint16_t length, double freq)
{
    tone_phasor_t h = {0.0, 0.0};
    uint16_t k;

    for (k = 0; k < length; k++) {
        tone_phasor_t e = tone_unit(-TONE_TWO_PI * freq * (double)k);

        h.re += e.re;
        h.im += e.im;
    }
    h.re /= (double)length;
    h.im /= (double)length;
    return h;
}

tone_phasor_t tone_response_biquad(const q15_t *coeffs, uint16_t num_stages,
                                   uint8_t post_shift, double freq)
{
    tone_phasor_t h = {1.0, 0.0};
    tone_phasor_t z1 = tone_unit(-TONE_TWO_PI * freq);       /* z^-1 */
    tone_phasor_t z2 = tone_unit(-2.0 * TONE_TWO_PI * freq); /* z^-2 */
    double unit = ldexp(1.0, 15 - (int)post_shift);
    uint16_t s;

    for (s = 0; s < num_stages; s++) {
        const q15_t *c = &coeffs[(size_t)s * BIQUAD_Q15_COEFFS_PER_STAGE];
        double b0 = (double)c[0] / unit;
        double b1 = (double)c[1] / unit;
        double b2 = (double)c[2] / unit;
        double a1 = (double)c[3] / unit;
        double a2 = (double)c[4] / unit;
        tone_phasor_t num;
        tone_phasor_t den;

        /* B(z) = b0 + b1 z^-1 + b2 z^-2, A(z) = 1 + a1 z^-1 + a2 z^-2. */
        num.re = b0 + (b1 * z1.re) + (b2 * z2.re);
        num.im = (b1 * z1.im) + (b2 * z2.im);
        den.re = 1.0 + (a1 * z1.re) + (a2 * z2.re);
        den.im = (a1 * z1.im) + (a2 * z2.im);
        h = tone_mul(h, tone_div(num, den));
    }
    return h;
}
