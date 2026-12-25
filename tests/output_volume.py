"""Check every library drive and amp through its own output knob at DMA8."""
import ctypes as ct
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from llfx_inventory import active_inventory

with tempfile.TemporaryDirectory() as temp:
    for manifest, (source, _) in sorted(active_inventory().items()):
        spec = json.loads(Path(manifest).read_text())
        if spec.get("category") not in ("DRV", "DRIVE", "AMP"):
            continue
        controls = spec["parameters"]
        if spec.get("nam_layer_split"):
            # NAM runs a capture on two cores. The Make target exercises Output Lvl on the loaded model.
            assert [p["name"] for p in controls] == ["Model", "Input Gain", "Output Lvl", "Bass", "Mid", "Treble"]
            continue
        levels = [i for i,p in enumerate(controls) if p["name"].upper() in ("LEVEL", "VOLUME")]
        assert len(levels) == 1, spec["name"]
        lib = Path(temp)/(spec["name"]+".so")
        subprocess.run([os.environ.get("CC","cc"), "-O2", "-shared", "-fPIC", "-Isdk/llfx",
                        "-DLLFX_SAMPLE_RATE=48000", str(source), "-o", str(lib)], check=True)
        process = ct.CDLL(str(lib)).llfx_process
        width = 2 if spec.get("abi_minor")==2 or all(p.get("bits")==16 for p in controls) else 1
        mix = next((i for i,p in enumerate(controls) if p["name"]=="MIX"),None)
        dry = next((i for i,p in enumerate(controls) if p["name"].upper() in ("DRY LEVEL", "DRY MIX")), None)
        for blend in ([0,50,100] if mix is not None else [None]):
            state = ct.create_string_buffer(spec["state_bytes"])
            p = (ct.c_uint8*21)()
            for i,control in enumerate(controls):
                v = control["default"]
                p[i*width] = v & 255
                if width==2: p[i*width+1] = v>>8
            if mix is not None: p[mix*width]=blend
            if dry is not None: p[dry*width]=0
            peaks=[]
            for level in (50,0,100):
                p[levels[0]*width]=level
                peak=0
                # Feedback and DC blockers can retain the history produced
                # while a smoothed knob moves to zero. Allow the control to
                # settle for 256 DMA8 blocks (43 ms), then require no new signal
                # and a tail that decays to digital zero.
                settled = 256
                if level==0:
                    last_peak = None
                blocks = 24 * 256 if level==0 else 2 * settled
                for n in range(blocks):
                    if level==0 and n==settled:
                        silent_state = type(state).from_buffer_copy(state)
                    block=(ct.c_int32*16)(*[v for i in range(8) for v in
                        (int(240000*math.sin(.071*(8*n+i))),int(140000*math.cos(.057*(8*n+i))))])
                    process(state,p,block,8)
                    if level==0 and n>=settled:
                        silence=(ct.c_int32*16)()
                        process(silent_state,p,silence,8)
                        assert block[:]==silence[:],(spec["name"],blend,"signal leak",n)
                    if n>=settled: peak=max(peak,max(map(abs,block)))
                    if level==0 and n>=settled and (n+1)%256==0:
                        if last_peak is not None:
                            assert peak<=last_peak,(spec["name"],blend,"rising tail",n)
                        if peak==0 or n+1==blocks: break
                        last_peak,peak=peak,0
                peaks.append(peak)
            assert peaks[0]>0 and peaks[1]==0 and peaks[2]>peaks[0],(spec["name"],blend,peaks)
        print(spec["name"],"OK")
