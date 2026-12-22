# SPDX-License-Identifier: GPL-3.0-only
"""Attribute linked LIB5 bytes, including inlined code. Requires pyelftools."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
from elftools.elf.elffile import ELFFile


# Classify by implementation, not caller. Keep merged literals and padding
# separate when no reliable owner survived optimization.
FILES = {
    "audio": "iis.c iis.h iis_driver.h audio.h raw.h mode.h m3_audio.h m5_cpu.h m3_stream.h fm1_cpu1.h fm1_cpu1_stop.h gate.h dma_slices.h dma_admission.h adaptive_dma.h preset_clock.h eq_svf.h three_band_eq.h master_eq.h attack.h fm1_timer.h hardware_dsp_driver.h",
    "runtime": "m5_runtime.h m6_effects.h llfx.h llfx_metadata.h nam_lane.h wet_lane.h wet.h wet_fft.h split_lane.h sync_tails.h",
    "routing": "effect_route.h split.h m8_chain.h aux_audio.h levels.h",
    "display": "display.h px_leds.h m3_panel.h m7_panel.h m8_panel_io.h m8_ui.h m8_screen.h effect_menu.h llfx_ui.h sequence_panel.h sequence_view.h midi_panel.h midi_view.h cpu1_view.h ble_view.h lcd_value.h pitsch_controls.h",
    "graphics": "fonts.h ui_text.h lcd_font.h lcd_text.h boot_logo.h",
    "usb": "fm1_usb.h usb.c asrc.h midi_transport.h",
    "midi": "midi_router.h midi.h midi_service.h midi_voice.h midi_commands.h",
    "radio": "ble_service.h radio.h ble_cpu.h",
    "editor": "m8_editor.h m7_exchange.h split_service.h m6_service.h m5_service.h editor_events.h",
    "presets": "m7_presets.h m7_store.h micro_presets.h m7_work.h",
    "library": "m6_store.h m6_image.h storage_management.h library_transfer.h m5_upload.h nam_models.h categories.h llfx_category.h",
    "tuner": "tuner.h",
    "diagnostics": "ble_diagnostics.h dma_diagnostic.h cpu1_diagnostics.h m5_dma_meter.h nor_dump.h fm1_exception_log.h fm1_scale_trace.h fm1_guard.h",
    "update": "fm1_flash.h ota.c update.h",
    "platform": "compute.c fm1_sys.h fm1_irq.h fm1_gpio.h fm1_time.h fm1_adc.h libc.c",
}
OWNERS = {name: key for key, names in FILES.items() for name in names.split()}
OBJECTS = {
    "raw": "audio", "mode": "audio", "cpu1": "audio", "gate": "audio",
    "ble-radio": "radio", "iis": "audio", "effect_route": "routing",
    "asrc": "usb", "tuner": "tuner", "scale_probe": "diagnostics",
    "crt0": "platform", "fm1_isr": "platform", "fm1_vec": "platform",
}
# Large state declared by a containing header on behalf of another service.
STATE = {
    "usb_audio": "usb", "usb_batch": "usb", "fx_transfer": "transfer",
    "fx_state_pool": "pool", "fx_routes": "routing", "tuner": "tuner",
    "bt_diagnostic_exchange.report": "diagnostics", "timings": "diagnostics",
    "fx_instances": "runtime", "jl_heap": "audio", "stats": "diagnostics",
    "sx_frame": "usb", "fm1_cpu1_stack": "audio",
}
CATEGORIES = ["shared", *FILES, "pool", "transfer"]
FLASH = {".text", ".ram_text", ".data"}
SECTIONS = FLASH | {".bss", ".fx_pool", ".fx_states", ".noinit", ".ble"}


def audit(folder):
    with (folder / "compute.elf").open("rb") as fp:
        elf = ELFFile(fp)
        sections = {i: s for i, s in enumerate(elf.iter_sections()) if s.name in SECTIONS}
        labels = {s.name: bytearray(s.data_size) for s in sections.values()}
        assert labels.keys() == SECTIONS

        def mark(addr, length, owner):
            if not owner or length <= 0 or not addr:
                return
            for section in sections.values():
                start = addr - section["sh_addr"]
                if 0 <= start < section.data_size:
                    end = start + length
                    assert end <= section.data_size, (hex(addr), length, owner)
                    labels[section.name][start:end] = bytes([CATEGORIES.index(owner)]) * length
                    return

        # Only the final map, after the discarded input sections.
        linked = (folder / "compute.map").read_text().split("\n.text ", 1)[1]
        for addr, size, obj in re.findall(r" (0x[\da-f]+) +(0x[\da-f]+) +\S*/([\w-]+)\.o$", linked, re.M):
            mark(int(addr, 16), int(size, 16), OBJECTS.get(obj))

        variables = {}
        dwarf = elf.get_dwarf_info()
        for cu in dwarf.iter_CUs():
            lines = dwarf.line_program_for_CU(cu)
            if not lines:
                continue
            owners = [None] + [OWNERS.get(f.name.decode()) for f in lines["file_entry"]]
            prev = None
            for row in lines.get_entries():
                cur = row.state
                if cur is None:
                    continue
                if prev is not None:
                    mark(prev.address, cur.address - prev.address, owners[prev.file])
                prev = None if cur.end_sequence else cur
            for die in cu.iter_DIEs():
                if die.tag != "DW_TAG_variable":
                    continue
                attrs = die.attributes
                if "DW_AT_location" not in attrs or "DW_AT_decl_file" not in attrs:
                    continue
                loc = attrs["DW_AT_location"].value
                if isinstance(loc, list) and len(loc) == 5 and loc[0] == 3:  # DW_OP_addr
                    variables[int.from_bytes(loc[1:], "little")] = owners[attrs["DW_AT_decl_file"].value]

        largest = []
        symbols = {}
        for sym in elf.get_section_by_name(".symtab").iter_symbols():
            size, addr, index = sym["st_size"], sym["st_value"], sym["st_shndx"]
            if sym.name in ("_effect_storage", "_effect_storage_end", "_llfx_banks", "_llfx_end"):
                symbols[sym.name] = addr
            if index not in sections or not size or sym.name.startswith(".L_MergedGlobals"):
                continue
            if sym["st_info"]["type"] == "STT_OBJECT":
                mark(addr, size, STATE.get(sym.name, variables.get(addr)))
            if size >= 512:
                largest.append((size, sections[index].name, sym.name))

        counts = {name: Counter(data) for name, data in labels.items()}
        rows = {}
        for i, owner in enumerate(CATEGORIES):
            ram = sum(c[i] for name, c in counts.items() if name != ".text")
            flash = sum(counts[name][i] for name in FLASH)
            rows[owner] = {"flash": flash, "sram": ram}
        return dict(sections={k: len(v) for k, v in labels.items()},
                    owners=rows, symbols=symbols, largest=sorted(largest, reverse=True))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, help="directory with compute.elf and compute.map")
    print(json.dumps(audit(parser.parse_args().folder), indent=2))
