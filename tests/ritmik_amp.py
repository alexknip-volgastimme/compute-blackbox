"""Exercise RITMIK's native DSP, packaged pi32v2 instructions and input boost."""
import ctypes as ct
import itertools
import json
import math
import os
from pathlib import Path
import random
import subprocess
import tempfile
import zlib

from latency_modules import call, module

Params = ct.c_uint8 * 16
FS = 1 << 23
PACKAGE = Path("build/modules/pedal-effects/ritmik-amp.llfx")
ARCHIVE = Path("archive/llfx/ritmik-amp/RITMIK-AMP-v6.llfx")
SOURCE = Path("modules/pedal-effects/ritmik-amp")
SPEC = json.loads((SOURCE / "module.json").read_bytes())
DEFAULT = {p["name"]: p["default"] for p in SPEC["parameters"]}


def controls(**edits):
    return Params(*(DEFAULT | edits).values())


def host_library(directory, reference_rate=1, probe=False):
    source = SOURCE / "amp.c"
    if probe:
        source = directory / "probe.c"
        source.write_text('''
#include "amp.c"
void boost(float *pcm, unsigned frames, float amount) {
    BellMemory s={0};
    for (unsigned i=0; i<frames; ++i) pcm[i]=boost_sample(&s,pcm[i],amount);
}
void neutral_eq(float *pcm, unsigned frames) {
    Baxandall eq;
    ToneMemory state={0};
    configure_bax(&eq,.5f,.5f);
    for (unsigned i=0; i<frames; ++i) pcm[i]=stomp_sample(&eq,&state,pcm[i],0.f);
}
''')
    library = directory / f"amp-{reference_rate}.so"
    compiler = [os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off",
                "-Wall", "-Wextra", "-Werror", "-fPIC", "-shared", "-Isdk/llfx",
                "-I", SOURCE, "-DLLFX_SAMPLE_RATE=48000", "-DLLFX_HEADROOM=1"]
    if reference_rate != 1:
        compiler += ["-DRITMIK_REFERENCE", f"-DRITMIK_RATE_FACTOR={reference_rate}"]
    subprocess.run([*compiler, source, "-lm", "-o", library], check=True)
    return ct.CDLL(str(library))


def check_dma(proc, native, state_type):
    eight, sixteen, host, irregular = (state_type() for _ in range(4))
    rng = random.Random(5150)
    for i in range(8192):
        if i % 73 == 0:
            params = Params(*(rng.randrange(p["min"], p["max"]+1) for p in SPEC["parameters"]))
        pcm = [rng.randrange(-FS, FS) for _ in range(32)]
        expected = call(native, host, params, pcm)
        split = call(proc, eight, params, pcm[:16]) + call(proc, eight, params, pcm[16:])
        chunked = call(native, irregular, params, pcm[:6]) + call(native, irregular, params, pcm[6:])
        assert call(proc, sixteen, params, pcm) == split == expected == chunked, i
        assert split[::2] == split[1::2] and max(map(abs, split)) < 8*FS
    assert bytes(eight) == bytes(sixteen) == bytes(host) == bytes(irregular)
    assert not any(bytes(host)[SPEC["state_bytes"]:])
    print("131072 frames: DMA8/DMA16/pi32v2/C PCM and state match through random control changes")


def tone_input(bin_number, n, amplitude, periods=4):
    return [int(FS * amplitude * math.sin(math.tau*bin_number*i/n)) for i in range(periods*n)]


def render(proc, state_type, p, source, chunk=16):
    state = state_type()
    mono = []
    for i in range(0,len(source),chunk):
        pcm = [word for x in source[i:i+chunk] for word in (x,x)]
        mono.extend(call(proc,state,p,pcm)[::2])
    return mono


def spectral_energy(samples, bin_number):
    n = len(samples)
    omega = math.tau*bin_number/n
    re = sum(x*math.cos(omega*i) for i,x in enumerate(samples))/n
    im = sum(x*math.sin(omega*i) for i,x in enumerate(samples))/n
    return 2*(re*re+im*im)


