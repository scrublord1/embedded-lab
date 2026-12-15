# 02 · Fixed-point Q15 filters

**Status:** in progress — Q15 arithmetic core and moving-average filter
done, 18 unit tests under AddressSanitizer and UndefinedBehaviorSanitizer.

A small filter library for MCUs without a floating-point unit (Cortex-M0+,
many Cortex-M3 parts) or where float is too slow for the sample rate: FIR,
IIR biquad and moving-average filters in Q15 fixed point, written in
portable C99 with no heap and no HAL dependency.

## Q15 in one table

A Q15 number is a signed 16-bit integer that means `raw / 32768`, so it
covers [-1, 1) in steps of 2^-15 ≈ 0.0000305.

| Real value | Q15 integer | Hex |
|---|---|---|
| -1.0 | -32768 | `0x8000` |
| -0.5 | -16384 | `0xC000` |
| 0.0 | 0 | `0x0000` |
| 0.5 | 16384 | `0x4000` |
| 1 − 2^-15 | 32767 | `0x7FFF` |

## What is built so far

### Q15 arithmetic — `include/q15.h`

| Function | Behaviour |
|---|---|
| `q15_add`, `q15_sub`, `q15_neg`, `q15_abs` | Saturate at -1.0 / +0.99997 instead of wrapping |
| `q15_mul` | Q15 × Q15 → Q30 in 32 bits, add 2^14, shift right 15: round to nearest, ties up; only (-1)·(-1) saturates |
| `q15_from_double`, `q15_to_double` | Coefficient set-up and tests; ties away from zero, NaN → 0, out-of-range clipped |

Why round instead of truncate: a plain `>> 15` is wrong by −0.5 LSB on
average. A recursive filter integrates that bias into a DC offset. The test
suite measures it: over 10^6 random products truncation's mean error is
−0.50 LSB and `q15_mul`'s is below 0.01 LSB.

### Moving average — `include/moving_average.h`

- O(1) per sample: an integer running sum adds the newest sample and
  subtracts the oldest. Being an integer, it is exact and never drifts.
- Window length N up to 65535, chosen so the sum always fits in 32 bits
  (65535 × 32768 < 2^31).
- Power-of-two N divides with a shift; other N with one 32-bit divide.
- Starts from zero history, like `scipy.signal.lfilter`, so it can be
  checked against Python test vectors sample for sample.

## Build and test

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

| Suite | Tests | What it proves |
|---|---|---|
| `q15` | 9 | Saturation at both ends; `q15_mul` equals an independent reference on 2 million random pairs and equals negation for all 65536 inputs times -1.0; rounding has no DC bias; float conversion is exact for every Q15 value |
| `moving_average` | 9 | Matches a recompute-from-scratch reference for 12 window lengths (1 to 1000) on 20 000 random samples; worst-case N = 65535 at full scale does not overflow; the sum is exactly 0 again after 10^6 random samples |

## Next milestones

FIR filter with a wide accumulator → IIR biquad (direct form I) → Python
script that designs filters with scipy and exports test vectors as C
headers → frequency-response plots → final README.
