# SPDX-License-Identifier: GPL-3.0-only
"""Check packed legacy layouts and exercise both independent return mixers."""
import ctypes as c
from pathlib import Path
import random
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def descriptors(blob):
    fields = {}
    schema = bytearray(blob[6:7])
    table = 68 + 24 * blob[32]
    for pos in range(68, table, 24):
        d = blob[pos:pos + 24]
        name = d[:12].rstrip(b'\0').decode()
        fields[name] = tuple(d[20:22])
        schema.extend(d[:16] + d[18:22])
        low, high, _, step, unit, _, _, offset = struct.unpack_from('<3H4BH', d, 12)
        if offset:
            start = table + offset - 1
            size = (1 + (high - low) // step) * (2 if unit >= 9 else 12)
            schema.extend(blob[start:start + size])
    h = 2166136261
    for byte in schema:
        h = ((h ^ byte) * 16777619) & 0xffffffff
    return fields, h


def verify(name, version, package):
    old = (ROOT / f'archive/llfx/{name}/{name}-v{version}.llfx').read_bytes()
    new = (ROOT / f'web/modules/pedal-effects-v1/{package}.llfx').read_bytes()
    assert old[12:16] == new[12:16]
    fields, schema = descriptors(old)
    current, _ = descriptors(new)
    assert set(current) == (set(fields) - {'MIX'}) | {'WET', 'DRY'}
    layout = new.index(b'LMD1') + 10 + 14 * len(current)
    assert struct.unpack_from('<cBI', new, layout) == (
        b'N' if old[33] == 3 else b'P', len(fields), schema)
    for i, key in enumerate(current):
        assert struct.unpack_from('BB', new, layout + 6 + 2*i) == fields.get(key, (0, 0))

    with tempfile.TemporaryDirectory() as tmp:
        module = 'spring-tank' if name == 'spring' else 'reverb'
        lib = Path(tmp) / 'effect.so'
        subprocess.run(['cc', '-shared', '-fPIC', '-O2', '-DLLFX_SAMPLE_RATE=48000',
                        '-DLLFX_HEADROOM=1', '-Isdk/llfx', f'modules/pedal-effects/{module}.c',
                        '-o', lib], cwd=ROOT, check=True)
        process = c.CDLL(str(lib)).llfx_process
        process.argtypes = [c.c_void_p, c.c_void_p, c.c_void_p, c.c_uint]
        process.restype = None
        rng = random.Random(42)
        samples = [rng.randrange(-2000000, 2000000) for _ in range(24000)]

        def render(wet, dry, mute=False):
            packed = 0
            for i, (key, (bit, _)) in enumerate(current.items()):
                default = int.from_bytes(new[84+24*i:86+24*i], 'little')
                value = {'WET': wet, 'DRY': dry, 'KICK': 1}.get(key, default)
                packed |= value << bit
            p = (c.c_uint8 * 44)()
            p[:16] = packed.to_bytes(16, 'little')
            state = c.create_string_buffer(int.from_bytes(new[26:28], 'little'))
            pcm = (c.c_int32 * len(samples))(*samples)
            for frame in range(0, len(samples)//2, 8):
                if frame == 800 and name == 'spring':
                    p[19] = 1
                if mute and frame == 2048:
                    p[0] &= ~((1 << current['WET'][1]) - 1)
                process(state, p, c.byref(pcm, frame * 8), 8)
            return list(pcm)

        assert render(0, 61) == samples
        assert not any(render(0, 0))
        wet = render(61, 0)
        assert any(wet)
        assert max(abs(a + b - y) for a, b, y in zip(wet, samples, render(61, 61))) <= 2
        for signal, boosted in [(wet, render(67, 0)), (samples, render(0, 67))]:
            assert max(abs(x * 10**.3 - y) for x, y in zip(signal, boosted)) < 5
        ramp = render(61, 0, True)
        assert any(ramp[4100:4200]) and not any(ramp[12000:])
        print(name, 'legacy coordinates, levels and smoothing passed')


if __name__ == '__main__':
    verify('spring', 1, 'spring-v2')
    verify('reverb', 2, 'reverb')
