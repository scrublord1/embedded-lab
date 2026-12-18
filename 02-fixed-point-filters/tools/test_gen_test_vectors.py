"""pytest checks for gen_test_vectors.py.

Run from the project folder:
    python3 -m pytest tools
"""
import pathlib
import re

import numpy as np
import pytest
import scipy
from scipy import signal

import gen_test_vectors as gen

HEADER = pathlib.Path(__file__).resolve().parent.parent / "test" / "vectors" / "filter_vectors.h"


def test_round_half_away_matches_c99_round():
    assert gen.round_half_away(0.5) == 1
    assert gen.round_half_away(-0.5) == -1
    assert gen.round_half_away(2.5) == 3
    assert gen.round_half_away(-2.4999) == -2
    # floor(x + 0.5) gets this one wrong: the sum rounds up to 1.0.
    assert gen.round_half_away(0.49999999999999994) == 0


def test_quantize_saturates_at_both_ends():
    assert gen.quantize(1.0, 15) == gen.Q15_MAX
    assert gen.quantize(-1.0, 15) == gen.Q15_MIN
    assert gen.quantize(-3.0, 15) == gen.Q15_MIN
    assert gen.quantize(-2.0, 14) == gen.Q15_MIN
    assert gen.quantize(0.25, 14) == 4096


def test_round_shift_rounds_ties_up_for_both_signs():
    assert gen.round_shift(3, 1) == 2    # 1.5 -> 2
    assert gen.round_shift(-3, 1) == -1  # -1.5 -> -1
    assert gen.round_shift(-5, 2) == -1  # -1.25 -> -1
    assert gen.round_shift(np.array([3, -3], dtype=np.int64), 1).tolist() == [2, -1]


def test_moving_average_model_is_within_half_lsb_of_exact_mean():
    rng = np.random.default_rng(1)
    x = [int(v) for v in rng.integers(gen.Q15_MIN, gen.Q15_MAX + 1, 500)]
    for length in (1, 3, 8, 10):
        exact = signal.lfilter(np.ones(length), 1.0, x) / length
        err = np.asarray(gen.model_moving_average(x, length)) - exact
        assert np.max(np.abs(err)) <= 0.5


def test_fir_model_is_within_half_lsb_of_scipy():
    rng = np.random.default_rng(2)
    taps = [gen.quantize(c, 15) for c in signal.firwin(21, 0.2, fs=1)]
    x = [int(v) for v in rng.integers(-16384, 16384, 500)]
    exact = signal.lfilter(np.asarray(taps) / 32768.0, 1.0, x)
    y, clipped = gen.model_fir(x, taps)
    assert clipped == 0
    assert np.max(np.abs(np.asarray(y) - exact)) <= 0.5


def test_biquad_model_counts_clipped_outputs():
    unity_gain_two = [[16384, 0, 0, 0, 0]]  # b0 = 2.0 in Q13
    y, clipped = gen.model_biquad([20000, -20000, 100], unity_gain_two, 2)
    assert y == [gen.Q15_MAX, gen.Q15_MIN, 200]
    assert clipped == 2


def test_scale_sos_keeps_response_and_limits_every_stage_to_unity_peak():
    sos = signal.ellip(3, 0.5, 50, [0.15, 0.25], "bandpass", fs=1, output="sos")
    scaled = gen.scale_sos(sos)
    _, h_orig = signal.sosfreqz(sos, worN=4096)
    _, h_scaled = signal.sosfreqz(scaled, worN=4096)
    assert np.allclose(h_orig, h_scaled, rtol=1e-9, atol=1e-12)
    for k in range(len(scaled) - 1):
        _, h = signal.sosfreqz(scaled[:k + 1], worN=gen.SCALE_GRID)
        assert np.max(np.abs(h)) == pytest.approx(1.0, rel=1e-12)


def test_rounding_bound_of_feedforward_stage_is_half_lsb():
    sos_q = np.array([[0.5, 0.25, 0.125, 1.0, 0.0, 0.0]])
    assert gen.iir_rounding_bound(sos_q) == pytest.approx(0.5)


def test_rounding_bound_of_one_pole_matches_geometric_series():
    # 1 / (1 - 0.5 z^-1) has h[n] = 0.5^n, so sum |h| = 2 and the bound is 1 LSB.
    sos_q = np.array([[1.0, 0.0, 0.0, 1.0, -0.5, 0.0]])
    assert gen.iir_rounding_bound(sos_q) == pytest.approx(1.0)


def test_post_shift_is_the_smallest_that_fits():
    assert gen.choose_post_shift(np.array([[0.5, 0.0, 0.0, 1.0, -0.9, 0.2]])) == 0
    assert gen.choose_post_shift(np.array([[0.5, 1.0, 0.5, 1.0, -1.8, 0.81]])) == 1
    assert gen.choose_post_shift(np.array([[2.5, 0.0, 0.0, 1.0, 0.0, 0.0]])) == 2


def test_committed_header_is_up_to_date():
    text = HEADER.read_text(encoding="ascii")
    versions = re.search(r"numpy (\S+), scipy (\S+)\.\n", text)
    if versions.groups() != (np.__version__, scipy.__version__):
        pytest.skip("header was generated with different numpy/scipy versions")
    designs, mix, overload = gen.build()
    assert gen.render_header(designs, mix, overload) == text


def test_every_design_meets_its_bound_and_overload_exercises_clipping():
    designs, _, _ = gen.build()
    for d in designs:
        assert d.max_error <= d.bound + gen.REFERENCE_SLACK
        assert d.max_error > 0.0
    assert any(d.kind == "fir" and d.overload_clips > 0 for d in designs)
    assert any(d.kind == "biquad" and d.overload_clips > 0 for d in designs)
