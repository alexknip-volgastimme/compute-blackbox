"""Select existing offline COMPUTE checks. Run from any directory."""

import argparse
import json
import os
import re
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

import agent_limits

ROOT = Path(__file__).resolve().parents[1]
PY = sys.executable
LIB5_PROFILES = ("m12-unified", "m12-modern")
PROFILE = LIB5_PROFILES[0]
MODULE_GOALS = [
    "pedal-effects",
    "streckwerk",
    "kentaur",
    "mistress",
    "tempo-delay",
    "nam",
]
EDITOR = [
    "editor",
    "demo_editor",
    "chocolate",
    "library-reinstall",
    "delay_readouts",
    "quadramaschine_tables",
    "telemetry",
    "bluetooth_report",
]
NATIVE_PROBES = {
    "chorus-bbd",
    "elady",
    "ddly",
    "phaser",
    "ring-mod",
    "poly24",
    "flanger",
    "dafilter",
    "rotormaschine",
    "repeat",
    "tnmschn-comb",
}
HOST_PROBES = {
    "computressor", "harmonik-fuzz", "tommy-od", "orange-squeezer", "nietzsche-dly",
    "palindrom-dly", "blues-driver",
}
SPECIAL = {
    "streckwerk": "streckwerk-test",
    "stereotool": "stereotool-test",
    "stutter": "stutter-attack-test",
    "nebelmaschine": "nebelmaschine-test",
    "schwarzloch": "schwarzloch-test",
    "glitschmaschine": "glitschmaschine-test",
    "quadramaschine": "quadramaschine-test",
    "pitschmaschine": "sequence-host-test",
    "midimaschine": "midimaschine-test",
    "stimmaschine": "stimmaschine-degrade-test",
    "ritmik-amp": "ritmik-test",
    "cab-open": "cab-open-test",
    "cab-ir": "cab-test",
    "poly-pitch-st": "pitch-test",
    "transpose": "transpose-test",
    "polyharm": "pitch-test",
    "poly-octave": "pitch-test",
}
SYSTEM_HOST = ["test", "abi14-test", "spl2-test", "wireless-library-test", "sequence-host-test"]
SYSTEM_MODEL = [
    "dma_admission_compumulator",
    "dma_bypass_compumulator",
    "dma_topology_compumulator",
    "llfx_release_compumulator",
]


def output(*cmd, cwd=ROOT):
    return subprocess.check_output(cmd, cwd=cwd, text=True)


def inventory(cwd=ROOT):
    # Make is authoritative for nonmatching manifest/source/output names and case.
    rows = {}
    for line in output("make", "-Bn", *MODULE_GOALS, cwd=cwd).splitlines():
        if line.startswith("python3 sdk/llfx/build.py "):
            _, _, manifest, source, target, *_ = shlex.split(line)
            if manifest.startswith("modules/"):
                rows[manifest] = (source, target)
    return rows


def changed(base):
    paths = set()
    for args in (
        ["diff", "--no-renames", "--name-only", "-z", base, "--"],
        ["ls-files", "--others", "--exclude-standard", "-z"],
    ):
        paths.update(output("git", *args).split("\0"))
    return sorted(paths - {""})


