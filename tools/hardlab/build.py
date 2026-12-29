# SPDX-License-Identifier: GPL-3.0-only
"""Windows PI32 LLVM 23 M12 application. Reuse an unmodified verified OTA payload."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pxpkg

HERE = Path(__file__).resolve().parent
SDK = Path("firmware/hardware/sdk")
BSP = Path("firmware/hardware/bsp")
RELEASE = Path("web/firmware/0.9.7")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def loader(profile):
    manifest = json.loads((RELEASE / "manifest.json").read_bytes())
    entry, = [e for e in manifest["packages"] if e["profile"] == profile]
    raw = (RELEASE / entry["file"]).read_bytes()
    if digest(raw) != entry["sha256"] or pxpkg.product_of(raw) != entry["protocolId"]:
        raise ValueError("Reference FWSC does not match manifest")
    logical = bytearray(b"".join(raw[i:i+47] for i in range(0, 960, 48)) + raw[960:])
    pxpkg.enc(logical, 0x90, 0x50)
    kind, crc, offset, length = struct.unpack_from("<H2xH2xII", logical, 0x90)
    data = logical[offset:offset+length]
    if kind != 100 or len(data) != length or pxpkg.crc16(data) != crc:
        raise ValueError("Invalid loader entry")
    return data


def write(path, data):
    if not path.exists() or path.read_bytes() != data:
        path.write_bytes(data)


def run(*args):
    subprocess.run(args, check=True)


def build(profile, enabled, probe, bare=False, phase=False):
    cc = Path(shutil.which("clang") or "").resolve(strict=True)
    suffix = cc.suffix
    ld = cc.with_name("ld.lld"+suffix)
    oc = cc.with_name("llvm-objcopy"+suffix)
    version = subprocess.check_output([cc, "--version"])
    if b"clang version 23." not in version or b"pi32v2" not in version:
        raise ValueError("Set PATH to PI32 LLVM 23")
    label = "bare" if bare else "hardlab" if enabled else "control"
    out = Path("build/hardlab") / label / ("m12-modern" if profile == "Modern" else "m12-unified")
    out.mkdir(exist_ok=True, parents=True)
    inputs = [Path(__file__), HERE / "memmove.c", Path("tools/build.sh"),
              Path("tools/gains.py"), Path("tools/usb_filter.py"), SDK / "iis.bc"]
    if bare:
        inputs.append(HERE / "bare.c")
        if phase:
            inputs.append(HERE / "alnk.h")
    for folder in ("firmware", "sdk/llfx", "third_party/optimist-ble"):
        inputs.extend(sorted(p for p in Path(folder).rglob("*") if p.suffix in
                             (".h", ".c", ".inc", ".S", ".ld", ".py")))
    h = hashlib.sha256(version + label.encode() + bytes([probe]))
    for path in inputs:
        h.update(hashlib.sha256(path.read_bytes()).digest())
    if phase:
        h.update(bytes([phase]))
    identity = h.hexdigest()[:12]
    for script, name in (("tools/gains.py", "gains.inc"), ("tools/usb_filter.py", "usb_coeff.inc"),
                         ("firmware/ble/pack_rf.py", "packed_rf.h")):
        if not bare:
            write(out / name, subprocess.check_output([sys.executable, script]))
    write(out / "build_id.h", (f'#define BUILD_ID "{identity}"\n#define COMPUTE_BENCH 0\n'
                              '#define COMPUTE_TRACE 0\n#define BOOT_MODE 5\n').encode())
    # Keep target/features in sync with the unified application in tools/build.sh.
    script = Path("tools/build.sh").read_text()
    defines = next(line for line in script.splitlines() if line.strip().startswith("-DCOMPUTE_DUAL="))
    flags = ("-target pi32v2 -mcpu=r3 -Os -ffunction-sections -fdata-sections -fno-builtin "
             "-Wall -Werror=implicit-function-declaration -Wno-unused-function -DCOMPUTE_HWDSP=0 "
             f"-DCOMPUTE_HARDLAB={int(enabled)} -DCOMPUTE_PROBE={int(probe)}").split()
    if bare:
        flags.append(f"-DCOMPUTE_PHASE={int(phase)}")
        flags += ("-DCOMPUTE_BARE=1 -DCOMPUTE_UNIFIED=1 -DCOMPUTE_DUAL=1 -DCOMPUTE_LIB6=1 "
                  "-DCOMPUTE_WET=1 -DFM1_CPU1=1 -DFM1_CPU1_FALLBACK=1 -DCOMPUTE_M7=0 "
                  "-Ifirmware/core").split()
    else:
        flags += re.sub(r"\$[a-z0-9_]+", lambda m: "0" if m[0] == "$scale_trace" else "1",
                        defines.split("-Isdk/")[0]).split()
    flags += ["-Isdk/llfx", "-I"+BSP.as_posix(), "-Ifirmware/hardware", "-Ifirmware/audio",
              "-Ifirmware/usb", "-I"+out.as_posix()]
    objects = []

    def compile_unit(src, dest, extra=""):
        obj = out / (dest+".o")
        objects.append(obj.as_posix())
        args = [*flags, *extra.split(), "-c", str(src), "-o", obj.as_posix()]
        deps, key = obj.with_suffix(".d"), obj.with_suffix(".key")
        if deps.exists():
            names = deps.read_text().replace(chr(92)+"\n", " ").split(": ", 1)[-1].split()
            if dest == "core":
                names.append(str(SDK / "iis.bc"))
            if names and all(Path(n).is_file() for n in names):
                signature = digest(version + str(args).encode() + b"".join(
                    hashlib.sha256(Path(n).read_bytes()).digest() for n in names))
                if obj.exists() and key.exists() and key.read_text() == signature:
                    return
        run(cc, "-MMD", "-MF", deps, *args)
        names = deps.read_text().replace(chr(92)+"\n", " ").split(": ", 1)[-1].split()
        if dest == "core":
            names.append(str(SDK / "iis.bc"))
        key.write_text(digest(version + str(args).encode() + b"".join(
            hashlib.sha256(Path(n).read_bytes()).digest() for n in names)))

    for unit in ("crt0", "fm1_vec", "fm1_isr"):
        compile_unit(BSP / (unit+".S"), unit)
    compile_unit("tools/hardlab/bare.c" if bare else "firmware/core/compute.c", "core", "-Oz -gdwarf-4 -Xclang -mlink-bitcode-file -Xclang firmware/hardware/sdk/iis.bc")
    for unit in () if bare else ("raw", "mode", "asrc", "gate", "tuner", "effect_route"):
        subdir = "usb" if unit == "asrc" else "audio"
        compile_unit(f"firmware/{subdir}/{unit}.c", unit, "-Oz" if unit == "tuner" else "")
    compile_unit(BSP / "fm1_cpu1.S", "cpu1")
    if not bare:
        compile_unit("firmware/ble/radio.c", "ble-radio", "-Oz -DBT_EXPERIMENT_ZERO_END=1 -DBT_EXPERIMENT_WIFI_DMA_OFF=1 -iquote firmware/ble -Ithird_party/optimist-ble/src -Ithird_party/optimist-ble/hal")
    compile_unit("tools/hardlab/memmove.c", "memmove")
    elf = out / "compute.elf"
    run(ld, "--gc-sections", "-e", "_start", "--defsym=APP_SIZE=0x4D740", "--defsym=LIBRARY_POOL=1",
        "--defsym=LIB6_IMAGE=1", "-T", "firmware/app.ld", "-Map", out / "compute.map", *objects, "-o", elf)
    app = bytearray()
    for sec in ("text", "ram_text", "data"):
        path = out / (sec+".bin")
        run(oc, "-O", "binary", "-j", "."+sec, elf, path)
        app.extend(path.read_bytes())
    write(out / "COMPUTE-0.9.7.bin", app)
    run(sys.executable, "tools/check_layout.py", out, "0x4D740", "0.9.7", "--app-only")
    modern = profile == "Modern"
    manifest = pxpkg.build(bytes(app), loader(profile), out, 77 if modern else 76, None,
                           SDK / "packager", "COMPUTE 0.9.7 "+profile, label.upper(), True,
                           0x4D740 if modern else 0x4F740)
    if manifest["build"] != identity:
        raise ValueError("Incorrect application identity")
    print(label, identity, len(app), "bytes")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile", choices=["Legacy", "Modern"], default="Legacy")
    parser.add_argument("--control", action="store_true")
    parser.add_argument("--probe", action="store_true")
    parser.add_argument("--bare", action="store_true", help="Legacy USB + CPU/SRAM/XIP/ALNK, no COMPUTE engine")
    parser.add_argument("--alnk", action="store_true", help="Use the isolated ALNK sweep instead of CPU kernels")
    parser.add_argument("--paired", action="store_true", help="Vary stop alignment with paired ALNK enables")
    parser.add_argument("--edge", action="store_true", help="Stop both channels relative to an observed TX bank edge")
    args = parser.parse_args()
    if args.edge and not args.paired:
        parser.error("--edge requires --paired")
    if args.paired and not args.alnk:
        parser.error("--paired requires --alnk")
    if args.alnk and not args.bare:
        parser.error("--alnk requires --bare")
    if args.bare and (args.profile != "Legacy" or args.control or args.probe):
        parser.error("--bare is a standalone Legacy target")
    if args.control and args.probe:
        parser.error("probe requires instrumentation")
    build(args.profile, not (args.control or args.bare), args.probe, args.bare, 3 if args.edge else 2 if args.paired else args.alnk)
