/**
 * @file moving_average.c
 * @brief Q15 moving-average filter implementation.
 */
#include "moving_average.h"

/**
 * @brief Divide the window sum by N, rounding to nearest (ties up).
 *
 * Computes floor((sum + floor(N/2)) / N). For even N that is
 * floor(sum/N + 0.5); for odd N an exact tie cannot occur, so it is plain
 * round-to-nearest. C's / truncates towards zero, so negative quotients are
 * corrected to floor. The addition cannot overflow:
 * |sum| <= 65535 * 32768 = 2^31 - 2^15, and floor(N/2) <= 32767.
 */
static q15_t ma_divide(const ma_q15_t *ma, int32_t sum)
{
    int32_t n = sum + (int32_t)(ma->length / 2u);
    int32_t len = (int32_t)ma->length;
    int32_t q;

    if (ma->pow2) {
        return (q15_t)(n >> ma->shift); /* arithmetic shift = floor */
    }

    q = n / len;
    if ((n % len != 0) && (n < 0)) {
        q -= 1;
    }
    return (q15_t)q;
}

dsp_status_t ma_q15_init(ma_q15_t *ma, q15_t *history, uint16_t length)
{
    uint8_t shift = 0;

    if ((ma == NULL) || (history == NULL) || (length == 0u)) {
        return DSP_EINVAL;
    }

    ma->history = history;
    ma->length = length;
    ma->pow2 = (length & (length - 1u)) == 0u;
    while (((uint32_t)1u << shift) < length) {
        shift++;
    }
    ma->shift = shift;
    ma_q15_reset(ma);
    return DSP_OK;
}

void ma_q15_reset(ma_q15_t *ma)
{
    uint16_t i;

    for (i = 0; i < ma->length; i++) {
        ma->history[i] = 0;
    }
    ma->sum = 0;
    ma->pos = 0;
}

q15_t ma_q15_step(ma_q15_t *ma, q15_t x)
{
    /* Replace the oldest sample and update the sum by the difference. */
    ma->sum += (int32_t)x - (int32_t)ma->history[ma->pos];
    ma->history[ma->pos] = x;

    ma->pos = (uint16_t)(ma->pos + 1u);
    if (ma->pos == ma->length) {
        ma->pos = 0;
    }
    return ma_divide(ma, ma->sum);
}

void ma_q15_process(ma_q15_t *ma, const q15_t *in, q15_t *out, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        out[i] = ma_q15_step(ma, in[i]);
    }
}
