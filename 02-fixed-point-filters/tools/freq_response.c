/**
 * @file freq_response.c
 * @brief Command-line sweep of the scipy test-vector filters, CSV on stdout.
 *
 * Usage:
 *     freq_response sweep [step]   frequency response, every step-th DFT bin
 *     freq_response mix            each filter's output for the mix input
 *
 * tools/plot_freq_response.py runs both modes and draws the plots in docs/.
 *
 * sweep: N = 4096-sample measurement after 4096 settling samples, input
 * amplitude 0.25 of full scale. 0.25 is small enough that no stage can clip
 * on any input of that size (0.25 times the largest sum of |h[n]| of any
 * cascade prefix in the vector set is below 0.75), so the rounding bound
 * from the test vectors holds. Columns:
 *
 *     filter, bin, freq        name, DFT bin k, k / N in cycles per sample
 *     gain_db, phase_deg       measured Y / X
 *     exact_db, exact_deg      exact response H of the quantised coefficients
 *     deviation_lsb            |Y - H X|, in LSB
 *     limit_lsb                2 x the filter's rounding bound: deviation
 *                              can never exceed this
 */
#include "tone_sweep.h"
#include "vector_filter.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/** @brief Measurement length N. */
#define SWEEP_LENGTH 4096u

/** @brief Settling samples before each measurement. */
#define SWEEP_SETTLE 4096u

/** @brief Input amplitude, fraction of full scale. */
#define SWEEP_AMPLITUDE 0.25

/** @brief Default distance between measured bins. */
#define SWEEP_DEFAULT_STEP 8u

/** @brief Radians to degrees. */
#define DEG_PER_RAD 57.295779513082320876798154814105

/** @brief Print the usage line and return the "bad arguments" exit code. */
static int usage(void)
{
    fprintf(stderr, "usage: freq_response sweep [step] | freq_response mix\n");
    return 2;
}

/** @brief Sweep every filter, one CSV row per filter and frequency. */
static int run_sweep(uint32_t step)
{
    size_t k;

    printf("filter,bin,freq,gain_db,phase_deg,exact_db,exact_deg,deviation_lsb,limit_lsb\n");
    for (k = 0; k < TV_NUM_FILTERS; k++) {
        const tv_filter_t *tv = &tv_filters[k];
        vector_filter_t f;
        uint32_t bin;

        if (vector_filter_init(&f, tv) != DSP_OK) {
            fprintf(stderr, "%s: cannot initialise\n", tv->name);
            return 1;
        }
        for (bin = step; bin < SWEEP_LENGTH / 2u; bin += step) {
            tone_config_t cfg = {bin, SWEEP_LENGTH, SWEEP_SETTLE, SWEEP_AMPLITUDE};
            tone_result_t res;
            tone_phasor_t measured;
            tone_phasor_t exact;
            tone_phasor_t expected_out;
            tone_phasor_t diff;

            vector_filter_reset(&f);
            if (tone_measure(&cfg, vector_filter_step, &f, &res) != DSP_OK) {
                fprintf(stderr, "%s: bad sweep configuration\n", tv->name);
                return 1;
            }
            measured = tone_transfer(&res);
            exact = vector_filter_response(tv, res.freq);
            expected_out = tone_mul(exact, res.input);
            diff.re = res.output.re - expected_out.re;
            diff.im = res.output.im - expected_out.im;
            printf("%s,%u,%.12f,%.6f,%.4f,%.6f,%.4f,%.6f,%.6f\n", tv->name, (unsigned)bin,
                   res.freq, tone_db(measured), atan2(measured.im, measured.re) * DEG_PER_RAD,
                   tone_db(exact), atan2(exact.im, exact.re) * DEG_PER_RAD, tone_abs(diff),
                   2.0 * tv->error_bound);
        }
    }
    return 0;
}

/** @brief Print every filter's output for the mix test input. */
static int run_mix(void)
{
    size_t k;
    size_t n;

    printf("filter,n,input,output\n");
    for (k = 0; k < TV_NUM_FILTERS; k++) {
        const tv_filter_t *tv = &tv_filters[k];
        vector_filter_t f;

        if (vector_filter_init(&f, tv) != DSP_OK) {
            fprintf(stderr, "%s: cannot initialise\n", tv->name);
            return 1;
        }
        for (n = 0; n < TV_MIX_LEN; n++) {
            q15_t y = vector_filter_step(&f, tv_input_mix[n]);
            printf("%s,%u,%d,%d\n", tv->name, (unsigned)n, tv_input_mix[n], y);
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    if ((argc >= 2) && (strcmp(argv[1], "sweep") == 0) && (argc <= 3)) {
        unsigned long step = SWEEP_DEFAULT_STEP;

        if (argc == 3) {
            char *end;
            step = strtoul(argv[2], &end, 10);
            if ((*end != '\0') || (step == 0ul) || (step >= SWEEP_LENGTH / 2u)) {
                return usage();
            }
        }
        return run_sweep((uint32_t)step);
    }
    if ((argc == 2) && (strcmp(argv[1], "mix") == 0)) {
        return run_mix();
    }
    return usage();
}
