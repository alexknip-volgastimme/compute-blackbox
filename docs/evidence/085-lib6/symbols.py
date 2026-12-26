#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Size and placement of individual diagnostic and shared symbols from each ELF."""

import csv
import re
import sys
from pathlib import Path

from elftools.elf.elffile import ELFFile

here = Path(__file__).resolve().parent
patterns = re.compile(
    r"^(fm1_(ble|crash|cpu1|log_exception|fault|alnk|timer5)|bt_|ble_wl82|dma|usb|audio|llp|cpu[01]|recall|graph_|timing|stat|sched|midi|admission|runtime|spl|wet|nam|fx_(dma|admit|expire|record|profile)|trace|history|exception|library|store_|scale_|lbuf|tuner|jl_heap|fx_transfer|fx_instances|probe|panel_render)"
)
assert len(sys.argv) == 5
with (here / "symbols.csv").open("w", newline="") as fp:
    w = csv.writer(fp, lineterminator="\n")
    w.writerow(["stage", "profile", "symbol", "section", "bytes", "address"])
    for stage, folder in zip("ABCD", sys.argv[1:]):
        for profile, target in [("Legacy", "unified"), ("Modern", "modern")]:
            with (Path(folder) / "build" / ("m12-" + target) / "compute.elf").open("rb") as binary:
                elf = ELFFile(binary)
                for sym in sorted(elf.get_section_by_name(".symtab").iter_symbols(), key=lambda x: x.name):
                    if sym["st_size"] and patterns.match(sym.name) and isinstance(sym["st_shndx"], int):
                        w.writerow(
                            [
                                stage,
                                profile,
                                sym.name,
                                elf.get_section(sym["st_shndx"]).name,
                                sym["st_size"],
                                hex(sym["st_value"]),
                            ]
                        )
