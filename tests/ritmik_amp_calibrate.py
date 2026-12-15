#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Render repeatable RITMIK v6/v7 listening pairs, spectra and latency evidence."""
import argparse
import ctypes as ct
import itertools
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np
from scipy import signal

from ritmik_amp import FS, SOURCE, controls, host_library

ROOT=Path(__file__).resolve().parents[1]
BASE="ec792b6"


def reference_v6(work):
    for name in ("amp.c","curve.h","tone.h"):
        (work/name).write_bytes(subprocess.check_output(["git","show",f"{BASE}:{SOURCE}/{name}"],cwd=ROOT))
    lib=work/"v6.so"
    subprocess.run(["cc","-std=c11","-O2","-ffp-contract=off","-fPIC","-shared","-Isdk/llfx",
                    "-DLLFX_SAMPLE_RATE=48000","-DLLFX_HEADROOM=1",work/"amp.c","-o",lib],check=True)
    return ct.CDLL(str(lib))


def render(lib, params, samples):
    state=(ct.c_uint32*256)()
    pcm=np.repeat(np.rint(samples*FS).astype(np.int32),2)
    entry=lib.llfx_process
    entry.argtypes=[ct.c_void_p,ct.c_void_p,ct.c_void_p,ct.c_uint]
    entry(state,params,pcm.ctypes.data,len(samples))
    return pcm[::2]/FS


def level(x):
    return float(20*np.log10(np.maximum(x,1.e-12)))


def read_audio(path):
    result=subprocess.check_output(["ffmpeg","-v","error","-i",path,"-ar","48000","-ac","1","-f","f32le","-"])
    return np.frombuffer(result,"<f4").astype(np.float64)


def write_wav(path, audio):
    subprocess.run(["ffmpeg","-nostdin","-y","-v","error","-f","f32le","-ar","48000","-ac","1","-i","-",
                    "-c:a","pcm_s24le",path],input=audio.astype("<f4").tobytes(),check=True)


def loudness(audio):
    result=subprocess.run(["ffmpeg","-nostdin","-hide_banner","-f","f32le","-ar","48000","-ac","1","-i","-",
                           "-af","loudnorm=print_format=json","-f","null","-"],input=audio.astype("<f4").tobytes(),
                          capture_output=True,check=True)
    report=result.stderr.decode()
    return float(json.JSONDecoder().raw_decode(report[report.rindex("{"):])[0]["input_i"])


def old_knobs(channel, gain=45, stomp=0):
    return (ct.c_uint8*16)(channel,gain,50,50,50,50,70,35,stomp)


def latency(lib, params, amplitude):
    n=8192
    impulse=np.zeros(n)
    impulse[0]=amplitude
    wave=render(lib,params,impulse)
    group=-np.diff(np.unwrap(np.angle(np.fft.rfft(wave))))*n/(2*np.pi)
    strong=np.flatnonzero(abs(wave)>=1024/FS)
    onset=np.flatnonzero(wave)
    return {"firstNonzero":int(onset[0]) if len(onset) else None,
            "first1024":int(strong[0]) if len(strong) else None,
            "peak":int(np.argmax(abs(wave))),
            "groupDelayFrames":{hz: round(float(group[round(hz*n/48000)]),4)
                                for hz in (100,250,750,1500,3000,5000,9000,12000)}}


def spectrum(lib, params, bin_number, amplitude, factor):
    n=4096
    x=amplitude*np.sin(2*np.pi*bin_number*np.arange(4*n*factor)/(n*factor))
    y=render(lib,params,x)
    if factor!=1:
        # Kaiser anti-aliasing low-pass with a zero-phase polyphase decimator.
        taps=signal.firwin(512*factor+1,.98/factor,window=("kaiser",16.))
        y=signal.resample_poly(y,1,factor,window=taps)
    amps=np.abs(np.fft.rfft(y[-2*n:-n]))
    carrier=amps[bin_number]
    amps[::bin_number]=0
    return {"folded_dBc":level(np.linalg.norm(amps)/carrier),"carrier_dBFS":level(2*carrier/n)}


