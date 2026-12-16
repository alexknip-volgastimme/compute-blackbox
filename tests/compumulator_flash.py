"""Exercise guest SPI NOR commits, torn writes, reboot and optional V21 recovery offline."""
import argparse
import contextlib
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile

import rom_recovery as recovery_test
from rom_recovery import r

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools/compumulator.sh"


def run(fw, out, *options, status=0, env=None):
    cmd = [TOOL, "run", "--firmware", fw, "--out", out, *options]
    rc = subprocess.run(cmd, env=env).returncode
    assert rc == status, (cmd, rc)
    return json.loads((out / "report.json").read_bytes())


def check(before, after, *args, status=0):
    rc = subprocess.run([TOOL, "flash-check", before, after, *args], stdout=subprocess.PIPE)
    assert rc.returncode == status, rc.stdout
    return json.loads(rc.stdout)


def recovery(fw, v21, work, source):
    # The package has a placeholder SPL and erased RF. Supply the verified V21
    # head and synthetic unit records from the existing offline recovery suite.
    official = r.factory_image(v21.read_bytes())
    original = bytearray(source.read_bytes())
    original[:r.HEAD] = official[:r.HEAD]
    fixture = recovery_test.fixture()
    for lo, hi in r.PROTECTED[1:]:
        original[lo:hi] = fixture[lo:hi]
    backup = bytes(original)
    current = backup
    for name in ("factory", "restore"):
        plan = r.plan(current, official=official) if name == "factory" else r.plan(current, backup=backup)
        bus = recovery_test.Nor(current)
        with contextlib.redirect_stdout(io.StringIO()):
            r.apply(r.usb.Uboot(bus), recovery_test.CHIP, plan)
        assert bus.erased == list(plan.sectors) and bus.erased[-1] == r.HEAD
        current = bytes(bus.data)
        assert all(current[lo:hi] == backup[lo:hi] for lo, hi in r.PROTECTED)
        path = work / (name + ".nor")
        path.write_bytes(current)
        if name == "factory":
            assert current[:len(official)] == official
            # Stock has its own startup. Preserve the observed boot result even
            # when it never reaches the COMPUTE 48 kHz capture conditions.
            target = work / "stock-boot"
            rc = subprocess.run([TOOL, "run", "--firmware", v21, "--flash-in", path, "--out", target]).returncode
            stock = json.loads((target / "report.json").read_bytes())
            assert rc == 0 or (rc == 1 and stock["failure"] == "firmware reset during test"), stock["failure"]
            print("V21 firmware-only boot:", stock["failure"] or "captured audio", "at", stock["boot_ms"], "ms")
        else:
            assert current == backup
            report = run(fw, work / "compute-return", "--flash-in", path)
            assert report["after"]["llp_active"] == 0 and report["irqs"] == 750
        print(name, len(bus.erased), "sectors verified through the existing offline recovery transport")


def library_only_boot(fw, work, seed):
    flash = bytearray(seed)
    # Clear all five paired preset groups while preserving the installed LLFX.
    flash[0x90000:0x9A000] = b"\xff" * 0xA000
    before = work / "library-only.nor"
    before.write_bytes(flash)
    out = work / "library-only-boot"
    status = run(fw, out, "--mode", "strict", "--flash-in", before, "--save-flash")
    assert status["before"]["llp_active"] == 0xffffffff
    assert status["before"]["fx_live.enabled"] == 0 and not status["before"].get("slot0.image")
    assert (out / "physical.nor").read_bytes() == flash
    print("PASS native startup keeps the chain empty and the NOR unchanged with LLFX installed")


