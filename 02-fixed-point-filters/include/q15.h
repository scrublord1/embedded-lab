/**
 * @file q15.h
 * @brief Q15 fixed-point arithmetic: saturating add, subtract, multiply.
 *
 * Q15 stores a real number in [-1, 1) as a signed 16-bit integer scaled by
 * 2^15 = 32768:
 *
 * | Real value      | Q15 integer | Hex    |
 * |-----------------|-------------|--------|
 * | -1.0            | -32768      | 0x8000 |
 * | -0.5            | -16384      | 0xC000 |
 * |  0.0            |  0          | 0x0000 |
 * |  0.5            |  16384      | 0x4000 |
 * |  0.999969...    |  32767      | 0x7FFF |
 *
 * One LSB is 2^-15 (about 30.5e-6). +1.0 itself cannot be represented; the
 * largest value is 1 - 2^-15.
 *
 * Design choices:
 * - Every operation saturates instead of wrapping. In a filter, wrap-around
 *   turns a slightly-too-large sample into a full-scale sample of the
 *   opposite sign (a loud click); saturation only clips it.
 * - q15_mul() rounds to nearest (half up) instead of truncating. Truncation
 *   is always biased towards minus infinity by 0.5 LSB on average, which a
 *   recursive filter integrates into a DC offset.
 * - The sample-path functions are static inline so the compiler can map them
 *   onto single instructions (e.g. SSAT, SMULBB on Cortex-M4).
 *
 * Portability: plain C99. Requires the compiler to implement >> on negative
 * signed integers as an arithmetic shift, which GCC, Clang, IAR and Arm
 * Compiler all do on every MCU target; a compile-time check enforces it.
 */
#ifndef Q15_H
#define Q15_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Q15 sample or coefficient: real value = raw / 32768. */
typedef int16_t q15_t;

/** @brief 32-bit intermediate for Q15 sums and products. */
typedef int32_t q31_t;

/** @brief Number of fractional bits in a Q15 value. */
#define Q15_FRAC_BITS 15

/** @brief Largest Q15 value, 1 - 2^-15. */
#define Q15_MAX ((q15_t)0x7FFF)

/** @brief Smallest Q15 value, -1.0. */
#define Q15_MIN ((q15_t)(-0x7FFF - 1))

/** @brief Half an LSB of a Q30 product, added before shifting to round. */
#define Q15_ROUND_HALF ((q31_t)1 << (Q15_FRAC_BITS - 1))

/** @cond INTERNAL */
/* Fails to compile (negative array size) if >> is not an arithmetic shift. */
typedef char q15_requires_arithmetic_shift[((-8 >> 1) == -4) ? 1 : -1];
/** @endcond */

/**
 * @brief Clamp a 32-bit value into the Q15 range.
 * @param x Value to clamp.
 * @return @p x limited to [Q15_MIN, Q15_MAX].
 */
static inline q15_t q15_sat(q31_t x)
{
    if (x > Q15_MAX) {
        return Q15_MAX;
    }
    if (x < Q15_MIN) {
        return Q15_MIN;
    }
    return (q15_t)x;
}

/**
 * @brief Saturating addition, a + b.
 * @return The sum, clipped to the Q15 range.
 */
static inline q15_t q15_add(q15_t a, q15_t b)
{
    return q15_sat((q31_t)a + (q31_t)b);
}

/**
 * @brief Saturating subtraction, a - b.
 * @return The difference, clipped to the Q15 range.
 */
static inline q15_t q15_sub(q15_t a, q15_t b)
{
    return q15_sat((q31_t)a - (q31_t)b);
}

/**
 * @brief Saturating negation, -a.
 * @return -a, except q15_neg(Q15_MIN) = Q15_MAX (since +1.0 does not exist).
 */
static inline q15_t q15_neg(q15_t a)
{
    return q15_sat(-(q31_t)a);
}

/**
 * @brief Saturating absolute value, |a|.
 * @return |a|, except q15_abs(Q15_MIN) = Q15_MAX.
 */
static inline q15_t q15_abs(q15_t a)
{
    return (a < 0) ? q15_neg(a) : a;
}

/**
 * @brief Rounding, saturating multiplication, a * b.
 *
 * The exact product of two Q15 values is a Q30 value that fits in 31 bits.
 * Adding half an LSB (2^14) and shifting right by 15 rounds it to the
 * nearest Q15 value, with ties going up. The only product that overflows is
 * (-1.0) * (-1.0) = +1.0, which saturates to Q15_MAX.
 *
 * @return round(a * b / 32768), clipped to the Q15 range.
 */
static inline q15_t q15_mul(q15_t a, q15_t b)
{
    q31_t product = (q31_t)a * (q31_t)b; /* Q30, |product| <= 2^30 */
    return q15_sat((product + Q15_ROUND_HALF) >> Q15_FRAC_BITS);
}

/**
 * @brief Convert a real number to Q15 with rounding and saturation.
 *
 * Rounds to nearest with ties away from zero, clips values outside
 * [-1, 1 - 2^-15], and maps NaN to 0. Uses double-precision maths, so it is
 * meant for coefficient set-up and test code, not for the per-sample path.
 *
 * @param x Real value.
 * @return Nearest Q15 value.
 */
q15_t q15_from_double(double x);

/**
 * @brief Convert a Q15 value to a real number (exact).
 * @param x Q15 value.
 * @return x / 32768.
 */
double q15_to_double(q15_t x);

#ifdef __cplusplus
}
#endif

#endif /* Q15_H */
