#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
"""Compare BEHSWERK against the pinned NoAmp V1 Early DSP at 48 kHz."""
import argparse
from itertools import product
import os
from pathlib import Path
import subprocess

import numpy as np


def render(exe, volts, controls, factor=None):
    args = [exe, *([] if factor is None else [factor]), *controls]
    env = None if factor is None else dict(os.environ, NALR_NODRY="1")
    result = subprocess.run(list(map(str, args)), input=volts.tobytes(),
                            capture_output=True, check=True, env=env)
    data = np.frombuffer(result.stdout, dtype=np.float64)
    assert data.shape == volts.shape and np.isfinite(data).all()
    return data


def db(magnitude):
    return 20 * np.log10(np.maximum(magnitude, 1e-14))


def response(host, reference):
    count = 16384
    impulse = np.zeros(count)
    impulse[0] = 1e-4
    frequency = np.fft.rfftfreq(count, 1 / 48000)
    band = (frequency >= 30) & (frequency <= 12000)
    corners = [(d, v, b, t, p) for v in (1, 100)
               for d, b, t, p in product((0, 100), repeat=4)]
    corners.extend((d, 50, b, t, p)
                   for d, b, t, p in product((0, 50, 100), repeat=4))
    worst = 0
    for knobs in corners:
        got = db(abs(np.fft.rfft(render(host, impulse, knobs))))
        want = db(abs(np.fft.rfft(render(reference, impulse, knobs, factor=2))))
        significant = band & (want >= want[band].max() - 40)
        error = max(abs(got[significant] - want[significant]))
        worst = max(worst, error)
        assert error < .85, (knobs, error)
    print(f"FR, {len(corners)} settings at 30 Hz–12 kHz: {worst:.3f} dB max")


def harmonics(volts, fundamental):
    spectrum = abs(np.fft.rfft(volts[-24000:]))
    indices = np.arange(fundamental // 2, len(spectrum), fundamental // 2)
    root = spectrum[indices[0]]
    alias = np.setdiff1d(np.arange(1, 6001), indices)
    return np.array([db(root), db(np.linalg.norm(spectrum[indices[1:]]) / root),
                     db(np.linalg.norm(spectrum[alias]) / root)])


def nonlinear(host, reference):
    knobs = (90, 50, 50, 50, 85)
    time = np.arange(48000) / 48000
    worst = np.zeros(2)
    for hz, amplitude in product((32, 110, 220, 960, 3254, 5754, 7918),
                                 (.03, .3, 1.62, 3.24)):
        wave = amplitude * np.sin(2 * np.pi * hz * time)
        want = harmonics(render(reference, wave, knobs, factor=2), hz)
        got = harmonics(render(host, wave, knobs), hz)
        delta = abs(got[:2] - want[:2])
        worst = np.maximum(worst, delta)
        assert delta[0] < .25 and delta[1] < .65, (hz, amplitude, delta)
        if hz in (3254, 5754, 7918) and amplitude >= .3:
            single = harmonics(render(reference, wave, knobs, factor=1), hz)
            assert got[2] <= want[2] + 1 and got[2] <= single[2] - 10, (hz, got, want, single)
    low_b = 1.62 * np.sin(2 * np.pi * 30.8677 * time)
    y = render(host, low_b, knobs)
    ref = render(reference, low_b, knobs, factor=2)
    np.testing.assert_allclose(np.max(abs(y[-24000:])), np.max(abs(ref[-24000:])), rtol=.01)
    print(f"28 nonlinear inputs: fundamental {worst[0]:.3f} dB, THD {worst[1]:.3f} dB max")
    print("Low B 30.87 Hz at full-scale input: peak matches reference within 1%")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host", type=Path)
    parser.add_argument("reference", type=Path)
    args = parser.parse_args()
    response(args.host.resolve(), args.reference.resolve())
    nonlinear(args.host.resolve(), args.reference.resolve())
