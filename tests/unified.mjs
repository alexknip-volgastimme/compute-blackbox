// SPDX-License-Identifier: GPL-3.0-only
// Run after STOCK_FOCUSED=1 node tests/stock.mjs with the same original V20.
import assert from "node:assert/strict";
import {readFileSync,writeFileSync} from "node:fs";
import {execFileSync} from "node:child_process";
import {crc32} from "../web/stock-assets.js";
import {storageRequest,dumpNor} from "../web/llfx.js";
import {guest} from "./ota_guest.mjs";
import {nativeFactory as factoryID,writerID as unifiedID,stockWriterID as rollbackID,serviceImage,migrationPlan,readSnapshot,backupPlan,stockPlan} from "../web/stock-plan.js";
import {deviceArchive} from "../web/recovery.js";
import {readDirectory} from "../web/unified.js";
import {loadBuild} from "../web/catalog.js";
import {sha256hex,ufwEntries,crc16} from "../web/pxpkg.js";
const [emu,v20,scenario]=process.argv.slice(2);
const dir="build/stock-test/";
const read=name=>new Uint8Array(readFileSync(name));
const data=name=>read(dir+name);
const save=(name,b)=>writeFileSync(dir+name,b);
globalThis.fetch=async p=>new Response(read("web/"+p));
const build=await loadBuild("m12-unified-03"), old=await loadBuild("m12-dma-live-04");
const path=v=>"web/firmware/"+v+"/COMPUTE-0.2.2-"+v+"-BlackBox.fwsc";
const fw=path("m12-unified-03"), legacy=path("m12-dma-live-04");
const {stage,handoff}=guest(emu,v20,dir);
const archive=async bytes=>deviceArchive({bytes,jedec:0x856014,sha256:await sha256hex(bytes)});
const factory=await serviceImage(read("web/factory-v5.bin"),factoryID);
const writer=await serviceImage(read("web/unified-v4.bin"),unifiedID);
const stock=await serviceImage(read("web/rollback-v4.bin"),rollbackID);
async function enter(firmware,before,name,id,ufw) {
  await stage(id,{firmware,flash_in:dir+before,stock_probe:dir+name},ufw,0xe0000000);
  const ram_service=handoff(name,firmware===v20?0xbcf00:0xe4f00,ufw);
  return {firmware,flash_in:dir+name,ram_service};
}
async function write(id,job,out,transfer) {
  await stage(id,{...job,stock_probe:dir+out},transfer,0xf0000000);
}
const original=data("after");
if (!scenario || scenario==="factory") {
  const job=await enter(v20,"after","from20","BlackBox_020",factory);
  await stage(factoryID,{...job,stock_probe:dir+"factory-cancel"},null,null,async link=>{
    let count=0;
    const start=performance.now();
    const snapshot=await dumpNor({send(frame){ count++; return link.send(frame); },read:()=>link.read()},()=>{});
    assert.deepEqual(snapshot.bytes,data("from20"));
    assert.equal(count,2306);
    console.log("PASS RAM snapshot",count,"requests",Math.round(performance.now()-start),"ms (guest)");
    await storageRequest(link,62,0x5354);
  });
  const cancelled=data("factory-cancel");
  assert(cancelled.slice(0,0xa6000).every((x,i)=>x===original[i]));
  assert(cancelled[0xbcf00]===0 && cancelled[0xbcf01]===0);
  const safety=await archive(data("from20"));
  const plan=await migrationPlan(safety,safety,factory,build,true);
  await write(factoryID,job,"direct",plan.transfer);
  const raw=data("direct");
  assert.deepEqual(raw.slice(0xbd000,0xbf000),data("from20").slice(0xbd000,0xbf000));
  assert.deepEqual(raw.slice(0xbd000,0xbe000),original.slice(0xa5000,0xa6000));
  assert.deepEqual(raw.slice(0,0x4000),original.slice(0,0x4000));
  assert.deepEqual(raw.slice(0xfd000),original.slice(0xfd000));
  assert.equal(readDirectory(raw,true,true).files.size,0);
  await stage(build.product,{firmware:fw,flash_in:dir+"direct",stock_probe:dir+"boot"});
  console.log("PASS direct V20 → Unified boot");
}