def select(paths, mode):
    groups, modules = set(), set()
    if mode == "quick":
        return {"groups": ["quick"], "modules": []}
    probes = {"tests/" + n.replace("-", "_") + ".py": n for n in HOST_PROBES}
    probes.update({f"tests/{n}.py": n for n in NATIVE_PROBES})
    probes["tests/nietzsche_dly_strict.py"] = "nietzsche-dly"
    probes["tests/env_shaper.c"] = probes["tests/env_shaper_compumulator.py"] = "env-shaper"
    rows = (
        inventory()
        if mode in ("full", "release")
        or any(p.startswith("modules/") or p in probes for p in paths)
        else {}
    )
    for name in paths:
        p = Path(name)
        if name.startswith("docs/bench-assets/") and p.suffix != ".md":
            groups.add("system")
        elif p.suffix.lower() == ".md" or name.startswith((".agents/", "docs/")):
            groups.add("audit")
        elif name in ("tools/agent_limits.json", "tools/agent_limits.py"):
            groups.add("full")
        elif name in ("tests/usb_incremental_browser.py", "tests/demo_editor_browser.py",
                      "tests/editor_events_browser.py", "tests/chocolate_browser.py"):
            groups.add("browser")
        elif name in ("tests/demo_editor.mjs", "tests/chocolate.mjs"):
            groups.add("editor")
        elif name == "tests/agent_llfx.mjs":
            groups.add("llfx-catalog")
        elif name.startswith(
            ("tools/agent_", "tests/agent_", ".github/workflows/agent-checks")
        ):
            groups.add("workflow")
        elif name in probes:
            owned = {
                m
                for m, (_, target) in rows.items()
                if Path(target).stem.lower() == probes[name]
            }
            if not owned:
                raise ValueError(f"No LLFX build found for {name}")
            modules.update(owned)
        elif name.startswith("web/modules/"):
            groups.update(("llfx-catalog", "editor"))
        elif name.startswith("web/"):
            groups.add("editor")
            if name.startswith("web/firmware/") or p.name == "catalog.js":
                groups.add("distributed")
            if p.suffix in (".html", ".css", ".js") and not name.startswith(
                ("web/firmware/", "web/modules/")
            ):
                groups.add("browser")
            if name.startswith(("web/firmware/", "web/basic/")) or p.name in (
                "catalog.js",
                "pxota.js",
                "installer.js",
                "index.html",
                "pxpkg.js",
            ):
                groups.add("installer")
            if p.name == "module-library.js":
                groups.add("llfx-catalog")
            if p.name in ("storage.js", "module-library.js", "llfx.js", "pxota.js"):
                groups.add("system")
        elif name.startswith("modules/"):
            # Headers can be included across module directories (e.g. polyharm/yin.h).
            matches = {
                m
                for m, (source, _) in rows.items()
                if name in (m, source, m[:-5] + ".ui.json")
            }
            if (
                matches
                and p.suffix in (".json", ".c")
                and not name.startswith("modules/nam/")
            ):
                modules.update(matches)
            else:
                groups.add("full")
                if (
                    p.suffix == ".json"
                    and not name.endswith(".ui.json")
                    and p.is_file()
                ):
                    spec = json.loads(p.read_bytes())
                    if "parameters" in spec and "id" in spec and name not in rows:
                        raise ValueError(
                            f"{name}: register the new LLFX in the Make module goals"
                        )
        elif name.startswith(("firmware/", "third_party/")):
            groups.add("system")
            if name.startswith("firmware/usb/") or "midi" in name.lower():
                groups.add("midi")
        else:
            groups.add("full")
    if mode in ("full", "release") or "full" in groups:
        groups.update(
            (
                "system",
                "editor",
                "installer",
                "all-modules",
                "workflow",
                "midi",
                "llfx-catalog",
            )
        )
        groups.discard("full")
    if "system" in groups:
        groups.update(("editor", "installer", "browser"))
    if mode == "release":
        groups.update(("release", "distributed"))
    if "all-modules" in groups:
        modules.update(rows or inventory())
    return {"groups": sorted(groups), "modules": sorted(modules)}


def run(*cmd, cwd=ROOT):
    if cmd[0] == "make":
        # Old host targets consume the distributed model bank. Keep their build
        # dependency from overwriting a release artifact in a developer checkout.
        cmd = (
            "make",
            "--old-file=web/modules/pedal-effects-v1/NAM-DUAL.llfx",
            *cmd[1:],
        )
    print("+", shlex.join(map(str, cmd)), flush=True)
    subprocess.run(cmd, cwd=cwd, check=True)


