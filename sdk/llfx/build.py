"""Build a relocation-free pi32v2 LLFX package with the pinned JieLi compiler."""
import argparse
import json
import os
import re
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

if __package__:
    from .categories import category_tag
else:
    from categories import category_tag


def label(value, width):
    raw = value.encode("ascii")
    if not 0 < len(raw) < width or any(b < 32 or b > 126 for b in raw):
        raise ValueError(f"invalid display label {value!r}")
    return raw.ljust(width, b"\0")


def snapshot_size(spec):
    minor = spec.get("abi_minor", 1)
    legacy = 24 if spec.get("factory_patterns") else 8 if minor == 1 else 16
    size = spec.get("snapshot_bytes", legacy)
    if type(size) is not int or (size != legacy and (size != 32 or minor != 4 or spec.get("nam_layer_split"))):
        raise ValueError("unsupported snapshot size for this LLFX port")
    return size


def presentation(spec, ui, names, meta):
    """Expand UI 2/3 once. Reuse LMD1 ranks and predicates on both hosts."""
    if ui is None or ui.get("version", 1) == 1:
        return meta, ui
    if ui["version"] not in (2, 3) or "primary" not in ui:
        raise ValueError("expected UI version 2 or 3 and primary")
    visible = dict(meta.get("visible", {}))
    for field, options in ui.get("controls", {}).items():
        if "visible" in options:
            if field in visible:
                raise ValueError(f"duplicate visibility declaration for {field}")
            visible[field] = [options["visible"]]
    sections, order, views, placements = [], [], [], []
    def visit(items, parent, conditions):
        if not isinstance(items, list):
            raise ValueError("menu fields must be a list")
        for item in items:
            if isinstance(item, str):
                fields = [item]
            elif ui["version"] == 3 and isinstance(item, dict) and set(item) == {"ref"}:
                if conditions or not isinstance(item["ref"], str):
                    raise ValueError("a reference inherits only its field's visibility")
                placements.append((item["ref"], parent, len(order)))
                continue
            elif item == {"view": "sequence"} and "sequence" in ui:
                fields = ui["sequence"]["steps"]
                views.append(fields)
            else:
                if not isinstance(item, dict) or set(item) - {"title", "editor", "fields", "visible", "kind", "panel"}:
                    raise ValueError(f"unknown menu: {item}")
                if not item.get("title") or not item.get("fields") or len(sections) >= 32:
                    raise ValueError("expected up to 32 named, non-empty menus")
                group = dict(item, parent=parent, fields=[])
                sections.append(group)
                extra = [item["visible"]] if "visible" in item else []
                visit(item["fields"], len(sections), conditions+extra)
                continue
            for name in fields:
                order.append(name)
                if parent:
                    sections[parent-1]["fields"].append(name)
                rules = list(visible.get(name, []))
                for rule in conditions:
                    if rule not in rules:
                        rules.append(rule)
                visible[name] = rules
    visit(ui["primary"], 0, [])
    if "sequence" in ui:
        if len(views) != 1 or not views[0] or any(visible[name] != visible[views[0][0]] for name in views[0]):
            raise ValueError("use one sequence view with shared visibility")
    setup = ui.get("setup", {})
    if set(setup) - {"sync", "fields"}:
        raise ValueError("unknown setup option")
    settings = [p["name"] for p in spec["parameters"] if p.get("unit") == "tails"]
    native = [p["name"] for p in spec["parameters"] if p.get("unit") == "sync"]
    if native and "sync" in setup:
        raise ValueError("native sync is already bound")
    settings += native or ([setup["sync"]] if "sync" in setup else [])
    settings += setup.get("fields", [])
    order.extend(settings)
    hidden = meta.get("hidden", [])
    if set(hidden).intersection(settings) or "sections" in ui:
        raise ValueError("hidden setup or duplicate UI structure")
    order.extend(hidden)
    if sorted(order) != sorted(names):
        raise ValueError("UI must cover each active field exactly once: " + str(set(names)^set(order)))
    if ui["version"] == 3 and (len(names)+len(placements)>255 or
            not (placements or any("alternate" in c for c in ui.get("controls", {}).values()))):
        raise ValueError("UI 3 needs references or alternate choices and at most 255 total placements")
    if "placements" in ui:
        raise ValueError("reserved UI key")
    return dict(meta, order=order, visible=visible), dict(ui, sections=sections, setup=settings,
        primary_setup=setup.get("fields", []), placements=placements)


