# 02 · Fixed-point Q15 filters

**Status:** in progress — Q15 arithmetic core, moving-average, FIR and
IIR biquad filters done and checked against scipy-designed test vectors,
45 unit tests under AddressSanitizer and UndefinedBehaviorSanitizer plus
12 pytest checks for the vector generator.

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

### FIR filter — `include/fir.h`

`y[n] = h[0]·x[n] + h[1]·x[n-1] + … + h[N-1]·x[n-N+1]`, coefficients in the
same order as scipy's `lfilter(b, 1, x)`.

- **64-bit accumulator.** One Q15 × Q15 product can be as large as 2^30, so
  a 32-bit sum can overflow after two taps. The sum of up to 32767 products
  is kept exactly in 64 bits (below 2^45) and rounded and saturated once at
  the end, so partial sums may go above 1.0 and come back without error.
  On Cortex-M4/M7/M33 this is the SMLAL/SMLALD multiply-accumulate.
- **Double-write circular buffer.** Each new sample is stored at `p` and
  `p + N` in a 2N-sample state array, so the last N samples are always the
  contiguous run `state[p … p+N-1]`. The inner loop is a plain dot product:
  no modulo, no wrap check, no shifting of the delay line.
- **Same rounding as `q15_mul`.** Round to nearest, ties up, once per
  output; a 1-tap FIR equals `q15_mul` for every input.
- Coefficients are `const` and caller-owned, so tables can live in flash.

A test-designed 63-tap Hamming low-pass (cut-off 0.1 fs) with Q15
coefficients measures +0.02 dB at 0.02 fs and −64.3 dB at 0.25 fs.

### IIR biquad cascade — `include/biquad.h`

`y[n] = b0·x[n] + b1·x[n-1] + b2·x[n-2] − a1·y[n-1] − a2·y[n-2]` per stage,
stages in series. Same second-order-sections layout and sign convention as
scipy's `butter(..., output='sos')` / `sosfilt`, so a scipy design drops in.

- **Coefficients with a post-shift.** Biquad coefficients reach ±2 (a
  low-pass has a1 close to −2), so they are stored as Q15 integers scaled
  down by 2^s: s = 1 is Q14, range [−2, 2), for low/high/band-pass and
  notch; s = 2 is Q13 for EQ sections that boost.
- **Direct form I.** Each stage keeps its last two inputs and outputs, all
  ordinary Q15 samples, and rounds once. No internal node can overflow,
  unlike direct form II, whose internal signal can be much larger than the
  input.
- **64-bit accumulator.** Five products can sum to 5 × 2^30, beyond 32
  bits; the sum is exact in 64 bits and rounded half up and saturated once
  per stage, so overload clips instead of wrapping inside the feedback loop.

A 2nd-order Butterworth low-pass at 0.05 fs (coefficients
`{329, 658, 329, −25576, 10508}` in Q14) measures:

| Frequency | Measured | Exact response of the Q14 coefficients |
|---|---|---|
| 0.005 fs | 0.000 dB | 0.000 dB |
| 0.02 fs | −0.106 dB | −0.107 dB |
| 0.05 fs (cut-off) | −3.011 dB | −3.011 dB |
| 0.2 fs | −26.474 dB | −26.473 dB |
| 0.4 fs | −51.560 dB | −51.542 dB |

**The fixed-point catch: limit cycles.** With zero input, a rounded
recursive filter need not decay to zero. Each output is the fed-back past
outputs plus at most 0.5 LSB of rounding error, so the leftover can never
exceed 0.5 LSB × Σ|h[n]| of the feedback part 1/A(z), a bound the tests
check on 20 pole pairs. Measured after 30 000 silent samples (single
stage, s = 1):

| Pole radius | 0.01 rad/sample | 0.6 rad/sample | 3.0 rad/sample |
|---|---|---|---|
| 0.90 | stuck at −31 LSB (bound 49.6) | stuck at 1 LSB (5.9) | ±12 LSB (21.7) |
| 0.99 | stuck at −2622 LSB (2910.6) | ±8 LSB (56.7) | ±25 LSB (226.6) |
| 0.995 | stuck at 4015 LSB (6197.1) | ±11 LSB (113.3) | ±27 LSB (453.1) |

Mid-band poles leave a few LSB; poles close to z = 1 (very low cut-off or
high Q) can leave 12 % of full scale. For such filters, decimate first so
the cut-off is a larger fraction of the sample rate.

## Verified against scipy test vectors

`tools/gen_test_vectors.py` designs seven filters with `scipy.signal`,
quantises them exactly as firmware would, and writes
`test/vectors/filter_vectors.h`. The C test `test/test_vectors.c` runs the
library over the same inputs and checks two things:

1. **Bit-exact output.** The script contains an integer model of each
   filter, written from the rounding rules in the headers, not translated
   from the C source (the moving average recomputes every window sum, the
   FIR is one `numpy.convolve`, the biquad reads full histories instead of
   delay lines). Every C output sample must equal the model's, for a
   chirp-plus-noise input and for a full-scale overload input that makes
   the filters clip.