def listen(old,new,inputs,cab,output):
    report={}
    for pickup,filename in inputs.items():
        di=read_audio(filename)
        variants={}
        for channel in range(5):
            if channel<4:
                variants[f"v6-ch{channel}-amp"]=render(old,old_knobs(channel),di)
            for boost in (0,50,100):
                variants[f"v7-ch{channel}-amp-boost{boost}"]=render(new,controls(CHANNEL=channel,BOOST=boost),di)
            for mode,name in ((1,"preamp"),(2,"stomp")):
                variants[f"v7-ch{channel}-{name}"]=render(new,controls(CHANNEL=channel,MODE=mode),di)
            variants[f"v7-ch{channel}-amp-hot"]=render(new,controls(CHANNEL=channel,BOOST=100),di*2)
        peak=lambda x:level(np.max(np.abs(x)))
        report[pickup]={"DI":str(filename),"inputPeak_dBFS":peak(di),"renders":{}}
        for name,audio in variants.items():
            wet=signal.fftconvolve(audio,cab)[:len(audio)]
            raw_i,cab_i=loudness(audio),loudness(wet)
            report[pickup]["renders"][name]={"raw_peak_dBFS":peak(audio),"raw_LUFS":raw_i,
                                              "cab_peak_dBFS":peak(wet),"cab_LUFS":cab_i}
            # Keep raw recorded levels and provide a separate loudness-matched
            # cabinet render. Use one fixed gain per listening file.
            assert peak(audio)<0, (pickup,name,peak(audio))
            write_wav(output/f"{pickup}-{name}-raw.wav",audio)
            gain=10**((-23-cab_i)/20)
            assert peak(wet*gain)<0, (pickup,name,peak(wet*gain))
            write_wav(output/f"{pickup}-{name}-cab-minus23-LUFS.wav",wet*gain)
    return report


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--single-coil",type=Path,required=True)
    parser.add_argument("--humbucker",type=Path,required=True)
    parser.add_argument("--low-riff",type=Path,help="optional Guitar-TECHS DI from the DSP profile")
    parser.add_argument("--cab",type=Path,default=ROOT/"modules/pedal-effects/cab-ir/irs/Atlanta.wav")
    parser.add_argument("out",type=Path)
    args=parser.parse_args()
    args.out.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory() as work:
        work=Path(work)
        old=reference_v6(work)
        new=host_library(work)
        high=host_library(work,reference_rate=8)
        metrics={"base":BASE,"reference_rate":384000,"spectrum":[],"latency":{}}
        for channel,boost,bin_number in itertools.product((2,3,4),(0,100),(431,897,1393)):
            params=controls(CHANNEL=channel,GAIN=65,BOOST=boost)
            item={"channel":channel,"boost":boost,"frequency":bin_number*48000/4096,
                  "v7":spectrum(new,params,bin_number,.25,1),"reference":spectrum(high,params,bin_number,.25,8)}
            if channel<4:
                item["v6"]=spectrum(old,old_knobs(channel,65),bin_number,.25,1)
            metrics["spectrum"].append(item)
        for channel in range(5):
            if channel<4:
                metrics["latency"][f"v6-{channel}"]=latency(old,old_knobs(channel),.004)
            for mode in range(3):
                metrics["latency"][f"v7-{channel}-{mode}"]=latency(new,controls(CHANNEL=channel,MODE=mode),.004)
        metrics["cab"]=str(args.cab)
        cab=read_audio(args.cab)
        cab*=.25/np.sqrt(np.dot(cab,cab))
        inputs={"single-coil":args.single_coil,"humbucker":args.humbucker}
        if args.low_riff:
            inputs["low-riff"]=args.low_riff
        metrics["listening"]=listen(old,new,inputs,cab,args.out)
        (args.out/"measurements.json").write_text(json.dumps(metrics,indent=2)+"\n")


if __name__=="__main__":
    main()
