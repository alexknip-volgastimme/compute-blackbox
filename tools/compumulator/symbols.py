"""Read pi32v2 ELF32 load images, symbols and debug structure offsets."""

import os
import sys
import re
import struct
import subprocess
from pathlib import Path

WATCH = """
observing hint_cursor dma_admission.compatible dma_serial
midi_voice_pending page setup_group bt.failure bt.mode bt.menu bt.section bt.settings.role llp_value
auto_tap.mode auto_tap.attenuation tap_mode preset_bpm tuning tuner.note
clock_actual_mhz clock_domain active_mode amp_state fm1_cpu1_on cpu0_percent llp_active llp_missing
cpu1_boot.ready cpu1_before.ready cpu1_after.ready cpu1_after.barred cpu1_trip.status
nam_lane.jobs nam_lane.misses nam_lane.prefix_ticks nam_lane.tail_ticks nam_lane.split
dma_admission.attempts dma_admission.frames dma_admission.estimate dma_admission.selected dma_admission.peak dma_admission.interval
dma_admission.faults dma_admission.blocks dma_admission.result
dma_recovery.pending dma_recovery.stable dma_recovery.requested dma_recovery.backoff dma_recovery.attempts dma_recovery.retry_from runtime_deadline_misses
topology_edited_at topology_check_pending adaptive_reason adaptive_warning adaptive_services spl.state_size spl.buffers spl.ir spl.work spl.state
battery analog_key foreground_max_ticks adc_max_ticks setup_cursor live_numbers live_target live_mode live_fsw preset_epoch
master_eq_prefs.selected master_eq_saved.selected master_eq_field master_eq_edit master_eq_request master_eq_applied master_eq.left
guitar_route.align8 guitar_route.align_suspended fx_live.enabled fx_live.parallel llp_edit.scene wet.misses wet.submitted wet.peak_ticks
wet_fft_buffer wet_fft_failed wet_fft_job.start wet_fft_job.ticks
spl.long_on spl.bound spl.ir_slot spl.ir_generation spl.sequence spl.misses spl.drops spl.overruns fm1_cpu1_fault.count fm1_cpu1_mb.jobs fm1_cpu1_mb.rejected
usb_audio.capture.rate usb_audio.playback.rate usb_audio.capture.enabled usb_audio.playback.enabled
usb_audio.capture.underruns usb_audio.capture.overruns usb_audio.playback.underruns usb_audio.playback.overruns
""".split()