if (!scenario || scenario==="legacy") {
  const before=original.slice();
  before.fill(255,0xa5000,0xa6000);
  before.fill(255,0x40000,0xa3000);
  before.fill(255,0xe0000,0xe5000);
  const flash=ufwEntries(old.image).find(e=>e.type===0);
  before.set(old.image.slice(flash.off+0x4000,flash.off+flash.len),0x4000);
  before.set(execFileSync("python3",["-c",`
import sys
sys.path.insert(0,"tools/compumulator")
from fixture import prepare
p="web/modules/pedal-effects-v1/"
sys.stdout.buffer.write(prepare([p+"KENTAUR.llfx"],16,scenes=[1,0,1,1],
  ir=p+"ir/Atlanta.llir",library_modules=[p+"NAM-DUAL.llfx"]))`]),0x40000);
  // Unknown raw preferences must survive migration even when the panel uses defaults.
  before.set([0x78,0x56,0x34,0x12],0x9a000);
  save("972",before);
  const job=await enter(legacy,"972","972-stage",old.product,writer);
  const staged=data("972-stage"), safety=await archive(staged);
  const plan=await migrationPlan(safety,safety,writer,build,false);
  save("972-transfer",plan.transfer);
  await write(unifiedID,job,"migrated",plan.transfer);
  const raw=data("migrated");
  const source=readDirectory(staged,false), dest=readDirectory(raw,true,true);
  assert.equal(dest.files.size,3);
  for(const [key,f] of source.files) assert.deepEqual(dest.files.get(key).file,f.file);
  assert.deepEqual(raw.slice(0x90000,0xa3000),staged.slice(0x90000,0xa3000));
  await stage(build.product,{firmware:fw,flash_in:dir+"migrated",stock_probe:dir+"unified-boot"});
  console.log("PASS 972 → Unified, LLFX, NAM, IR and all LLP/settings sectors");
}

// Populate the former application tail and all four temporary service pages.
function occupied(raw) {
  const d=new Uint8Array(3044);
  const put=(b,i,x)=>new DataView(b.buffer).setUint32(i,x,true);
  put(d,0,0x3442494c); put(d,4,42); put(d,8,~42);
  for (const [i,page] of [0xa4,0xb5,0xb6,0xb7,0xb8].entries()) {
    const file=read("web/modules/pedal-effects-v1/KENTAUR.llfx");
    put(file,12,i+1);
    const crc=crc32(file.subarray(0,-4));
    put(file,file.length-4,crc);
    raw.set(file,page*4096);
    const p=12+20*i;
    d.set(file.subarray(12,20),p);
    put(d,p+8,1); put(d,p+12,crc); put(d,p+16,file.length);
    d[2892+(i?140+i:125)]=i+1;
  }
  put(d,3040,crc16(d.subarray(4,3040)));
  raw.set(d,0xbf000); raw.set(d,0xc0000);
  assert.equal(readDirectory(raw,true,true).files.size,5);
  return raw;
}
if (!scenario || scenario==="rollback") {
  const raw=occupied(data("direct"));
  save("full",raw);
  const job=await enter(fw,"full","r-stage",build.product,stock);
  const transfer=await stockPlan(await archive(data("r-stage")),original.slice(0,0xa5000),
    original.slice(0xbf000,0xbf000+253130),stock,20,true);
  await write(rollbackID,job,"back",transfer);
  const back=data("back");
  for (const [a,b] of [[0,0xa6000],[0xbf000,0xbf000+253130],[0xfd000,0x100000]])
    assert(back.slice(a,b).every((x,i)=>x===original[a+i]),"restore at "+a.toString(16));
  assert(back.slice(0xbd000,0xbf000).every((x,i)=>x===raw[0xbd000+i]));
  assert(back.slice(0xa6000,0xba000).every(x=>x===255));
  save("verify-job",JSON.stringify({firmware:v20,flash_in:dir+"back",stock_probe:dir+"verified"}));
  execFileSync("node",["tests/stock_probe.mjs",emu,dir+"verify-job"],{stdio:"inherit"});
  console.log("PASS occupied Unified → V20 application, bank, VM and protected data");
}

