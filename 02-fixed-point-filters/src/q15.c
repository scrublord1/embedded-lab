/**
 * @file q15.c
 * @brief Conversions between Q15 and double.
 */
#include "q15.h"

#include <math.h>

/** @brief Scale factor between a real value and its Q15 integer. */
#define Q15_SCALE 32768.0

q15_t q15_from_double(double x)
{
    double scaled;

    if (x != x) { /* NaN compares unequal to itself */
        return 0;
    }

    /* Multiplying by a power of two is exact. C99 round() rounds ties away
     * from zero without the classic floor(x + 0.5) bug, where the largest
     * double below 0.5 plus 0.5 rounds up to 1.0 and gives a wrong answer. */
    scaled = round(x * Q15_SCALE);

    /* Clamp before converting: casting an out-of-range double to an
     * integer is undefined behaviour in C. */
    if (scaled >= (double)Q15_MAX) {
        return Q15_MAX;
    }
    if (scaled <= (double)Q15_MIN) {
        return Q15_MIN;
    }
    return (q15_t)scaled;
}

double q15_to_double(q15_t x)
{
    return (double)x / Q15_SCALE;
}
