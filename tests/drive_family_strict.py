"""Measure both catalogs on the same Legacy build. Run from the COMPUTE root."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
import json
from pathlib import Path
import subprocess

from drive_family import AMPS, PEDALS, FX
from gain_staging import stimulus, pcm


def scenario(model, case, spec, paths):
    mask = (1 << len(paths)) - 1
    config = dict(dma=8, overclock="off", modules=list(map(str, paths)),
                  require_execution=[p.name for p in paths], latency_impulse_frame=128,
                  events=[dict(frame=1000, expect={"fx_live.enabled": mask})])
    if model:
        knobs = [p["name"] for p in spec["parameters"]]
        config["parameters"] = {"0": {
            "eq": dict(BASS=75, MIDDLE=25, TREBLE=80),
            "gain": dict(GAIN=100),
            "boost": dict(BOOST=100),
            "max": {p["name"]: p["max"] for p in spec["parameters"]},
            "min": {k: 0 for k in knobs if k not in ("VOLUME", "MASTER")},
        }.get(case, {})}
        if case == "edit":
            keys = ["GAIN", "BASS", "MIDDLE", "TREBLE", "VOLUME"]
            if model in PEDALS:
                keys.append("BOOST")
            config["mappings"] = [[20+i, 0, knobs.index(k)] for i, k in enumerate(keys)]
            config["events"] += [dict(frame=start+96*i, cc=20+i, value=value)
                                 for start, value in [(1200, 127), (3100, 0), (5000, 68)]
                                 for i in range(len(keys))]
    if case in ("factory", "eq", "gain", "boost", "chain"):
        config["pcm"] = [dict(start=900, end=6700, window=580, min_rms=10)]
    return config


def matrix(args, side, root):
    out = args.out / side
    out.mkdir(parents=True, exist_ok=args.verify)
    library = root.resolve() / "web/modules"
    catalog = json.loads((library / "catalog.json").read_text())["modules"]
    packages = {m["name"]: library / m["file"] for m in catalog}
    wave = out / "probe.wav"
    samples = [0]*256 + [2100000]*2 + [0]*1022 + stimulus()[:12288] + [0]*1024
    if not args.verify:
        pcm.wav(wave, samples)
    assert list(pcm.read(wave)) == samples
    jobs = [("", "factory", {}, [])]
    for m in AMPS + (PEDALS[:2] if side == "before" else PEDALS):
        spec = json.loads((root / FX / (m+".json")).read_text())
        paths = [packages[spec["name"]]]
        cases = ["factory", "eq", "gain", "max", "min", "edit"]
        if m in PEDALS:
            cases.append("boost")
            if side == "after":
                cases.append("chain")
        for case in cases:
            chain = []
            if case == "chain":
                amp = AMPS[PEDALS.index(m)]
                name = json.loads((root / FX / (amp+".json")).read_text())["name"]
                chain = [packages[name], packages["CABINET"]]
            jobs.append((m, case, spec, paths+chain))

    def capture(job):
        m, case, spec, paths = job
        tag = (m or "empty")+"-"+case
        folder = out / tag
        script = out / (tag+".json")
        config = scenario(m, case, spec, paths)
        if not args.verify:
            script.write_text(json.dumps(config))
            with (out / (tag+".log")).open("w") as log:
                subprocess.run(["tools/compumulator.sh", "run", "--mode", "strict", "--firmware",
                                args.firmware, "--input", wave, "--scenario", script, "--out", folder],
                               stdout=log, stderr=subprocess.STDOUT, check=True)
        d = json.loads((folder/"report.json").read_text())
        prov = d["provenance"]
        assert not d["diagnostics"] and not d["failure"], tag
        assert d["requested_dma"] == d["peak_dma_frames"] == d["last_dma_frames"] == 8
        assert d["capture_clock_mhz"] == d["clock_mhz"] == 360 and d["rate"] == 48000
        assert d["mode"] == "strict" and d["minimum_slack_us"] > 0
        assert d["frames"] == 7296 and d["irqs"] == 912
        assert not any(d[k] for k in ("late_blocks", "overwritten_blocks", "dma_gap_frames", "masked_blocks"))
        assert d["after"]["fx_live.enabled"] == (1 << len(paths))-1
        assert [x[1] for x in prov["modules"]] == [hashlib.sha256(p.read_bytes()).hexdigest() for p in paths]
        if paths:
            assert d["after"]["slot0.latency_frames"] == spec["latency_frames"]
        if case == "edit":
            assert d["before"]["slot0.param_byte1"] != d["after"]["slot0.param_byte1"]
        return dict(side=side, model=m or "empty", case=case, cpu0=round(d["cpu0_irq_percent"], 5),
                    peak_us=round(d["irq_peak_us"], 4), slack_us=round(d["minimum_slack_us"], 4),
                    impulse=d["impulse_latency_frames"], peak_pcm24=d["peak_pcm24"], pcm=d["output_sha256"],
                    firmware=prov["firmware_sha256"], di=prov["di_pcm_sha256"])

    with ThreadPoolExecutor(args.jobs) as pool:
        return list(pool.map(capture, jobs))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", type=Path)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--verify", action="store_true", help="recheck existing captures")
    args = parser.parse_args()
    rows = matrix(args, "before", args.base) + matrix(args, "after", Path("."))
    assert {r["firmware"] for r in rows} == {hashlib.sha256(args.firmware.read_bytes()).hexdigest()}
    assert len({r["di"] for r in rows}) == 1
    for model in AMPS:
        for case in ("factory", "eq", "gain", "max", "min"):
            assert len({r["pcm"] for r in rows if r["model"] == model and r["case"] == case}) == 1
    with (args.out/"summary.csv").open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(rows[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    print(len(rows), "strict captures passed")
