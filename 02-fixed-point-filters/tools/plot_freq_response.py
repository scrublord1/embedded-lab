#!/usr/bin/env python3
"""Plot the frequency response and rounding error of the Q15 test-vector filters.

Usage:
    python3 tools/plot_freq_response.py build/freq_response docs

Runs the C sweep tool (``freq_response sweep 4`` and ``freq_response mix``),
checks its numbers, and writes two figures:

- ``frequency_response.png``: gain of each filter measured on the C code with
  sine waves, against the exact response of its Q15 coefficients and the
  unquantised scipy design;
- ``rounding_error.png``: how the C output differs from double precision,
  in the time domain (mix input) and in the sweep, as a share of the proven
  worst-case bound.

Before plotting it checks that:

1. the exact response the C tool computes agrees with ``scipy.signal.freqz``
   on the same quantised coefficients;
2. no measurement deviates from the exact response by more than twice the
   filter's rounding bound (the limit the C tool prints);
3. the C outputs for the mix input are bit-exact against the integer model
   in gen_test_vectors.py.

It prints a markdown summary table for the README.
"""
import csv
import io
import os
import subprocess
import sys
from collections import OrderedDict

import matplotlib
import numpy as np
from scipy import signal

import gen_test_vectors as gen

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

SERIES = ["#257de0", "#f47230", "#00b894"]
LIGHT_BLUE = "#84b9f3"
TEXT_PRIMARY = "#191919"
TEXT_SECONDARY = "#666666"
GRID = "#e6e6e6"

SWEEP_STEP = 4
FLOOR_DB = -100.0
EXACT_CHECK_DB = 1e-6
EXACT_CHECK_FLOOR_DB = -150.0

# Stopband of each filter, in cycles per sample, for the attenuation summary.
# None means the filter has no stopband to speak of (moving averages).
STOPBANDS = {
    "ma8": None,
    "ma10": None,
    "fir_lp31": [(0.16, 0.5)],
    "fir_bp48": [(0.0, 0.08), (0.24, 0.5)],
    "iir_lp4": [(0.25, 0.5)],
    "iir_hp4": [(0.0, 0.02)],
    "iir_bp6": [(0.0, 0.04), (0.425, 0.5)],
}

# Title, filters and legend position of each response panel.
PANELS = [
    ("Moving averages", ["ma8", "ma10"], "lower left"),
    ("FIR filters", ["fir_lp31", "fir_bp48"], "lower left"),
    ("IIR biquad cascades", ["iir_lp4", "iir_hp4", "iir_bp6"], "lower center"),
]

LABELS = {
    "ma8": "ma8: N = 8",
    "ma10": "ma10: N = 10",
    "fir_lp31": "fir_lp31: 31-tap low-pass",
    "fir_bp48": "fir_bp48: 48-tap band-pass",
    "iir_lp4": "iir_lp4: Butterworth low-pass",
    "iir_hp4": "iir_hp4: Chebyshev high-pass",
    "iir_bp6": "iir_bp6: elliptic band-pass",
}


def run_csv(binary, *args):
    """Run the C tool and return its CSV rows grouped by filter name."""
    out = subprocess.run([binary, *args], check=True, capture_output=True, text=True).stdout
    groups = OrderedDict()
    for row in csv.DictReader(io.StringIO(out)):
        groups.setdefault(row["filter"], []).append(row)
    return groups


def column(rows, name):
    """One CSV column as a float array."""
    return np.array([float(r[name]) for r in rows])


def unquantised_db(design, freqs):
    """Gain in dB of the original double-precision scipy design."""
    w = 2 * np.pi * freqs
    if design.kind == "ma":
        _, h = signal.freqz(np.ones(design.length) / design.length, 1.0, worN=w)
    elif design.kind == "fir":
        _, h = signal.freqz(design.make(), 1.0, worN=w)
    else:
        _, h = signal.sosfreqz(design.make(), worN=w)
    return 20 * np.log10(np.maximum(np.abs(h), 1e-300))


def quantised_db(design, freqs):
    """Gain in dB of the quantised coefficients, computed by scipy."""
    w = 2 * np.pi * freqs
    if design.kind == "ma":
        return unquantised_db(design, freqs)
    if design.kind == "fir":
        _, h = signal.freqz(np.asarray(design.coeffs) / 32768.0, 1.0, worN=w)
    else:
        unit = 2.0 ** (15 - design.post_shift)
        st = np.asarray(design.coeffs, dtype=float).reshape(-1, 5) / unit
        sos = np.column_stack([st[:, 0:3], np.ones(len(st)), st[:, 3:5]])
        _, h = signal.sosfreqz(sos, worN=w)
    return 20 * np.log10(np.maximum(np.abs(h), 1e-300))


