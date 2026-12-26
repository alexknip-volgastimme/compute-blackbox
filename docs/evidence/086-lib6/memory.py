# SPDX-License-Identifier: GPL-3.0-only
"""Run from repo root. Arguments are A B C D E build roots."""

import csv
import hashlib
import json
import sys
from pathlib import Path

sys.path.insert(0, "tools")
import memory_audit as m

m.OWNERS.update({k: "diagnostics" for k in ["dma_evidence.h", "dma_history.h"]})
m.OWNERS["lcd_stream.h"] = "display"
m.OWNERS.update(
    {k: "presets" for k in ["bank_store.h", "bank_journal.h", "bank_control.h"]}
)
m.STATE.update(
    {
        k: "diagnostics"
        for k in ["dma_log", "dma_event", "bt_diagnostic_exchange.recall_snapshot"]
    }
)
here = Path(__file__).resolve().parent
assert len(sys.argv) == 6
result = {}
for stage, root in zip("ABCDE", sys.argv[1:]):
    for profile, target, capacity in [
        ("Legacy", "unified", 0x43740),
        ("Modern", "modern", 0x41740),
    ]:
        if stage in "CDE":
            capacity += 0xC000
        path = Path(root) / "build" / ("m12-" + target)
        data = m.audit(path)
        sec = data["sections"]
        app = sum(sec[k] for k in m.FLASH)
        assert app == next(path.glob("COMPUTE*.bin")).stat().st_size
        assert sum(d["flash"] for d in data["owners"].values()) == app
        sym = data["symbols"]
        data.update(
            app=app,
            slot=capacity,
            free=capacity - app,
            ram_free=sym["_effect_storage_end"] - sym["_effect_storage"],
            ble_free=0x3F00 - sec[".ble"],
            noinit_free=0x3D50 - sec[".noinit"],
            banks=sym["_llfx_end"] - sym["_llfx_banks"],
            digest=hashlib.sha256(next(path.glob("*.fwsc")).read_bytes()).hexdigest(),
            build=json.loads((path / "manifest.json").read_text())["build"],
        )
        print(
            stage,
            profile,
            app,
            data["free"],
            data["ram_free"],
            data["banks"],
            flush=True,
        )
        assert sec[".fx_pool"] == 253952 and data["banks"] >= 65936
        result[stage + "-" + profile] = data
(here / "memory.json").write_text(json.dumps(result, indent=2) + "\n")
with (here / "owners.csv").open("w", newline="") as fp:
    writer = csv.writer(fp, lineterminator="\n")
    writer.writerow(["stage", "profile", "owner", "Flash", "SRAM"])
    for k, data in result.items():
        for name, c in data["owners"].items():
            writer.writerow([*k.split("-"), name, c["flash"], c["sram"]])