def exercise(fw, work, factory):
    spec = work / "presets.json"
    spec.write_text(json.dumps({"dma": 16, "presets": [{"index": 1, "dma": 8}],
        "library_modules": [str(ROOT / "web/modules/pedal-effects-v1/computressor.llfx")]}))
    run(fw, work / "seed", "--scenario", spec, "--save-flash")
    source = work / "seed/physical.nor"
    initial = bytearray(source.read_bytes())
    assert len(initial) == r.SIZE
    library_only_boot(fw, work, initial)
    # Give preserved sectors recognisable bytes, including the last byte.
    initial[0xBE040:0xBE044] = b"BTIF"
    initial[-4:] = b"UNIT"
    before = work / "input.nor"
    before.write_bytes(initial)
    select = work / "select.json"
    select.write_text(json.dumps({"events": [{"frame": 2000, "preset": 1},
        {"frame": 10000, "expect": {"llp_active": 1}}], "allow_dma_gap_frames": 800,
        "transitions": [{"start": 1900, "end": 4200, "allow": ["masked", "amp"]}]}))
    args = ("--scenario", select, "--trace-flash")
    target = work / "commit"
    report = run(fw, target, "--flash-in", before, "--save-flash", *args)
    assert report["last_dma_frames"] == 8
    journal = target / "flash.jsonl"
    changed = check(before, target / "physical.nor", "--trace", journal)
    assert changed["changed_sectors"] == [0x90000]
    check(before, target / "physical.nor", "--preserve", "0:0x100000", status=1)
    ops = [json.loads(line) for line in journal.read_text().splitlines()]
    assert any(op["op"] == "read" and op["completed"] for op in ops)
    programs = [op for op in ops if op["op"] == "program"]
    assert [op["requested"] for op in programs] == [12, 4]
    # Even a transient write with identical final bytes violates this assertion.
    check(before, before, "--preserve", "0x90000:0x91000", "--trace", journal, status=1)
    saved = run(fw, work / "reboot", "--flash-in", target / "physical.nor")
    assert saved["before"]["llp_active"] == 1 and saved["last_dma_frames"] == 8

    # Fill the cursor journal and dirty the spare sector so the same guest
    # operation must erase the spare before sealing its checkpoint.
    full = bytearray(initial)
    cursor = programs[1]["address"]
    full[cursor:0x90f00] = bytes(0x90f00 - cursor)
    full[0x91000:0x92000] = bytes(r.BLOCK)
    crowded = work / "crowded.nor"
    crowded.write_bytes(full)
    for name, image, op, expected_size in (
        ("program", before, programs[0], 6),
        ("erase", crowded, {"address": 0x91000}, r.BLOCK//2),
    ):
        out = work / ("cut-" + name)
        env = os.environ.copy()
        options = []
        if name == "program":
            env["FM1_FLASH_CUT"] = "1"
        else:
            options = ["--flash-cut", "1"]
        cut = run(fw, out, "--flash-in", image, *args, *options, status=1, env=env)
        assert cut["power_cut"] and cut["failure"] == "power cut during NOR mutation"
        trace = [json.loads(line) for line in (out / "flash.jsonl").read_text().splitlines()]
        mutation = next(e for e in trace if e["operation"] == 1)
        assert (mutation["op"], mutation["completed"]) == (name, expected_size)
        a = op["address"]
        expected = bytearray(image.read_bytes())
        expected[a:a+expected_size] = (b"\xff"*expected_size if name == "erase" else
            (target / "physical.nor").read_bytes()[a:a+expected_size])
        assert (out / "physical.nor").read_bytes() == expected
        retry = run(fw, work / ("retry-" + name), "--flash-in", out / "physical.nor", *args)
        assert retry["before"]["llp_active"] == 0 and retry["after"]["llp_active"] == 1
    # A changed on-chip instruction must also change XIP. An ELF for the
    # original package cannot supply symbol evidence for this altered app.
    damaged = bytearray(initial)
    damaged[0x4120] ^= 1
    bad = work / "altered.nor"
    bad.write_bytes(damaged)
    mismatch = subprocess.run([TOOL, "run", "--firmware", fw, "--flash-in", bad,
                               "--out", work / "altered"], capture_output=True)
    assert mismatch.returncode and b"ELF load segments do not match the installed NOR app" in mismatch.stderr
    if factory:
        recovery(fw, factory.resolve(), work, source)
    print("PASS physical images, protected ranges, SPI0 trace, cursor commit, torn program/erase and retry")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("--factory-v21", type=Path)
    parser.add_argument("--out", type=Path, help="keep all evidence in a new directory")
    args = parser.parse_args()
    if args.out:
        args.out.mkdir(parents=True)
        exercise(args.firmware.resolve(), args.out.resolve(), args.factory_v21)
    else:
        with tempfile.TemporaryDirectory() as tmp:
            exercise(args.firmware.resolve(), Path(tmp), args.factory_v21)