def ui_metadata(spec, ui, names, condition):
    """Compile foreground presentation and service bindings to LMD1 indices."""
    def keys(obj, allowed):
        if not isinstance(obj, dict) or set(obj) - set(allowed):
            raise ValueError(f"unknown UI keys in {obj!r}")
    tree = ui.get("version") in (2, 3)
    keys(ui, ("version", "sections", "controls", "sequence") + (("primary", "setup", "primary_setup", "placements") if tree else ()))
    controls = ui.get("controls", {})
    if set(controls) - set(names):
        raise ValueError("unknown UI control")
    groups, membership, rules = [], {}, bytearray()
    aliases = bytearray()
    for name in ui.get("setup", []):
        membership[name] = 62 if name in ui["primary_setup"] else 63
    for section in ui.get("sections", []):
        if tree:
            title = section["title"]
            flags = section["parent"] | (64 * ("section", "column").index(section.get("kind", "section")))
            if section.get("panel", "menu") == "inline":
                if section["parent"] or any(child["parent"] == len(groups)+1 for child in ui["sections"]):
                    raise ValueError("inline groups must be top-level leaves")
                flags |= 32
            elif section.get("panel", "menu") != "menu":
                raise ValueError("unknown panel presentation")
            if "editor" in section:
                aliases.extend(label(section["editor"], 16))
                flags |= 128
            groups.append(bytes([flags]) + label(title, 16))
            for field in section["fields"]:
                membership[field] = len(groups)
            continue
        keys(section, ("title", "kind", "fields", "repeat"))
        kind = ("section", "column", "advanced").index(section.get("kind", "section"))
        for token in section.get("repeat", [""]):
            title = section["title"].replace("{}", token)
            groups.append(bytes([kind]) + label(title, 16))
            for field in section["fields"]:
                field = field.replace("{}", token)
                if field not in names or field in membership:
                    raise ValueError(f"invalid or repeated section member {field}")
                membership[field] = len(groups)
    seq = ui.get("sequence")
    binding = bytes(20)
    if seq is not None:
        keys(seq, ("pattern", "steps", "free_rate", "hold", "hold_retrig", "length", "playhead"))
        steps = seq["steps"]
        params = spec["parameters"]
        def ref(key):
            return 1+names.index(seq[key]) if key in seq else 0
        roles = [ref(key) for key in ("pattern", "free_rate", "hold", "hold_retrig")]
        length = ref("length")
        refs = [1+names.index(name) for name in steps]
        used = [r for r in roles+[length]+refs if r]
        if not 2 <= len(refs) <= 32 or len(used) != len(set(used)):
            raise ValueError("invalid or duplicate sequence bindings")
        factory = bool(spec.get("metadata", {}).get("sequence_controls"))
        if factory != bool(roles[0]) or (not factory and any(roles)):
            raise ValueError("factory service roles require a factory sequence")
        def limits(name):
            p = params[names.index(name)]
            return p["min"], p["max"], p["step"]
        if factory and (len(steps) != 16 or limits(seq["pattern"]) != (0,4,1)
                        or any(limits(k) != (0,48,1) for k in steps)):
            raise ValueError("invalid factory sequence fields")
        playhead = seq.get("playhead", False)
        if type(playhead) is not bool or (playhead and (not spec["state_bytes"] or
                spec.get("async_wet") or spec.get("split") or spec.get("nam_layer_split"))):
            raise ValueError("playhead requires synchronous per-instance state")
        if length:
            minimum, maximum, stride = limits(seq["length"])
            if minimum < 2 or maximum != len(steps) or stride != 1:
                raise ValueError("invalid sequence length range")
        if factory and not length and not playhead:
            binding = bytes(roles+refs)
        else:
            binding = bytes(roles+[length,len(refs),int(playhead)]+refs)
    elif spec.get("metadata", {}).get("sequence_controls"):
        raise ValueError("supply bindings for the sequence service")
    # Leading type-3 rows insert the original field before a canonical rank.
    def menu(group):
        return 0 if group and groups[group-1][0]&32 else group
    seen = set()
    for name, group, rank in ui.get("placements", []):
        index = names.index(name)
        original = membership.get(name, 0)
        if (original >= 62 or menu(original) == menu(group) or (name,menu(group)) in seen or
                name in spec.get("metadata", {}).get("hidden", []) or
                (seq and index+1 in used) or "service" in controls.get(name, {}) or
                spec["parameters"][index].get("unit") in ("tails","sync","retrig","pedal_hold")):
            raise ValueError(f"invalid repeated control: {name}")
        seen.add((name,menu(group)))
        rules += bytes([index, 3, group, rank, 0, 0, 0, 0])
    fields = bytearray()
    for i, name in enumerate(names):
        ctl = controls.get(name, {})
        keys(ctl, (("alternate",) if ui.get("version")==3 else ()) + ("widget", "editable", "limit", "service") + (("visible",) if tree else ()))
        widget = ("auto","slider","select","semitones").index(ctl.get("widget","auto"))
        p = spec["parameters"][i]
        if widget == 3 and (p["min"],p["max"],p["step"]) != (0,48,1):
            raise ValueError("signed pitch requires the sequence port's 0..48 encoding")
        if widget == 2 and not p.get("choices"):
            raise ValueError("select requires choices")
        if "alternate" in ctl:
            source = names.index(ctl["alternate"])
            choices = p.get("choices", [])
            switch = spec["parameters"][source]
            if (not choices or p.get("unit") or p.get("sync_choices") or source==i or
                    widget==3 or (seq and i+1 in used) or name in spec.get("metadata",{}).get("promote",{}) or
                    (switch["min"],switch["max"],switch["step"])!=(0,1,1) or
                    any(len(c.split("|"))!=2 or not all(c.split("|")) for c in choices)):
                raise ValueError("alternate needs paired choices and a binary selector")
            rules += bytes([i, 4, source+1, 0, 1, 0, 0, 0])
        if "service" in ctl:
            if (ctl["service"] != "freeze_foot" or not spec.get("host_controls") or
                    spec.get("factory_patterns") or spec.get("nam_layer_split") or spec.get("split") or
                    spec.get("async_wet") or any(p.get("unit") in ("sync","retrig","pedal_hold") for p in spec["parameters"]) or
                    (p["min"],p["max"],p["step"]) != (0,2,1) or
                    sum(c.get("service")=="freeze_foot" for c in controls.values())!=1):
                raise ValueError("freeze_foot requires one OFF/LEFT/RIGHT synchronous host control")
            rules += struct.pack("<BBBBHH", i, 2, 0, 0, 0, 0)
        fields.extend((membership.get(name,0), widget))
        for kind, key in enumerate(("editable","limit")):
            if key not in ctl: continue
            rule = ctl[key]
            if key=="limit":
                rule, maximum = rule
                if not p["min"] <= maximum <= p["max"] or (maximum-p["min"]) % p["step"]:
                    raise ValueError("invalid conditional maximum")
            else:
                maximum = 0
            if rule is False and key=="editable":
                ref, mask, match = 0, 0, 0
            else:
                ref, mask, match = condition(rule)
                if not ref: raise ValueError("missing control condition")
            rules += struct.pack("<BBBBHH", i, kind, ref, mask, match, maximum)
    if len(groups)>32 or len(rules)//8>255:
        raise ValueError("too many UI sections or rules")
    extended_seq = seq is not None and not (factory and not length and not playhead)
    data = bytes([len(groups) | (64 if tree else 0) | (128 if extended_seq else 0),len(rules)//8]) + binding + fields + b"".join(groups) + rules + aliases
    return data + struct.pack("<H",len(data)+2)


def module_metadata(spec, ui=None):
    dma = spec.get("min_dma_frames", 8)
    has_dma = "min_dma_frames" in spec
    fft = spec.get("real_fft2048", False)
    if type(fft) is not bool or (fft and (spec.get("abi_minor") != 4 or
            not spec.get("async_wet") or spec["state_bytes"] < 4*2050)):
        raise ValueError("real_fft2048 requires ABI 1.4 async wet and a 2050-word state prefix")
    split_fft = spec.get("split_fft256", False)
    split = spec.get("split", {})
    if type(split_fft) is not bool or (split_fft and (
            spec.get("abi_minor") != 4 or split.get("resource") != "LIR1" or
            split.get("block_frames") != 128 or "mode_control" in split)):
        raise ValueError("split_fft256 requires ABI 1.4 SPL1 with 128-frame blocks")
    fft = fft or split_fft
    retain = spec.get("retain_bypass_state", False)
    if type(retain) is not bool or (retain and (spec.get("abi_minor") != 4 or
            spec.get("async_wet") or spec.get("split") or spec.get("nam_layer_split") or
            spec["state_bytes"] < 16)):
        raise ValueError("retain_bypass_state requires synchronous ABI 1.4 with at least 16 state bytes")
    raw_input = spec.get("raw_input", False)
    if type(raw_input) is not bool:
        raise ValueError("raw_input must be boolean")
    if raw_input and (spec.get("abi_minor") != 4 or spec.get("sample_rate", 48000) != 48000 or
                      spec.get("async_wet") or spec.get("nam_layer_split")):
        raise ValueError("raw_input requires a CPU0 or SPL1 head at 48 kHz and ABI 1.4")
    midi_in, midi_out = spec.get("midi_in"), spec.get("midi_out", False)
    midi_tail = spec.get("midi_split_tail", False)
    midi = midi_in is not None or midi_out
    if type(midi_out) is not bool or (midi_in is not None and not isinstance(midi_in, dict)) or (
        midi and (spec.get("abi_minor") != 4 or spec.get("nam_layer_split"))):
        raise ValueError("MIDI I/O requires packed ABI 1.4 and a supported port")
    if type(midi_tail) is not bool or (midi_tail and (not midi or not spec.get("split") or "mode_control" in spec["split"])):
        raise ValueError("MIDI split tail requires SPL1 and MIDI I/O")
    voice = spec.get("midi_voice", False)
    if type(voice) is not bool or (voice and (not midi_out or spec.get("split") or spec.get("async_wet"))):
        raise ValueError("managed MIDI voice requires synchronous MIDI output")
    midi_fields = b""
    if midi:
        rx = midi_in or {}
        sources = ("usb", "ble", "system", "llfx")
        types = ("note", "poly_pressure", "cc", "pc", "channel_pressure", "bend", "common", "realtime", "sysex")
        def mask(values, names):
            return sum(1 << names.index(value) for value in set(values))
        flags = int(midi_in is not None) | (int(midi_out) << 1) | (int(midi_tail) << 2) | (int(voice) << 3)
        channels, bus = rx.get("channels", 65535), rx.get("bus", 0)
        if not 0 <= channels <= 65535 or not 0 <= bus <= 15:
            raise ValueError("invalid MIDI channel mask or bus")
        midi_fields = struct.pack("<BBBHH", flags, mask(rx.get("sources", ["usb", "ble"]), sources),
                                  bus, channels, mask(rx.get("types", types), types))
    ports = spec.get("aux_audio", {})
    limit = spec.get("max_instances", 0)
    if type(limit) is not int or not (int("max_instances" in spec) <= limit <= 255):
        raise ValueError("max_instances must be 1..255")
    if not isinstance(ports, dict) or set(ports) - {"send","return"}:
        raise ValueError("invalid auxiliary audio ports")
    if ports and (spec.get("abi_minor") != 4 or spec.get("sample_rate",48000) != 48000 or
                  (spec.get("split") and "mode_control" not in spec["split"]) or
                  any(spec.get(k) for k in ("async_wet","nam_layer_split","sync_tail_ms"))):
        raise ValueError("AUX requires synchronous stereo PCM24 at 48 kHz")
    aux = bytearray([limit])
    names = [p["name"] for p in spec["parameters"]]
    for key in ("send","return"):
        rule = ports.get(key, False)
        field, mask = 0, int(rule is True)
        if isinstance(rule,list) and len(rule)==2:
            field = 1+names.index(rule[0])
            values = rule[1]
            if not values or any(type(v) is not int or not 0 <= v < 16 for v in values):
                raise ValueError("invalid AUX selector")
            mask = sum(1<<v for v in set(values))
        elif type(rule) is not bool:
            raise ValueError("invalid AUX request")
        aux += struct.pack("<BH",field,mask)
    extended = bool(limit or ports)
    meta = spec.get("metadata")
    if meta is None:
        if not raw_input and not midi and not extended and not retain and not has_dma and not fft and ui is None:
            return b""
        meta = {}
    params = spec["parameters"]
    names = [p["name"] for p in params]
    meta, ui = presentation(spec, ui, names, meta)
    order = meta.get("order", names)
    if spec["abi_minor"] != 4 or len(set(names)) != len(names) or sorted(names) != sorted(order):
        raise ValueError("metadata requires packed controls and a unique display order")

    def condition(rule):
        if not rule:
            return 0, 0, 0
        field, match = rule
        source = params[names.index(field)]
        values = match if isinstance(match, list) else [match]
        if not values or any(type(n) is not int or not source["min"] <= n <= source["max"]
                             or (n-source["min"]) % source["step"] for n in values):
            raise ValueError(f"unselectable condition value for {field}")
        if isinstance(match, list):
            if not all(isinstance(n, int) and 0 <= n < 16 for n in match):
                raise ValueError("conditional value masks support values 0..15")
            return 1+names.index(field), 1, sum(1 << n for n in set(match))
        return 1+names.index(field), 0, match

    for key in ("visible", "hidden", "promote"):
        if set(meta.get(key, ())) - set(names): raise ValueError("unknown " + key + " field")
    peak = meta.get("input_peak")
    field, kind, value = condition(peak.get("except") if peak is not None else None)
    if kind or (peak is not None and (not spec.get("host_controls") or spec.get("async_wet") or
                                     spec.get("split") or spec.get("factory_patterns"))):
        raise ValueError("input peak requires synchronous host controls and an optional single skip value")
    layouts = meta.get("legacy", [])
    sequence_controls = meta.get("sequence_controls", False)
    if sequence_controls and not spec.get("factory_patterns"):
        raise ValueError("sequence controls require a sequence port")
    result = bytearray(struct.pack("<4sBBHBB", b"LMD1", int(peak is not None), field, value, len(layouts), int(sequence_controls) | (int(raw_input) << 1) | (int(bool(midi)) << 2) | (int(extended)<<3) | (int(retain)<<5)))
    if fft: result[9] |= 128
    stable = meta.get("stable", {})
    if stable and set(stable) != set(names):
        raise ValueError("give every control a stable bit offset and width")
    bits = set()
    wide = snapshot_size(spec) == 32
    limit = 8 * snapshot_size(spec)
    for p in params:
        name = p["name"]
        offset, width = stable.get(name, (0, 0))
        if stable and (not 1 <= width <= 16 or p["max"]+int(not wide) >= 1 << width or not 0 <= offset <= limit-width
                       or bits.intersection(range(offset, offset+width))):
            raise ValueError("invalid or overlapping stable snapshot field")
        bits.update(range(offset, offset+width))
        rules = meta.get("visible", {}).get(name, [])
        if len(rules) > 2:
            raise ValueError("each control supports up to two visibility conditions")
        a, amask, avalue = condition(rules[0] if rules else None)
        b, bmask, bvalue = condition(rules[1] if len(rules)>1 else None)
        promoted = meta.get("promote", {}).get(name, 0)
        if promoted and (not p.get("choices") or not p["min"] < promoted <= p["max"]
                         or (promoted-p["min"]) % p["step"]):
            raise ValueError("promoted value must be a selectable choice after minimum")
        result += struct.pack("<4B2H4BH", offset, width, order.index(name), a, avalue, promoted,
                              name in meta.get("hidden", []), amask, b, bmask, bvalue)
    if wide:
        since = meta.get("stable_since", {})
        schema = meta.get("stable_schema", 1 if stable else 0)
        if (type(schema) is not int or not int(bool(stable)) <= schema <= 255 or
                (not stable and (schema or since)) or not set(since) <= set(stable) or
                any(type(v) is not int or not 1 <= v <= schema for v in since.values())):
            raise ValueError("invalid stable schema revision or introduction revision")
        result += bytes([schema, *(since.get(name,1 if stable else 0) for name in names)])
    result += midi_fields
    if extended: result += aux
    if has_dma:
        sizes = (8, 16, 32, 64, 128)
        def size(value):
            if type(value) is not int or value not in sizes:
                raise ValueError("min_dma_frames must be 8, 16, 32, 64 or 128")
            return value
        rules = []
        if isinstance(dma, dict):
            if set(dma) - {"default", "rules"} or not isinstance(dma.get("rules"), list) or not 1 <= len(dma["rules"]) <= 16:
                raise ValueError("invalid min_dma_frames rules")
            rules = dma["rules"]
            dma = dma.get("default", 8)
        result[9] |= 64
        result += bytes([size(dma), len(rules)])
        for rule in rules:
            if not isinstance(rule, dict) or set(rule) != {"frames", "when"}:
                raise ValueError("expected frames and when in each DMA rule")
            ref, mask, value = condition(rule["when"])
            cab = spec.get("split", {})
            if not ref or ref-1 in (cab.get("resource_control"), cab.get("enable_control")):
                raise ValueError("DMA conditions require a user-controlled parameter")
            if spec.get("nam_layer_split") and sum(
                    p.get("bits",max(1,p["max"].bit_length())) for p in params[:ref])>24:
                raise ValueError("NAM DMA conditions require a control in the copied three-byte port")
            result += struct.pack("<BBBH",size(rule["frames"]),ref,mask,value)
    for old in layouts:
        tag = old.get("tag", "P")
        count = old["count"]
        if tag not in ("P", "N", "W", "X") or not 1 <= count <= (255 if tag=="X" else 128):
            raise ValueError("invalid source layout")
        result += struct.pack("<cBI", tag.encode(), count, int(old["schema"], 0))
        for name in names:
            offset, width = old["fields"].get(name, (0, 0))
            if not 0 <= width <= 16 or not 0 <= offset <= ({"W":192,"X":256}.get(tag,128))-width:
                raise ValueError("invalid legacy snapshot field")
            result += bytes((offset, width))
    if ui is not None:
        result[9] |= 16
        result += ui_metadata(spec, ui, names, condition)
    return result + struct.pack("<H",len(result)+2)


def display_table(spec, low, high, step):
    unit, curve, points = spec["unit"], spec["curve"], spec["points"]
    if unit not in ("Hz", "ms") or not 1 <= (high-low)//step < 255:
        raise ValueError("invalid physical control display")
    values = []
    if spec.get("sync_at_min"):
        if unit != "Hz" or high-low <= step:
            raise ValueError("the Sync detent needs a free rate range")
        values.append(0)
        low += step
    for value in range(low, high+1, step):
        x = (value-low)/(high-low)
        a, b = points[:2]
        if curve == "linear": y = a + (b-a)*x
        elif curve == "quadratic": y = a + (b-a)*x*x
        elif curve == "switch": y = a if x < .5 else b
        elif curve == "exponential": y = a*(b/a)**x
        elif curve == "piecewise_exponential":
            middle, end = points[2:]
            if not (low < b < high and a > 0 and middle > 0 and end > 0):
                raise ValueError("invalid exponential ranges")
            y = (a*(middle/a)**((value-low)/(b-low)) if value <= b else
                 middle*(end/middle)**((value-b)/(high-b)))
        elif curve == "polynomial": y = a + b*x + points[2]*x*x
        elif curve == "piecewise_quadratic_linear":
            middle, end = points[2:]
            if not low < b < high:
                raise ValueError("invalid quadratic/linear breakpoint")
            y = (a+(middle-a)*((value-low)/(b-low))**2 if value <= b else
                 middle+(end-middle)*(value-b)/(high-b))
        elif curve == "piecewise":
            middle, end = points[2:]
            y = a+(middle-a)*(value-low)/(b-low) if value <= b else middle+(end-middle)*(value-b)/(high-b)
        else: raise ValueError("unknown control display curve")
        values.append(round(y * (100 if unit == "Hz" else 1)))
    return (9 if unit == "Hz" else 10), struct.pack("<" + "H"*len(values), *values)


def physical_labels(display, low, high, step):
    unit, table = display_table(display, low, high, step)
    values = (value for value, in struct.iter_unpack("<H", table))
    if unit == 9:
        return [f"{v//100}.{v%100:02d} Hz" for v in values]
    return [f"{v} ms" for v in values]


def native_text(elf, symbol="llfx_process"):
    if elf[:7] != b"\x7fELF\x01\x01\x01" or struct.unpack_from("<HH", elf, 16) != (1, 0xf1):
        raise ValueError("expected a pi32v2 relocatable object")
    shoff, = struct.unpack_from("<I", elf, 32)
    stride, count, _ = struct.unpack_from("<HHH", elf, 46)
    sections = [struct.unpack_from("<10I", elf, shoff + i*stride) for i in range(count)]
    allocated = [i for i, s in enumerate(sections) if s[2] & 2 and s[5]]
    if len(allocated) != 1 or any(s[1] in (4, 9) and s[5] for s in sections):
        raise ValueError("ABI 1 requires one code section, no imports, data sections or relocations")
    index, = allocated
    code = sections[index]
    if code[1] != 1 or code[2] != 6 or code[8] > 16:
        raise ValueError("unsupported text flags or alignment")
    symbols, = [s for s in sections if s[1] == 2]
    strings = sections[symbols[6]][4]
    for at in range(symbols[4], symbols[4] + symbols[5], symbols[9]):
        name, entry, size, info, _, section = struct.unpack_from("<IIIBBH", elf, at)
        if elf.startswith(symbol.encode("ascii") + b"\0", strings + name) and section == index and info == 0x12:
            if entry % 2 or not size or entry + size > code[5]:
                raise ValueError("invalid process symbol")
            return elf[code[4]:code[4]+code[5]], entry
    raise ValueError(f"missing public {symbol} entry")


def micro_bank(spec):
    rows = spec.get("micro_presets", [])
    if not isinstance(rows, list) or len(rows) > 32:
        raise ValueError("expected up to 32 micro presets")
    if not rows:
        return b""
    params = spec["parameters"]
    minor = spec.get("abi_minor", 1)
    size = snapshot_size(spec)
    bank = bytearray(struct.pack("<4s4B", b"MPR1", 1, len(rows), size, len(params)))
    names = set()
    for row in rows:
        name = label(row["name"], 16)
        values = row["values"]
        if name in names or not isinstance(values, list) or len(values) != len(params):
            raise ValueError("duplicate name or incorrect micro preset parameter count")
        names.add(name)
        packed = bit = 0
        for param, value in zip(params, values):
            if (type(value) is not int or not param["min"] <= value <= param["max"]
                    or (value-param["min"]) % param["step"]):
                raise ValueError(f"invalid micro preset value for {param['name']}")
            packed |= value << bit
            bit += (param.get("bits", max(1, param["max"].bit_length())) if minor == 4
                    else 8 if minor == 1 else 16)
        bank.extend(name + packed.to_bytes(size, "little"))
    return bank + struct.pack("<H", len(bank)+2)


def foot_controls(spec):
    """Append the standard pair without renumbering the module's controls."""
    if spec["foot_midi"] is not True or spec.get("abi_minor") != 4:
        raise ValueError("foot_midi requires packed ABI 1.4")
    controls = [dict(name="FOOT SOURCE", min=0, max=3, default=0, step=1,
                     choices=["LOCAL", "MIDI", "BOTH", "OFF"]),
                dict(name="FOOT CC", min=0, max=127, default=0, step=1)]
    spec["parameters"].extend(controls)
    for row in spec.get("micro_presets", []):
        row["values"].extend([0, 0])
    meta = spec.get("metadata", {})
    stable = meta.get("stable")
    if stable:
        offset = max(start + width for start, width in stable.values())
        wide = snapshot_size(spec) == 32
        if wide:
            meta["stable_schema"] = meta.get("stable_schema", 1) + 1
        for control in controls:
            width = (control["max"] + int(not wide)).bit_length()
            stable[control["name"]] = [offset, width]
            offset += width
            if wide:
                meta.setdefault("stable_since", {})[control["name"]] = meta["stable_schema"]
    return controls


def build(module, source, output, defines, version):
    spec = json.loads(module.read_text())
    # The host owns spillover. Keep its saved bit and all later offsets
    # stable by materialising a host descriptor at the original coordinate.
    if "host_tails" in spec:
        option = spec["host_tails"]
        if type(option["default"]) is not bool or not 0 <= option["index"] <= len(spec["parameters"]):
            raise ValueError("invalid instance tails setting")
        spec["parameters"].insert(option["index"], dict(name="TAILS", unit="tails",
            min=0, max=1, step=1, default=int(option["default"]), bits=option.get("bits", 1)))
    foot = foot_controls(spec) if "foot_midi" in spec else []
    category = category_tag(spec["category"]) if "category" in spec else None
    rate = spec.get("sample_rate", 48000)
    if rate not in (48000, 96000):
        raise ValueError("unsupported LLFX build rate")
    tc = Path(os.environ.get("JIELI_TOOLCHAIN", Path.home() / ".jieli/toolchain"))
    shared_tables = spec.get("shared_tables", False)
    if type(shared_tables) is not bool or (shared_tables and spec.get("abi_minor") != 4):
        raise ValueError("shared_tables requires packed ABI 1.4")
    optimize = spec.get("optimize", "size")
    if optimize not in ("size", "speed"):
        raise ValueError("optimize must be size or speed")
    no_jump_tables = spec.get("no_jump_tables", False)
    if type(no_jump_tables) is not bool:
        raise ValueError("no_jump_tables must be boolean")
    snapshot = snapshot_size(spec)
    if snapshot != 16:
        defines = [*defines, f"LLFX_SNAPSHOT_BYTES={snapshot}"]
    headroom = spec.get("audio_headroom", False)
    if type(headroom) is not bool:
        raise ValueError("audio_headroom must be boolean")
    if headroom:
        defines = [*defines, "LLFX_HEADROOM=1"]
    host = spec.get("host_controls", False)
    if not isinstance(host, bool):
        raise ValueError("host_controls must be boolean")
    native_units = {"sync": 18, "retrig": 1, "pedal_hold": 1}
    native = [p for p in spec["parameters"] if p.get("unit") in native_units]
    if len(set(p["unit"] for p in native)) != len(native):
        raise ValueError("duplicate native control")
    for p in native:
        if (spec.get("abi_minor", 1) < 2 or p["min"] != int(bool(spec.get("factory_patterns")) and p["unit"]=="sync") or (p["max"] != native_units[p["unit"]] and not (p["unit"]=="retrig" and p["max"]==2))
                or p["step"] != 1 or "choices" in p):
            raise ValueError("invalid native control descriptor")
    if native:
        host = True
        defines = [*defines, "LLFX_NATIVE_CLOCK=1"]
    if host:
        defines = [*defines, "LLFX_HOST_CONTROLS=1"]
    patterns = spec.get("factory_patterns")
    sequence_profile = spec.get("sequence_profile", 4)
    if sequence_profile not in (4, 6) or ("sequence_profile" in spec and patterns is None):
        raise ValueError("invalid sequence port profile")
    if patterns is not None and (not native or spec.get("abi_minor") != 4 or
            spec.get("async_wet") or spec.get("split") or spec.get("sync_tail_ms") or
            len(patterns) != 4 or any(len(row) != 16 or any(not -24 <= x <= 24 for x in row) for row in patterns)):
        raise ValueError("invalid synchronous pitch sequence profile")
    wet = spec.get("async_wet")
    if wet is not None:
        if (spec.get("abi_minor") not in (2, 4) or wet["block_frames"] not in (32, 64, 128) or
                wet["return_blocks"] != 2 or not 1 <= wet["tail_quiet_ms"] <= 65535):
            raise ValueError("unsupported wet block, return latency or silence window")
        defines = [*defines, f"LLFX_WET_FRAMES={wet['block_frames']}"]
    minor = spec.get("abi_minor", 1)
    split = spec.get("split")
    if spec.get("nam_layer_split") and (minor!=4 or rate!=48000 or host or wet or split or
            patterns or spec.get("sync_tail_ms") or spec["latency_frames"]!=8):
        raise ValueError("NAM Layer Split requires packed controls and an 8-frame return")
    if minor not in (1, 2, 3, 4) or (minor == 3 and split is None) or (split is not None and minor < 3):
        raise ValueError("ABI 1.3 requires the split execution descriptor")
    if split is not None and not isinstance(split, dict):
        raise ValueError("split must be a descriptor object")
    if split is not None and (wet or rate != 48000 or spec["latency_frames"] != 0):
        raise ValueError("Split processing requires synchronous 48 kHz head with zero latency")

    dynamic = spec.get("dynamic_latency", False)
    if type(dynamic) is not bool or (dynamic and (
            minor != 4 or wet is not None or split is not None or spec.get("nam_layer_split")
            or rate != 48000)):
        raise ValueError("dynamic_latency requires synchronous CPU0 ABI 1.4 at 48 kHz")
    if any(d.split("=")[0] == "LLFX_DYNAMIC_LATENCY" for d in defines):
        raise ValueError("set dynamic_latency in the module manifest")
    defines = [*defines, f"LLFX_DYNAMIC_LATENCY={int(dynamic)}"]

    def compile_entry(path, symbol):
        with tempfile.TemporaryDirectory() as tmp:
            obj = Path(tmp) / "module.o"
            subprocess.run([tc / "pi32v2/bin/clang", "-target", "pi32v2", "-mcpu=r3", "-mfprev1",
                            ("-O3" if optimize == "speed" else "-Os"), "-ffreestanding", "-fno-builtin", "-Wall", "-Werror",
                            *(["-fno-jump-tables"] if no_jump_tables else []),
                            *(["-include", "llfx.h"] if dynamic else []),
                            "-I", Path(__file__).parent, *["-D" + d for d in defines],
                            f"-DLLFX_SAMPLE_RATE={rate}", "-c", path, "-o", obj], check=True)
            return native_text(obj.read_bytes(), symbol)

    code, entry = compile_entry(source, "llfx_head" if split is not None else "llfx_process")
    if dynamic:
        # Entry-relative code stays aligned. Old loaders jump over the
        # descriptor and ignore r0, as for any other synchronous entry.
        tag = b"LLFX-LATENCY-R0\x01"
        assert len(tag) == 16
        code, entry = tag + code, entry + len(tag)
    extension = constants = b""
    if split is not None:
        params_spec = spec["parameters"]
        exchange = "mode_control" in split
        if (not all(type(split.get(k)) is int for k in ("block_frames", "return_blocks", "phases", "state_bytes"))
                or split["block_frames"] not in (32, 64, 128) or not 2 <= split["return_blocks"] <= 8
                or not 1 <= split["phases"] <= 8 or not 0 < split["state_bytes"] <= 0x3e000):
            raise ValueError("invalid split worker configuration")
        if exchange:
            enable = split["mode_control"]
            send, result = split.get("send_bytes", 0), split.get("result_bytes")
            pcm = split.get("capture_audio", True)
            if (minor != 4 or type(enable) is not int or not 0 <= enable < len(params_spec)
                    or type(pcm) is not bool or type(send) is not int or type(result) is not int
                    or not 0 <= send <= 2032 or not 16 <= result <= 4080 or (send | result) & 15
                    or set(split) - {"mode_control", "send_bytes", "result_bytes", "capture_audio",
                                     "block_frames", "return_blocks", "phases", "state_bytes", "tail", "constants"}):
                raise ValueError("invalid SPL2 message or mode")
            mode = params_spec[enable]
            size = ((split["state_bytes"]+15) & ~15) + 2*(send + 8*split["block_frames"]*pcm)
            size += (1+split["return_blocks"])*result
            if (mode["min"] or mode["step"] != 1 or not 1 <= mode["max"] <= 255 or size > 0x3e000):
                raise ValueError("invalid SPL2 mode range or worker allocation")
            resource, kind = send//16 | (0 if pcm else 128), result//16
        else:
            resource, enable, kind = split["resource_control"], split["enable_control"], 1
            if (split["resource"] != "LIR1" or resource == enable
                    or not all(0 <= i < len(params_spec) for i in (resource, enable))
                    or [params_spec[enable][k] for k in ("min", "max", "default", "step")] != [0, 1, 0, 1]
                    or params_spec[resource]["max"] > 31 or split["state_bytes"] + spec["state_bytes"] > 0x3e000):
                raise ValueError("invalid SPL1 resource, worker configuration or state limit")
        tail_code, tail_entry = compile_entry(module.parent / split["tail"], "llfx_tail")
        code += bytes(-len(code) % 16)  # preserve the second object's section alignment
        tail_entry += len(code)
        code += tail_code
        code += bytes(-len(code) % 4)  # keep the following constants four-byte aligned
        if "constants" in split:
            constants = (module.parent / split["constants"]).read_bytes()
        if len(code) > 65534 or len(constants) > 65534 or len(constants) % 4:
            raise ValueError("invalid SPL1 text or constant length")
        extension = struct.pack("<4sIHH4B", b"SPL2" if exchange else b"SPL1", split["state_bytes"], len(constants),
                                tail_entry, resource, enable, split["phases"], kind)
    sync_tail = spec.get("sync_tail_ms", 0)
    tails = [p for p in spec["parameters"] if p.get("unit") == "tails"]
    if sync_tail and (wet or split or not 1 <= sync_tail <= 65535 or not tails):
        raise ValueError("invalid synchronous tail window")
    if tails and (minor < 2 or not (wet or sync_tail) or tails != [p for p in spec["parameters"] if p not in native and p not in foot and p.get("unit")!="duck"][-1:] or
                  [tails[0][k] for k in ("min", "max", "step")] != [0, 1, 1]):
        raise ValueError("Tails must be the final on/off control on a tail-capable effect")
    params = bytearray()
    labels = bytearray()
    table_offsets = {}

    def table_offset(table, stride):
        key = (stride, table)
        if shared_tables and key in table_offsets:
            return table_offsets[key]
        offset = len(labels) + 1
        table_offsets[key] = offset
        labels.extend(table)
        return offset

    bit = 0
    descriptor_size = 24 if minor == 4 else 16
    levels = [p for p in spec["parameters"] if p.get("unit") in ("dry_db", "wet_db")]
    if levels and (minor < 2 or sorted(p["unit"] for p in levels) != ["dry_db", "wet_db"] or
                   any((p["min"], p["max"], p["step"]) != (0, 67, 1) for p in levels)):
        raise ValueError("Dry and Wet require a pair of 0..67 gain controls")
    duck = [p for p in spec["parameters"] if p.get("unit") == "duck"]
    if duck and (len(duck) != 1 or minor != 4 or not wet or not levels or "choices" in duck[0] or
                 [duck[0][k] for k in ("min", "max", "default", "step")] != [0, 100, 0, 1]):
        raise ValueError("Duck requires ABI 1.4 async wet, Dry/Wet and a 0..100 control")
    for param in spec["parameters"]:
        lo, hi, initial, step = [param[k] for k in ("min", "max", "default", "step")]
        if not (0 <= lo <= initial <= hi <= (65535 if minor >= 2 else 255) and 0 < step <= 255
                and (hi-lo) % step == 0 and (initial-lo) % step == 0):
            raise ValueError("invalid parameter range")
        if param.get("unit") == "pitch_st" and (minor < 2 or (lo, hi, step) != (0, 100, 1)):
            raise ValueError("Continuous pitch requires 0..100 in steps of one")
        synced = param.get("sync_choices")
        if synced is not None and (minor != 4 or param.get("unit") or not param.get("choices")
                                   or not any(p["unit"] == "sync" for p in native)):
            raise ValueError("sync_choices requires packed choices and native Sync")
        display = param.get("display")
        if display and (minor != 4 or not host or param.get("choices") or param.get("unit") or
                        (display.get("sync_at_min") and not native)):
            raise ValueError("physical display requires packed host controls and a native Sync detent")
        if minor == 4:
            width = param.get("bits", max(1, hi.bit_length()))
            if not 1 <= width <= 16 or hi >= 1 << width or bit + width > 8 * snapshot:
                raise ValueError("control does not fit ABI 1.4 parameter snapshot")
            choices = param.get("choices")
            if display and not native:
                # The compact physical table units require native profile 3.
                # Profile 2 carries the same readouts as ordinary labels.
                choices = physical_labels(display, lo, hi, step)
            offset = 0
            if choices is not None:
                if not isinstance(choices, list) or len(choices) != 1 + (hi-lo)//step or len(choices)>255:
                    raise ValueError("choice count must match the control steps and fit one byte")
                if synced is not None:
                    if (not isinstance(synced, list) or len(synced) != len(choices)
                            or any(not isinstance(ms, str) or not re.fullmatch(r"[0-9]+(?:\.[0-9]+)?", ms) for ms in choices)
                            or any(not isinstance(note, str) or not re.fullmatch(r"(?:1/[0-9]+[TD]?|GRID/[0-9]+)", note) for note in synced)):
                        raise ValueError("expected milliseconds and a matching bank of Sync labels")
                    # Preserve the original records, including spacing. User micro
                    # presets fingerprint every byte of the choice table.
                    choices = [(ms[1:] if ms.startswith("0.") else ms)
                               + ("ms " if note.startswith("GRID/") else " ") + note
                               for ms, note in zip(choices, synced)]
                offset = table_offset(b"".join(label(choice, 12) for choice in choices), 12)
            unit = {"": 0, "ms": 1, "dry_db": 2, "wet_db": 3, "tails": 4, "pitch_st": 5, "sync": 6, "retrig": 7, "pedal_hold": 8, "duck": 11}[param.get("unit", "")]
            if display and native:
                unit, table = display_table(display, lo, hi, step)
                offset = table_offset(bytes(table), 2)
            params.extend(label(param.get("lcd_name", param["name"]), 12) + struct.pack("<3H4BH", lo, hi, initial, step, unit, bit, width, offset))
            bit += width
        elif minor >= 2:
            unit = {"": 0, "ms": 1, "dry_db": 2, "wet_db": 3, "tails": 4, "pitch_st": 5, "sync": 6, "retrig": 7, "pedal_hold": 8}[param.get("unit", "")]
            params.extend(label(param["name"], 8) + struct.pack("<3H2B", lo, hi, initial, step, unit))
        else:
            params.extend(label(param["name"], 12) + bytes((lo, hi, initial, step)))
    ui_path = module.with_suffix(".ui.json")
    ui = json.loads(ui_path.read_text()) if ui_path.exists() else None
    if foot:
        if not ui or ui.get("version") not in (2, 3) or not (host or patterns):
            raise ValueError("foot_midi requires host controls and a UI 2 SETUP")
        ui.setdefault("setup", {}).setdefault("fields", []).extend(p["name"] for p in foot)
    metadata = module_metadata(spec, ui)
    labels += metadata
    control_header = struct.pack("<I", len(labels)) if minor == 4 else b""
    controls = control_header + params + labels
    if minor == 4:
        controls += bytes(-len(controls) % 16)  # retain the native object alignment
    if patterns is not None:
        constants = b"".join(struct.pack("16b", *row) for row in patterns)
    bank = micro_bank(spec)
    total = len(bank) + 64 + len(controls) + len(extension) + len(code) + len(constants) + 4
    ident = int(spec["id"], 0)
    version = spec["version"] if version is None else version
    if (total > 65534 or len(spec["parameters"]) > (255 if snapshot==32 else 128 if minor==4 else 8) or not ident or not version or
            not 0 <= spec["state_bytes"] <= (0x3e000 if minor >= 2 else 4800) or not code or len(code) % 2):
        raise ValueError("module exceeds ABI limits or has invalid identity")
    display = label(spec.get("lcd_name", spec["name"]), 20)
    if category:
        name_end = display.index(0) + 1
        display = display[:name_end] + label(category, 20-name_end)
    header = struct.pack("<4s4B4I4H4B2H20s4x", b"LLFX", (2 if bank else 1) | (128 if metadata else 0) | (64 if snapshot==32 else 0), 1, minor, 1,
                         total, ident, version, rate, 16, spec["state_bytes"] & 65535, len(code), entry,
                         len(params)//descriptor_size, (7 if spec.get("nam_post_eq") else 5) if spec.get("nam_layer_split") else sequence_profile if patterns is not None else 3 if native else 2 if host else 1, (129 if headroom else 1), 0, spec["latency_frames"], spec["state_bytes"] >> 16, display)
    if wet is not None:
        header = bytearray(header)
        header[35] = 1
        struct.pack_into("<BBH", header, 60, wet["block_frames"], wet["return_blocks"], wet["tail_quiet_ms"])
    if split is not None:
        header = bytearray(header)
        header[35] = 3 if exchange else 2
        struct.pack_into("<BBH", header, 60, split["block_frames"], split["return_blocks"], len(extension))
    if sync_tail:
        header = bytearray(header)
        struct.pack_into("<H", header, 62, sync_tail)
    payload = header + controls + extension + code + constants + bank
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(payload + struct.pack("<I", zlib.crc32(payload)))


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("metadata", type=Path)
    cli.add_argument("source", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("-D", action="append", default=[], dest="defines", metavar="NAME=VALUE")
    cli.add_argument("--version", type=int)
    a = cli.parse_args()
    build(a.metadata, a.source, a.output, a.defines, a.version)
