// SPDX-License-Identifier: GPL-3.0-only
// Build an offline Python zipapp on explicit download. No snapshot or MIDI
// data is an input. The external loader comes directly from its pinned source.
import {sha256hex} from "./pxpkg.js";
import {zipFiles} from "./sound-pack.js?v=rom-backup-1";

const project="https://raw.githubusercontent.com/alexknip-volgastimme/compute-blackbox/77cdef33a337fe25de4a7fa59685be88046f8f76/";
const loader="https://raw.githubusercontent.com/kagaimiq/jl-uboot-tool/c32b28e7a04f873f526ba929cb1bae9f05442fe9/data/loaderblobs/usb/wl82loader.bin";
const sources=[
  ["device_recovery.py",project+"tools/device_recovery.py",28511,"e4e23220bc05bdc954c96c5df130df308cf24ca3f7c753a7dc2001f1c547efd4"],
  ["recovery_usb.py",project+"tools/recovery_usb.py",17262,"dfa42f7c96cbf402d44995d5f50252f0c1bea5c24e602966dd74de5a862f5d39"],
  ["pxpkg.py",project+"tools/pxpkg.py",13696,"3cd1cd34c02d2df76161f25fb5ab8006703d089d299918f0bba92f742859a145"],
  ["LICENSE",project+"LICENSE",35149,"3972dc9744f6499f0f9b2dbf76696f2ae7ad8af9b23dde66d6af86c9dfb36986"],
  ["wl82loader.bin",loader,24064,"d41da6126760c9d66660bcc0cac8d27d221806c5e369a8036921efe68dca5376"]
];
const launcher=`# SPDX-License-Identifier: GPL-3.0-only
import runpy
import sys
import tempfile
import zipfile
from pathlib import Path

bundle = Path(sys.argv[0]).resolve()
if sys.argv[1:] not in ([], ["--check"]):
    sys.exit("Usage: python3 blackbox-rom-backup.pyz [--check]")
action = "check" if sys.argv[1:] else "backup"
with tempfile.TemporaryDirectory() as work:
    loader = Path(work) / "wl82loader.bin"
    with zipfile.ZipFile(bundle) as files:
        loader.write_bytes(files.read("wl82loader.bin"))
    sys.argv = ["device_recovery.py", action, "--loader", str(loader),
                "--folder", str(bundle.parent / "device-backups")]
    runpy.run_module("device_recovery", run_name="__main__")
`;

export async function romBackupHelper() {
  const files=await Promise.all(sources.map(async ([name,url,length,hash])=>{
    const response=await fetch(url,{credentials:"omit",referrerPolicy:"no-referrer",signal:AbortSignal.timeout(20000)})
      .catch(()=>null);
    if(!response?.ok) throw Error("Could not download "+name+". See Offline setup for the manual procedure.");
    const bytes=new Uint8Array(await response.arrayBuffer());
    if(bytes.length!==length || await sha256hex(bytes)!==hash) throw Error("ROM helper checksum failed for "+name+".");
    return [name,bytes];
  }));
  files.push(["__main__.py",new TextEncoder().encode(launcher)]);
  return zipFiles(new Map(files));
}
