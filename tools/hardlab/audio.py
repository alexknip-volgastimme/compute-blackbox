# SPDX-License-Identifier: GPL-3.0-only
"""Isolated Windows WASAPI I/O. Capture never feeds playback."""
import json
import sys
import wave
from pathlib import Path

import numpy as np
import sounddevice as sd


def endpoint(side):
    matches = [i for i, d in enumerate(sd.query_devices())
               if "COMPUTE" in d["name"].upper() and d["max_" + side + "_channels"] >= 2
               and sd.query_hostapis(d["hostapi"])["name"] == "Windows WASAPI"]
    if len(matches) != 1:
        raise ValueError(f"Expected one COMPUTE {side} endpoint")
    return matches[0]


def run(cfg):
    rate = cfg["rate"]
    mode = cfg["mode"]
    source = cfg.get("di")
    if source:
        with wave.open(str(Path(source)), "rb") as w:
            if w.getsampwidth() != 2 or w.getframerate() != rate or w.getnchannels() not in (1, 2):
                raise ValueError("Expected matched-rate mono/stereo PCM16")
            tone = np.frombuffer(w.readframes(rate * 65), dtype="<i2").reshape(-1, w.getnchannels())
            if not len(tone) or np.max(np.abs(tone.astype(np.int32))) > 4096:
                raise ValueError("Empty or excessive DI level")
    else:
        tone = np.rint(128*np.sin(np.arange(rate)*2*np.pi*500/rate)).astype(np.int16)[:, None]
    position = 0
    captured = []
    glitches = []

    def play(data, frames, time, status):
        nonlocal position
        if status:
            glitches.append(str(status))
        while frames:
            n = min(len(tone) - position, frames)
            data[:n] = tone[position:position+n]
            data = data[n:]
            position = (position+n) % len(tone)
            frames -= n

    def record(data, frames, time, status):
        if status:
            glitches.append(str(status))
        if len(captured) < 65536:
            captured.append(data.copy())

    cfg_stream = dict(channels=2, samplerate=rate, dtype="int16",
                      extra_settings=sd.WasapiSettings(exclusive=True))
    streams = []
    try:
        # Windows may expose independent endpoint formats and packet sizes.
        for side, kind, callback in [("output", sd.OutputStream, play), ("input", sd.InputStream, record)]:
            if (mode == "capture" and side == "output") or (mode == "playback" and side == "input"):
                continue
            stream = kind(device=endpoint(side), callback=callback, **cfg_stream)
            streams.append(stream)
            stream.start()
        print("ready", flush=True)
        sys.stdin.readline()
        if not all(s.active for s in streams):
            raise RuntimeError("Host stream stopped")
    finally:
        for stream in reversed(streams):
            stream.close()
    info = dict(hostXruns=len(glitches), examples=glitches[:3])
    if captured:
        samples = np.concatenate(captured)
        info["frames"] = len(samples)
        sig = samples[-rate:, 0].astype(float)
        info["peak"] = float(np.max(np.abs(sig)))
        info["tone500"] = float(2*abs(np.mean(sig*np.exp(-2j*np.pi*500*np.arange(len(sig))/rate))))
        if cfg.get("save"):
            with wave.open(cfg["save"], "wb") as w:
                w.setparams((2, 2, rate, 0, "NONE", ""))
                w.writeframes(samples.tobytes())
    print(json.dumps(info))


if __name__ == "__main__":
    run(json.loads(sys.argv[1]))
