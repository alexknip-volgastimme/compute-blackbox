# SPDX-License-Identifier: GPL-3.0-only
"""Check position independence, execute every kernel and verify deterministic results."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from elftools.elf.elffile import ELFFile


def validate(base):
    if not __debug__:
        raise RuntimeError("Enable assertions")
    with (base / "core.o").open("rb") as f:
        obj = ELFFile(f)
        section = obj.get_section_index(".probe.kernel")
        assert section is not None
        size = obj.get_section(section).data_size
        assert not any(s["sh_type"] in ("SHT_REL", "SHT_RELA") and
                       s["sh_info"] == section and s.data_size for s in obj.iter_sections())
    with (base / "compute.elf").open("rb") as f:
        table = ELFFile(f).get_section_by_name(".symtab")
        start, end, kernel, call = (table.get_symbol_by_name(n)[0]["st_value"] for n in
                                    ("_probe_start", "_probe_end", "probe_kernel", "probe_call"))
        assert start == call < kernel < end and end-start == size


def main():
    if not __debug__:
        raise RuntimeError("Enable assertions")
    base = Path("build/hardlab/hardlab/m12-unified")
    validate(base)
    root = Path("build/probe")
    root.mkdir(exist_ok=True, parents=True)
    identity = json.loads((base / "manifest.json").read_bytes())["build"]
    out = Path(tempfile.mkdtemp(prefix=identity+"-", dir=root))
    def node(fn):
        subprocess.run(["node", "--input-type=module", "-e",
                        f"import {{ {fn} }} from './tools/hardlab/probe.mjs'; {fn}('{out.as_posix()}')"], check=True)
    node("prepare")
    run = subprocess.run([sys.executable, "tools/compumulator/cli.py", "run", "--firmware",
                          base / "HARDLAB-BlackBox.fwsc", "--mode", "strict", "--input", out / "input.wav",
                          "--scenario", out / "scenario.json", "--warmup-ms", "1500", "--out", out / "capture"])
    report = json.loads((out / "capture/report.json").read_bytes())
    # ISOLATED explicitly drains and stops ALNK during the recorded window.
    assert run.returncode in (0, 1) and not report["late_blocks"] and not report["overwritten_blocks"]
    assert report["after"]["amp_state"] == 2 and report["last_dma_frames"] == 8
    assert {d["reason"] for d in report["diagnostics"]} <= {"DMA stopped during audio", "unexpected hardware MUTE"}
    node("decodeProbe")
    print("Validated probe kernels", out)


if __name__ == "__main__":
    main()
