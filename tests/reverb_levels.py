# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the independent WET and DRY controls in both return mixers."""
import ctypes as c
from pathlib import Path
import random
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def descriptors(blob):
    fields = {}
    table = 68 + 24 * blob[32]
    for pos in range(68, table, 24):
        d = blob[pos:pos + 24]
        name = d[:12].rstrip(b'\0').decode()
        fields[name] = tuple(d[20:22])
    return fields


def verify(name, package):
    new = (ROOT / f'web/modules/pedal-effects-v1/{package}.llfx').read_bytes()
    current = descriptors(new)
    assert {'WET', 'DRY'} <= current.keys() and 'MIX' not in current
    assert new[new.index(b'LMD1') + 8] == 0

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
        print(name, 'levels and smoothing passed')


if __name__ == '__main__':
    verify('spring', 'spring-v4')
    verify('reverb', 'reverb')
