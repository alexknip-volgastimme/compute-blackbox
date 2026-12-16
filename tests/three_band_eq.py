# SPDX-License-Identifier: GPL-3.0-only
"""Measure the shared three-band DSP through Master EQ and packaged LLFX."""
import ctypes as ct
import json
import math
import os
from pathlib import Path
import random
import subprocess
import tempfile

from equalizers import call, check_curve, module, multitone, snapshot

ROOT = Path(__file__).resolve().parents[1]
FIELDS = json.loads((ROOT / "modules/pedal-effects/eq/three-band-eq.json").read_text())["parameters"]
DEFAULTS = [p["default"] for p in FIELDS]


def master_model(folder):
    library = folder / "master-eq.so"
    # The wrapper omits routing and Master attenuation. Feed packed codec
    # words here, then test final DAC limiting separately in COMPUMULATOR.
    source = """
#include <string.h>
#include "raw.h"
#define FM1_TICKS_PER_US 24
#include "master_eq.h"

unsigned center(unsigned index) { return eq_center(index); }
void reset(void *state) {
    master_eq_init();
    master_eq_request = master_eq_applied = 0;
    master_eq_prefs = master_eq_defaults;
}
void process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames) {
    master_eq_prefs.selected = 1;
    master_eq_prefs.slot[0] = (ThreeBandControls){p[0],p[1],p[2],p[4],p[5]};
    master_eq_publish();
    int32_t packed[32];
    for (unsigned i=0; i<frames*2; ++i)
        packed[i] = (pcm[i] & 0xffffff) | 0x56000000;
    if (master_eq_process(packed,pcm,frames,1)==packed) {
        for (unsigned i=0; i<frames*2; ++i) pcm[i]=pcm24(packed[i]);
    }
}
"""
    subprocess.run([os.environ.get("CC", "cc"), "-O2", "-ffp-contract=off", "-shared", "-fPIC",
                    "-I" + str(ROOT / "sdk/llfx"), "-I" + str(ROOT / "firmware/core"),
                    "-I" + str(ROOT / "firmware/audio"), "-x", "c", "-", "-o", library],
                   input=source, text=True, check=True)
    lib = ct.CDLL(str(library))
    for index, value in enumerate(FIELDS[4]["choices"]):
        assert lib.center(index) == int(value.split()[0]), (index, value, lib.center(index))

    def state():
        lib.reset(None)
        return ct.c_uint8(0)

    return lib.process, state


def settings(**values):
    return snapshot(FIELDS, [values.get(field["name"], default) for field, default in zip(FIELDS, DEFAULTS)])


def checks(effect, llfx):
    process, State = effect
    state = State()
    rng = random.Random(31)
    limit = 1 << (26 if llfx else 23)
    samples = [limit-1, -limit] + [rng.randrange(-limit, limit) for _ in range(30)]
    assert call(process, state, settings(), samples) == samples
    # Only the other test instance gets this left-channel history.
    if llfx:
        a, b = State(), State()
        active = settings(MID=12, **{"MID FREQ":0, "MID Q":100})
        call(process, a, active, [1 << 22, 0] + [0]*30)
        assert any(call(process, a, active, [0]*32))
        assert not any(call(process, b, active, [0]*32))
        for gain in (-12, 12):
            p = settings(GAIN=gain+12)
            pcm = [8388607, -7654321]*8
            out = call(process, State(), p, pcm)
            assert all(abs(y-x*10**(gain/20)) < 1000 for x, y in zip(pcm, out))
            if gain > 0:
                assert max(out) > (1 << 24)
        state = State()
        pcm = [1800000, -2300000]*16
        assert call(process, state, settings(), pcm) == pcm
        rendered = [call(process, state, settings(GAIN=24), pcm) for _ in range(17)]
        rising = [sample for block in rendered for sample in block[::2]]
        assert all(0 <= b-a < 23000 for a, b in zip([pcm[0], *rising], rising))
        for _ in range(17):
            out = call(process, state, settings(), pcm)
        assert out == pcm

    def warm_state(prepared):
        # Master EQ fades in on request at a block boundary. Pre-roll on
        # silence so the impulse/tones measure the settled response.
        def fresh():
            state = State()
            for _ in range(17):
                call(process, state, prepared, [0]*32)
            return state
        return process, fresh

    worst = 0.
    for field, kind, hz in (("LOW", "low", 120), ("HIGH", "high", 4000)):
        for db in (-6, 6):
            p = settings(**{field: db+6})
            worst = max(worst, check_curve(warm_state(p), p, [(kind,hz,db,1)],
                                           [hz//4, hz, min(20000, hz*4)]))
    for index, hz in ((0,80), (48,800), (90,6000)):
        for q10 in (4, 7, 100):
            for db in (-6, 6):
                p = settings(MID=db+6, **{"MID FREQ":index, "MID Q":q10})
                worst = max(worst, multitone(warm_state(p), p, [("peak",hz,db,q10/10)],
                                            [hz//2, hz, hz*2], 0))
    # Two distinct, near-full-scale channels. The boost survives as a signed
    # graph sample above PCM24 at both frequency extremes.
    p = settings(LOW=12, HIGH=12)
    proc, fresh = warm_state(p)
    state = fresh()
    peak = [0, 0]
    for start in range(0, 24000, 16):
        pcm = [round(.95*(1<<23)*math.sin(2*math.pi*f*i/48000))
               for i in range(start, start+16) for f in (20, 12000)]
        out = call(proc, state, p, pcm)
        if start > 12000:
            for ch in range(2):
                peak[ch] = max(peak[ch], max(map(abs,out[ch::2])))
    assert all(1.7*(1<<23)<v<2*(1<<23) for v in peak), peak
    print(f"{'3 BAND EQ' if llfx else 'Master EQ'}: {worst:.3f} dB max response error, stereo hot/flat pass")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        checks(master_model(folder), llfx=False)
        effect = module(ROOT / "build/modules/pedal-effects/three-band-eq.llfx", folder / "native")
        checks(effect, llfx=True)
