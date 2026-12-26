# SPDX-License-Identifier: GPL-3.0-only
"""Measure nested foreground calls on an unmodified FWSC in the strict interpreter.

Build a private copy of COMPUMULATOR. The host clock observer never reads
guest payloads or changes a guest counter. Verify identical untraced results.
"""

import csv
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

functions = [
    "llp_load",
    "park_preset_audio",
    "llp_exists",
    "llp_flush_scene",
    "llp_cache",
    "bank_header",
    "bank_record",
    "bank_crc",
    "llp_valid",
    "llp_read",
    "llp_recall",
    "llp_stage",
    "store_file",
    "store_read",
    "ota_fread",
    "fx_crc_update",
    "fx_stage",
    "fx_validate",
    "llp_restore_controls",
    "llp_recall_limits",
    "llp_write_cursor",
    "bank_select",
    "llp_settings",
    "fx_apply_route",
    "commit_latency_floor",
    "plan_graph_for",
    "probe_route",
    "measure_route",
    "start_audio",
    "start_banks",
]

# Observe target function entries and the corresponding returns, including
# tail calls that share both the caller's stack pointer and return PC.
observer = """
    #[inline]
    fn recall_pc(&self, pc:u32, rets:u32, sp:u32) {
        use std::cell::RefCell;
        thread_local! {
            static CALLS: RefCell<Vec<(u32,u32,&'static str,u64)>> = RefCell::new(Vec::new());
        }
        let ticks = self.periph.cycles;
        CALLS.with(|stack| {
            let mut s=stack.borrow_mut();
            if s.is_empty() && pc!=ENTRY {return}
            while s.last().is_some_and(|p|p.0==pc && p.1==sp) {
                let (_,_,name,start)=s.pop().unwrap();
                println!("TICKS {} {} {} {}", s.len(),name,start,ticks);
            }
            let name=match pc {
                MARKERS
                _=>return,
            };
            s.push((rets,sp,name,ticks));
        });
    }
"""


def instrument(elf, root):
    root.mkdir(exist_ok=True, parents=True)
    tree = root / "machine"
    if tree.exists():
        raise FileExistsError(tree)
    src = cli.binary(modern=False).parents[2]
    shutil.copytree(src, tree, ignore=shutil.ignore_patterns("target"))
    nm = Path(os.environ["JIELI_TOOLCHAIN"]) / "pi32v2/bin/nm"
    exports = subprocess.check_output([nm, "-n", elf], text=True)
    names = {
        cols[2]: int(cols[0], 16)
        for line in exports.splitlines()
        if len(cols := line.split()) == 3 and cols[1].lower() == "t"
    }
    markers = "\n".join(f'{names[f]}=>"{f}",' for f in functions)
    code = observer.replace("MARKERS", markers).replace("ENTRY", str(names["llp_load"]))

    def insert(crate, match, added):
        path = tree / f"crates/fm1-{crate}/src/lib.rs"
        text = path.read_text()
        assert text.count(match) == 1
        path.write_text(text.replace(match, added))

    insert(
        "core",
        "pub trait Bus {",
        "pub trait Bus {\n fn recall_pc(&self,_pc:u32,_rets:u32,_sp:u32){}",
    )
    site = "let (outside, trip) = self.pc_enter(pc);"
    insert("core", site, "bus.recall_pc(pc, self.rets, self.sp);\n" + site)
    insert("soc", "impl Bus for Soc {", "impl Bus for Soc {" + code)
    subprocess.run(
        ["cargo", "build", "--offline", "--locked", "--release", "-j", "2"],
        cwd=tree,
        check=True,
    )


def capture(fw, root, order):
    case = root / ("unified-" + order)
    cli.binary = lambda modern: (root / "machine/target/release/compumulator").resolve()
    sys.argv = [
        "replay.py",
        str(fw),
        os.environ["Q"],
        os.environ["P"],
        str(case),
        "--order",
        order,
    ]
    runpy.run_path(str(here.parent / "084-dma/replay.py"), run_name="__main__")


def summarize(root, base):
    rows = []
    for order in ["pq", "qp"]:
        path = Path("unified-" + order) / "run/report.json"
        ref = json.loads((base / path).read_bytes())
        traced = json.loads((root / path).read_bytes())
        for field in (
            "output_sha256",
            "capture_ticks",
            "instructions",
            "last_dma_frames",
            "masked_blocks",
            "irq_peak_us",
            "after",
            "diagnostics",
        ):
            assert ref[field] == traced[field], field
        assert traced["mode"] == "strict" and not traced["failure"]
        assert (
            ref["provenance"]["firmware_sha256"]
            == traced["provenance"]["firmware_sha256"]
        )
        calls = []
        for line in (root / (order + ".log")).read_text().splitlines():
            if line.startswith("TICKS "):
                _, depth, label, start, end = line.split()
                calls.append((int(depth), label, int(start), int(end)))
        depth, label, lo, hi = calls[-1]
        assert depth == 0 and label == "llp_load" and lo >= traced["capture_start_tick"]

        def intervals(name, start=lo, end=hi, calls=calls):
            return [
                (a, b) for _, f, a, b in calls if name == f and start <= a <= b <= end
            ]

        assert len(intervals("llp_load")) == len(intervals("llp_stage")) == 1
        assert len(intervals("llp_cache")) == len(intervals("plan_graph_for")) == 1
        groups = {name: [b - a for a, b in intervals(name)] for name in functions}
        for parent in ("llp_cache", "llp_stage"):
            ((t0, t1),) = intervals(parent)
            for name in ("ota_fread", "fx_crc_update"):
                groups[parent + "/" + name] = [
                    b - a for a, b in intervals(name, t0, t1)
                ]
        assert len(groups["llp_cache/ota_fread"]) == 2
        ((a, b),) = intervals("llp_cache")
        # Index lookup, slot and page guards, scene assignment and call overhead.
        # Subtract both sibling intervals, which include reads and validation.
        ((c, d),) = intervals("bank_header", a, b)
        ((e, f),) = intervals("bank_record", a, b)
        assert a <= c <= d <= e <= f <= b
        groups["llp_cache/self"] = [(b - a) - (d - c) - (f - e)]
        for label, samples in groups.items():
            if samples:
                rows.append(
                    {
                        "case": order,
                        "function": label,
                        "calls": len(samples),
                        "ticks": sum(samples),
                        "inclusive_us": round(
                            sum(samples) * 1e6 / traced["ticks_per_second"], 3
                        ),
                    }
                )
    with (here / "phases.csv").open("w", newline="") as out:
        writer = csv.DictWriter(out, list(rows[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


if __name__ == "__main__":
    action, root, arg = sys.argv[1:]
    root = Path(root)
    if action == "build":
        instrument(Path(arg), root)
    elif action == "summarize":
        summarize(root, Path(arg))
    elif action in ("pq", "qp"):
        capture(Path(arg), root, action)
    else:
        raise ValueError(action)