if (!scenario || scenario==="ota") {
  save("ota-source",occupied(data("direct")));
  const ota=guest(emu,v20,dir,false);
  await ota.stage(build.product,{firmware:fw,flash_in:dir+"ota-source",stock_probe:dir+"normal-stage"},build.image,0xe0000000);
  const ram_service=handoff("normal-stage",0xe4f00,build.image);
  await stage("ota-OpenPocket_904",{firmware:fw,flash_in:dir+"normal-stage",ram_service,stock_probe:dir+"normal"},build.image,0xf0000000);
  const before=data("normal-stage"), after=data("normal");
  for (const [a,b] of [[0,0x4000],[0x48000,0xe0000],[0xe5000,0x100000]])
    assert(after.subarray(a,b).every((x,i)=>x===before[a+i]));
  console.log("PASS Unified → Unified OTA, all user data unchanged");
}

if (!scenario || scenario==="backup") {
  const model=dir+"backup-v3";
  execFileSync("cc",["-O2","-std=c11","-DCOMPUTE_STOCK=2","-DCOMPUTE_M6=1","-DCOMPUTE_SERVICE_V3=1","-DCOMPUTE_SERVICE_V4=1",
    "tests/backup_usb.c","-o",model]);
  execFileSync("cc",["-O2","-std=c11","-DCOMPUTE_M6=1","-DCOMPUTE_UNIFIED=1","tests/stock.c","-o",dir+"guard"]);
  save("old-image",old.image);
  execFileSync(dir+"guard",[dir+"unified-boot",dir+"old-image"],{stdio:"inherit"});
  const legacyCopy=await archive(data("972-stage"));
  const oldSnapshot=await readSnapshot(legacyCopy,"",[writer]);
  assert(oldSnapshot.staged && !oldSnapshot.expanded);
  const full=occupied(data("unified-boot"));
  const current=await archive(full);
  const fullSnapshot=await readSnapshot(current,"",[writer]);
  assert(fullSnapshot.expanded && !fullSnapshot.staged);
  const boot=data("unified-boot");
  const bootSnapshot=await readSnapshot(boot,await sha256hex(boot),[writer]);
  save("writer",writer);
  async function restore(source,snapshot) {
    save("source",source);
    save("expected",snapshot.raw);
    const plan=await backupPlan(snapshot,await archive(source),writer);
    save("restore",plan.transfer);
    execFileSync(model,["source","writer","restore","expected"].map(s=>dir+s),
      {stdio:"inherit"});
    return plan;
  }
  await restore(oldSnapshot.raw,fullSnapshot);
  await restore(full,bootSnapshot);
  await restore(full,oldSnapshot);
  // Cut the actual migration (the very same transfer sent to the PI32 guest).
  const restored=data("migrated");
  restored.fill(255,0xe0000,0xe5000);
  save("expected",restored);
  save("source",oldSnapshot.raw);
  execFileSync(model,["source","writer","972-transfer","expected"].map(s=>dir+s),
    {stdio:"inherit",env:{...process.env,UNIFIED_CUT:dir+"torn"}});
  const torn=await archive(data("torn"));
  const resume=await migrationPlan(legacyCopy,torn,writer,build,false);
  const originalTransfer=data("972-transfer");
  assert(resume.resume && resume.transfer.every((x,i)=>x===originalTransfer[i]));
  await assert.rejects(backupPlan(fullSnapshot,torn,writer,true,legacyCopy),/original files/);
  console.log("PASS full backups, 972 ↔ Unified, Unified → Unified restore, bound Resume after a torn write");
}
