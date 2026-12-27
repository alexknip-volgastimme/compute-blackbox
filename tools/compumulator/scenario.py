"""Translate panel gestures and MIDI messages into dated physical inputs."""

PINS = {
    "fx": (0, 0),
    "home": (0, 1),
    "up": (0, 2),
    "down": (0, 3),
    "push": (7, 4),
    "mod": (7, 7),
    "amp": (7, 9),
}
LADDER = {"cab": 617, "dly": 706, "rev": 788}


def integer(n, low, high):
    if type(n) != int or not low <= n <= high:
        raise ValueError(f"expected integer in {low}..{high}, got {n!r}")
    return n


def events(items, frames, watches):
    result = []
    enc = 3
    for item in items:
        at = integer(item["frame"], 0, frames - 1)

        def add(**kw):
            result.append({"frame": at, **kw})

        if "button" in item:
            name = item["button"].lower()
            action = item["action"]
            if action not in ("press", "release", "hold"):
                raise ValueError("button action must be press, hold or release")

            def button(down):
                if name in LADDER:
                    add(adc=[9, LADDER[name] if down else 1023])
                else:
                    port, pin = PINS[name]
                    add(gpio=[port, 1 << pin, down])

            button(action != "release")
            if action == "hold":
                at += integer(item["duration"], 1, frames - 1 - at)
                button(False)
        elif "battery_adc" in item:
            add(adc=[8, integer(item["battery_adc"], 0, 1023)])
        elif "master_adc" in item:
            add(adc=[2, integer(item["master_adc"], 0, 1023)])
        elif "encoder" in item:
            clicks = integer(item["encoder"], -1000, 1000)
            sequence = (0, 1, 3, 2)
            for _ in range(4 * abs(clicks)):
                enc = sequence[(sequence.index(enc) + (1 if clicks > 0 else -1)) % 4]
                if at >= frames:
                    raise ValueError("encoder motion extends beyond capture")
                add(encoder_pins=enc)
                at += 192
        elif "scene" in item:
            add(midi=[176, 16, integer(item["scene"], 0, 3)])
        elif "preset" in item:
            add(midi=[192, integer(item["preset"], 0, 39)])
        elif "cc" in item:
            add(midi=[176, integer(item["cc"], 0, 127), integer(item["value"], 0, 127)])
        elif "midi" in item:
            msg = bytes.fromhex(item["midi"])
            if not msg or msg[0] < 128 or (msg[0] == 240 and msg[-1] != 247):
                raise ValueError("expected a complete MIDI message in hex")
            add(midi=list(msg))
        elif "dma_veto" in item:
            add(dma_veto=integer(item["dma_veto"], 1, 255))
        elif "expect" in item:
            for key in item["expect"]:
                if key not in watches:
                    raise ValueError(f"{key} requires matching ELF debug information")
            add(check=item["expect"])
        else:
            raise ValueError(f"unknown event {item}")
    return sorted(result, key=lambda e: e["frame"])
