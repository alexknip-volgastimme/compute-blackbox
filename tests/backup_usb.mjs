// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {readFileSync as file,writeFileSync,mkdirSync} from "node:fs";
import {execFileSync as run} from "node:child_process";
import {crc16,sha256hex,ufwEntries,logicalImage} from "../web/pxpkg.js";
import {deviceArchive} from "../web/recovery.js";
import {readerID as usbID,writerID as backupID,readSnapshot,backupPlan,serviceImage} from "../web/stock-plan.js";

const dir="build/usb-test/";
mkdirSync(dir,{recursive:true});
const save=(name,data)=>writeFileSync(dir+name,data);
const load=name=>new Uint8Array(file(name));
const archive=async bytes=>deviceArchive({bytes,jedec:0x856014,sha256:await sha256hex(bytes)});
const service=await serviceImage(load("web/unified-v4.bin"),backupID);
const reader=await serviceImage(load("web/usb-v4.bin"),usbID);
const services=[reader,service];
const raw=new Uint8Array(run("python3",["-c",
  'import sys;sys.path.insert(0,"tests");from rom_recovery import fixture;sys.stdout.buffer.write(fixture())'],{maxBuffer:2<<20}));
const mac=Uint8Array.of(10,11,12,13,14,15);
raw.set([crc16(mac)&255,102,96,0,...mac],0xbe000);
raw.fill(42,0xff000);
function app(version) {
  const path="web/firmware/"+version+"/";
  const pkg=logicalImage(load(path+JSON.parse(file(path+"manifest.json")).packages[0].file));
  const e=ufwEntries(pkg).find(x=>x.type===0);
  const bytes=raw.slice();
  bytes.set(pkg.subarray(e.off+0x4000,e.off+e.len),0x4000);
  return bytes;
}
const current=app("m12-dma-live-04"), target=app("m5-dma16-01");
target.fill(0x71,0xbf000,0xc0000);
target.fill(0x43,0xf0000,0xf1000);
const src=await archive(current), want=await archive(target);
const snap=await readSnapshot(want,"",services);
assert.equal(snap.product,"BlackBox_970");
const {transfer}=await backupPlan(snap,src,service);
const bin=await readSnapshot(target,await sha256hex(target),services);
assert.deepEqual((await backupPlan(bin,src,service)).transfer,transfer);
for (const [a,b] of [[0,0x4000],[0xa3000,0xbf000],[0xe0000,0xe5000],[0xfd000,0x100000]])
  assert(transfer.subarray(a,b).every(x=>!x));
await assert.rejects(readSnapshot(target,"0".repeat(64),services));
const corrupt=want.slice(); corrupt[322]^=1;
await assert.rejects(readSnapshot(corrupt,"",services));
for (const a of [0x4002,0xe0123,0xbd00a,0xe7000,0x65]) {
  const b=target.slice();
  if (a===0xe7000) b.set([85,170,170,85],a);
  else b[a]^=1;
  await assert.rejects(readSnapshot(await archive(b),"",services),undefined,a.toString(16));
}
for (const a of [0x61,0xa3200,0xbd015,0xbe004,0xff004,0xfd000]) {
  const b=current.slice(); b[a]^=1;
  await assert.rejects(backupPlan(snap,await archive(b),service));
}
// An older board has no BD000 copy. The live VM must remain byte-identical.
const legacy=raw=>{const b=raw.slice(); b.copyWithin(0xa3000,0xbd000,0xbe000); b.fill(255,0xbd000,0xbe000); return b;};
const oldTarget=await readSnapshot(await archive(legacy(target)),"",services);
assert.equal(oldTarget.vm,0xa3000);
const oldPlan=await backupPlan(oldTarget,await archive(legacy(current)),service);
assert.equal(new DataView(oldPlan.transfer.buffer).getUint32(0x100014,true),0xa3000);
save("input",current); save("target",target); save("service",service); save("transfer",transfer);
save("source.compute-device",src); save("target.compute-device",want); save("reader",reader);
const cc=(name,source)=>run("cc",["-O2","-std=c11","-DCOMPUTE_STOCK=2","-DCOMPUTE_M6=1","-DCOMPUTE_SERVICE_V4=1",...(name==="backup"?["-DCOMPUTE_SERVICE_V3=1"]:[]),source,"-o",dir+name]);
cc("stock","tests/stock.c");
for(const name of ["reader","service"]) {
  run(dir+"stock",[dir+"input",dir+name,"stage",dir+name+"-stage"]);
  const staged=await archive(load(dir+name+"-stage"));
  const parsed=await readSnapshot(staged,"",services);
  assert(parsed.staged); assert.deepEqual(parsed.raw,current);
  if(name==="service") assert.deepEqual((await backupPlan(snap,staged,service,true)).transfer,transfer);
}
cc("backup","tests/backup_usb.c");
run(dir+"backup",["input","service","transfer","target"].map(n=>dir+n),{stdio:"inherit"});
console.log("PASS raw and CNOR, staged capture, M12 → M5, foreign identity and protected ranges");