def check(designs, sweep, mix):
    """The three consistency checks; returns a list of failure messages."""
    failures = []
    for d in designs:
        rows = sweep[d.name]
        freqs = column(rows, "freq")
        exact = column(rows, "exact_db")
        scipy_db = quantised_db(d, freqs)
        mask = scipy_db > EXACT_CHECK_FLOOR_DB
        gap = np.max(np.abs(exact[mask] - scipy_db[mask]))
        if gap > EXACT_CHECK_DB:
            failures.append(f"{d.name}: C exact response differs from scipy by {gap:g} dB")
        over = column(rows, "deviation_lsb") > column(rows, "limit_lsb")
        if np.any(over):
            failures.append(f"{d.name}: {int(np.sum(over))} points above the rounding limit")
        out = [int(r["output"]) for r in mix[d.name]]
        if out != d.expected_mix:
            failures.append(f"{d.name}: mix output is not bit-exact against the model")
    return failures


def style_axes(ax):
    """Recessive axes: light grid, no top/right spines, secondary text ink."""
    ax.grid(True, color=GRID, linewidth=0.8)
    ax.set_axisbelow(True)
    for side in ("top", "right"):
        ax.spines[side].set_visible(False)
    for side in ("left", "bottom"):
        ax.spines[side].set_color(TEXT_SECONDARY)
    ax.tick_params(colors=TEXT_SECONDARY, labelcolor=TEXT_PRIMARY)


def plot_response(designs, sweep, output):
    """Figure 1: measured gain against exact and unquantised responses."""
    by_name = {d.name: d for d in designs}
    fig, axes = plt.subplots(len(PANELS), 1, figsize=(10, 11), sharex=True)
    for ax, (title, names, legend_loc) in zip(axes, PANELS):
        for color, name in zip(SERIES, names):
            rows = sweep[name]
            f = column(rows, "freq")
            measured = np.maximum(column(rows, "gain_db"), FLOOR_DB)
            exact = np.maximum(column(rows, "exact_db"), FLOOR_DB)
            ideal = np.maximum(unquantised_db(by_name[name], f), FLOOR_DB)
            ax.plot(f, ideal, color=color, linewidth=1, linestyle=(0, (4, 3)), alpha=0.8)
            ax.plot(f, exact, color=color, linewidth=2, label=LABELS[name])
            ax.plot(f[::6], measured[::6], "o", color=color, markersize=4,
                    markeredgecolor="white", markeredgewidth=0.8)
        ax.set_ylim(FLOOR_DB - 3, 6)
        ax.set_xlim(0, 0.5)
        ax.set_ylabel("Gain (dB)", color=TEXT_PRIMARY)
        ax.set_title(title, color=TEXT_PRIMARY, loc="left")
        ax.legend(frameon=False, labelcolor=TEXT_PRIMARY, loc=legend_loc, fontsize=9)
        style_axes(ax)
    axes[-1].set_xlabel("Frequency (cycles per sample, 0.5 = Nyquist)", color=TEXT_PRIMARY)
    fig.text(0.01, 0.008,
             "Solid line: exact response of the Q15 coefficients. Dots: measured on the C "
             "code with a −12 dBFS sine at each frequency\n(every 6th of "
             f"{len(sweep[names[0]])} measured points drawn). Dashed: unquantised scipy "
             f"design. Gains below {FLOOR_DB:.0f} dB, and outputs that round to exactly 0, "
             f"are drawn at {FLOOR_DB:.0f} dB.",
             color=TEXT_SECONDARY, fontsize=8)
    fig.tight_layout(rect=(0, 0.035, 1, 1))
    fig.savefig(output, dpi=150, facecolor="white")
    plt.close(fig)