def module_checks(manifests, rows, check):
    tests = set()
    for m in manifests:
        pkg = rows[m][1]
        key = Path(pkg).stem.lower()
        if key in SPECIAL:
            tests.add(SPECIAL[key])
        if "/eq/" in m:
            tests.add("equalizers-test")
        if "/ettorebox/" in m:
            tests.add("ettorebox-test")
        if key in NATIVE_PROBES:
            check(PY, f"tests/{key}.py", pkg)
        if key in HOST_PROBES:
            check(PY, "tests/" + key.replace("-", "_") + ".py", pkg)
        if key in ("sc-02maschine", "epiano", "env-shaper"):
            exe = ROOT / "build/host" / key
            flags = ["-DLLFX_HEADROOM=1"] if key in ("epiano", "env-shaper") else []
            if key == "epiano":
                flags.append("-ffp-contract=off")
            if check(
                "cc",
                "-std=c11",
                "-O2",
                "-Wall",
                "-Wextra",
                "-Werror",
                *flags,
                "-DLLFX_SAMPLE_RATE=48000",
                "-Isdk/llfx",
                "tests/env_shaper.c" if key == "env-shaper" else f"tests/{key}.c",
                "-lm",
                "-o",
                exe,
            ):
                check(exe)
    if tests:
        check("make", "-k", *sorted(tests))


def build_firmware(cwd, profile):
    log = output("sh", "tools/build.sh", profile, cwd=cwd)
    print(log, end="", flush=True)
    packages = re.findall(r"^package (build/[^:\n]+\.fwsc):", log, re.MULTILINE)
    if len(packages) != 1:
        raise ValueError("Expected one freshly built Black Box package")
    fw = cwd / packages[0]
    run(PY, "tests/package.py", fw.parent.relative_to(cwd), cwd=cwd)
    return fw


def snapshot(cwd, manifests, system, profile):
    rows = inventory(cwd) if manifests else {}
    selected = {}
    # Only a manifest absent from the revision can represent a new module.
    for m in manifests:
        if (cwd / m).exists() and m not in rows:
            raise ValueError(f"Missing Make build for {m} in {cwd}")
    for manifest in manifests:
        if manifest not in rows:
            continue
        src, pkg = rows[manifest]
        run(PY, "sdk/llfx/build.py", manifest, src, pkg, cwd=cwd)
        if manifest == "modules/nam/module.json":
            engine, pkg = pkg, "build/modules/NAM-DUAL.llfx"
            run("node", "modules/nam/build.mjs", engine, pkg, cwd=cwd)
        selected[manifest] = pkg
    metrics = {}
    if selected:
        values = json.loads(
            output(
                "node",
                str(ROOT / "tools/agent_resources.mjs"),
                str(cwd),
                *selected.values(),
                cwd=cwd,
            )
        )
        metrics = {manifest: values[pkg] for manifest, pkg in selected.items()}
    fw = build_firmware(cwd, profile) if system else None
    if fw:
        # Multiple releases may have been built in the same profile directory.
        version = json.loads((fw.parent / "manifest.json").read_bytes())["version"]
        app = (fw.parent / f"COMPUTE-{version}.bin" if isinstance(version, str)
               else next(fw.parent.glob("COMPUTE-*.bin")))
        size = app.stat().st_size
        linkmap = (fw.parent / "compute.map").read_text()
        slot = int(re.search(r"^XIP\s+0x\w+\s+(0x\w+)\s", linkmap, re.MULTILINE)[1], 16)
        metrics["firmware"] = {
            "appBytes": size,
            "flashFreeBytes": slot - size,
            "packageBytes": fw.stat().st_size,
        }
        for section, hex_size in re.findall(
            r"^\s*\d+\s+(\.\w+)\s+([\da-fA-F]+)\s+\w+ (?:BSS|TEXT|DATA)",
            (fw.parent / "app-sections.txt").read_text(),
            re.MULTILINE,
        ):
            if section != ".text":
                metrics["firmware"]["SRAM" + section] = int(hex_size, 16)
    return metrics, fw


