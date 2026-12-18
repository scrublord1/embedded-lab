#!/usr/bin/env python3
"""Design reference filters with scipy and export Q15 test vectors as a C header.

Usage:
    python3 tools/gen_test_vectors.py                              # summary only
    python3 tools/gen_test_vectors.py test/vectors/filter_vectors.h

For every filter in DESIGNS the script:

1. designs it with scipy.signal (firwin, remez, butter, cheby1, ellip);
2. quantises the coefficients to the library's formats: Q15 for FIR taps,
   Q(15 - s) with the smallest post-shift s that fits for biquads, after
   scaling the biquad sections so that no stage's gain exceeds 1 at any
   frequency;
3. runs two inputs through an integer model of the library, written from the
   arithmetic rules documented in the C headers (not translated from the C
   source): its outputs are the bit-exact values the C code must produce;
4. runs the same input through scipy in double precision with the same
   quantised coefficients: the reference the C output is compared with;
5. computes the worst-case difference that rounding inside the filter can
   cause, which the C test checks the measured difference against.

The two inputs are a "mix" signal (linear chirp from DC to fs/2 plus uniform
noise, peak 0.5) that never clips, and an "overload" signal (full-scale square
wave, then full-scale random samples) that drives filters into saturation.
Everything is deterministic, so re-running the script reproduces the header
byte for byte with the same numpy/scipy versions.
"""
import math
import sys
from dataclasses import dataclass, field, replace
from typing import Callable, List, Optional

import numpy as np
import scipy
from scipy import signal

Q15_MAX = 32767
Q15_MIN = -32768
Q15_ONE = 32768.0

MIX_SAMPLES = 1000
OVERLOAD_SAMPLES = 512
RNG_SEED = 2026

# Impulse-response length used to sum |g[n]| for the IIR rounding bound, and
# the size of the tail that must already be negligible for the sum to count.
BOUND_IMPULSE_LEN = 1 << 15
BOUND_TAIL_LEN = 1024
BOUND_TAIL_LIMIT = 1e-12

# Frequency grid for scaling IIR sections (points between 0 and fs/2).
SCALE_GRID = 8192

# Allowance for scipy's own double-precision error and for the 12 significant
# digits the reference is printed with, in LSB.
REFERENCE_SLACK = 1e-6


# --------------------------------------------------------------------------
# Rounding rules (the same rules the C headers document)
# --------------------------------------------------------------------------

def round_half_away(value: float) -> int:
    """Round to nearest, ties away from zero, like C99 round().

    ``a - floor(a)`` is exact in double precision, so unlike floor(a + 0.5)
    this never rounds 0.49999999999999994 up.
    """
    mag = abs(value)
    whole = math.floor(mag)
    if mag - whole >= 0.5:
        whole += 1
    return -int(whole) if value < 0 else int(whole)


def saturate(value: int) -> int:
    """Clamp an integer into the Q15 range."""
    return max(Q15_MIN, min(Q15_MAX, value))


def quantize(value: float, frac_bits: int) -> int:
    """Real value to a raw integer with ``frac_bits`` fractional bits.

    Matches q15_from_double() (frac_bits = 15) and
    biquad_q15_coeff_from_double() (frac_bits = 15 - post_shift).
    """
    return saturate(round_half_away(math.ldexp(value, frac_bits)))


def round_shift(acc, shift: int):
    """floor(acc / 2^shift + 1/2): round to nearest, ties up.

    Works on Python ints and on numpy int64 arrays (>> is a floor shift for
    both).
    """
    return (acc + (1 << (shift - 1))) >> shift


# --------------------------------------------------------------------------
# Integer models of the three filters
# --------------------------------------------------------------------------

