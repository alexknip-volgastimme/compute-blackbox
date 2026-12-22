"""Run OCTAVER's packaged pi32v2 code, optionally on the Cycfi Q plucks."""
from array import array
import argparse
import math
from pathlib import Path
import re
from statistics import median
import subprocess
import tempfile

from latency_modules import Params, call, module
from midimaschine_audio import OPEN_KEYS
from polyharm import hz, pluck, render


def mono(process, state, controls, samples, size=8):
    return render(process, state, controls, samples[:len(samples)//size*size], size)


def frequency(samples):
    edges = [i for i in range(1, len(samples)) if samples[i-1] <= 0 < samples[i]]
    assert len(edges) >= 3
    return 48000 * (len(edges)-1) / (edges[-1]-edges[0])


def low_strings(process, State):
    sub = Params(0, 50, 0, 0, 40, 0, 0, 50)
    for key in range(28, 34):  # E1 through A1 on a four-string bass
        samples = pluck(key, 24000, bass=True)
        for bass in (0, 1):
            sub[5] = bass
            audio = mono(process, State(), sub, samples)
            measured = frequency(audio[6000:])
            assert abs(measured / (hz(key)*.5) - 1) < .02, (key, bass, measured)

    # B0 still ringing under G1 used to pull SUB -1 down to about 12 Hz.
    def note(key, t):
        p = 2*math.pi*hz(key)*t
        wave = math.sin(p) + .44*math.sin(2*p+.3) + .29*math.sin(3*p+.4)
        return wave * min(250*t, 1) * math.exp(-1.6*t)

    samples = []
    for i in range(36000):
        t = i/48000
        x = note(23, t)
        if t >= .24:
            x = x*.45*math.exp(-(t-.24)/.52) + note(31, t-.24)
        samples.append(int(1300000*x))
    sub[5] = 1
    audio = mono(process, State(), sub, samples)
    # Check individual cycles after acquisition so a short dip can't hide
    # in the average pitch of the sustained note.
    edges = [i for i in range(18000, len(audio)) if audio[i-1] <= 0 < audio[i]]
    assert len(edges) >= 8, edges
    for a, b in zip(edges, edges[1:]):
        assert abs(48000/(b-a) / (hz(31)*.5) - 1) < .05, (a, b)


def exercise(process, State):
    frame = [123456, -654321] + [0]*14
    dry = Params(50, 0, 0, 0, 40, 0, 55, 50)
    assert call(process, State(), dry, frame) == frame
    for field in (0, 7):
        dry[field] = 100
        assert call(process, State(), dry, frame) == [2*x for x in frame]
        dry[field] = 25
        assert call(process, State(), dry, frame) == [int(x/2) for x in frame]
        dry[field] = 0
        assert not any(call(process, State(), dry, frame))
        dry[field] = 50

    # A stronger second harmonic should not become the octave source.
    for key in (21, 23, 28, 40, 52, 69, 84, 88):
        signal = pluck(key, 24000, bass=True)
        for voice, ratio in ((1, .5), (2, .25), (3, 2)):
            controls = Params(0, 0, 0, 0, 60, key < 40, 0, 50)
            controls[voice] = 50
            state = State()
            audio = mono(process, state, controls, signal)
            assert audio == mono(process, State(), controls, signal, 16)
            onset = next(i for i, x in enumerate(audio) if abs(x) > 1024)
            assert onset < 3840, (key, voice, onset)
            measured = frequency(audio[6000:])
            assert abs(measured / (hz(key)*ratio) - 1) < .02, (key, voice, measured)
            tail = mono(process, state, controls, [0]*14400)
            assert not any(tail[-480:])

    low_strings(process, State)

    # Shape has a continuous midpoint. Muting all wet voices returns to
    # the exact dry stream, even with live envelope and filter history.
    signal = pluck(45, 12000)
    state = State()
    controls = Params(0, 50, 25, 0, 80, 0, 0, 50)
    soft = mono(process, State(), controls, signal)
    controls[6] = 50
    middle = mono(process, State(), controls, signal)
    controls[6] = 100
    hot = mono(process, state, controls, signal)
    assert max(abs(a-b) for a,b in zip(soft, hot)) > 10000
    assert max(abs(a+b-2*m) for a,b,m in zip(soft, hot, middle)) < 10
    assert mono(process, state, dry, signal)[64:] == signal[64:]

    # A continuous fretless slide, vibrato and two legato intervals.
    for key, bass in ((23, 1), (45, 0)):
        controls = Params(0, 50, 0, 0, 60, bass, 0, 50)
        def glide(t):
            return key + min(7, t*10) + .37*math.sin(2*math.pi*5*t)
        for pitch in (glide, lambda t: key + (0 if t < .3 else 5 if t < .6 else 2)):
            samples = pluck(pitch, 48000, bass)
            audio = mono(process, State(), controls, samples)
            # Estimate with the upper octave for enough cycles on low B.
            up = Params(0, 0, 0, 50, 60, bass, 0, 50)
            upper = mono(process, State(), up, samples)
            for end in (13200, 27600, 43200):
                measured = frequency(upper[end-7200:end])
                expected = 2*hz(pitch((end-3600)/48000))
                assert abs(measured/expected-1) < .08, (key, end, measured, expected)
                assert max(map(abs, audio[end-7200:end])) > 10000
    print("PASS OCTAVER dry, gain, DMA8/16, dominant harmonics, three voices, slides and release")


def di(process, State, folder):
    times, errors = [], []
    for path in sorted(folder.glob("*.wav")):
        name = re.match(r"(-?\d)([abc])-", path.name)
        if not name:
            continue
        key = OPEN_KEYS[int(name[1])] + 12*"abc".index(name[2])
        raw = subprocess.check_output(["ffmpeg", "-v", "error", "-i", path, "-ac", "1",
                                       "-ar", "48000", "-f", "s16le", "-"])
        signal = array("h", raw)
        start = next(i for i, v in enumerate(signal) if abs(v) > 655)
        samples = [256*v for v in signal[:start+24000]]
        controls = Params(0, 50, 0, 0, 60, key < 40, 0, 50)
        audio = mono(process, State(), controls, samples)[start:]
        times.append(next(i for i, v in enumerate(audio) if abs(v) > 2048)/48)
        errors.append(1200*math.log2(frequency(audio[-14400:])/(hz(key)*.5)))
    assert len(times) == 24 and max(map(abs, errors)) < 60, errors
    print(f"Q DI {len(times)} notes, median wet onset {median(times):.1f} ms, "
          f"worst sustained error {max(map(abs, errors)):.1f} cents")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("--di", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        process, State = module(args.package, Path(work)/"octaver")
        exercise(process, State)
        if args.di:
            di(process, State, args.di)