def compatible(old, new):
    def coordinates(spec):
        stable = spec.get("metadata", {}).get("stable", {})
        offset, fields = 0, {}
        for param in spec["parameters"]:
            minor = spec.get("abi_minor", 1)
            width = (
                param.get("bits", max(1, param["max"].bit_length()))
                if minor == 4
                else (8 if minor == 1 else 16)
            )
            name = param["name"]
            fields[name] = tuple(stable[name]) if name in stable else (offset, width)
            offset += width
        return fields

    if int(str(old["id"]), 0) != int(str(new["id"]), 0):
        raise ValueError(f"{old['name']}: existing manifest changed module ID")
    was, now = coordinates(old), coordinates(new)
    for name in was.keys() - now.keys():
        offset, width = was[name]
        for current, (start, size) in now.items():
            if start < offset + width and offset < start + size:
                raise ValueError(
                    f"{new['name']}: {current} reuses reserved coordinate of {name}"
                )
    for name in was.keys() & now.keys():
        if was[name] != now[name]:
            raise ValueError(f"{old['name']}: saved coordinate of {name} changed")


def check_identities(old, manifests):
    def source_ids(cwd):
        result = {}
        for path in inventory(cwd):
            spec = json.loads((cwd / path).read_bytes())
            result.setdefault(int(str(spec["id"]), 0), []).append(path)
        return result

    current, previous = source_ids(ROOT), source_ids(old)
    published = {
        r["id"]
        for r in json.loads((old / "web/modules/catalog.json").read_bytes())["modules"]
    }
    for m in manifests:
        spec = json.loads((ROOT / m).read_bytes())
        ident = int(str(spec["id"]), 0)
        if len(current[ident]) != 1:
            raise ValueError(f"Duplicate module ID {hex(ident)}: {current[ident]}")
        if (old / m).is_file():
            compatible(json.loads((old / m).read_bytes()), spec)
        elif ident in previous:
            (prior,) = previous[ident]
            compatible(json.loads((old / prior).read_bytes()), spec)
        elif ident in published:
            raise ValueError(f"{m}: module ID {hex(ident)} is already published")


def check_release(old, current, image):
    local = image.parent / "manifest.json"
    version = image.parent.name
    if local.is_file() and version in ("m12-unified", "m12-modern"):
        version = json.loads(local.read_bytes())["version"]
    staged = current / "web/firmware" / version
    for previous in (old / "web/firmware").glob("*/*"):
        if previous.parent.name == "0.7.8" and not (current / "web/firmware/0.7.8").exists():
            continue  # Withdrawn from distribution. The original stays in Git history.
        if previous.name != "manifest.json" and previous.suffix != ".fwsc":
            continue
        candidate = current / previous.relative_to(old)
        if not candidate.is_file() or previous.read_bytes() != candidate.read_bytes():
            raise ValueError(
                f"Published release artifact changed: {previous.relative_to(old)}"
            )
    manifest = staged / "manifest.json"
    if not manifest.is_file():
        raise ValueError(
            f"Stage the candidate manifest and package in {staged.relative_to(current)} for release verification"
        )
    (entry,) = (e for e in json.loads(manifest.read_bytes())["packages"] if e["file"] == image.name)
    if not (staged / entry["file"]).read_bytes() == image.read_bytes():
        raise ValueError(f"Staged {version} differs from the freshly built firmware")
    print("PASS immutable release history and staged firmware match")


