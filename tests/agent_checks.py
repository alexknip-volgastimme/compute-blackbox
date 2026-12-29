"""Regression tests for selection, preset compatibility and the project fast path."""

import importlib.util
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from shutil import copyfile
from unittest.mock import patch
from types import SimpleNamespace

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tools"))
from llfx_inventory import split_inventory

spec = importlib.util.spec_from_file_location("runner", root / "tools/agent_checks.py")
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)


class Selection(unittest.TestCase):
    def test_clean_editor_and_browser(self):
        workflow = (root / ".github/workflows/agent-checks.yml").read_text()
        for group in ("editor", "browser"):
            self.assertIn(f'. == "{group}"', workflow)
            self.assertIn("spl2-test", runner.host_fixtures([group]))
        self.assertTrue({"unified-store-test", "lib6-store-test"} <= runner.host_fixtures(["editor"]))
        self.assertIn("lib6-store-test", runner.host_fixtures(["native-installer"]))
        self.assertFalse(runner.host_fixtures(["installer"]))

    def test_stage_check_channel(self):
        catalog = 'const builds = [release("1.0.0", "a")]; const testing = [release("1.0.1", "b")];'
        self.assertEqual(runner.stage_check_flags("1.0.1", catalog), ["--check", "--testing"])
        for version in ("1.0.0", "1.0", "1.0.2"):
            self.assertEqual(runner.stage_check_flags(version, catalog), ["--check"])

    def test_native_profiles(self):
        workflow = (root / ".github/workflows/agent-checks.yml").read_text()
        self.assertIn("default: " + runner.PROFILE, workflow)
        for key in ("PROFILE", "BASE_PROFILE"):
            line, = (line for line in workflow.splitlines() if line.strip().startswith(key + ":"))
            self.assertIn("|| '" + runner.PROFILE + "'", line)
        self.assertEqual(set(runner.NATIVE_PROFILES), {"m12-unified", "m12-modern"})
        for profile in runner.NATIVE_PROFILES:
            self.assertIn('"' + profile + '"', (root / "tools/stage_firmware.py").read_text())

    def test_paired_build_with_older_reference(self):
        with patch.object(runner, "build_packages") as build:
            runner.native_pair(root, runner.NATIVE_PROFILES)
            build.assert_called_once_with(root, "m12-pair")
            with tempfile.TemporaryDirectory() as tmp:
                old = Path(tmp)
                (old / "tools").mkdir()
                (old / "tools/build.sh").write_text("echo old")
                self.assertEqual(runner.native_pair(old, runner.NATIVE_PROFILES), {})
                build.assert_called_once()

    def test_leaf_effect_and_parameter(self):
        src = "modules/pedal-effects/stereotool/"
        expected = {"groups": [], "modules": [src + "module.json"]}
        for name in ("module.json", "module.ui.json", "stereotool.c"):
            self.assertEqual(runner.select([src + name], "auto"), expected)
        self.assertEqual(
            runner.select(["tests/computressor.py"], "auto")["modules"],
            ["modules/pedal-effects/computressor.json"],
        )

    def test_pedal_effects_harness(self):
        plan = runner.select(["tests/pedal_effects.py"], "auto")
        self.assertEqual(plan, {"groups": ["pedal-effects"], "modules": []})

    def test_new_effect_build_rule(self):
        # Exercise the real Make pattern with a new manifest and source in an isolated repo.
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            # Copy the graph required by GNU Make including secondary prerequisites.
            subprocess.run(
                ["git", "clone", "-q", "--local", "--no-hardlinks", str(root), str(work)], check=True
            )
            p = work / "modules/pedal-effects"
            for ext in ("json", "c"):
                copyfile(p / f"computressor.{ext}", p / f"new-effect.{ext}")
            self.assertEqual(
                runner.inventory(work)["modules/pedal-effects/new-effect.json"],
                (
                    "modules/pedal-effects/new-effect.c",
                    "build/modules/pedal-effects/new-effect.llfx",
                ),
            )

            new = p / "new-effect.json"
            spec = json.loads(new.read_bytes())
            with patch.object(runner, "ROOT", work):
                with self.assertRaisesRegex(ValueError, "Duplicate module ID"):
                    runner.check_identities(
                        root, ["modules/pedal-effects/new-effect.json"]
                    )
                spec["id"] = "0x54455358"
                new.write_text(json.dumps(spec))
                runner.check_identities(root, ["modules/pedal-effects/new-effect.json"])

    def test_release_is_immutable(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            old, new = root / "base", root / "candidate"
            image = new / "build/v1/compute.fwsc"
            image.parent.mkdir(parents=True)
            image.write_bytes(b"v1")
            for tree in (old, new):
                catalog = tree / "web/firmware/v1"
                catalog.mkdir(parents=True)
                (catalog / image.name).write_bytes(image.read_bytes())
                (catalog / "manifest.json").write_text(
                    json.dumps({"packages": [{"file": image.name}]})
                )
            runner.check_release(old, new, image)
            (catalog / image.name).write_bytes(b"mutated")
            with self.assertRaisesRegex(
                ValueError, "Published release artifact changed"
            ):
                runner.check_release(old, new, image)

    def test_refresh_requires_matching_build_and_bytes(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            image = root / "build/m12-modern/compute.fwsc"
            image.parent.mkdir(parents=True)
            image.write_bytes(b"trial")
            build = "0123456789ab"
            meta = {"version": "trial", "build": build}
            (image.parent / "manifest.json").write_text(json.dumps(meta))
            staged = root / f"web/firmware/trial/compute-{build}.fwsc"
            staged.parent.mkdir(parents=True)
            staged.write_bytes(image.read_bytes())
            manifest = staged.parent / "manifest.json"
            meta["packages"] = [{"file": staged.name}]
            manifest.write_text(json.dumps(meta))
            runner.check_release(root / "old", root, image)
            staged.write_bytes(b"other")
            with self.assertRaisesRegex(ValueError, "differs"):
                runner.check_release(root / "old", root, image)
            staged.write_bytes(image.read_bytes())
            meta["build"] = "fedcba987654"
            manifest.write_text(json.dumps(meta))
            with self.assertRaises(ValueError):
                runner.check_release(root / "old", root, image)

    def test_scope_expands(self):
        def groups(name, mode="auto"):
            return set(runner.select([name], mode)["groups"])

        self.assertEqual(groups("docs/BENCH.md"), {"audit"})
        self.assertEqual(groups("web/editor.js"), {"editor", "browser"})
        self.assertEqual(groups("tests/usb_incremental_browser.py"), {"browser"})
        self.assertIn("distributed", groups("web/firmware/build/file.fwsc"))
        self.assertIn("system", groups("firmware/core/mode.c"))
        self.assertIn("all-modules", groups("modules/pedal-effects/polyharm/yin.h"))
        self.assertIn("system", groups("tests/fixtures/dma-admission/probe.c"))
        self.assertIn("all-modules", groups("sdk/llfx/llfx.h"))
        self.assertIn("release", groups("AGENTS.md", "release"))

    def test_full_includes_midi_and_catalog(self):
        self.assertIn(
            "midi", runner.select(["firmware/usb/m6_service.h"], "auto")["groups"]
        )
        for mode in ("full", "release"):
            self.assertTrue(
                {"midi", "llfx-catalog"} <= set(runner.select([], mode)["groups"])
            )
        for path in ("web/modules/catalog.json", "web/modules/ettorebox/test.llfx"):
            self.assertIn("llfx-catalog", runner.select([path], "auto")["groups"])

    def test_native_slot_accounting_keeps_strict_regressions(self):
        with tempfile.TemporaryDirectory() as tmp:
            def fixture(layout, size, ota):
                folder = Path(tmp) / layout
                folder.mkdir()
                (folder / "manifest.json").write_text(json.dumps({
                    "packages": [{"layout": layout, "profile": "Legacy"}]
                }))
                (folder / "ota.bin").write_bytes(bytes(ota))
                (folder / "compute.map").write_text(
                    " 0x1c63a00 _llfx_banks = ALIGN\n 0x1c74000 _llfx_end = limit\n"
                )
                end = 0x48000 if layout == "LIB5" else 0x54000
                # LIB6 links to the smaller Modern slot for both profiles.
                linked = 0x43740 if layout == "LIB5" else 0x4D740
                return folder / "test.fwsc", {
                    "appBytes": size, "packageBytes": end + ota + 1044,
                    "flashFreeBytes": linked - size, "SRAM.ble": 15124,
                }

            a, old = fixture("LIB5", 264504, 7985)
            b, new = fixture("LIB6", 267868, 8027)
            report = runner.compare_layout(a, b, old, new)
            self.assertEqual(report["delta"]["slotBytes"], 49152)
            self.assertEqual(report["delta"]["paddingBytes"], 49152 - 3364)
            self.assertEqual(report["packageDeltaExcludingSlotBytes"], 42)
            self.assertEqual(report["after"]["llfxBanksBytes"], 67072)
            self.assertEqual(report["after"]["paddingBytes"] - new["flashFreeBytes"], 8192)
            worse = new | {"appBytes": 267869, "flashFreeBytes": new["flashFreeBytes"] - 1,
                           "SRAM.ble": 15125}
            self.assertFalse(runner.compare_layout(b, b, new, worse)["slotChanged"])
            for left, right, failed in [
                (old, new, {"appBytes", "packageBytes"}),
                (new, worse, {"appBytes", "flashFreeBytes", "SRAM.ble"}),
            ]:
                checks = runner.agent_limits.memory_checks(
                    {"fw": left}, {"fw": right}, runner.agent_limits.limits_for(None)
                )
                self.assertEqual({row["metric"] for row in checks if not row["passed"]}, failed)
            with self.assertRaises(ValueError):
                runner.native_layout(b, new | {"flashFreeBytes": -1})

    def test_budget_boundaries(self):
        policy = runner.agent_limits
        with tempfile.TemporaryDirectory() as tmp:
            config = Path(tmp) / "limits.json"
            config.write_text('{"cpu1_scheduled_percent": 0.25, "stateBytes": 16}')
            limits = policy.limits_for(config)
            same = dict.fromkeys(policy.TIMING, 1)
            for key in policy.TIMING:
                at_limit = same | {key: 1 + limits[key]}
                self.assertTrue(
                    all(
                        x["passed"]
                        for x in policy.timing_checks(same, at_limit, limits)
                    )
                )
                for v in (2 + limits[key], None):
                    rows = policy.timing_checks(same, same | {key: v}, limits)
                    self.assertEqual(
                        [r["metric"] for r in rows if not r["passed"]], [key]
                    )
            old = {"fx": {"stateBytes": 0}, "firmware": {"flashFreeBytes": 65}}
            new = {
                "fx": {"stateBytes": 16},
                "firmware": {"flashFreeBytes": 64, "SRAM.bss": 8},
            }
            rows = policy.memory_checks(old, new, limits)
            self.assertEqual(
                {r["metric"] for r in rows if not r["passed"]},
                {"flashFreeBytes", "SRAM.bss"},
            )
            for invalid in (
                '{"typo": 0}',
                '{"irq_peak_us": -1}',
                '{"irq_peak_us": NaN}',
                "[]",
            ):
                config.write_text(invalid)
                with self.assertRaises(ValueError):
                    policy.limits_for(config)

    def test_dsp_pcm_policy(self):
        args = SimpleNamespace(
            dsp=True,
            input=None,
            scenario=None,
            profile="test",
            exact_pcm=False,
            allow_sound_change=None,
            limits=runner.agent_limits.limits_for(None),
        )
        module = "modules/pedal-effects/computressor.json"
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)
            for tag in ("base", "head"):
                (out / tag).mkdir()
                report = dict.fromkeys(runner.agent_limits.TIMING, 0) | {
                    "output_sha256": tag,
                    "provenance": dict.fromkeys(("emulator_sha256", "patch_sha256", "usb_sie_ns"), "same"),
                    "mode": "strict", "rate": 48000, "requested_dma": 16, "frames": 16,
                    "capture_clock_mhz": 360, "clock_mhz": 360, "ticks_per_second": 360000000,
                    "pll2_transitions": [], "diagnostics": [], "minimum_slack_us": 100,
                }
                (out / tag / "report.json").write_text(json.dumps(report))
                (out / tag / "blocks.jsonl").write_text('{"rate":48000,"frames":16,"end":16}\n')
            with (
                patch.object(runner, "build_firmware"),
                patch.object(
                    runner, "inventory", return_value={module: ("source", "test.llfx")}
                ),
                patch.object(runner, "run") as run,
            ):
                with self.assertRaisesRegex(ValueError, "PCM SHA-256"):
                    runner.compare_audio(root, None, None, [module], args, out)
                self.assertIn("--exact-pcm", run.call_args.args)
                args.allow_sound_change = "Intentional new filter response"
                runner.compare_audio(root, None, None, [module], args, out)
                self.assertNotIn("--exact-pcm", run.call_args.args)
                saved = json.loads((out / "timing-limits.json").read_text())
                self.assertEqual(saved["soundChangeReason"], args.allow_sound_change)
                self.assertFalse(saved["samePCM"])
                trace = out / "head/blocks.jsonl"
                trace.write_text('{"rate":48000,"frames":8,"end":8}\n')
                with self.assertRaisesRegex(ValueError, "DMA trace"):
                    runner.compare_audio(root, None, None, [module], args, out)
                trace.write_text('{"rate":48000,"frames":16,"end":16}\n')
                report["last_dma_frames"] = 32
                (out / "head/report.json").write_text(json.dumps(report))
                with self.assertRaisesRegex(ValueError, "last_dma_frames"):
                    runner.compare_audio(root, None, None, [module], args, out)

    def test_saved_controls(self):
        def effect(names):
            return {
                "id": "0x101",
                "name": "probe",
                "abi_minor": 4,
                "parameters": [{"name": n, "max": 15, "bits": 4} for n in names],
            }

        old = effect(["gain", "mix"])
        runner.compatible(old, effect(["gain", "mix", "dry"]))
        extended = {**effect(["gain", "mix", "dry"]), "abi_minor": 6, "snapshot_bytes": 64}
        runner.compatible(old, extended)
        with self.assertRaises(ValueError):
            runner.compatible(old, {**extended, "parameters": extended["parameters"][::-1]})
        for names in (["mix", "gain"], ["gain", "pitch"], ["a", "b"]):
            with self.assertRaises(ValueError):
                runner.compatible(old, effect(names))
        stable = effect(["gain", "mix"])
        stable["metadata"] = {"stable": {"gain": [8, 4], "mix": [0, 4]}}
        with self.assertRaises(ValueError):
            runner.compatible(old, stable)
        with self.assertRaises(ValueError):
            runner.compatible(old, {**old, "id": "0x102"})

    def test_active_catalog_routes_legacy_and_retired_sources(self):
        catalog = json.loads((root / "web/modules/catalog.json").read_bytes())["modules"]
        rows = runner.inventory()
        active, binaries = split_inventory(rows=rows)
        self.assertEqual(active, runner.active_inventory(rows=rows))
        ids = {int(json.loads((root / path).read_bytes())["id"], 0) for path in active}
        self.assertEqual(ids, {row["id"] for row in catalog if row.get("distribution") != "prebuilt"})
        self.assertEqual(len(active) + len(binaries), len(catalog))
        self.assertIn("modules/ettorebox/m77-od.json", rows)
        self.assertNotIn("modules/ettorebox/m77-od.json", active)
        self.assertIn("modules/pedal-effects/rockman-amp.json", active)
        for path in ("pv51", "pv53", "fraktur", "opamp-muff", "triangle-muff", "rockman-dist"):
            manifest = f"modules/pedal-effects/{path}.json"
            self.assertIn(manifest, rows)
            self.assertNotIn(manifest, active)

    def test_prebuilt_is_explicit_and_never_a_make_target(self):
        module = {"id": 123, "distribution": "prebuilt", "file": "prebuilt/0000007b.llfx"}
        self.assertEqual(split_inventory(rows={}, modules=[module]), ({}, {123: module["file"]}))
        for invalid in [[module, module], [{"id": 123}], [dict(module, distribution="binary")]]:
            with self.assertRaises(ValueError):
                split_inventory(rows={}, modules=invalid)
        source = "modules/pedal-effects/rockman-amp.json"
        ident = int(str(json.loads((root / source).read_bytes())["id"]), 0)
        with self.assertRaisesRegex(ValueError, "already has source"):
            split_inventory(rows={source: ()}, modules=[dict(module, id=ident)])
        plan = runner.select(["web/modules/" + module["file"]], "auto")
        self.assertEqual(plan, {"groups": ["editor", "llfx-catalog"], "modules": []})

    def test_firmware_artifacts_follow_manifest_after_version_change(self):
        with tempfile.TemporaryDirectory() as tmp:
            for profile in ("m8-dma-recover-01", "Modern"):
                directory = Path(tmp) / profile
                directory.mkdir()
                for version in ("0.8.2-dma", "0.8.3-rc.1"):
                    fwsc = f"COMPUTE-{version}-{profile}-BlackBox.fwsc"
                    app = f"COMPUTE-{version}.bin"
                    for file in (fwsc, app):
                        (directory / file).touch()
                    entry = {"model": "BlackBox", "file": fwsc}
                    manifest = {"version": 72, "label": f"COMPUTE {version} {profile}",
                                "packages": [entry]}
                    if profile == "Modern":
                        manifest["version"] = version
                        entry["profile"] = profile
                    (directory / "manifest.json").write_text(json.dumps(manifest))
                    self.assertEqual(runner.current_build(directory),
                                     (directory / fwsc, directory / app))
                self.assertEqual(len(list(directory.glob("*.fwsc"))), 2)

    def test_quick_continues_after_audit_failure(self):
        with tempfile.TemporaryDirectory() as tmp:
            with (
                patch.object(runner, "ROOT", Path(tmp)),
                patch.object(runner, "run") as run,
                patch("builtins.print"),
            ):
                run.side_effect = [subprocess.CalledProcessError(1, ["audit"]), None, None, None]
                with self.assertRaises(SystemExit):
                    runner.verify({"groups": ["quick"], "modules": []}, SimpleNamespace(), "base")
                self.assertEqual(run.call_args.args, ("make", "m9-ble-test", "CC=gcc"))
            log, = Path(tmp).glob("build/agent-checks/*/failures.json")
            failure, = json.loads(log.read_bytes())
            self.assertEqual(failure["command"][-1], "tools/agent_audit.py")
            self.assertEqual(failure["exitCode"], 1)


if __name__ == "__main__":
    unittest.main()
