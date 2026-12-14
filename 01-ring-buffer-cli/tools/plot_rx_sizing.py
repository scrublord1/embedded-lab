#!/usr/bin/env python3
"""Plot the RX buffer sizing results produced by the rx_sizing simulator.

Usage:
    python3 tools/plot_rx_sizing.py build/rx_sizing docs/rx_buffer_sizing.png

Runs ``rx_sizing sweep`` and ``rx_sizing drops``, checks that the simulated
peak fill matches the closed-form bound at every point, and draws two panels:
the smallest safe power-of-two RX buffer versus main-loop service interval
for four baud rates, and the share of bytes lost at 115200 baud when the
buffer is too small.
"""
import csv
import io
import subprocess
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
from matplotlib.ticker import FixedLocator, NullFormatter, NullLocator  # noqa: E402

SERIES = ["#257de0", "#f47230", "#00b894", "#6a4ce2"]
TEXT_PRIMARY = "#191919"
TEXT_SECONDARY = "#666666"
GRID = "#e6e6e6"


def run_table(binary, mode):
    """Run the simulator in the given mode and return its CSV rows as dicts."""
    out = subprocess.run([binary, mode], check=True, capture_output=True, text=True).stdout
    return list(csv.DictReader(io.StringIO(out)))


def style_axes(ax):
    """Recessive axes: light grid, no top/right spines, secondary text ink."""
    ax.grid(True, color=GRID, linewidth=0.8)
    ax.set_axisbelow(True)
    for side in ("top", "right"):
        ax.spines[side].set_visible(False)
    for side in ("left", "bottom"):
        ax.spines[side].set_color(TEXT_SECONDARY)
    ax.tick_params(colors=TEXT_SECONDARY, labelcolor=TEXT_PRIMARY)


def plot_sizes(ax, sweep):
    """Panel A: smallest safe power-of-two buffer versus service interval."""
    bauds = sorted({int(r["baud"]) for r in sweep})
    for color, baud in zip(SERIES, bauds):
        rows = [r for r in sweep if int(r["baud"]) == baud]
        x = [int(r["interval_us"]) / 1000.0 for r in rows]
        y = [int(r["min_pow2"]) for r in rows]
        # "pre" holds each sampled size back to the previous sample, so the
        # drawn level is never below the true requirement between samples.
        ax.step(x, y, where="pre", color=color, linewidth=2, label=f"{baud} baud")
        ax.plot(x, y, "o", color=color, markersize=4)
    ax.set_xscale("log")
    ax.set_yscale("log", base=2)
    ticks = [0.25, 0.5, 1, 2, 5, 10, 20, 50, 100]
    ax.xaxis.set_major_locator(FixedLocator(ticks))
    ax.xaxis.set_minor_locator(NullLocator())
    ax.xaxis.set_minor_formatter(NullFormatter())
    ax.set_xticklabels([f"{t:g}" for t in ticks])
    yticks = [2 ** k for k in range(0, 15, 2)]
    ax.yaxis.set_major_locator(FixedLocator(yticks))
    ax.set_yticklabels([str(t) for t in yticks])
    ax.set_xlabel("Longest main-loop gap between RX drains (ms)", color=TEXT_PRIMARY)
    ax.set_ylabel("Smallest RX buffer with zero loss (bytes)", color=TEXT_PRIMARY)
    ax.set_title("RX buffer size needed, UART 8N1", color=TEXT_PRIMARY, loc="left")
    handles, labels = ax.get_legend_handles_labels()
    ax.legend(handles[::-1], labels[::-1], frameon=False, labelcolor=TEXT_PRIMARY,
              loc="upper left")
    style_axes(ax)


def plot_drops(ax, drops):
    """Panel B: percentage of bytes lost versus buffer size at 115200 baud."""
    intervals = sorted({int(r["interval_us"]) for r in drops})
    for color, interval in zip(SERIES, intervals):
        rows = [r for r in drops if int(r["interval_us"]) == interval]
        x = [int(r["capacity"]) for r in rows]
        y = [float(r["drop_percent"]) for r in rows]
        ax.plot(x, y, "-o", color=color, linewidth=2, markersize=6,
                label=f"{interval // 1000} ms gap")
    ax.set_xscale("log", base=2)
    caps = sorted({int(r["capacity"]) for r in drops})
    ax.xaxis.set_major_locator(FixedLocator(caps))
    ax.set_xticklabels([str(c) for c in caps])
    ax.set_ylim(-3, 100)
    ax.set_xlabel("RX ring buffer capacity (bytes)", color=TEXT_PRIMARY)
    ax.set_ylabel("Bytes lost (%)", color=TEXT_PRIMARY)
    ax.set_title("Loss when the buffer is too small, 115200 baud",
                 color=TEXT_PRIMARY, loc="left")
    ax.legend(frameon=False, labelcolor=TEXT_PRIMARY, loc="upper right")
    style_axes(ax)


def main(argv):
    """Entry point: argv = [script, rx_sizing binary, output PNG]."""
    if len(argv) != 3:
        print(__doc__.strip().splitlines()[2], file=sys.stderr)
        return 2
    binary, output = argv[1], argv[2]
    sweep = run_table(binary, "sweep")
    drops = run_table(binary, "drops")

    mismatches = [r for r in sweep if r["bound_bytes"] != r["peak_fill"]]
    if mismatches:
        print(f"{len(mismatches)} points differ from the closed-form bound", file=sys.stderr)
        return 1

    plt.rcParams.update({"font.size": 10, "font.family": "DejaVu Sans"})
    fig, (left, right) = plt.subplots(1, 2, figsize=(12, 4.6))
    plot_sizes(left, sweep)
    plot_drops(right, drops)
    fig.text(0.01, 0.01,
             "Simulated with the real ring buffer (tools/rx_sim.c): "
             "continuous RX stream, buffer drained once per gap. "
             "Simulated peak fill equals ceil(gap [s] x baud / 10 bits) "
             f"at all {len(sweep)} sweep points.",
             color=TEXT_SECONDARY, fontsize=8)
    fig.tight_layout(rect=(0, 0.04, 1, 1))
    fig.savefig(output, dpi=150, facecolor="white")
    print(f"wrote {output}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
