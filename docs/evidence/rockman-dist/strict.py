"""Reproduce strict.csv from a fresh M12 Legacy build. Run at repository root."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import numpy as np
from probe import FS, modes, render, work
import pcm

fw = Path(sys.argv[1])
library = Path("web/modules/pedal-effects-v1").resolve()
archived = Path("archive/llfx/rockman-dist/rockman-dist-v1.llfx").resolve()
out = Path(tempfile.mkdtemp(dir=work))
print("Captures", out, file=sys.stderr)


def capture(case):
    name, mode, gain, cab = case
    paths = [] if name == "empty" else [archived]
    if name == "chain":
        paths.append(library/"three-band-eq.llfx")
    params = {"MODE": mode, "GAIN": gain, "CAB": cab}
    script = dict(dma=8, modules=list(map(str, paths)), parameters={"0": params} if paths else {},
                  require_execution=[p.name for p in paths],
                  pcm=[dict(start=1000, end=11000, window=1000, min_rms=40)])
    if name == "edits":
        script["mappings"] = [[20+i, 0, i*8, "stable"] for i in range(5)] + [[25, 0, 8]]
        edits = [(800,20,45), (1600,20,85), (2300,21,127), (3100,20,127),
                 (4000,23,0), (4800,22,0), (5800,24,120), (6500,23,127), (7300,20,0)]
        script["events"] = [dict(frame=f, cc=cc, value=v) for f,cc,v in edits] + [
            dict(frame=8050, expect={"slot0.param_byte1": 100}),
            dict(frame=8400, cc=25, value=0), dict(frame=9700, expect={"fx_live.enabled": 0}),
            dict(frame=10000, cc=25, value=127), dict(frame=11500, expect={"fx_live.enabled": 1})]
    path = out / f"{name}-{gain}-{cab}"
    cfg = path.with_suffix(".json")
    cfg.write_text(json.dumps(script))
    with path.with_suffix(".log").open("w") as log:
        subprocess.run(["tools/compumulator.sh", "run", "--mode", "strict", "--firmware", fw,
                        "--scenario", cfg, "--out", path], stdout=log, stderr=subprocess.STDOUT,
                       check=True)
    r = json.loads((path/"report.json").read_text())
    assert not r["diagnostics"] and not any(r[k] for k in (
        "late_blocks", "overwritten_blocks", "dma_gap_frames", "masked_blocks"))
    assert r["peak_dma_frames"] == r["last_dma_frames"] == 8 and r["minimum_slack_us"] > 0
    assert r["capture_clock_mhz"] == 360 and r["frames"] == 12000
    assert not any(r["after"][k] for k in ("runtime_deadline_misses", "spl.drops", "spl.misses",
                                          "wet.misses", "fm1_cpu1_fault.count"))
    error = ""
    if name in modes:
        x = np.array(pcm.read(path/"input.wav"))[::2]
        w = np.array(pcm.read(path/"output.wav"))
        assert np.array_equal(w[::2], w[1::2])
        y = render(x/FS, mode, gain, cab=cab)*FS
        error = int(abs(w[32::2]-np.trunc(y[:-16]/4)).max())
        assert error == 0, (case, error)
    return (name, gain, cab, round(r["cpu0_irq_percent"], 3), r["cpu0_firmware_percent"],
            round(r["cpu1_scheduled_percent"], 3), round(r["irq_peak_us"], 3),
            round(r["minimum_slack_us"], 3), r["impulse_latency_frames"],
            r["sampled_stack_peak_bytes"]["cpu0_irq"], error)


cases = [("empty", 0, "", "")]
cases += [(n, m, g, c) for m,n in enumerate(modes) for g in (0,50,100) for c in (0,1)]
cases += [("chain", 3, 100, 1), ("edits", 0, 50, 1)]
print("mode,gain,cab,cpu0_irq_percent,cpu0_fw_percent,cpu1_scheduled_percent,"
      "irq_peak_us,min_slack_us,first_hit_frames,irq_stack_bytes,host_max_error")
with ThreadPoolExecutor(max_workers=4) as pool:
    for row in pool.map(capture, cases):
        print(*row, sep=",", flush=True)