def compare_audio(old, fw, base_fw, manifests, args, out):
    common = ["--mode", "strict"]
    if args.input:
        common += ["--input", args.input.resolve()]
    if args.scenario:
        common += ["--scenario", args.scenario.resolve()]
    else:
        common += ["--dma", "16"]
    if args.dsp:
        # Both modules run on the same image. Source and ELF remain in build/.
        fw = base_fw = build_firmware(ROOT, args.profile)
    renders = []
    for tag, cwd, image in (("base", old, base_fw), ("head", ROOT, fw)):
        cmd = ["tools/compumulator.sh", "run", "--firmware", image, *common]
        if args.dsp:
            m = manifests[0]
            if not (cwd / m).is_file():
                raise ValueError(
                    "--dsp requires a baseline implementation of the module"
                )
            pkg = (
                "build/modules/NAM-DUAL.llfx"
                if m == "modules/nam/module.json"
                else inventory(cwd)[m][1]
            )
            cmd += ["--module", cwd / pkg]
        run(*cmd, "--out", out / tag)
        renders.append(out / tag / "report.json")
    reports = [json.loads(path.read_bytes()) for path in renders]
    exact = args.exact_pcm or (args.dsp and not args.allow_sound_change)
    for key in ("last_dma_frames", "peak_dma_frames"):
        if reports[0].get(key) != reports[1].get(key):
            raise ValueError(f"{key} differs, repeat at a common FIXED size before comparing load")
    checks = agent_limits.timing_checks(*reports, args.limits)
    same_pcm = reports[0]["output_sha256"] == reports[1]["output_sha256"]
    if exact:
        checks.append(
            {
                "metric": "PCM SHA-256",
                "base": reports[0]["output_sha256"],
                "head": reports[1]["output_sha256"],
                "passed": same_pcm,
            }
        )
    # Persist budget and PCM evidence even if either independent criterion fails.
    try:
        agent_limits.require_checks(
            out / "timing-limits.json",
            checks,
            exactPCM=exact,
            soundChangeReason=args.allow_sound_change,
            samePCM=same_pcm,
        )
    finally:
        run(
            "tools/compumulator.sh",
            "compare",
            *renders,
            *(["--exact-pcm"] if exact else []),
        )


