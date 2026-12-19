"""pytest checks for the helpers in plot_freq_response.py.

Run from the project folder:
    python3 -m pytest tools
"""
import numpy as np
import pytest
from scipy import signal

import gen_test_vectors as gen
import plot_freq_response as plot


def test_quantised_biquad_response_rebuilds_the_scipy_reference_filter():
    designs, _, _ = gen.build()
    lp4 = next(d for d in designs if d.name == "iir_lp4")
    freqs = np.array([0.01, 0.1, 0.3])
    unit = 2.0 ** (15 - lp4.post_shift)
    st = np.asarray(lp4.coeffs, dtype=float).reshape(-1, 5) / unit
    sos = np.column_stack([st[:, 0:3], np.ones(len(st)), st[:, 3:5]])
    _, h = signal.sosfreqz(sos, worN=2 * np.pi * freqs)
    assert plot.quantised_db(lp4, freqs) == pytest.approx(20 * np.log10(np.abs(h)))
    # Quantising to Q14 moves the -3.01 dB cut-off by far less than 0.01 dB.
    assert plot.quantised_db(lp4, np.array([0.1]))[0] == pytest.approx(
        plot.unquantised_db(lp4, np.array([0.1]))[0], abs=0.01)


def test_stopband_level_is_the_highest_gain_inside_any_band():
    freqs = np.array([0.0, 0.1, 0.2, 0.3, 0.4, 0.5])
    gain = np.array([-60.0, -10.0, 0.0, -5.0, -45.0, -70.0])
    assert plot.stopband_db(freqs, gain, [(0.0, 0.05), (0.35, 0.5)]) == -45.0
    assert plot.stopband_db(freqs, gain, [(0.0, 0.1)]) == -10.0
