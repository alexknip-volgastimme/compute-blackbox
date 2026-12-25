// SPDX-License-Identifier: GPL-3.0-only
// Host simulation only. Never copy the test planner or the C model to previews.
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {mkdirSync,readFileSync,writeFileSync} from "node:fs";
import {loadBuild} from "../../web/catalog.js";
import {factoryBank} from "../../web/stock-assets.js";
import {deviceArchive} from "../../web/recovery.js";
import {crc16,sha256hex,logicalImage,ufwEntries} from "../../web/pxpkg.js";
import {nativeFactory,lib5Factory,lib5Stock,serviceImage,officialImage,migrationPlan,stockPlan} from "../../web/stock-plan.js";

const [v20,zip]=process.argv.slice(2);
const run=(bin,...args)=>execFileSync(bin,args,{stdio:"inherit"});
run("python3","experiments/eb6014/build.py");
const {EB,checkChip,inspectV20,analyze}=await import("../../build/previews/eb6014/diagnose.js");
const dir="build/eb-model/";
mkdirSync(dir,{recursive:true});
const read=p=>new Uint8Array(readFileSync(p)), save=(p,data)=>writeFileSync(dir+p,data);
const text=p=>readFileSync(p,"utf8");
const archive=async(bytes,jedec=EB)=>deviceArchive({bytes,jedec,sha256:await sha256hex(bytes)});
const image=await officialImage(read(v20));
const bank=await factoryBank([new Blob([read(zip)])]);
const factory=await serviceImage(read("web/factory-lib5-modern.bin"),lib5Factory);
const rollback=await serviceImage(read("web/rollback-lib5-v4.bin"),lib5Stock);
const logical=logicalImage(read(v20)), e=ufwEntries(logical).find(e=>e.type===100);
const ota=logical.slice(e.off,e.off+e.len);
assert.equal(ota.length,19969);
assert.equal(await sha256hex(ota),"ef1f2db89b011fa53e71df363f0122de0ea896618c53fb53e8da676322004541");
globalThis.fetch=async path=>new Response(read("web/"+path));
const build=await loadBuild("0.8.2-dma"), older=await loadBuild("0.8.1");

// Instrument disposable host copies only. Fail on drift in model anchors.
// The browser never loads these files. All original archives retain their ID.
function edit(src,from,to) {
  assert.equal(src.split(from).length,2,"Unexpected model anchor "+from);
  return src.replace(from,to);
}
let planner=edit(text("web/stock-plan.js"),"const geometry=chip=>[","const geometry=chip=>[0xeb6014,");
planner=edit(planner,"for (let a=base;a<0xba000;a+=4096) {",`
    const {fragments,service}=await inspectV20(raw);
    require(service===lib5Factory && !modern,"Unsupported migration service");
    for (let a=base;a<0xba000;a+=4096) {
      if(fragments && a>=0xb7000) continue;`);
planner=edit(planner,"if (resume) require(digest.every",`
  if(resume && factory) {
    const restored=live.slice();
    restored.fill(255,tag,tag+64);
    if(!digest.every((x,i)=>live[tag+i]===x && live[tag+32+i]===255-x))
      require(equal(restored,before),"Damaged source with incomplete pin");
    for(const [a,b] of [[0,start],[0xa3000,0xa4000],[0xa5000,0xa6000],[0xba000,0xbf000],[0xfd000,0x100000]])
      require(equal(restored.subarray(a,b),before.subarray(a,b)),"Resume device mismatch");
  }
  if (resume) require(digest.every`);
save("planner.mjs",planner.replaceAll('from "./','from "../../web/')+
  '\nimport {inspectV20} from "../previews/eb6014/diagnose.js";\n');
const model=await import("../../build/eb-model/planner.mjs");
let c=edit(text("tests/stock.c"),"static uint32_t fl_jedec_ram(void) { return 0x856014; }",
  "static uint32_t device_id; static uint32_t fl_jedec_ram(void) { return device_id; }");
c=edit(c,'#include "../firmware/loader/stock.c"',edit(text("firmware/loader/stock.c"),
  "return id==0x856014","return id==0xeb6014 || id==0x856014"));
c=edit(c,"host[ST_META+sizeof meta+sizeof stage]","host[ST_META+sizeof meta+sizeof stage+1024]");
// Match the existing factory service's own cleanup, restart and pin windows.
c=edit(c,"(writable(a) ||","(writable(a) || (FROM_V20 && a>=0xba000 && a<0xbd000) ||");
c=edit(c,"writable(a & ~(ST_BLOCK-1)) ||",
  "writable(a & ~(ST_BLOCK-1)) || (FROM_V20 && ((a==0xbcd00 && n==64) || (a==0xbcf00 && n==2))) ||");
