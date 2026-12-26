# SPDX-License-Identifier: GPL-3.0-only
"""Measure CPU0 XIP stalls within ALNK without modifying the guest or guest clock."""

import json
import os
import runpy
import shutil
import subprocess
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
sys.path.insert(0, str(Path.cwd() / "tools/compumulator"))
import cli


def build(tree):
    shutil.copytree(
        cli.binary(modern=False).parents[2],
        tree,
        ignore=shutil.ignore_patterns("target"),
    )
    soc = tree / "crates/fm1-soc/src"

    def insert(path, key, addition):
        src = path.read_text()
        assert src.count(key) == 1
        path.write_text(src.replace(key, addition + key))

    insert(
        soc / "periph.rs",
        "pub last_irq_ticks: u64,",
        """
    pub irq_xip: u64,
    pub last_xip: u64,
    pub total_xip: u64,
    """,
    )
    insert(
        soc / "lib.rs",
        "self.periph.cycles += t;\n        }\n    }\n\n    /// The CPU's guards",
        """
            let b = &mut self.periph.blackbox;
            if b.irq_start.is_some() { b.irq_xip += t; }
            """,
    )
    insert(
        soc / "machine.rs",
        "b.last_irq_ticks = duration;",
        """
                b.last_xip = b.irq_xip;
                b.total_xip += b.irq_xip;
                b.irq_xip = 0;
                """,
    )
    main = tree / "src/main.rs"
    insert(
        main, "let masked = b.masked_overruns;", "let start_xip = b.total_xip;\n    "
    )
    insert(main, '"previous_irq_ticks":b.last_irq_ticks', '"previous_xip":b.last_xip,')
    insert(main, '"cpu0_irq_percent":100.0', '"xip_ticks":b.total_xip-start_xip,')
    subprocess.run(
        ["cargo", "build", "--release", "--offline", "--locked", "-j", "2"],
        cwd=tree,
        check=True,
    )


def measure(tree, fw, output, case, reference):
    cli.binary = lambda modern: (tree / "target/release/compumulator").resolve()
    if case == "pq":
        sys.argv = [
            "replay.py",
            fw,
            os.environ["Q"],
            os.environ["P"],
            str(output),
            "--order",
            case,
        ]
        prepare = cli.prepare
        try:
            runpy.run_path(str(here.parent / "084-dma/replay.py"), run_name="__main__")
        except SystemExit as result:
            assert result.code in (0, 1)
        finally:
            # replay installs a preset-specific NOR builder for this one case.
            cli.prepare = prepare
        output /= "run"
    else:
        sys.argv = [
            "cli.py",
            "run",
            "--mode",
            "strict",
            "--dma",
            "16",
            "--firmware",
            fw,
            "--out",
            str(output),
        ]
        assert cli.main() in (None, 0)
    report = json.loads((output / "report.json").read_bytes())
    original = json.loads((reference / "report.json").read_bytes())
    # The interpreter also attaches its new counter to diagnostic context.
    for diag in report["diagnostics"]:
        for block in diag["nearby_blocks"]:
            block.pop("previous_xip")
    for k in (
        "irqs",
        "cpu0_irq_percent",
        "irq_peak_us",
        "minimum_slack_us",
        "output_sha256",
        "masked_blocks",
        "late_blocks",
        "overwritten_blocks",
        "diagnostics",
    ):
        assert report[k] == original[k], k
    with (output / "blocks.jsonl").open() as fp:
        peak = max(map(json.loads, fp), key=lambda row: row["previous_irq_ticks"])
    scale = report["ticks_per_second"] / 1e6
    assert abs(peak["previous_irq_ticks"] / scale - report["irq_peak_us"]) < 1e-6
    print(
        case,
        fw,
        "peak frame",
        peak["end"],
        "peak us",
        report["irq_peak_us"],
        "peak XIP us",
        peak["previous_xip"] / scale,
        "capture XIP us",
        report["xip_ticks"] / scale,
    )


if __name__ == "__main__":
    root = Path(sys.argv[1])
    tree = root / "machine"
    if not tree.exists():
        build(tree)
    for name in sys.argv[2:]:
        (fw,) = (root / name / "build/m12-unified").glob("*.fwsc")
        for case in ["ci"] if name == "main" else ["ci", "pq"]:
            reference = root / (
                f"ci-{name}-unified" if case == "ci" else f"run{name}/unified-pq/run"
            )
            dest = root / f"xip-{name}-{case}"
            if (
                not (dest / "report.json").exists()
                and not (dest / "run/report.json").exists()
            ):
                measure(tree, str(fw), dest, case, reference)
