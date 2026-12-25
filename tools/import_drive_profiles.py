"""Refresh fitted constants from a trusted drive-profiler checkout, never its LLFX wrappers."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

FX = Path(__file__).resolve().parents[1] / "modules/pedal-effects"
SCALAR = re.compile(r"-?\d\.\d+e[+-]\d+f")
JVM = re.compile(r"^#define ((?:FIT|PW|T)_\w+) \(\(Real\)([^)]+)\)$", re.M)


def export(repo, scratch):
    dest = scratch / "modules/pedal-effects"
    dest.mkdir(parents=True)
    for name in ("pv53.json", "pv53.ui.json"):
        shutil.copyfile(FX / name, dest / name)

    def run(*args, cwd=repo):
        subprocess.run([sys.executable, *args], cwd=cwd, check=True,
                       env={**os.environ, "PYTHONPATH": str(repo / "multicapture"),
                            "JVM_PROFILE": "profile"})

    run("package.py", "4", dest, cwd=repo / "jvm")
    run("-m", "xtc.export", "--out", dest)
    run("crunch88/export.py", dest)
    run("blackmesa/export.py", scratch)
    return {f.stem: f.read_text() for f in dest.glob("*.c")}


def block(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i)]


def import_models(models):
    result = {}
    values = dict(JVM.findall(models["jvm-od1"]))
    for name in ("jvm-core.h", "jvm-od1.c"):
        result[name] = JVM.sub(lambda m: f"#define {m[1]} ((Real){values.pop(m[1])})",
                               (FX / name).read_text())
    if set(values) != {"FIT_SCALE"}:  # offline reference only
        raise ValueError(f"Unexpected JVM fields: {values.keys()}")

    layouts = hashlib.sha256()

    def fit(name, start, end, source):
        text = result.get(name, (FX / name).read_text())
        old = block(text, start, end)
        # A reordered section can have the same number of coefficients.
        for snippet in (source, old):
            shape = "".join(SCALAR.sub("@", snippet).split())
            layouts.update(shape.encode() + b"\0")
        numbers = SCALAR.findall(source)
        if not numbers or len(numbers) != len(SCALAR.findall(old)):
            raise ValueError(f"Changed fit layout in {name} at {start}")
        it = iter(numbers)
        result[name] = text.replace(old, SCALAR.sub(lambda _: next(it), old), 1)

    # The full-profile output has been split at the original stack insertion.
    xtc = models["xtc"]
    fit("xtc-core.h", "INL float preamp", "// Midpoint", block(xtc, "INL float preamp", "// Midpoint"))
    fit("xtc-core.h", "INL float blue", "    return x;",
        block(xtc, "x -= low(x,s->z,", "if (s->ramp)") + block(xtc, "x -= low(x,s->z+10", "x = tone"))
    fit("xtc.c", "INL float output", "INL void controls", block(xtc, "x = tone", "INL float amount"))

    crunch = models["crunch88"]
    fit("crunch88-core.h", "INL float stages", "    return v;",
        block(crunch, "INL float stages", "// Only the three") +
        block(crunch, "INL float circuit", "float y=s->delay"))
    fit("crunch88-core.h", "void anchor", "void gain_setup", block(crunch, "void anchor", "void gain_setup"))
    # The second section is a pure bell. Reject exports which change that constraint.
    second = block(crunch, "    y=eq_section_tick", "    y=peak").splitlines()[1]
    params = SCALAR.findall(second)
    if float(params[3][:-1]) != 1 or float(params[5][:-1]) != 0:
        raise ValueError("X88 second section is no longer a bell")
    output = block(crunch, "float y=s->delay", "// X88R Crunch")
    fit("crunch88.c", "float y=s->delay", "// X88R Crunch",
        output.replace(second, " ".join(params[:3]+[params[4]])))

    recto = block(models["blackmesa"], "INLINE void fixed", "enum {")
    for i in (1, 2):
        section = SCALAR.findall("\n".join(line for line in recto.splitlines() if f"s->eq[{i}]" in line))
        if float(section[3][:-1]) != 1 or float(section[5][:-1]) != 0:
            raise ValueError(f"RECTO section {i} is no longer a bell")
    fixed = block((FX / "blackmesa-core.h").read_text(), "INLINE void fixed", "#ifndef DISTORTION")
    if SCALAR.sub("@", recto).strip() != SCALAR.sub("@", fixed).strip():
        raise ValueError("Unexpected RECTO cascade layout")
    fit("blackmesa-core.h", "INLINE void fixed", "#ifndef DISTORTION", recto)
    if layouts.hexdigest() != "fc19581e334b59e17d3ce996d1c381803d2c4cc508e2ad745461ed68cc9f5eed":
        raise ValueError("Coefficient layout changed. Review mappings before importing.")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profiler", type=Path)
    parser.add_argument("--write", action="store_true", help="apply after validating all layouts")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        sources = import_models(export(args.profiler.resolve(), Path(work)))
    changed = [name for name, text in sources.items() if (FX / name).read_text() != text]
    if changed and not args.write:
        sys.exit(f"Changed calibrations: {changed}")
    for name in changed:
        (FX / name).write_text(sources[name])
    print("Validated JVM, XTC, CRUNCH 88 and RECTO. Updated", changed)
