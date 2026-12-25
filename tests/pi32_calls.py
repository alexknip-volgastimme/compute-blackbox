"""Exercise nested local calls, return paths and indexed stores."""

import ctypes
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from pi32_model import translate

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "sdk/llfx"))
from build import native_text


if __name__ == "__main__":
    tc = Path(os.environ.get("JIELI_TOOLCHAIN", Path.home() / ".jieli/toolchain"))
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        source = work / "calls.c"
        source.write_text("""
__attribute__((noinline)) static unsigned triple(unsigned x) { return x * 3; }
__attribute__((noinline)) static unsigned plus(unsigned x) { return triple(x + 2) + x; }
unsigned llfx_process(unsigned *state, const unsigned char *p, int *pcm, unsigned frames) {
    unsigned saved = *state + frames;
    *state = plus(p[0]) + saved;
    pcm[0] = triple(*state);
    return saved;
}
""")
        obj = work / "calls.o"
        subprocess.run([tc / "pi32v2/bin/clang", "-target", "pi32v2", "-mcpu=r3", "-Os",
                        "-c", source, "-o", obj], check=True)
        code, entry = native_text(obj.read_bytes())
        process = translate(code, entry, work, state_bytes=4).process
        state = ctypes.c_uint32(19)
        params = (ctypes.c_uint8 * 8)(7)
        pcm = (ctypes.c_int32 * 16)()
        assert process(ctypes.byref(state), params, pcm, 8) == 27
        assert state.value == 61 and pcm[0] == 183

        work = work / "addressing"
        work.mkdir()
        source = work / "stores.S"
        source.write_text("""
.text
.global llfx_process
.type llfx_process,@function
llfx_process:
    r3 = 3
    r4 = 0x10ab
    b[r2++=r3] = r4
    r4 = 0x10cd
    b[r2++=r3] = r4
    b[r2] = r3
    rts
.size llfx_process, .-llfx_process
""")
        obj = work / "stores.o"
        subprocess.run([tc / "pi32v2/bin/clang", "-target", "pi32v2", "-mcpu=r3",
                        "-c", source, "-o", obj], check=True)
        code, entry = native_text(obj.read_bytes())
        process = translate(code, entry, work, state_bytes=4).process
        pcm[0] = pcm[1] = 0x11223344
        process(ctypes.byref(state), params, pcm, 8)
        assert bytes(pcm)[:8] == bytes([0xab, 0x33, 0x22, 0xcd, 0x44, 0x33, 3, 0x11])
    print("PASS nested PI32 calls and returns preserve caller state")
    print("PASS PI32 byte stores write at the old address and add the register stride")