def check_boost(lib):
    samples = [1.01, -.39, 3.11, 0., -2.]
    array = (ct.c_float * len(samples))(*samples)
    reference = bytes(array)
    lib.boost(array, len(array), ct.c_float(0.))
    assert bytes(array) == reference
    lib.neutral_eq(array, len(array))
    assert max(abs(x-y) for x,y in zip(array,samples)) < .00004
    print("BOOST at zero is bit-exact and STOMP EQ at center is flat")
    n = 4096
    for bin_number, peak in ((4,3.), (67,9.), (1021,3.)):
        raw = tone_input(bin_number,n,.95)
        increases = []
        for boost in (0., .5, 1.):
            array = (ct.c_float * len(raw))(*(x/FS for x in raw))
            lib.boost(array, len(array), ct.c_float(boost))
            ratio = spectral_energy(array[-n:],bin_number)/spectral_energy(raw[-n:],bin_number)*FS**2
            increases.append(10*math.log10(ratio))
        assert 0 < increases[1] < increases[2] and abs(increases[2]-peak) < .15, increases
        if bin_number == 67:
            assert max(array) > 2.6  # internal excitation stays above PCM unity
        print(f"BOOST {48000*bin_number/n:.1f} Hz: " + "/".join(f"{v:.2f}" for v in increases) + " dB")