2. **Error against scipy within a proven bound.** scipy runs the same
   quantised coefficients in double precision. The C output may differ
   only by the rounding the fixed-point code does on purpose:
   - Moving average and FIR round once per output from an exact integer
     sum, so the error can never exceed 0.5 LSB.
   - A biquad cascade rounds once per stage, and each rounding error
     (at most 0.5 LSB) is fed back through that stage's poles and filtered
     by every later stage. The bound is
     0.5 × Σₖ Σₙ |gₖ[n]|, where gₖ is the impulse response of
     1/Aₖ(z) followed by stages k+1 … K. The script computes it per filter.

Two practical steps happen in the script before the IIR coefficients are
quantised:

- **Section scaling.** scipy's `output='sos'` puts the whole gain in the
  first section and leaves the others as b = [1, 2, 1]. b1 = 2.0 does not
  fit Q14's range [−2, 2), and a stage with gain above 1 can clip inside
  the filter. Each section's b coefficients are multiplied so the cascade
  up to that section peaks at exactly 1 (L∞ scaling); the last section
  takes the remaining factor, so the overall response does not change.
  `butter(4, 0.1)` becomes `{1014, 2028, 1014, −17180, 4852}` and
  `{1277, 2554, 1277, −21642, 10367}` in Q14.
- **Post-shift choice.** The smallest post-shift whose range holds every
  coefficient, so no precision is wasted.

Results over the 1000-sample mix input (1 LSB = 2⁻¹⁵ of full scale, about
0.003 %):

| Filter | scipy design | Size | Max error vs scipy | Bound | Max error vs unquantised design | Clipped outputs, overload input |
|---|---|---|---|---|---|---|
| `ma8` | moving average, N = 8 (shift path) | N = 8 | 0.500 LSB | 0.5 | 0.50 LSB | 0 |
| `ma10` | moving average, N = 10 (divide path) | N = 10 | 0.500 LSB | 0.5 | 0.50 LSB | 0 |
| `fir_lp31` | `firwin(31, 0.1, fs=1)` | 31 taps | 0.500 LSB | 0.5 | 1.45 LSB | 80 |
| `fir_bp48` | `remez(48, [0, 0.08, 0.12, 0.2, 0.24, 0.5], [0, 1, 0], fs=1)` | 48 taps | 0.500 LSB | 0.5 | 1.69 LSB | 0 |
| `iir_lp4` | `butter(4, 0.1, fs=1, output='sos')` | 2 stages, Q14 | 2.769 LSB | 5.793 | 3.97 LSB | 48 |
| `iir_hp4` | `cheby1(4, 1, 0.05, 'highpass', fs=1, output='sos')` | 2 stages, Q14 | 7.587 LSB | 34.065 | 7.76 LSB | 33 |
| `iir_bp6` | `ellip(3, 0.5, 50, [0.15, 0.25], 'bandpass', fs=1, output='sos')` | 3 stages, Q14 | 3.952 LSB | 12.045 | 4.07 LSB | 0 |

"Max error vs unquantised design" adds the effect of rounding the
coefficients themselves. The high-pass at 0.05 fs has the largest error and
bound: its poles sit close to z = 1, so each rounding error is fed back
many times before it dies away, the same effect the limit-cycle table
above shows.

Regenerate the vectors and run the generator's own checks:

```sh
python3 tools/gen_test_vectors.py test/vectors/filter_vectors.h   # needs numpy, scipy
python3 -m pytest tools                                            # needs pytest
```

The generator is deterministic; with the numpy and scipy versions named
in the header, a pytest check confirms the committed header is exactly
what the script produces.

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
| `fir` | 11 | Impulse response is exactly the coefficient table; matches a direct-convolution reference for 11 tap counts (1 to 256) on 20 000 random samples, with and without saturation; 1 tap equals `q15_mul` for all 65536 inputs; rounding happens once per output; a 1.8 partial sum comes back to 0.9 exactly; the worst case 32767 taps × (−1)·(−1) fits the accumulator; a low-pass passes 0.02 fs within 0.05 dB and rejects 0.25 fs by more than 60 dB; a symmetric filter delays by exactly (N−1)/2 samples |
| `biquad` | 12 | Matches an independent full-history reference bit for bit on 20 random stable cascades (1 to 8 stages, post-shift 0 to 3, with and without clipping); a unity stage passes all 65536 inputs unchanged; rounding happens once per stage; the worst-case 5 × 2^30 sum fits the accumulator and overload clips to the right rail; a Butterworth low-pass is within 0.05 dB of its exact response and −3.01 dB at cut-off; a 2-stage cascade equals the stages run one after another; zero-input limit cycles never exceed the 0.5 × Σ\|h\| bound |
| `vectors` | 4 | Every filter (2 moving averages, 2 FIRs, 3 IIR cascades designed with scipy) is bit-exact against the integer model on a chirp-plus-noise input and on a full-scale overload input; the error against scipy's double-precision output never exceeds the proven rounding bound and is non-zero, so the reference is independent; processing in 37-sample chunks in place gives the same output as one block |

## Next milestones

Frequency-response and error plots from the Q15 filters → final README.
