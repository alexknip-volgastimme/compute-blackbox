# SPDX-License-Identifier: GPL-3.0-only
"""Gate the local app on the matching FWSC, ELF, current user data and live DSP."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def read(file):
    return json.loads(file.read_bytes())


def package(folder, profile):
    manifest = read(folder / "manifest.json")
    entry, = [e for e in manifest["packages"] if e["profile"] == profile]
    data = (folder / entry["file"]).read_bytes()
    if hashlib.sha256(data).hexdigest() != entry["sha256"]:
        raise ValueError("Package hash mismatch")
    return manifest, entry, data


def main():
    if not __debug__:
        raise ValueError("Do not disable assertions")
    private = Path(os.environ["HARDLAB_BACKUP"])
    baseline = read(private / "baseline.json")
    state = baseline["state"]
    profile = baseline["identity"]["firmware"]["profile"]
    if sys.argv[1:] not in ([], ["--candidate"]):
        raise SystemExit("usage: preflight.py [--candidate]")
    candidate = bool(sys.argv[1:])
    base = Path("build/hardlab", "control" if candidate else "hardlab") / ("m12-unified" if profile == "Legacy" else "m12-modern")
    manifest, entry, data = package(base, profile)
    fw = base / entry["file"]
    if candidate and manifest["version"] == "0.9.8":
        # Linux handoff contains the linked application and its unstripped ELF.
        elf = (base / "compute.elf").read_bytes()
        assert manifest["build"].encode() in elf
        assert not any(name in elf for name in (b".probe.kernel", b"hl_state", b"probe_phase", b"bare_main"))
    elif b".probe.kernel" in (base / "core.o").read_bytes():
        assert profile == "Legacy"
        subprocess.run([sys.executable, "tests/hardlab_probe.py"], check=True)
    _, original, initial = package(private, profile)
    image = bytearray((private / "COMPUTE-NOR-original.bin").read_bytes())
    start, end = entry["appStart"], 0x54000
    assert len(image) == 1 << 20 and original["appStart"] == start
    assert image[start:end] == initial[1044+start:1044+end]
    assert data[1044+end:] == initial[1044+end:], "Different OTA payload"
    image[start:end] = data[1044+start:1044+end]
    out = Path(tempfile.mkdtemp(prefix="preflight-", dir=base))
    copy = out / "COMPUTE-NOR-model.bin"
    copy.write_bytes(image)
    if not candidate:
        subprocess.run([sys.executable, "tests/hardlab_compumulator.py", fw, out / "signal",
                        "web/modules/pedal-effects-v1/PLATFORM-v1.llfx"], check=True)
    subprocess.run([sys.executable, "tools/compumulator/cli.py", "run", "--firmware", fw,
                    "--mode", "strict", "--flash-in", copy, "--warmup-ms", "3200",
                    "--out", out / "boot"], check=True)
    model = read(out / "boot/report.json")
    after = model["after"]
    assert after["llp_active"] == state["active"] and not after["llp_missing"]
    assert after["fx_live.enabled"] == state["masks"][state["scene"]]
    assert after["amp_state"] == 2 and model["irqs"] and not model["diagnostics"]
    assert model["minimum_slack_us"] > 0 and not model["late_blocks"] and not model["overwritten_blocks"]
    gate = dict(status="PASS", build=manifest["build"], sha256=entry["sha256"],
                original=original["sha256"], backup=read(private / "ready.json")["sha256"],
                modelRadioError=after.get("bt.failure"), evidence=str(out))
    (base / "preflight.json").write_text(json.dumps(gate, indent=2))
    print(gate)


if __name__ == "__main__":
    main()
