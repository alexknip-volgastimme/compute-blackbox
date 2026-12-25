"""Compare every packaged pi32v2 entry to host C with actual LLFX control bytes."""
import ctypes as ct
import json
import math
import os
from pathlib import Path
import random
from shutil import copyfile
import struct
import subprocess
import sys
import tempfile
import zlib

from latency_modules import call
from pi32_model import PcRelativeData, translate

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from llfx_inventory import active_inventory, flat_pedal_effect, inventory


def controls(spec, field):
    raw = bytearray(128)  # includes the optional AUX pointer on host and target
    if spec["abi_minor"] == 4:
        packed = shift = 0
        for param in spec["parameters"]:
            packed |= param[field] << shift
            shift += param.get("bits",max(1,param["max"].bit_length()))
        width = spec.get("snapshot_bytes", 16)
        offset = 44 if width == 32 else 0  # extended snapshot follows the host context
        raw[offset:offset+width] = packed.to_bytes(width,"little")
        return (ct.c_uint8 * len(raw)).from_buffer_copy(raw)
    for i, p in enumerate(spec["parameters"]):
        struct.pack_into("<H", raw, 2*i, p[field])
    return (ct.c_uint8 * len(raw)).from_buffer_copy(raw)


# Short-window quadrature tolerates the donor's SOLA grain sidebands.
def band_power(rendered, hz):
    size = 1600
    co = [math.cos(math.tau*hz*i/48000) for i in range(size)]
    si = [math.sin(math.tau*hz*i/48000) for i in range(size)]
    power = 0
    for t in range(6400, len(rendered)-size+1, size):
        chunk = rendered[t:t+size]
        power += sum(x*c for x, c in zip(chunk, co))**2 + sum(x*s for x, s in zip(chunk, si))**2
    return power


