# SPDX-License-Identifier: GPL-3.0-only
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import wave


def pack7(data):
    bits = int.from_bytes(data, "little")
    return bytes((bits >> i) & 127 for i in range(0, len(data) * 8, 7))


def service_frame(value, body):
    return b"\xf0" + pack7(bytes([0, 0x59, value, len(body), 0, 0, *body, ~sum(body) & 255])) + b"\xf7"


def run(case, root, firmware):
    kind, dma, mhz = case
    paths = {"serial": ["sink", "source"], "wet": ["wet"], "split": ["split"]}[kind]
    messages = [bytes.fromhex(m) for m in (
        "903c64", "803c00", "b03634", "c050", "a03e28", "d022", "e00040", "f27f02", "f07d0102f7",
    )]
    editor = [9, 1, 0, 0, 0, 0, 0]  # slot count request, transaction 1
    events = [dict(frame=1000 + 500 * i, midi=m.hex()) for i, m in enumerate(
        [*messages, service_frame(0x48, editor)]
    )]
    config = {"events": events, "require_cpu1_jobs": kind != "serial"}
    if kind == "split":
        config.update(ir=str(Path("web/modules/pedal-effects-v1/ir/Atlanta.llir").resolve()),
                      parameters={"0": {"USB": 0, "Long": 1}})
    out = root / f"{kind}-{dma}-{mhz}"
    scenario = out.with_suffix(".json")
    scenario.write_text(json.dumps(config))
    args = ["tools/compumulator.sh", "run", "--mode", "strict", "--firmware", str(firmware),
            "--input", str(root / "input.wav"), "--scenario", str(scenario), "--out", str(out),
            "--dma", str(dma), "--mhz", str(mhz)]
    for path in paths:
        args += ["--module", f"build/host/fixtures/midi-{path}.llfx"]
    subprocess.run(args, check=True)
    report = json.loads((out / "report.json").read_text())
    # M8 advertises two capability extension bytes on the non-BLE transport.
    capability_reply = service_frame(0x49, [*editor, 0, 16, 255, 1, 255, 255, 235, 59])
    assert [bytes(m) for m in report["usb"]["midi_received"]] == [*messages, capability_reply]
    assert report["last_dma_frames"] == dma and not report["late_blocks"] and not report["dma_gap_frames"]
    for field in ("wet.misses", "spl.misses", "spl.overruns", "spl.drops"):
        assert report["after"][field] == report["before"][field], field
    print(f"PASS {kind} DMA{dma}/{mhz} MHz: USB MIDI, editor, deadline and worker", flush=True)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: midi_compumulator.py <fresh Black Box FWSC>")
    package = Path(sys.argv[1])
    with tempfile.TemporaryDirectory(prefix="compute-midi-") as directory:
        root = Path(directory)
        with wave.open(str(root / "input.wav"), "wb") as wav:
            wav.setparams((2, 2, 48000, 0, "NONE", ""))
            wav.writeframes(bytes(4 * 7200))
        cases = [(kind, dma, mhz) for kind in ("serial", "wet", "split") for dma, mhz in ((8, 360), (16, 396))]
        with ThreadPoolExecutor(max_workers=3) as pool:
            list(pool.map(lambda case: run(case, root, package), cases))