def plot_error(designs, sweep, mix, output):
    """Figure 2: time-domain error histograms and share of bound used."""
    by_name = {d.name: d for d in designs}
    fig, (left, right) = plt.subplots(1, 2, figsize=(12, 4.8))

    shown = ["fir_lp31", "iir_lp4", "iir_hp4"]
    edges = np.linspace(-8, 8, 65)
    for color, name in zip(SERIES, shown):
        d = by_name[name]
        err = np.array([int(r["output"]) for r in mix[name]]) - d.reference_mix
        left.hist(err, bins=edges, histtype="step", linewidth=2, color=color,
                  label=f"{name}: max |e| {np.max(np.abs(err)):.2f} LSB, bound {d.bound:.1f}")
    left.set_ylim(0, left.get_ylim()[1] * 1.25)  # room for the legend
    left.set_xlabel("C output − scipy double precision (LSB)", color=TEXT_PRIMARY)
    left.set_ylabel(f"Samples (of {len(mix[shown[0]])}, 0.25 LSB bins)", color=TEXT_PRIMARY)
    left.set_title("Rounding error on the mix input", color=TEXT_PRIMARY, loc="left")
    left.legend(frameon=False, labelcolor=TEXT_PRIMARY, loc="upper right", fontsize=8)
    style_axes(left)

    names = [d.name for d in designs]
    time_share = []
    sweep_share = []
    for d in designs:
        err = np.array([int(r["output"]) for r in mix[d.name]]) - d.reference_mix
        time_share.append(100 * np.max(np.abs(err)) / d.bound)
        rows = sweep[d.name]
        sweep_share.append(100 * np.max(column(rows, "deviation_lsb") / column(rows, "limit_lsb")))
    y = np.arange(len(names))
    height = 0.38
    right.barh(y - height / 2, time_share, height=height - 0.04, color=SERIES[0],
               label="Time domain: max |C − scipy| ÷ bound B")
    right.barh(y + height / 2, sweep_share, height=height - 0.04, color=LIGHT_BLUE,
               label="Sine sweep: max |Y − H·X| ÷ 2B")
    right.set_yticks(y)
    right.set_yticklabels(names)
    right.invert_yaxis()
    right.set_xlim(0, 110)
    right.axvline(100, color=TEXT_SECONDARY, linewidth=1, linestyle=(0, (4, 3)))
    right.set_xlabel("Share of the proven worst-case bound used (%)", color=TEXT_PRIMARY)
    right.set_title("How close the C code gets to its error bound", color=TEXT_PRIMARY,
                    loc="left")
    right.legend(frameon=False, labelcolor=TEXT_PRIMARY, loc="lower right", fontsize=8)
    style_axes(right)

    fig.tight_layout()
    fig.savefig(output, dpi=150, facecolor="white")
    plt.close(fig)
    return dict(zip(names, zip(time_share, sweep_share)))


def stopband_db(freqs, gain_db, bands):
    """Highest gain inside the stopband (the least attenuation)."""
    mask = np.zeros(len(freqs), dtype=bool)
    for lo, hi in bands:
        mask |= (freqs >= lo) & (freqs <= hi)
    return float(np.max(gain_db[mask]))


def summary(designs, sweep, shares):
    """Markdown table for the README."""
    lines = ["| Filter | Max \\|measured − exact\\| where exact ≥ −20 dB "
             "| Stopband: unquantised / Q15 coefficients / measured C "
             "| Sweep deviation, % of 2B |",
             "|---|---|---|---|"]
    for d in designs:
        rows = sweep[d.name]
        f = column(rows, "freq")
        measured = column(rows, "gain_db")
        exact = column(rows, "exact_db")
        mask = exact >= -20
        gap = np.max(np.abs(measured[mask] - exact[mask]))
        bands = STOPBANDS[d.name]
        if bands is None:
            stop = "—"
        else:
            stop = (f"{stopband_db(f, unquantised_db(d, f), bands):.1f} / "
                    f"{stopband_db(f, exact, bands):.1f} / "
                    f"{stopband_db(f, measured, bands):.1f} dB")
        lines.append(f"| `{d.name}` | {gap:.4f} dB | {stop} | {shares[d.name][1]:.1f} % |")
    return "\n".join(lines)


def main(argv):
    """Entry point: argv = [script, freq_response binary, output folder]."""
    if len(argv) != 3:
        print(__doc__.strip().splitlines()[2], file=sys.stderr)
        return 2
    binary, outdir = argv[1], argv[2]
    designs, _, _ = gen.build()
    sweep = run_csv(binary, "sweep", str(SWEEP_STEP))
    mix = run_csv(binary, "mix")
    if list(sweep) != [d.name for d in designs] or list(mix) != list(sweep):
        print("filter list of the C tool differs from gen_test_vectors.py", file=sys.stderr)
        return 1
    failures = check(designs, sweep, mix)
    if failures:
        print("\n".join(failures), file=sys.stderr)
        return 1

    plt.rcParams.update({"font.size": 10, "font.family": "DejaVu Sans"})
    os.makedirs(outdir, exist_ok=True)
    plot_response(designs, sweep, os.path.join(outdir, "frequency_response.png"))
    shares = plot_error(designs, sweep, mix, os.path.join(outdir, "rounding_error.png"))
    print(summary(designs, sweep, shares))
    print(f"\nwrote {outdir}/frequency_response.png and {outdir}/rounding_error.png")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