def muff_pro_response(process, State, spec):
    fields = spec["parameters"]
    assert [f["name"] for f in fields] == [
        "SUSTAIN", "TONE", "VOLUME", "FILTER", "LOW CUT", "DRY MIX"]
    assert [f["default"] for f in fields[3:]] == [0, 0, 0]
    assert [f["choices"] for f in fields[3:5]] == [["PRO", "MUFF"]]*2
    assert fields[5]["max"] == 200 and spec["latency_frames"] == 7

    def render(data, values, state=None):
        p = controls(spec, "default")
        p[:6] = values
        if state is None:
            state = State()
        out = []
        for i in range(0, len(data), 32):
            out.extend(call(process, state, p, data[i:i+32]))
        return out

    source = [2100000, -900000]+[0]*62
    for mix in (0, 100, 200):
        dry = render(source, [50, 50, 0, 0, 0, mix])
        assert dry == [0]*14 + [v*mix//100 for v in source[:-14]]
    # A muted dry path must still retain the preceding seven stereo frames.
    # On the next block the first mix step is 1/256 of unity.
    state = State()
    impulse = [0]*18 + [256000, -128000] + [0]*12
    assert render(impulse, [50, 50, 0, 0, 0, 0], state) == [0]*32
    assert render([0]*32, [50, 50, 0, 0, 0, 100], state) == [1000, -500]+[0]*30
    params = [50, 50, 100, 0, 0]
    wet = render(source, params+[0])
    assert render(source, params+[100]) == [
        a+b for a, b in zip(wet, [0]*14+source[:-14])]

    def energy(hz, sustain=50, tone=50, stock=0, bass=0):
        mono = [round(1600*math.sin(math.tau*hz*i/48000)) for i in range(9600)]
        out = render([v for x in mono for v in (x, x)],
                     [sustain, tone, 100, stock, bass, 0])
        return sum(x*x for x in out[9600::2])

    assert energy(640, 100) > 10*energy(640, 0)
    for stock in (0, 1):
        assert energy(4000, tone=100, stock=stock) > 8*energy(4000, tone=0, stock=stock)
        assert energy(80, stock=stock, bass=1) > 2*energy(80, stock=stock)
    assert energy(120, stock=0, tone=100) > 4*energy(120, stock=1, tone=100)
    state = State()
    for v in (0, 1, 0):
        render([4000000]*512, [100, 0, 100, v, v, 0], state)
    mute = render([0]*1024, [0, 100, 0, 0, 0, 0], State.from_buffer_copy(state))
    assert not any(mute[512:])
    tail = render([0]*48000, [0, 100, 100, 0, 0, 0], state)
    assert any(tail[:512]) and not any(tail[-2000:])


def pitch_range(process, State, p):
    # Two independent notes exercise a polyphonic input at both extremes.
    # Each shifted note must dominate its original frequency at 100% MIX.
    frequencies = (240, 360)
    for shift, ratio in ((0, .25), (48, 4)):
        state = State()
        p[0], p[2], p[4] = shift, 100, 0
        rendered = []
        for t in range(0, 38400, 16):
            data = []
            for j in range(t, t+16):
                sample = int(1200000*sum(math.sin(math.tau*f*j/48000) for f in frequencies))
                data.extend((sample, sample))
            rendered.extend(call(process, state, p, data)[::2])
        for f in frequencies:
            assert band_power(rendered, f*ratio) > 5*band_power(rendered, f), ("pitch range", shift, f)


def church_registers(process, State):
    # Solo each stop on the same two-note chord, left channel only.
    chord = [int(900000*(math.sin(math.tau*240*t/48000) + math.sin(math.tau*360*t/48000)))
             for t in range(25600)]
    for stop, ratio in enumerate((.5, 1, 2, 4)):
        state, p = State(), (ct.c_uint8 * 44)()
        p[2*stop] = 100
        rendered = []
        for t in range(0, len(chord), 16):
            src = [v for x in chord[t:t+16] for v in (x, 0)]
            y = call(process, state, p, src)
            assert y[::2] == y[1::2], ("organ mono wet", stop)
            rendered.extend(y[::2])
        # The 1600-frame windows have 30 Hz bins. The adjacent bin falls
        # outside either note for all four registrations.
        for f in (240, 360):
            hz = f*ratio
            assert band_power(rendered, hz) > 5*band_power(rendered, hz+30), ("organ stop", stop, hz)
    state, p = State(), (ct.c_uint8 * 44)()
    p[8] = 100
    src = [8388607, -8388608]*8
    assert call(process, state, p, src) == src


def triangle_response(process, State):
    # The linear tone stack follows both clippers. Relative fundamental levels
    # at different pot positions must match the loaded analogue network.
    def render(hz, sustain, tone, volume=65):
        state = State()
        p = (ct.c_uint8 * 44)(sustain, 0, tone, 0, volume)
        result = []
        for t in range(0, 11200, 16):
            pcm = [v for k in range(t, t+16)
                   for v in [round(8389*math.sin(math.tau*hz*k/48000))]*2]
            out = call(process, state, p, pcm)
            assert out[::2] == out[1::2]
            result.extend(out[::2])
        return result

    for hz in (120, 960, 4800):
        omega = 2j*48000*math.tan(math.pi*hz/48000)
        r, pot = 1/33000, 1/100000
        # Common denominator cancels in the ratio to the dark endpoint.
        low = r*(r+pot+omega*4e-9) + pot*omega*4e-9
        high = r*pot + (r+pot+omega*10e-9)*omega*4e-9
        dark = band_power(render(hz, 50, 0), hz)
        for tone in (50, 100):
            measured = band_power(render(hz, 50, tone), hz)/dark
            expected = abs(1+(high/low-1)*tone/100)**2
            assert abs(10*math.log10(measured/expected)) < .05, (hz, tone)
    clean, fuzz = [render(960, sustain, 50) for sustain in (0, 100)]
    assert band_power(clean, 2880) < .00001*band_power(clean, 960)
    assert band_power(fuzz, 2880) > .01*band_power(fuzz, 960)
    assert not any(render(120, 100, 50, 0))

    # Both inputs contribute with equal weight to the single circuit.
    left, right = State(), State()
    p = (ct.c_uint8 * 44)(70, 0, 50, 0, 60)
    rng = random.Random(71)
    for block in range(80):
        block = [rng.randrange(-1000000, 1000000) for _ in range(16)]
        swapped = [x for l,r in zip(block[::2],block[1::2]) for x in (r,l)]
        result = call(process, left, p, block)
        assert result == call(process, right, p, swapped)
        assert result[::2] == result[1::2]


def reverse_grain(process, State, p):
    state = State()
    p[0], p[1], p[2], p[4], p[6] = 250, 0, 0, 61, 0
    echoes = []
    for t in range(0, 24000, 16):
        data = [0]*32
        if t in (2400, 7200):
            data[0] = data[1] = 4194304 if t == 2400 else 1048576
        out = call(process, state, p, data)
        if t < 12000:
            assert not any(out), "dry leaked through fully wet reverse delay"
        else:
            echoes.extend((l+r)*.5 for l,r in zip(out[::2],out[1::2]))
    # Pulses at 50 and 150 ms return in reverse order, around 350 and 450 ms.
    for at, amplitude in ((4800, 1048576), (9600, 4194304)):
        assert .5*amplitude < max(echoes[at-4:at+4]) < .65*amplitude


def reverse_levels(process, State, p):
    state = State()
    dry = [100000, -250000]*8
    p[4], p[6] = 0, 61
    assert call(process, state, p, dry) == dry
    p[6] = 67
    ramp = []
    for _ in range(8):
        ramp.extend(call(process, state, p, dry)[::2])
    assert all(a < b for a, b in zip([dry[0]] + ramp, ramp))
    assert abs(ramp[-1] - dry[0]*10**.3) <= 1
    p[6] = 0
    for _ in range(8):
        call(process, state, p, dry)
    assert not any(call(process, state, p, dry))


def rotary_latch(process, State, spec):
    # Compare latched transitions against explicit manual speed selection.
    # A disabled binding and cancel must never force STOP or change speed.
    a, b = State(), State()
    p, manual = controls(spec, "default"), controls(spec, "default")
    p[1] = 1
    p[19] = manual[19] = 253
    rng = random.Random(4201)

    def equivalent(n=100):
        for _ in range(n):
            pcm = [rng.randrange(-1000000, 1000001) for _ in range(32)]
            assert call(process, a, p, pcm) == call(process, b, manual, pcm)

    equivalent()
    p[19] = 254
    manual[0] = 2
    equivalent()
    p[1] = 0
    p[19] = 255
    equivalent()
    p[1] = 1
    equivalent()
    p[19] = 0  # accepted edge across counter wrap
    manual[0] = 1
    equivalent()
    p[21] = 1
    p[19] = 1  # cancellation resynchronizes the counter, no speed change
    equivalent()
    p[19] = 2
    manual[0] = 2
    equivalent()
    p[1] = 0
    equivalent()

    # With no depth or Doppler, the complementary split should be transparent
    # for a mono source. At WIDTH=0 a fully wet rotor has identical outputs.
    for mode in (0, 1):
        state = State()
        q = controls(spec, "default")
        q[3], q[7], q[6], q[11] = 0, 0, 100, mode
        for _ in range(32):
            pcm = [v for i in range(16)
                   for v in [rng.randrange(-1000000, 1000001)] * 2]
            out = call(process, state, q, pcm)
            assert max(abs(x-y) for x,y in zip(out, pcm)) <= 2
        q[3], q[7], q[4] = 100, 100, 0
        for block in range(64):
            pcm = [rng.randrange(-1000000, 1000001) for _ in range(32)]
            out = call(process, state, q, pcm)
            if block >= 2:
                assert out[::2] == out[1::2]


def interpreted(code, entry, work, state_bytes, fft):
    # Disassembling an inline data table as instructions is invalid.
    # Run the packaged code against the pinned COMPUMULATOR CPU instead.
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools/compumulator"))
    from build import binary
    core = binary().parents[2]/"crates/fm1-core"
    (work/"Cargo.toml").write_text(
        '[package]\nname="llfx_entry"\nversion="0.1.0"\nedition="2021"\n'
        '[lib]\npath="lib.rs"\ncrate-type=["cdylib"]\n[dependencies]\n'
        f'fm1-core={{path={json.dumps(str(core))}}}\n')
    (work/"text.bin").write_bytes(code)
    (work/"lib.rs").write_text(Path(__file__).with_name("pi32_entry.rs").read_text() +
        f"\nconst ENTRY:u32={entry}; const STATE_BYTES:usize={state_bytes};\n")
    target = work.parent / "pi32-target"
    subprocess.run(["cargo", "build", "--offline", "--release", "--target-dir", target],
                   cwd=work, check=True)
    library = work / "libllfx_entry.so"
    copyfile(target / "release/libllfx_entry.so", library)
    fn = ct.CDLL(str(library)).process
    fn.restype = None
    return lambda state, params, samples, frames: fn(state, params, samples, frames, fft)


def check(path, work, source, package):
    spec = json.loads(path.read_text())
    blob = Path(package).read_bytes()
    state_bytes = spec["state_bytes"]
    wet = "async_wet" in spec
    frames = spec["async_wet"]["block_frames"] if wet else 16
    assert blob[:4] == b"LLFX" and blob[4] & 63 == (2 if spec.get("micro_presets") else 1), path.stem
    assert blob[5:8] == bytes([1,spec["abi_minor"],1])
    assert struct.unpack_from("<4I", blob, 8) == (len(blob), int(spec["id"], 0), spec["version"], 48000)
    assert struct.unpack_from("<H", blob, 26)[0] + (blob[38] << 16) == state_bytes
    assert zlib.crc32(blob[:-4]) == int.from_bytes(blob[-4:], "little")
    assert blob[35] == wet and blob[60:62] == (bytes([frames, spec["async_wet"]["return_blocks"]]) if wet else bytes(2))
    services = ["tests/fixtures/spektralmaschine_fft.c","-lm"] if spec.get("real_fft2048") else []
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-shared", "-fPIC",
                    "-ffp-contract=off", "-DLLFX_SAMPLE_RATE=48000", "-DLLFX_HEADROOM=1", f"-DLLFX_WET_FRAMES={blob[60]}", f"-DLLFX_SNAPSHOT_BYTES={32 if blob[4] & 64 else 16}",
                    "-Isdk/llfx", source, *services, "-o", work/"ref.so"], check=True)
    host = ct.CDLL(str(work/"ref.so"))
    reference = host.process_with_fft if services else host.llfx_process
    if path.stem == "multigate":
        from multigate import parity
        parity(reference, package, work, None)
        print(path.stem, "OK", flush=True)
        return
    offset=(68+24*blob[32]+int.from_bytes(blob[64:68],"little")+15)&~15 if blob[6]==4 else 64+16*blob[32]
    code_size = int.from_bytes(blob[28:30], "little")
    code, entry = blob[offset:offset+code_size], int.from_bytes(blob[30:32], "little")
    if services or path.stem in ("blues-driver", "fluerescent-micro"):
        native = interpreted(code, entry, work, state_bytes, host.reference_fft if services else None)
    else:
        try:
            native = translate(code, entry, work, state_bytes, 128, frames).process
        except PcRelativeData:
            native = interpreted(code, entry, work, state_bytes, None)
    State = ct.c_uint8 * state_bytes
    ref, actual, short, short_ref = State(), State(), State(), State()
    rng = random.Random(249)
    p = controls(spec, "default")
    energy = 0
    # Two full max reverse grains, multiple ring wraps, control changes, and
    # full-scale stereo input. Verify both callback sizes, including effects
    # whose control smoothing intentionally depends on the callback rate.
    blocks = 6800 if path.stem == "reverse-delay" else 1200
    for k in range(blocks):
        if k == blocks//3:
            p = controls(spec, "max")
        if k == 2*blocks//3:
            p = controls(spec, "min")
        p[16] = int(wet and k in (0, blocks//2))
        data = [rng.randint(-8388608, 8388607) for _ in range(2*frames)]
        if path.stem == "muff-pro-6" and k < 60:
            data[1::2] = data[::2]
        y = call(native, actual, p, data)
        if path.stem in ("poly-pitch-st", "poly-octave"):
            dry = p[0]*.01 if path.stem=="poly-octave" else 1-p[2]*.01
            for i in range(0,len(y),2):
                assert abs((y[i]-y[i+1]) - dry*(data[i]-data[i+1])) <= 8, path.stem
        expected = call(reference, ref, p, data)
        assert all(-(8<<23) <= n < (8<<23) for n in y)
        diff = max(abs(a-b) for a, b in zip(y, expected))
        assert diff <= 2, (path.stem, k, diff, y[:4], expected[:4])
        if not wet:
            split = call(native, short, p, data[:16]) + call(native, short, p, data[16:])
            split_ref = call(reference, short_ref, p, data[:16]) + call(reference, short_ref, p, data[16:])
            diff = max(abs(a-b) for a, b in zip(split, split_ref))
            assert diff <= 2, (path.stem, k, "DMA8 C parity", diff)
            if split_ref == expected:
                assert split == y, (path.stem, k, "DMA8/16")
        energy += sum(abs(v) for v in y)
    assert energy > 0, path.stem
    if wet:
        # Poisoned audio histories after a drop must behave as fresh silence,
        # even for the shimmer feedback path and stereo side return.
        clean = State()
        p = controls(spec, "default")
        tail_energy = 0
        for k in range(1400):
            p[16] = int(k == 0)
            data = [0]*(2*frames)
            if path.stem == "spektralmaschine":
                # Spectral capture needs a pitched window. An isolated
                # impulse cannot establish a partial for resynthesis.
                if k < 100:
                    for i in range(frames):
                        v = int(2000000 * math.sin(math.tau * 220 * (k*frames+i) / 48000))
                        data[2*i:2*i+2] = [v, v]
            elif not k:
                data[:2] = [4194304, 2097152]
            tail = call(native, actual, p, data)
            assert tail == call(native, clean, p, data), (path.stem, k, "reset")
            if path.stem != "spektralmaschine" or k >= 100:
                tail_energy += sum(abs(x) for x in tail)
        assert tail_energy > 0, (path.stem, "missing wet return")
    elif bytes(ref) == bytes(short_ref):
        assert bytes(actual) == bytes(short), path.stem
    if path.stem == "muff-pro-6":
        muff_pro_response(native, State, spec)
    if path.stem == "triangle-muff":
        triangle_response(native, State)
    if path.stem == "poly-pitch-st":
        pitch_range(native, State, p)
    if path.stem == "church-organ":
        church_registers(native, State)
    if path.stem == "reverse-delay":
        reverse_grain(native, State, p)
        reverse_levels(native, State, p)
    if path.stem == "rotormaschine":
        rotary_latch(native, State, spec)
    print(path.stem, "OK", flush=True)


if __name__ == "__main__":
    if sys.argv[1:]:
        rows = inventory()
        paths = sys.argv[1:]
    else:
        rows = active_inventory()
        paths = [path for path in sorted(rows) if flat_pedal_effect(path)]
        targets = [rows[path][1] for path in paths]
        subprocess.run(["make", *targets], check=True)
    failures = []
    with tempfile.TemporaryDirectory() as temp:
        for manifest in paths:
            path = Path(manifest)
            work = Path(temp)/path.stem
            work.mkdir()
            try:
                check(path, work, *rows[manifest])
            except (AssertionError, KeyError, ValueError, OSError, subprocess.CalledProcessError) as error:
                failures.append(f"{path}: {error}")
    if failures:
        raise SystemExit("\n".join(failures))