def check_modes(proc, state_type):
    n = 1024
    stimulus = tone_input(17,n,.018)
    for channel, mode in itertools.product(range(5), range(3)):
        p = controls(CHANNEL=channel, MODE=mode)
        reference = render(proc,state_type,p,stimulus)
        boosted = render(proc,state_type,controls(CHANNEL=channel,MODE=mode,BOOST=100),stimulus)
        assert boosted != reference
        attack = call(proc,state_type(),p,[FS//4]*2 + [0]*14)
        assert attack[0], (channel,mode)
        assert call(proc,state_type(),p,[0]*16) == [0]*16
        assert call(proc,state_type(),controls(CHANNEL=channel,MODE=mode,VOLUME=0),[FS]*16) == [0]*16
        for power_knob in ("MASTER","RESONANCE"):
            variation=render(proc,state_type,controls(CHANNEL=channel,MODE=mode,**{power_knob:100}),stimulus)
            assert (variation != reference) == (mode == 0), (channel,mode,power_knob)
        quiet = render(proc,state_type,p,tone_input(5,n,.001))[-n:]
        loud = render(proc,state_type,p,tone_input(5,n,.25))[-n:]
        assert spectral_energy(quiet,5)/.001**2 > spectral_energy(loud,5)/.25**2
    print("All 15 routes: boost response, silence, same-frame onset, mute, power-only controls and compression")


def check_automation(proc, state_type):
    # The parameter is exercised across zero twice on a held note.
    raw = tone_input(7,2048,.013,18)
    p = controls(CHANNEL=0, MODE=1)
    state = state_type()
    boosted = []
    for i in range(0,len(raw),16):
        if i in (2048,8192):
            p[9] = 100 if i == 2048 else 0
        pcm = [word for x in raw[i:i+16] for word in (x,x)]
        boosted.extend(call(proc,state,p,pcm)[::2])
    unboosted = render(proc,state_type,controls(CHANNEL=0,MODE=1),raw)
    assert boosted[:2048] == unboosted[:2048] and boosted[4096:8192] != unboosted[4096:8192]
    assert max(abs(a-b) for a,b in zip(boosted[-2048:],unboosted[-2048:])) < 20
    assert max(abs(a-b) for a,b in zip(boosted[1024:],boosted[1025:])) < FS*.01

    state = state_type()
    p = controls(CHANNEL=4, BOOST=100)
    for _ in range(40):
        call(proc,state,p,[FS//4]*16)
    p[0],p[8] = 1,2
    transition = [sample for _ in range(17) for sample in call(proc,state,p,[FS//4]*16)[::2]]
    assert transition[63] == 0 and max(abs(x) for x in transition) < FS


def check_extremes(proc, state_type):
    # Test the eight EQ corners in every route. Exercise both polarities of
    # the 18 dB bus guard band before letting the coupling networks recover.
    for channel, mode, knobs in itertools.product(range(5),range(3),itertools.product((0,100),repeat=3)):
        p = controls(CHANNEL=channel,MODE=mode,GAIN=100,BOOST=100,BASS=knobs[0],MID=knobs[1],
                     TREBLE=knobs[2],MASTER=100,VOLUME=100,PRESENCE=100,RESONANCE=100,**{"LOW CUT Hz":250})
        state = state_type()
        for peak in (8*FS-1,-8*FS):
            for _ in range(16):
                out = call(proc,state,p,[peak]*32)
                assert max(map(abs,out)) < 8*FS-1, (channel,mode,knobs)
        for _ in range(4500):
            out = call(proc,state,p,[0]*32)
        assert max(map(abs,out)) < 8, (channel,mode,knobs,out)
        assert all(math.isfinite(x) for x in (ct.c_float*((SPEC["state_bytes"]-20)//4)).from_buffer(state))


def folded_level(samples, bin_number):
    dc = (sum(samples)/len(samples))**2
    in_band = [spectral_energy(samples,k) for k in range(bin_number,len(samples)//2,bin_number)]
    energy = sum(x*x for x in samples)/len(samples)
    return 10*math.log10(max((energy-dc-sum(in_band))/in_band[0],1.e-14))


def check_adaa(native, state_type, directory):
    old, old_state = module(ARCHIVE, directory/"v6")
    n=4096
    # Coherent single tones leave only harmonics and foldback in the FFT.
    # Use the same input level and GAIN for the two released shapes.
    for channel, bin_number in itertools.product((2,3),(431,897)):
        signal=tone_input(bin_number,n,.25)
        baseline=render(old,old_state,Params(channel,65,50,50,50,50,70,35,0),signal)[-n:]
        a=folded_level(baseline,bin_number)
        for boost in (0,100):
            revised=render(native,state_type,controls(CHANNEL=channel,GAIN=65,BOOST=boost),signal)[-n:]
            b=folded_level(revised,bin_number)
            assert a-b > 5, (channel,bin_number,boost,a,b)
            print(f"Channel {channel}, {bin_number*48000/n:.0f} Hz, BOOST {boost}: folded energy {a:.1f} → {b:.1f} dBc")


def main():
    blob=PACKAGE.read_bytes()
    assert blob == Path("web/modules/pedal-effects-v1/ritmik-amp.llfx").read_bytes()
    assert blob == Path("web/basic/ritmik-amp.llfx").read_bytes()
    assert list(blob[4:8]) == [129,1,4,1] and int.from_bytes(blob[20:24],"little") == 48000
    assert int.from_bytes(blob[12:16],"little") == int(SPEC["id"],16)
    assert int.from_bytes(blob[16:20],"little") == SPEC["version"]
    assert int.from_bytes(blob[26:28],"little") == SPEC["state_bytes"]
    assert list(blob[32:38]) == [12,1,129,0,0,0]
    assert [int.from_bytes(blob[84+24*i:86+24*i],"little") for i in range(12)] == list(DEFAULT.values())
    assert zlib.crc32(blob[:-4]) == int.from_bytes(blob[-4:],"little")
    with tempfile.TemporaryDirectory() as work:
        root=Path(work)
        proc, state_type=module(PACKAGE,root/"pi32")
        lib=host_library(root,probe=True)
        native=lib.llfx_process
        check_dma(proc,native,state_type)
        check_modes(native,state_type)
        check_boost(lib)
        check_automation(native,state_type)
        check_extremes(native,state_type)
        check_adaa(native,state_type,root)


if __name__ == "__main__":
    main()