def debug_fields(elf):
    # The toolchain emits DWARF 4. Read the actual structures for this build,
    # including anonymous and nested ones (their layouts change between M5/M8).
    output = subprocess.check_output(
        ([sys.executable, os.environ["COMPUMULATOR_READELF"]] if os.getenv("COMPUMULATOR_READELF") else ["readelf"])
        + ["--debug-dump=info", elf],
        text=True,
        env={**os.environ, "LC_ALL": "C"},
        errors="replace",
    )
    dies, stack, variables = {}, {}, {}
    node = None
    for line in output.splitlines():
        match = re.match(r"\s*<(\d+)><([0-9a-f]+)>:.*?\(DW_TAG_(\w+)\)", line)
        if match:
            level, addr, tag = match.groups()
            depth = int(level)
            node = None
            if depth <= 2:
                node = {"tag": tag, "children": []}
                dies[int(addr, 16)] = stack[depth] = node
                if depth == 2:
                    stack[1]["children"].append(node)
            continue
        if node is not None and "DW_AT_" in line:
            match = re.search(r"DW_AT_(name|type|count|byte_size|data_member_location)\s*:\s*(.*)", line)
            if match:
                key, val = match.groups()
                if key == "name":
                    val = val.rsplit("): ", 1)[-1]
                    if node["tag"] == "variable":
                        variables.setdefault(val, node)
                elif key == "type":
                    ref = re.match(r"<0x([a-f0-9]+)>", val)
                    if not ref:
                        continue
                    val = int(ref[1], 16)
                else:
                    if not val.isdecimal():
                        continue
                    val = int(val)
                node[key] = val

    def resolve(node):
        while "type" in node and node["tag"] in (
            "variable",
            "member",
            "typedef",
            "volatile_type",
            "const_type",
        ):
            node = dies[node["type"]]
        return node

    fields = {}
    # Fault injection uses the guest's own GraphTiming layout and active key.
    if "timings" in variables:
        array = resolve(variables["timings"])
        record = resolve(dies[array["type"]])
        count = next(c["count"] for c in array["children"] if c["tag"] == "subrange_type")
        for field in record["children"]:
            key = field.get("name")
            if key in ("faults", "budget", "probe_failed", "qualified", "used"):
                offset = field["data_member_location"]
                width = resolve(field)["byte_size"]
                # ".faults" is reserved for monotonic hardware counters.
                name = "fault_mask" if key == "faults" else key
                fields["observing." + name] = ("observing", 0, width, offset)
                if key == "used":
                    fields["timings.last_used"] = ("timings", (count - 1) * record["byte_size"] + offset, 1)
    if "stats" in variables:
        array = resolve(variables["stats"])
        if array["tag"] == "array_type":
            record = resolve(dies[array["type"]])
            count = next((c.get("count", 0) for c in array["children"] if c["tag"] == "subrange_type"), 0)
            for i in range(count):
                for member in record["children"]:
                    key = member.get("name")
                    if key in ("long_interval", "missing", "repeated"):
                        off = i * record["byte_size"] + member["data_member_location"]
                        for channel, direction in enumerate(("rx", "tx")):
                            fields[f"dma{i}.{key}_{direction}"] = ("stats", off + 4 * channel, 4)
                    if key in {
                        "active_reject",
                        "expired",
                        "start_failures",
                        "starts",
                        "transfers",
                        "faults",
                        "underruns",
                        "max_irq_ticks",
                        "max_service_ticks",
                        "reclaimed",
                        "overruns",
                        "bad_address",
                        "service_overruns",
                        "stalls",
                    }:
                        off = i * record["byte_size"] + member["data_member_location"]
                        fields[f"dma{i}.{key}"] = ("stats", off, 4)
    # Follow the actual instance pointer in each slot. LLFX host-control bytes
    # 18..20 are the public HELD, UP and DOWN fields of the module ABI.
    for node in dies.values():
        if node.get("tag") != "typedef" or node.get("name") != "FxInstance":
            continue
        instance = resolve(node)
        values = next((c for c in instance["children"] if c.get("name") == "value"), None)
        if (
            values
            and "fx_live" in variables
            and any(c.get("name") in ("contacts", "claimed_contacts") for c in instance["children"])
        ):
            setup = resolve(variables["fx_live"])
            count = (
                next(c["data_member_location"] for c in setup["children"] if c.get("name") == "enabled")
                // 4
            )
            for i in range(count):
                for member in ["image", "crc", "state", "ticks8", "ticks16", "budget_key", "budget_frames", "budget_peak", "budget_previous", "budget_block",
                               "latency_frames", "dynamic_latency"]:
                    field = next((c for c in instance["children"] if c.get("name") == member), None)
                    if field is not None:
                        size = resolve(field).get("byte_size", 4)
                        fields[f"slot{i}.{member}"] = ("fx_live", 4 * i, size, field["data_member_location"])
                for key, n in [("param_byte1", 1), ("held", 18), ("press_up", 19), ("press_down", 20)]:
                    fields[f"slot{i}.{key}"] = ("fx_live", 4 * i, 1, values["data_member_location"] + n)
        break
    for path in WATCH:
        base, *members = path.split(".")
        if base not in variables:
            continue
        node = resolve(variables[base])
        offset = 0
        for member in members:
            child = next((c for c in node["children"] if c.get("name") == member), None)
            if child is None or "data_member_location" not in child:
                break
            offset += child["data_member_location"]
            node = resolve(child)
        else:
            size = node.get("byte_size", 4 if node["tag"] == "pointer_type" else None)
            if size in (1, 2, 4):
                fields[path] = (base, offset, size)
    return fields


def load(elf):
    data = Path(elf).read_bytes()
    if data[:6] != b"\x7fELF\x01\x01":
        raise ValueError("expected a little-endian ELF32")
    header = struct.unpack_from("<16sHHIIIIIHHHHHH", data)
    ph, sh = header[5:7]
    segments, memory = [], []
    for i in range(header[10]):
        kind, off, va, pa, size, mem, _, _ = struct.unpack_from("<8I", data, ph + i * header[9])
        if kind == 1:
            # pi32v2 ld may include only the ELF headers in the first
            # NOLOAD SRAM segment, even though no firmware loads there.
            headers_only = off == 0 and size == ph + header[9] * header[10]
            memory.append({"address": va, "reserved_bytes": mem,
                           "initialized_bytes": 0 if headers_only else size})
            if size and not headers_only:
                segments.append((pa, data[off : off + size]))
    sections = [struct.unpack_from("<10I", data, sh + i * header[11]) for i in range(header[12])]
    funcs, objects = [], {}
    for _, kind, _, _, off, size, link, _, _, ent in sections:
        if kind != 2:
            continue
        strings = sections[link][4]
        for p in range(off, off + size, ent):
            name, addr, n, info, _, _ = struct.unpack_from("<IIIBBH", data, p)
            if not name or not addr:
                continue
            start = strings + name
            label = data[start : data.index(0, start)].decode(errors="replace")
            if info & 15 == 2 and n:
                funcs.append((addr, n, label))
            elif info & 15 in (0, 1):
                objects[label] = addr
    watches = {
        path: [objects[base] + off, n, *extra]
        for path, (base, off, n, *extra) in debug_fields(elf).items()
        if base in objects
    }
    stacks = []
    for name, lo, hi in [
        ("cpu0_user", "_ustack_lo", "_ustack_top"),
        ("cpu0_irq", "_sstack_lo", "_sstack_top"),
        ("cpu1_user", "fm1_cpu1_ustack", "fm1_cpu1_ustack_top"),
        ("cpu1_irq", "fm1_cpu1_ustack_top", "fm1_cpu1_sstack_top"),
    ]:
        if lo in objects and hi in objects:
            stacks.append((objects[lo], objects[hi], name))
    return segments, sorted(funcs), watches, memory, stacks