def verify(plan, args, base):
    groups, manifests = set(plan["groups"]), plan["modules"]
    system = "system" in groups
    parent = ROOT / "build/agent-checks"
    parent.mkdir(parents=True, exist_ok=True)
    out = Path(tempfile.mkdtemp(prefix="run-", dir=parent))
    print("Evidence:", out, flush=True)
    (ROOT / "build/host").mkdir(exist_ok=True)
    if groups & {"audit", "workflow", "quick"}:
        run(PY, "tools/agent_audit.py")
    if groups & {"workflow", "quick"}:
        run(PY, "tests/agent_checks.py")
    if "quick" in groups:
        run("make", "test")
        run("make", "m9-ble-test", "CC=gcc")
    failures = []

    def gate(fn, *arguments):
        try:
            fn(*arguments)
        except (ValueError, subprocess.CalledProcessError) as error:
            print(f"FAIL {fn.__name__}: {error}", flush=True)
            failures.append({"check": fn.__name__, "error": str(error)})

    if system or manifests:
        after, fw = snapshot(ROOT, manifests, system, args.profile)
        with tempfile.TemporaryDirectory(prefix="compute-base-") as tmp:
            old = Path(tmp)
            run("git", "clone", "--quiet", "--local", "--no-checkout", str(ROOT), old)
            run("git", "checkout", "--quiet", "--detach", base, cwd=old)
            before, base_fw = snapshot(
                old, manifests, system, args.base_profile or args.profile
            )
            # Exercise both real slots without rebuilding the module inventory.
            images = [fw] if system else []
            if system and args.profile in LIB5_PROFILES:
                other, = (p for p in LIB5_PROFILES if p != args.profile)
                extra, companion = snapshot(ROOT, [], True, other)
                prior, _ = snapshot(old, [], True, other)
                before[other], after[other] = prior["firmware"], extra["firmware"]
                images.append(companion)
            delta = {
                k: {
                    n: v - before[k][n]
                    for n, v in row.items()
                    if n in before.get(k, {})
                }
                for k, row in after.items()
            }
            report = {
                "evidence": "static build bytes",
                "profile": args.profile,
                "baseProfile": args.base_profile or args.profile,
                "base": base,
                "head": output("git", "rev-parse", "HEAD").strip(),
                "workingTreeChanged": bool(output("git", "status", "--porcelain")),
                "before": before,
                "after": after,
                "delta": delta,
            }
            (out / "resources.json").write_text(json.dumps(report, indent=2) + "\n")
            diffs = {key: row for key, row in delta.items() if any(row.values())}
            print(
                f"Compared {len(delta)} components; changed sizes in bytes: {diffs}",
                flush=True,
            )
            gate(
                agent_limits.require_checks,
                out / "memory-limits.json",
                agent_limits.memory_checks(before, after, args.limits),
            )
            if "release" in groups:
                for image in images:
                    gate(check_release, old, ROOT, image)
            if manifests:
                gate(check_identities, old, manifests)
            if system or args.dsp:
                gate(compare_audio, old, fw, base_fw, manifests, args, out)

    def check(*cmd):
        # Preserve existing exit codes while collecting independent diagnostics.
        try:
            run(*cmd)
        except subprocess.CalledProcessError as error:
            failures.append(
                {"command": list(map(str, cmd)), "exitCode": error.returncode}
            )
            return False
        return True

    if manifests:
        check(PY, "sdk/llfx/categories.py", "--check")
        module_checks(manifests, inventory(), check)
    if "all-modules" in groups:
        check("make", "-k", "pedal-effects-test", "output-volume-test", "cab-host-test")
    if "editor" in groups:
        for name in EDITOR:
            check("node", f"tests/{name}.mjs")
    if "browser" in groups:
        for name in (
            "editor_events_browser",
            "usb_incremental_browser",
            "demo_editor_browser",
            "chocolate_browser",
            "sequence_browser",
            "rom_browser",
        ):
            check(PY, f"tests/{name}.py")
    if "installer" in groups:
        check("node", "tests/installer.mjs")
        check(PY, "tests/rom_recovery.py")
    if groups & {"workflow", "llfx-catalog"}:
        check("node", "tests/agent_llfx.mjs")
    if groups & {"workflow", "distributed"}:
        check("node", "tests/agent_packages.mjs")
    if system:
        check("make", "-k", "m9-ble-test", "CC=gcc")
        check("make", "-k", *SYSTEM_HOST)
        if args.profile in (*LIB5_PROFILES, "m12-nor-dump", "m12-restore"):
            if check(
                "cc", "-std=c11", "-O2", "tests/nor_dump.c", "-o", out / "nor-model"
            ):
                check("node", "tests/nor_dump.mjs", out / "nor-model")
            for image in images:
                check(PY, "tests/nor_dump_compumulator.py", image, out / ("nor-" + image.parent.name))
                if image.parent.name in LIB5_PROFILES:
                    check(PY, "tests/dma_fixed_nam_compumulator.py", image,
                          out / ("cold-" + image.parent.name), "--cold-only")
        for name in SYSTEM_MODEL:
            check(PY, f"tests/{name}.py", fw, out / name)
        check(
            PY,
            "tests/dma_recovery_live.py",
            fw,
            "docs/bench-assets/pulses-48k.wav",
            out / "recovery",
            "--case",
            "sustained",
        )
    if "midi" in groups:
        check("make", "midi-emu-test")
    if "release" in groups:
        check("make", "-k", "installer-check", "compumulator-test")
        try:
            bypass_reference(fw, out / "hygiene")
        except subprocess.CalledProcessError as error:
            failures.append(
                {"command": list(map(str, error.cmd)), "exitCode": error.returncode}
            )
    if failures:
        (out / "failures.json").write_text(json.dumps(failures, indent=2) + "\n")
        raise SystemExit(
            f"{len(failures)} verification commands failed; see {out / 'failures.json'}"
        )


