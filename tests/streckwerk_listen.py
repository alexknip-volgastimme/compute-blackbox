"""Render an A/B from the actual host C DSP, with identical synthesized DI."""
import argparse
import array
import json
from pathlib import Path
import subprocess
import tempfile
import wave

ROOT = Path(__file__).resolve().parents[1]
MODULE = Path("modules/pedal-effects/streckwerk")
PACKAGE = Path("web/modules/pedal-effects-v1/STRECKWERK.llfx")
HARNESS = r"""
#define main streckwerk_regression_main
#include "tests/streckwerk.c"
#undef main
int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    unsigned engine = (unsigned)atoi(argv[1]);
    FILE *f = fopen(argv[2], "wb");
    if (!f) return 3;
    reset();
    set(F_ENGINE, engine);
    set(F_CAPTURE, 120);
    set(F_WINDOW_RAND, 100);
#ifdef F_STRETCH_RAND
    set(F_STRETCH_RAND, 100);
    set(F_SIZE_RAND, 100);
#endif
    set(F_GRAIN_SIZE, 100);
    set(F_STRETCH, 32);
    set(F_XFADE, 20);
    set(F_INITIAL_ATK, 0);
    set(F_AMP_ATTACK, 0);
    set(F_AMP_RELEASE, 150);
    set(F_HOLD_MODE, 0);
    set(F_MIX, 100);
    for (unsigned i=0; i<4*RATE; i+=8) {
        int32_t block[16];
        for (unsigned j=0; j<8; ++j) {
            unsigned n=i+j, note=n/RATE, at=n%RATE;
            const float hz[4]={110.f,146.83f,164.81f,82.41f};
            float t=at/(float)RATE;
            float a=6.28318530718f*hz[note]*t;
            float env=at<30000 ? expf(-3.f*t)*fminf(t*900.f,1.f) : 0.f;
            float x=env*(sinf(a)+.48f*sinf(2*a+.2f)+.28f*sinf(3*a+.4f)+.18f*sinf(5*a)+.11f*sinf(7*a));
            block[2*j]=block[2*j+1]=(int32_t)(1800000.f*x);
        }
        process(&state,block,8);
        if (fwrite(block,sizeof(int32_t),16,f)!=16) return 4;
    }
    return fclose(f)!=0;
}
"""

def render(root, package, temp, label):
    spec=json.loads((root/MODULE/"module.json").read_text())
    data=package.read_bytes()
    lines=["static const struct { unsigned bit,width,min,max,initial; } controls[] = {"]
    for i,p in enumerate(spec["parameters"]):
        bit,width=data[68+24*i+20:68+24*i+22]
        lines.append(f"    {{{bit}, {width}, {p['min']}, {p['max']}, {p['default']}}},")
    lines.append("};")
    for i,p in enumerate(spec["parameters"]):
        lines.append(f"#define F_{p['name'].replace(' ', '_')} {i}")
    lines.append(f"#define CONTROL_COUNT {len(spec['parameters'])}")
    (temp/"streckwerk-controls.h").write_text("\n".join(lines)+"\n")
    src=temp/"listen.c"
    src.write_text(HARNESS)
    exe=temp/label
    subprocess.run(["cc","-std=c11","-O2","-ffp-contract=off","-fsanitize=undefined,float-cast-overflow","-fno-sanitize-recover=all","-DLLFX_SAMPLE_RATE=48000","-DLLFX_SNAPSHOT_BYTES=32","-DLLFX_HEADROOM=1","-I",str(root),"-I",str(root/"sdk/llfx"),"-I",str(temp),str(src),"-lm","-o",str(exe)],check=True)
    outputs=[]
    for mode in (0,1):
        raw=temp/f"{label}-{mode}.raw"
        subprocess.run([str(exe),str(mode),str(raw)],check=True)
        a=array.array("i")
        a.frombytes(raw.read_bytes())
        assert len(a)==4*48000*2 and max(map(abs,a))>10000
        outputs.append(a)
    return outputs

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("old",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    args.output.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory() as d:
        temp=Path(d)
        old=render(args.old,args.old/PACKAGE,temp,"old")
        new=render(ROOT,ROOT/"build/modules/pedal-effects/STRECKWERK.llfx",temp,"new")
        peak=max(max(map(abs,a)) for a in old+new)
        gain=28000/peak
        gap=array.array("h",[0])*(48000//3*2)
        def pcm(a): return array.array("h",(round(s*gain) for s in a))
        for mode,label in enumerate(("LOOP","GRAIN")):
            assert old[mode]!=new[mode]
            with wave.open(str(args.output/f"STRECKWERK-{label}-v6-v10.wav"),"wb") as w:
                w.setparams((2,2,48000,0,"NONE","not compressed"))
                w.writeframes((pcm(old[mode])+gap+pcm(new[mode])).tobytes())
        print("Rendered v6 then v10, each 4 seconds; same input and common peak scaling.")
if __name__=="__main__":
    main()
