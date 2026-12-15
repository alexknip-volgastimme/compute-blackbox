// SPDX-License-Identifier: GPL-3.0-only
// One native V23 round trip, followed by focused checks on the resulting NOR.
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {readFileSync,writeFileSync,mkdirSync} from "node:fs";
import {storageRequest} from "../web/llfx.js";
import {guest} from "./ota_guest.mjs";
import {nativeFactory,modernStock,modernWriter,serviceImage,migrationPlan,officialImage,
  nativeStart,stockPlan,readSnapshot,backupPlan} from "../web/stock-plan.js";
import {deviceArchive} from "../web/recovery.js";
import {loadBuild,modernVersion,defaultVersion} from "../web/catalog.js";
import {sha256hex,ufwEntries} from "../web/pxpkg.js";
import {factoryBank} from "../web/stock-assets.js";
import {readDirectory} from "../web/unified.js";

const dir="build/modern-test/";
mkdirSync(dir,{recursive:true});
const read=f=>new Uint8Array(readFileSync(f));
const data=f=>read(dir+f);
const save=(f,b)=>writeFileSync(dir+f,b);
const archive=async bytes=>deviceArchive({bytes,jedec:0x856014,sha256:await sha256hex(bytes)});
globalThis.fetch=async p=>new Response(read("web/"+p));
const pkg=await loadBuild(modernVersion), legacy=await loadBuild(defaultVersion);
const firmware="web/firmware/"+modernVersion+"/COMPUTE-0.2.2-"+modernVersion+"-BlackBox.fwsc";
const factory=await serviceImage(read("web/factory-v5.bin"),nativeFactory);
const writer=await serviceImage(read("web/unified-v5.bin"),modernWriter);
const rollback=await serviceImage(read("web/rollback-v5.bin"),modernStock);
const [emu,v23,zip]=process.argv.slice(2);
if (emu) {
  const {stage,handoff}=guest(emu,v23,dir);
  const image=await officialImage(read(v23),23);
  const bank=await factoryBank([new Blob([read(zip)])]);
  await stage("BlackBox_023",{firmware:v23,stock_probe:dir+"boot"});
  const source=data("boot");
  source.set(bank,0xbf000);
  source.fill(0x62,0xff000);
  save("23-bank",source);
  await stage("BlackBox_023",{firmware:v23,flash_in:dir+"23-bank",stock_probe:dir+"23-stage"},factory,0xe0000000);
  const copy=await archive(data("23-stage"));
  const plan=await migrationPlan(copy,copy,factory,pkg,true);
  const staged={firmware:v23,flash_in:dir+"23-stage",ram_service:handoff("23-stage",0xbcf00,factory)};
  await stage(nativeFactory,{...staged,stock_probe:dir+"cancel"},null,null,async link=>{
    await storageRequest(link,62,0x5354);
  });
  const cancelled=data("cancel");
  assert.deepEqual(cancelled.slice(0,0xba000),source.slice(0,0xba000));
  assert.equal(new DataView(cancelled.buffer).getUint16(0xbcf00,true),0);
  await stage(nativeFactory,{...staged,stock_probe:dir+"23-unified"},plan.transfer,0xf0000000);
  const transfer=await stockPlan(await archive(data("23-unified")),image,bank,rollback,23);
  await stage(pkg.product,{firmware,flash_in:dir+"23-unified",stock_probe:dir+"rollback-stage"},rollback,0xe0000000);
  await stage(modernStock,{firmware,flash_in:dir+"rollback-stage",ram_service:handoff("rollback-stage",0xe4f00,rollback),
    stock_probe:dir+"restored"},transfer,0xf0000000);
  await stage("BlackBox_023",{firmware:v23,flash_in:dir+"restored",stock_probe:dir+"restored-boot"});
}
const source=data("23-bank"), raw=data("23-unified"), restored=data("restored-boot");
assert.equal(nativeStart(source),0x6000);
for (const b of [raw,restored]) {
  for (const [lo,hi] of [[0,0x6000],[0xbe000,0xbf000],[0xfd000,0x100000]])
    assert.deepEqual(b.slice(lo,hi),source.slice(lo,hi));
  assert.deepEqual(b.slice(0xbd000,0xbe000),source.slice(0x9f000,0xa0000));
}
assert.deepEqual(restored.slice(0,0xbd000),source.slice(0,0xbd000));
assert.deepEqual(restored.slice(0xbe000),source.slice(0xbe000));
const app=ufwEntries(pkg.image).find(e=>!e.type);
assert.deepEqual(raw.slice(0x6000,0x48000),pkg.image.slice(app.off+0x6000,app.off+0x48000));
assert.equal(readDirectory(raw,true,true).owners.length,146);
const copy=await archive(data("23-stage"));
await assert.rejects(migrationPlan(copy,copy,factory,legacy,true),/Invalid Unified/);
console.log("PASS Modern XIP, SPL, RF journal, BTIF, key_mac, 144 LIB4 pages and V23 return");

const run=(cmd,args,env={})=>execFileSync(cmd,args,{stdio:"inherit",env:{...process.env,...env}});
const compile=(name,file,flags)=>run("cc",["-O2","-std=c11","-DCOMPUTE_M6=1","-DCOMPUTE_MODERN=1",
  "-DCOMPUTE_UNIFIED=1",...flags,file,"-o",dir+name]);
compile("repeat","tests/stock.c",[]);
save("legacy",legacy.image);
save("update",pkg.image);
run(dir+"repeat",[dir+"23-unified",dir+"legacy"]);
run(dir+"repeat",["23-unified","update","bridge","updated"].map(f=>f==="bridge"?f:dir+f),{STOCK_FOCUSED:"1"});
assert.deepEqual(data("updated"),raw);
const changed=raw.slice();
changed[0x90010]^=1;
changed[0x9f712]^=1;
save("changed",changed);
const snapshot=await readSnapshot(await archive(raw),"",[writer]);
const safety=await archive(changed);
const plan=await backupPlan(snapshot,safety,writer);
assert(plan.transfer.subarray(0,0x6000).every(b=>!b));
const other=changed.slice();
other[0x5010]^=1;
await assert.rejects(backupPlan(snapshot,await archive(other),writer),/SPL/);
save("writer",writer);
save("restore",plan.transfer);
compile("backup","tests/backup_usb.c",["-DCOMPUTE_STOCK=2","-DCOMPUTE_SERVICE_V3=1","-DCOMPUTE_SERVICE_V4=1"]);
run(dir+"backup",["changed","writer","restore","23-unified"].map(f=>dir+f),{UNIFIED_CUT:dir+"torn"});
const interrupted=await archive(data("torn"));
const resumed=await backupPlan(snapshot,interrupted,writer,true,safety);
assert(resumed.resume);
assert.deepEqual(resumed.transfer,plan.transfer);
console.log("PASS Modern update, Legacy rejection, backup restore and bound Resume");