def model_moving_average(x: List[int], length: int) -> List[int]:
    """Mean of the last ``length`` inputs, rounded to nearest, ties up.

    Recomputes every window sum from scratch, so it shares no running-sum
    logic with the C implementation.
    """
    out = []
    for i in range(len(x)):
        window = x[max(0, i - length + 1):i + 1]
        out.append((sum(window) + length // 2) // length)  # // is floor
    return out


def model_fir(x: List[int], taps: List[int]):
    """Exact convolution in 64-bit integers, then one rounding and saturation.

    Returns the output and the number of outputs that were clipped.
    """
    acc = np.convolve(np.asarray(x, dtype=np.int64),
                      np.asarray(taps, dtype=np.int64))[:len(x)]
    rounded = round_shift(acc, 15)
    y = np.clip(rounded, Q15_MIN, Q15_MAX)
    return [int(v) for v in y], int(np.count_nonzero(y != rounded))


def model_biquad(x: List[int], stages: List[List[int]], post_shift: int):
    """Direct form I cascade evaluated from the full input/output histories.

    Returns the output and the number of stage outputs that were clipped.
    """
    shift = 15 - post_shift
    clipped = 0
    for b0, b1, b2, a1, a2 in stages:
        y: List[int] = []
        for n, xn in enumerate(x):
            acc = b0 * xn
            if n >= 1:
                acc += b1 * x[n - 1] - a1 * y[n - 1]
            if n >= 2:
                acc += b2 * x[n - 2] - a2 * y[n - 2]
            v = round_shift(acc, shift)
            if v != saturate(v):
                clipped += 1
            y.append(saturate(v))
        x = y
    return x, clipped


# --------------------------------------------------------------------------
# Coefficient preparation
# --------------------------------------------------------------------------

def scale_sos(sos: np.ndarray) -> np.ndarray:
    """Spread the gain of a cascade so no stage's output can exceed its input.

    scipy puts the whole gain of an 'sos' design into the first section's b
    coefficients and leaves later sections with b = [1, +-2, 1]. In fixed
    point that is a problem twice over: b1 = 2.0 does not fit the Q14 range
    [-2, 2), and an early stage can have a gain far above 1 at its resonance,
    so a full-scale sine would clip inside the filter. This is "L-infinity
    scaling": each section's b coefficients are multiplied by a constant so
    that the peak magnitude of the cascade up to and including that section
    is exactly 1. The last section absorbs the remaining factor, so the
    overall response is unchanged.
    """
    sos = np.array(sos, dtype=float)
    product = 1.0
    for k in range(len(sos) - 1):
        _, h = signal.sosfreqz(sos[:k + 1], worN=SCALE_GRID)
        factor = 1.0 / np.max(np.abs(h))
        sos[k, :3] *= factor
        product *= factor
    sos[-1, :3] /= product
    return sos


def choose_post_shift(sos: np.ndarray) -> int:
    """Smallest post-shift whose coefficient range holds every coefficient."""
    coeffs = np.concatenate([sos[:, 0:3].ravel(), sos[:, 4:6].ravel()])
    for shift in range(15):
        if all(Q15_MIN <= round_half_away(math.ldexp(c, 15 - shift)) <= Q15_MAX
               for c in coeffs):
            return shift
    raise ValueError("coefficients too large for any post-shift")


def iir_rounding_bound(sos_q: np.ndarray) -> float:
    """Worst-case |C output - exact output| for a cascade, in LSB.

    Stage k adds a rounding error e_k[n] with |e_k| <= 0.5 LSB. That error
    goes through the stage's own feedback 1/A_k(z) and then through every
    later stage, so its effect on the output is e_k filtered by
    g_k = (1/A_k) * H_{k+1} * ... * H_{K-1}. The output error is the sum of
    those, and |e_k * g_k| can never exceed 0.5 * sum(|g_k[n]|).
    """
    impulse = np.zeros(BOUND_IMPULSE_LEN)
    impulse[0] = 1.0
    bound = 0.0
    for k in range(len(sos_q)):
        feedback = np.array([[1.0, 0.0, 0.0, 1.0, sos_q[k, 4], sos_q[k, 5]]])
        g = signal.sosfilt(np.vstack([feedback, sos_q[k + 1:]]), impulse)
        tail = np.max(np.abs(g[-BOUND_TAIL_LEN:]))
        if tail > BOUND_TAIL_LIMIT:
            raise ValueError(f"impulse response still {tail:g} at the end")
        bound += 0.5 * float(np.sum(np.abs(g)))
    return bound


# --------------------------------------------------------------------------
# Test inputs
# --------------------------------------------------------------------------

def make_inputs():
    """The 'mix' and 'overload' input signals as lists of Q15 integers."""
    rng = np.random.default_rng(RNG_SEED)
    n = np.arange(MIX_SAMPLES)
    # Linear chirp: instantaneous frequency rises from 0 to 0.5 cycles/sample.
    chirp = 0.25 * np.sin(np.pi * 0.5 * n * n / MIX_SAMPLES)
    noise = rng.uniform(-0.25, 0.25, MIX_SAMPLES)
    mix = [quantize(v, 15) for v in chirp + noise]

    half = OVERLOAD_SAMPLES // 2
    square = [Q15_MAX if (i // 32) % 2 == 0 else Q15_MIN for i in range(half)]
    loud = [int(v) for v in rng.integers(Q15_MIN, Q15_MAX + 1, OVERLOAD_SAMPLES - half)]
    return mix, square + loud


# --------------------------------------------------------------------------
# Filter designs
# --------------------------------------------------------------------------

@dataclass
class Design:
    """One filter under test and everything computed for it."""

    name: str
    kind: str                     # "ma", "fir" or "biquad"
    design: str                   # how it was designed, for humans
    make: Optional[Callable] = None
    length: int = 0               # window length, taps or stages
    post_shift: int = 0
    coeffs: List[int] = field(default_factory=list)
    expected_mix: List[int] = field(default_factory=list)
    expected_overload: List[int] = field(default_factory=list)
    reference_mix: Optional[np.ndarray] = None
    bound: float = 0.0
    max_error: float = 0.0
    rms_error: float = 0.0
    ideal_max_error: float = 0.0
    overload_clips: int = 0


DESIGNS = [
    Design("ma8", "ma", "moving average, N = 8 (shift path)", length=8),
    Design("ma10", "ma", "moving average, N = 10 (divide path)", length=10),
    Design("fir_lp31", "fir", "firwin(31, 0.1, fs=1)",
           make=lambda: signal.firwin(31, 0.1, fs=1)),
    Design("fir_bp48", "fir",
           "remez(48, [0, 0.08, 0.12, 0.2, 0.24, 0.5], [0, 1, 0], fs=1)",
           make=lambda: signal.remez(48, [0, 0.08, 0.12, 0.2, 0.24, 0.5],
                                     [0, 1, 0], fs=1)),
    Design("iir_lp4", "biquad", "butter(4, 0.1, fs=1, output='sos')",
           make=lambda: signal.butter(4, 0.1, fs=1, output="sos")),
    Design("iir_hp4", "biquad", "cheby1(4, 1, 0.05, 'highpass', fs=1, output='sos')",
           make=lambda: signal.cheby1(4, 1, 0.05, "highpass", fs=1, output="sos")),
    Design("iir_bp6", "biquad",
           "ellip(3, 0.5, 50, [0.15, 0.25], 'bandpass', fs=1, output='sos')",
           make=lambda: signal.ellip(3, 0.5, 50, [0.15, 0.25], "bandpass", fs=1,
                                     output="sos")),
]


def evaluate(d: Design, mix: List[int], overload: List[int]) -> Design:
    """Quantise one design, run the model and scipy, fill in the results.

    Each branch sets ``run``, the integer model as a function returning
    (output, clipped count), the scipy reference with quantised coefficients
    and the "ideal" output of the unquantised design, both for the mix input.
    """
    x_mix = np.asarray(mix, dtype=float) / Q15_ONE

    if d.kind == "ma":
        def run(x):
            return model_moving_average(x, d.length), 0
        reference = signal.lfilter(np.ones(d.length) / d.length, 1.0, x_mix)
        ideal = reference
        d.bound = 0.5
    elif d.kind == "fir":
        taps = d.make()
        d.length = len(taps)
        d.coeffs = [quantize(c, 15) for c in taps]

        def run(x):
            return model_fir(x, d.coeffs)
        reference = signal.lfilter(np.asarray(d.coeffs) / Q15_ONE, 1.0, x_mix)
        ideal = signal.lfilter(taps, 1.0, x_mix)
        d.bound = 0.5
    else:
        sos = scale_sos(d.make())
        d.length = len(sos)
        d.post_shift = choose_post_shift(sos)
        frac = 15 - d.post_shift
        stages = [[quantize(c, frac) for c in (s[0], s[1], s[2], s[4], s[5])]
                  for s in sos]
        d.coeffs = [c for st in stages for c in st]
        sos_q = np.array([[st[0], st[1], st[2], 2 ** frac, st[3], st[4]]
                          for st in stages], dtype=float) / 2 ** frac

        def run(x):
            return model_biquad(x, stages, d.post_shift)
        reference = signal.sosfilt(sos_q, x_mix)
        ideal = signal.sosfilt(sos, x_mix)
        d.bound = iir_rounding_bound(sos_q)

    d.expected_mix, mix_clips = run(mix)
    d.expected_overload, d.overload_clips = run(overload)
    if mix_clips:
        raise ValueError(f"{d.name}: mix input clips, so the rounding bound does not apply")

    d.reference_mix = reference * Q15_ONE
    out = np.asarray(d.expected_mix, dtype=float)
    err = out - d.reference_mix
    d.max_error = float(np.max(np.abs(err)))
    d.rms_error = float(np.sqrt(np.mean(err * err)))
    d.ideal_max_error = float(np.max(np.abs(out - ideal * Q15_ONE)))
    if d.max_error > d.bound + REFERENCE_SLACK:
        raise ValueError(f"{d.name}: model error {d.max_error} above bound {d.bound}")
    return d


# --------------------------------------------------------------------------
# Output
# --------------------------------------------------------------------------

def c_array(ctype: str, name: str, values, fmt: str, per_line: int) -> str:
    """A static const C array definition, ``per_line`` values per line."""
    items = [fmt % v for v in values]
    lines = [", ".join(items[i:i + per_line]) for i in range(0, len(items), per_line)]
    body = ",\n    ".join(lines)
    return f"static const {ctype} {name}[{len(items)}] = {{\n    {body}\n}};\n"


def render_header(designs: List[Design], mix: List[int], overload: List[int]) -> str:
    """The complete generated C header."""
    out = [
        "/**\n",
        " * @file filter_vectors.h\n",
        " * @brief Test vectors generated by tools/gen_test_vectors.py. Do not edit.\n",
        " *\n",
        f" * numpy {np.__version__}, scipy {scipy.__version__}.\n",
        " *\n",
        " * For each filter: the quantised coefficients, the bit-exact expected\n",
        " * output for both inputs (from an integer model of the library), the\n",
        " * scipy double-precision output for the mix input in LSB (1 LSB =\n",
        " * 2^-15), and the worst-case rounding error allowed against it.\n",
        " */\n",
        "#ifndef FILTER_VECTORS_H\n#define FILTER_VECTORS_H\n\n",
        '#include "q15.h"\n\n#include <stdint.h>\n\n',
        f"#define TV_MIX_LEN {len(mix)}u\n",
        f"#define TV_OVERLOAD_LEN {len(overload)}u\n",
        f"#define TV_NUM_FILTERS {len(designs)}u\n\n",
        "/** @brief Which library filter a vector set exercises. */\n",
        "typedef enum { TV_MOVING_AVERAGE, TV_FIR, TV_BIQUAD } tv_kind_t;\n\n",
        "/** @brief One filter, its coefficients and its expected outputs. */\n",
        "typedef struct {\n",
        "    const char *name;               /**< Short name used in failure messages. */\n",
        "    const char *design;             /**< scipy call that designed it. */\n",
        "    tv_kind_t kind;                 /**< Library filter type. */\n",
        "    uint16_t length;                /**< Window length, taps or stages. */\n",
        "    uint8_t post_shift;             /**< Biquad coefficient post-shift. */\n",
        "    const q15_t *coeffs;            /**< Raw coefficients (NULL for MA). */\n",
        "    const q15_t *expected_mix;      /**< Bit-exact output, mix input. */\n",
        "    const double *reference_mix;    /**< scipy output in LSB, mix input. */\n",
        "    double error_bound;             /**< Max |output - reference| in LSB. */\n",
        "    const q15_t *expected_overload; /**< Bit-exact output, overload input. */\n",
        "} tv_filter_t;\n\n",
        "/** @brief Chirp from DC to fs/2 plus uniform noise, peak 0.5. */\n",
        c_array("q15_t", "tv_input_mix", mix, "%d", 12), "\n",
        "/** @brief Full-scale square wave, then full-scale random samples. */\n",
        c_array("q15_t", "tv_input_overload", overload, "%d", 12), "\n",
    ]
    for d in designs:
        out.append(f"/* {d.name}: {d.design} */\n")
        if d.coeffs:
            out.append(c_array("q15_t", f"tv_{d.name}_coeffs", d.coeffs, "%d",
                               5 if d.kind == "biquad" else 12))
        out.append(c_array("q15_t", f"tv_{d.name}_expected_mix", d.expected_mix, "%d", 12))
        out.append(c_array("double", f"tv_{d.name}_reference_mix", d.reference_mix,
                           "%.12g", 6))
        out.append(c_array("q15_t", f"tv_{d.name}_expected_overload",
                           d.expected_overload, "%d", 12))
        out.append("\n")

    kinds = {"ma": "TV_MOVING_AVERAGE", "fir": "TV_FIR", "biquad": "TV_BIQUAD"}
    out.append("/** @brief Every filter under test. */\n")
    out.append("static const tv_filter_t tv_filters[TV_NUM_FILTERS] = {\n")
    for d in designs:
        coeffs = f"tv_{d.name}_coeffs" if d.coeffs else "NULL"
        out.append(
            f'    {{"{d.name}", "{d.design}", {kinds[d.kind]}, {d.length}u, '
            f"{d.post_shift}u, {coeffs},\n"
            f"     tv_{d.name}_expected_mix, tv_{d.name}_reference_mix, "
            f"{math.ceil((d.bound + REFERENCE_SLACK) * 1e6) / 1e6:.6f}, tv_{d.name}_expected_overload}},\n")
    out.append("};\n\n#endif /* FILTER_VECTORS_H */\n")
    return "".join(out)


def summary(designs: List[Design]) -> str:
    """Markdown table of the results, as used in the README."""
    rows = ["| Filter | scipy design | Size | Max error vs scipy | RMS | Bound "
            "| Max error vs unquantised design | Overload clips |",
            "|---|---|---|---|---|---|---|---|"]
    for d in designs:
        if d.kind == "ma":
            size = f"N = {d.length}"
        elif d.kind == "fir":
            size = f"{d.length} taps"
        else:
            size = f"{d.length} stages, Q{15 - d.post_shift}"
        rows.append(f"| `{d.name}` | `{d.design}` | {size} | {d.max_error:.3f} LSB "
                    f"| {d.rms_error:.3f} | {d.bound:.3f} | {d.ideal_max_error:.2f} LSB "
                    f"| {d.overload_clips} |")
    return "\n".join(rows)


def build():
    """Evaluate every design; return (designs, mix, overload)."""
    mix, overload = make_inputs()
    designs = [evaluate(replace(d), mix, overload) for d in DESIGNS]
    return designs, mix, overload


def main(argv: List[str]) -> int:
    designs, mix, overload = build()
    print(summary(designs))
    if len(argv) > 1:
        with open(argv[1], "w", encoding="ascii", newline="\n") as f:
            f.write(render_header(designs, mix, overload))
        print(f"\nwrote {argv[1]}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
