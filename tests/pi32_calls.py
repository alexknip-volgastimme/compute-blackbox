"""Exercise nested local calls, saved registers and both return paths."""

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
    print("PASS nested PI32 calls and returns preserve caller state")