def bypass_reference(fw, out):
    # The test reads DMA watch symbols from compute.elf on BOTH sides.
    # Rebuild the reference from the last revision before soft bypass landed.
    revision = "9cbca8ed52508b12e475b2d35262a01511a98ccc"
    upstream = "https://github.com/alexknip-volgastimme/compute-blackbox.git"
    present = (
        subprocess.run(
            ["git", "cat-file", "-e", revision + "^{commit}"],
            cwd=ROOT,
            stderr=subprocess.DEVNULL,
            check=False,
        ).returncode
        == 0
    )
    with tempfile.TemporaryDirectory(prefix="compute-bypass-reference-") as work:
        ref = Path(work)
        run("git", "init", "--quiet", ref)
        run(
            "git",
            "fetch",
            "--quiet",
            "--depth=1",
            str(ROOT) if present else upstream,
            revision,
            cwd=ref,
        )
        run("git", "checkout", "--quiet", "--detach", "FETCH_HEAD", cwd=ref)
        baseline = build_firmware(ref, "m12-llfx-release")
        distributed = ROOT / "web/firmware" / baseline.parent.name / baseline.name
        if baseline.read_bytes() != distributed.read_bytes():
            raise ValueError(
                "Bypass reference build differs from the originally shipped package"
            )
        # Use identical images that both ABI generations can load.
        run(PY, "tests/bypass_hygiene_compumulator.py", baseline, fw, out,
            "--modules", ref / "web/modules/pedal-effects-v1")


def main():
    os.chdir(ROOT)
    os.environ.setdefault("CC", "clang")
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument(
        "mode", choices=("auto", "quick", "full", "release"), default="auto", nargs="?"
    )
    p.add_argument(
        "--base",
        default="origin/main",
        help="compare the merge base with working files",
    )
    p.add_argument("--profile", default=PROFILE, help="tools/build.sh firmware profile")
    p.add_argument(
        "--base-profile",
        help="equivalent base profile when the candidate introduces a new build ID",
    )
    p.add_argument(
        "--dsp",
        action="store_true",
        help="compare one changed module on identical firmware and DI",
    )
    pcm = p.add_mutually_exclusive_group()
    pcm.add_argument(
        "--exact-pcm",
        action="store_true",
        help="require an identical render when this is the optimization contract",
    )
    pcm.add_argument(
        "--allow-sound-change",
        metavar="REASON",
        help="allow intentional DSP PCM differences and record the reason",
    )
    p.add_argument(
        "--limits",
        type=Path,
        default=ROOT / "tools/agent_limits.json",
        help="JSON overrides for maximum resource increases",
    )
    p.add_argument("--input", type=Path, help="48 kHz DI for paired renders")
    p.add_argument(
        "--scenario", type=Path, help="same COMPUMULATOR scenario for both renders"
    )
    p.add_argument("--plan", action="store_true")
    p.add_argument(
        "--paths", nargs="+", help="explicit scenario paths in place of Git discovery"
    )
    args = p.parse_args()
    if (args.profile in LIB5_PROFILES and args.base_profile in LIB5_PROFILES
            and args.profile != args.base_profile):
        p.error("Legacy and Modern have different XIP slots. Compare the same profile.")
    if args.allow_sound_change is not None and (
        not args.dsp or not args.allow_sound_change.strip()
    ):
        p.error("--allow-sound-change requires --dsp and a nonempty reason")
    args.limits = agent_limits.limits_for(args.limits)
    base = output("git", "merge-base", args.base, "HEAD").strip()
    plan = select(args.paths or changed(base), args.mode)
    print(json.dumps(plan, indent=2), flush=True)
    if args.dsp and (len(plan["modules"]) != 1 or "system" in plan["groups"]):
        p.error("--dsp needs one module on fixed firmware; use --paths to isolate it")
    if (args.exact_pcm or args.input or args.scenario) and not (
        args.dsp or "system" in plan["groups"]
    ):
        p.error("audio options require --dsp or a system comparison")
    if not args.plan:
        verify(plan, args, base)


if __name__ == "__main__":
    main()