for(const [signature,body] of [
  ["ldr_fread(uint32_t a,void *p,uint32_t n)", "if (io_error==READ_FAIL) return -1;"],
  ["ldr_erase(uint32_t a)", "if (io_error==ERASE_TIMEOUT) return -4;"],
  ["ldr_prog(uint32_t a,const void *p,uint32_t n)", `
    if (io_error==PROGRAM_TIMEOUT) return -4;
    if (io_error==VERIFY_FAIL) return 0; // silently ignored program
    if (a==0xa5000 && !cut) rf_operation=calls+1;`]
]) c=edit(c,signature+" {",signature+" {\n    "+body);
save("host-stock.c",c);
for(const i of [1,0]) run("cc","-O2","-std=c11","-Itests","-I"+dir,"-DCOMPUTE_M6=1",
  "-DCOMPUTE_SERVICE_V3=1","-DCOMPUTE_SERVICE_V4=1","-DCOMPUTE_SERVICE_LIB5=1","-DCOMPUTE_STOCK=2",
  "-DFROM_V20="+i,"-DCOMPUTE_BACKUP="+i,"experiments/eb6014/model.c","-lcrypto","-o",dir+"model"+i);

const raw=read("build/eb-guest/clean-stage");
const vendor=read("build/eb-guest/vendor");
assert.equal((await inspectV20(read("build/eb-guest/reader"))).service,nativeFactory);
assert.deepEqual(vendor.subarray(0xb8020,0xba000),ota.subarray(32,8192));
assert.equal((await inspectV20(raw)).fragments,false);
const empty=await archive(raw);
for(const id of [0x856014,0xef4014,0xc84014,0xc22014]) {
  checkChip(id);
  const a=await archive(raw,id);
  await migrationPlan(a,a,factory,build,true);
}
assert.throws(()=>checkChip(0x126014),/Unsupported NOR JEDEC 0x126014/);
await assert.rejects(migrationPlan(empty,empty,factory,build,true),/Unsupported NOR/);
await model.migrationPlan(empty,empty,factory,older,true);
raw.set(vendor.subarray(0xb8000,0xba000),0xb8000);
raw.copyWithin(0xb7000,0xb8000,0xb9000);
const recheck=(p,a)=>new DataView(p.buffer).setUint16(a,crc16(p.subarray(a+2,a+32)),true);
new DataView(raw.buffer).setUint32(0xb7004,0xb7000,true);
recheck(raw,0xb7000);
const original=raw.slice(), safety=await archive(raw);
const reader=read("build/eb-guest/reader");
reader.set(raw.subarray(0xb7000,0xba000),0xb7000);
assert((await inspectV20(reader)).fragments);
await assert.rejects(model.migrationPlan(await archive(reader),safety,factory,build,true));
assert((await analyze(safety,console.log)).fragments);
const copy=raw.slice();
copy.copyWithin(0xa6000,0xbd000,0xbe000);
await inspectV20(copy);
copy[0xa6005]^=1;
await assert.rejects(inspectV20(copy));
for(const a of [0,0x4000,0xa6000,0xb7000,0xb7020,0xb7fff,0xb8000,0xb8020,0xb8fff,0xb9000,0xb9fff,
                0xba060,0xbcd00,0xbcf00,0xbcf70,0xbcfff,0xbd005,0xbe006,0xfd000]) {
  const b=raw.slice(); b[a]^=1;
  await assert.rejects(inspectV20(b));
}
for(const a of [0xb7000,0xb8000]) for(const i of [2,4,8,12,16,26,27,31]) {
  const b=raw.slice(); b[a+i]^=1; recheck(b,a);
  await assert.rejects(inspectV20(b),/Unknown VM/);
}
for(const a of [0xb7000,0xb8000,0xb9000]) {
  const b=raw.slice(); b.fill(255,a,a+4096);
  await assert.rejects(inspectV20(b),/Unknown VM/);
}
const swapped=raw.slice();
swapped.copyWithin(0xb7000,0xb8000,0xb9000);
swapped.set(raw.subarray(0xb7000,0xb8000),0xb8000);
await assert.rejects(inspectV20(swapped));
const badService=raw.slice(); badService[0xba050]^=1;
await assert.rejects(inspectV20(badService),/Unsupported migration service/);
await assert.rejects(serviceImage(factory.slice(1024),lib5Stock));
const broken=rollback.slice(1024); broken[125]^=1;
await assert.rejects(serviceImage(broken,lib5Stock));
const {transfer}=await model.migrationPlan(safety,safety,factory,build,true);
const torn=raw.slice(); torn.set(transfer.subarray(0x100420,0x100440),0xbcd00);
const partial=torn.slice();
torn.set(transfer.subarray(0x100420,0x100440).map(x=>255-x),0xbcd20);
torn.fill(255,0xb7000,0xb8000); torn.fill(255,0x4000,0x5000);
assert.deepEqual((await model.migrationPlan(safety,await archive(torn),factory,build,true)).transfer,transfer);
await assert.rejects(model.migrationPlan(safety,await archive(torn),factory,older,true));
assert((await model.migrationPlan(safety,await archive(partial),factory,build,true)).resume);
partial[0x4000]^=1;
await assert.rejects(model.migrationPlan(safety,await archive(partial),factory,build,true),/incomplete pin/);
torn[0xff000]^=1;
await assert.rejects(model.migrationPlan(safety,await archive(torn),factory,build,true),/device mismatch/);
assert.deepEqual(original,raw);
assert.deepEqual(await archive(raw),safety);
save("safety.compute-device",safety);
const execute=async(install,source,tr,name)=>{
  save("source",source);save("transfer",tr);
  const path=dir+"reconnects";
  run(dir+"model"+Number(install),dir+"source",dir+"transfer",dir+name,path);
  // A fresh planner sees only the saved archive, pinned files and (for
  // Factory) a new NOR capture. Stock Resume uses the original archive alone.
  const saved=await archive(read(dir+"source"));
  if(install) {
    const captures=read(path);
    assert(captures.length>0 && captures.length%0x100000===0);
    for(let i=0;i<captures.length;i+=0x100000) {
      const current=await archive(captures.subarray(i,i+0x100000));
      assert.deepEqual((await model.migrationPlan(saved,current,factory,build,true)).transfer,tr);
    }
    console.log("PASS rebuilt",captures.length/0x100000,"Factory transfers after reconnect");
  } else {
    assert.deepEqual(await stockPlan(saved,image,bank,rollback,20,false),tr);
    // A boot changes 24 bytes in sector 9A000 in this guest. Only the
    // post-boot direct dump matches the normalized staged source.
    const direct=read("build/eb-guest/boot");
    assert.deepEqual(await stockPlan(await archive(direct),image,bank,rollback,20,false),tr);
    const stale=await stockPlan(await archive(read(dir+"clean")),image,bank,rollback,20,false);
    const pin=0x100000+1056+0x3d00;
    assert.notDeepEqual(stale.subarray(pin,pin+64),tr.subarray(pin,pin+64));
    console.log("PASS rebuilt Stock transfer from staged and direct safety copies");
  }
  return read(dir+name);
};
const clean=await execute(true,raw,transfer,"clean");
assert.deepEqual(clean,read("build/eb-guest/clean"));
const returnSource=read("build/eb-guest/returned-stage");
const back=await stockPlan(await archive(returnSource),image,bank,rollback,20,true);
const returned=await execute(false,returnSource,back,"returned");
assert.deepEqual(returned.slice(0,image.length),image);
assert.deepEqual(returned.slice(0xbf000,0xbf000+bank.length),bank);
assert.deepEqual(returned.slice(0xa5000,0xa6000),raw.slice(0xbd000,0xbe000));
console.log("PASS V20 / LIB5 and return, image, bank and local calibration");
assert.deepEqual(returned,read("build/eb-guest/returned"));
const again=read("build/eb-guest/again-stage"), next=await archive(again);
const repeat=await model.migrationPlan(next,next,factory,build,true);
assert.deepEqual(await execute(true,again,repeat.transfer,"again"),clean);
assert.deepEqual(clean,read("build/eb-guest/again"));
const {planV20}=await import("./rom.mjs");
const assets=new Blob([read(zip)]), firmware=read(v20);
const own=await archive(clean), damaged=clean.slice();
damaged.fill(255,0x4000,0x5abc);
const plan=await planV20(await archive(damaged),own,firmware,assets);
assert.equal(plan.targetSHA,await sha256hex(returned));
assert(plan.sectors.includes(0xa4000) && plan.sectors.includes(0xa5000));
const stockCopy=await archive(returned);
assert.deepEqual((await planV20(stockCopy,stockCopy,firmware,assets)).sectors,[]);
for(const a of [0x100,0xa3000,0xa4000,0xa5000,0xb7000,0xbd006,0xbe00a,0xe3d00,0xff121]) {
  const other=damaged.slice(); other[a]^=1;
  await assert.rejects(planV20(await archive(other),own,firmware,assets));
}
await assert.rejects(planV20(safety,own,firmware,assets),/Pending/);
await assert.rejects(planV20(await archive(returnSource),own,firmware,assets),/Pending/);
const inactive=returnSource.slice(); inactive[0xe4f00]^=1;
await assert.rejects(planV20(await archive(inactive),own,firmware,assets),/scratch/);
await assert.rejects(planV20(await archive(clean,0xff6014),own,firmware,assets),/JEDEC/);
await assert.rejects(planV20(own,own,firmware,new Blob([bank])));
firmware[1300]^=1;
await assert.rejects(planV20(own,own,firmware,assets));
console.log("PASS V20 offline ROM diff, known tail, blocked ambiguous identity, active OTA and missing originals");
