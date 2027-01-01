// SPDX-License-Identifier: GPL-3.0-only
// node tests/nor_compatibility.mjs /path/to/BlackBox_020.fwsc
// No pedal data. Recreate #27 from the verified vendor package and synthetic RF.
import {readFileSync,writeFileSync,mkdirSync} from "node:fs";
import {execFileSync} from "node:child_process";
import assert from "node:assert/strict";
import {loadBuild} from "../web/catalog.js";
import {deviceArchive} from "../web/recovery.js";
import {crc16,sha256hex,logicalImage,ufwEntries} from "../web/pxpkg.js";
import {currentService,revisionPaths,serviceRole,serviceImage,lib6Factory,lib5Factory,nativeFactory,
  layoutFactory,factoryStage,restartArea,migrationSource,migrationPlan,officialImage} from "../web/stock-plan.js";
import {factorySource,servicePaths,modernHint} from "../web/stock.js";
const read=p=>new Uint8Array(readFileSync(p));
globalThis.fetch=async p=>new Response(read("web/"+p));
const build=await loadBuild(process.argv[3]??"0.8.8");
const EB=0xeb6014;
const pinned=id=>serviceImage(read("web/"+servicePaths[id]),id);
assert.equal(currentService(lib6Factory),"ota-COMPUTE-Factory_015");
for (const id of Object.keys(revisionPaths)) {
  if (id!==lib6Factory) assert.equal(currentService(serviceRole(id)),id);
  if (id!==lib6Factory) assert.notEqual(serviceRole(id),id);
  assert.equal(modernHint({text:id}),modernHint({text:serviceRole(id)}));
  await pinned(id);
  if (id!==lib6Factory) await assert.rejects(serviceImage(read("web/"+servicePaths[id]),serviceRole(id)));
}
for (const v of ["008","009","016","017","019","020","021","022","023"])
  assert(factorySource({text:"BlackBox_"+v}));
for (const text of ["BlackBox_000","BlackBox_970","PocketX_020","BlackBox_020a"])
  assert(!factorySource({text}));
const ascii=s=>new TextEncoder().encode(s);
const view=p=>new DataView(p.buffer,p.byteOffset,p.byteLength);
const set16=(p,i,n)=>view(p).setUint16(i,n,true);
const set32=(p,i,n)=>view(p).setUint32(i,n,true);
const archive=async (bytes,jedec=EB)=>deviceArchive({bytes,jedec,sha256:await sha256hex(bytes)});
const v20=read(process.argv[2]), image=await officialImage(v20,20);
const v20Logical=logicalImage(v20);
const otaEntry=ufwEntries(v20Logical).find(e=>e.type===100);
assert(otaEntry.crcOk);
const ota=v20Logical.subarray(otaEntry.off,otaEntry.off+otaEntry.len);
const saved=0xbd000, restart=0xbcf00, factory=0xba000;

function sealRestart(raw,length) {
  set32(raw,restart+0x2c,length);
  set16(raw,restart,crc16(raw.subarray(restart+2,restart+80)));
}

function header(raw,address,length) {
  set16(raw,address+2,0xffff);
  set32(raw,address+4,address);
  set32(raw,address+8,length);
  set32(raw,address+12,0xffffff41);
  raw.set(ascii("LOADER.BIN\0SHA-2"),address+16);
  set16(raw,address,crc16(raw.subarray(address+2,address+32)));
}

function journal(raw,length,address=saved) {
  raw.fill(255,address,address+4096);
  set32(raw,address,0x55aaaa55);
  let end=address+4;
  for (const [key,size] of [[106,2],[107,7],[108,20],[187,68],[321,length-121]]) {
    const data=new Uint8Array(size).fill(0xff);
    data[0]=(key+1)&255;
    if(key===187) set16(data,64,crc16(data.subarray(0,64)));
    set32(raw,end,(size<<20)|(key<<8)|(crc16(data)&255));
    raw.set(data,end+4);
    end+=4+size;
  }
  assert.equal(end-address,length);
}

const direct=new Uint8Array(0x100000).fill(255);
direct.set(image);
journal(direct,173,0xa5000);
const btif=ascii("MockBT");
direct.set([crc16(btif)&255,0x66,0x60,0,...btif],0xbe000);

function fixture(ufw,n=512) {
  const raw=direct.slice();
  raw.fill(255,0xa5000,0xa6000);
  raw.set(ufw.subarray(1024),factory);
  header(raw,factory,ufw.length-1024);
  raw.fill(0,restart,restart+112);
  raw.set([13,90,1,90,65,84],restart+2);
  raw.set(ascii("ota-BlackBox_020"),restart+8);
  set32(raw,restart+40,saved);
  set32(raw,restart+72,factory);
  raw.set(ascii("ota.bin"),restart+88);
  journal(raw,n);
  sealRestart(raw,n);
  raw.set(ota.subarray(32,4096),0xb7020);
  raw.set(ota.subarray(32,8192),0xb8020);
  header(raw,0xb7000,ota.length);
  header(raw,0xb8000,ota.length);
  return raw;
}
for (const role of [nativeFactory,lib5Factory,lib6Factory,layoutFactory]) {
  const service=await pinned(currentService(role));
  for (const n of [173,512,4093,4096]) {
    const raw=fixture(service,n);
    factoryStage(raw,service,"BlackBox_020");
    raw.fill(0,restart,restart+2);
    assert.match(await restartArea(raw),/retired OTA/);
    raw[factory+85]^=1;
    await assert.rejects(restartArea(raw));
  }
}
const service=await pinned(currentService(lib6Factory)),raw=fixture(service);
const source=await archive(raw);
for (const chip of [0x856014,0xef4014,0xc84014,0xc22014,EB,0xb36014]) {
  const src=await archive(raw,chip);
  const plan=await migrationPlan(src,src,service,build,true);
  assert.equal(view(plan.transfer).getUint32(0x100008,true),chip);
}
for (const chip of [0x123414,0x006014,0xff6014,0xeb4014])
  await assert.rejects(migrationSource(await archive(raw,chip),service,true),/NOR/);
for (const chip of [0x856013,0xb36015,0,0xffffff])
  await assert.rejects(archive(raw,chip));
const old=await pinned(lib5Factory),previous=fixture(old,173);
await migrationSource(await archive(previous,0x856014),old,true);
await assert.rejects(migrationSource(await archive(previous),old,true),/NOR/);
for (const end of [0xb8000,0xba000]) {
  const alternate=raw.slice();
  alternate.fill(255,0xb7000,end);
  await migrationSource(await archive(alternate),service,true);
}
for (const offset of [1,0x4004,0xa7000,0xb7001,0xb7050,0xb8006,0xb8050,0xb9500,
  0xba068,restart,restart+90,restart+130,saved,saved+15,saved+700,0xbe004]) {
  const bad=raw.slice();bad[offset]^=1;
  await assert.rejects(migrationSource(await archive(bad),service,true),undefined,offset.toString(16));
}
for (const change of [
  b=>b.fill(255,0xb8000,0xb9000),
  b=>b.fill(255,0xb9000,0xba000),
  b=>header(b,0xb7000,ota.length+1),
  b=>{b[0xb801d]^=1;set16(b,0xb8000,crc16(b.subarray(0xb8002,0xb8020)));},
  b=>sealRestart(b,173),
  b=>{set32(b,restart+40,0xa5000);sealRestart(b,512);},
  b=>{set32(b,saved+4,0xfff00000);sealRestart(b,512);},
  b=>b.fill(255,saved,saved+4096),
]) {
  const bad=raw.slice(); change(bad);
  await assert.rejects(migrationSource(await archive(bad),service,true));
}
const {transfer}=await migrationPlan(source,source,service,build,true);
assert.deepEqual([...transfer.slice(0x100018,0x10001c)],[2,6,0,4]);
await assert.rejects(migrationPlan(source,source,service,await loadBuild("0.8.8",true),true),/profile/);
await assert.rejects(migrationPlan(source,source,service,await loadBuild("0.8.3-fix"),true),/LIB5/);
const priorService=await pinned(currentService(lib5Factory)),priorSource=await archive(fixture(priorService));
await assert.rejects(migrationPlan(priorSource,priorSource,priorService,build,true),/LIB5/);
const pin=transfer.subarray(0x100420,0x100440),live=raw.slice();
live.set(pin,0xbcd00);
const resume=async b=>migrationPlan(source,await archive(b),service,build,true);
assert((await resume(live)).resume);
live[0x4104]^=1;
await assert.rejects(resume(live),/pin/);
live.set(pin.map(v=>255-v),0xbcd20);
assert((await resume(live)).resume);
live[0xff040]^=1;
await assert.rejects(resume(live),/Protected/);
// A torn 014 pin predates the package receipt. Only the exact original
// source (apart from the compatible tag bits) may reach confirmation.
const oldWriter=await pinned(lib6Factory),oldStage=fixture(oldWriter);
const oldBackup=await archive(oldStage);
const oldPlan=await migrationPlan(oldBackup,oldBackup,oldWriter,build,true);
oldStage.set(oldPlan.transfer.slice(0x100420,0x100424),0xbcd00);
assert((await migrationPlan(oldBackup,await archive(oldStage),oldWriter,build,true)).resume);
oldStage[0x4104]^=1;
await assert.rejects(migrationPlan(oldBackup,await archive(oldStage),oldWriter,build,true),/pin/);
const dir="build/nor-test/";
mkdirSync(dir,{recursive:true});
writeFileSync(dir+"staged",raw);
writeFileSync(dir+"transfer",transfer);
execFileSync("cc",["-O2","-DCOMPUTE_STOCK=2","-DCOMPUTE_M6=1","-DCOMPUTE_SERVICE_V3=1",
  "-DCOMPUTE_SERVICE_V4=1","-DCOMPUTE_SERVICE_LIB6=1","-DCOMPUTE_MODERN=1","-DFROM_V20=1","-DFACTORY_015=1",
  "tests/factory_nor.c","-o",dir+"factory"],{stdio:"inherit"});
execFileSync(dir+"factory",[dir+"staged",dir+"transfer"],{stdio:"inherit"});
console.log("PASS service pins, geometry, #27 fragments, VM boundaries, corruption and factory resume");

// #56. Independent source checks and recovery from a verified staged backup.
const {issue56}=await import("./issue56.mjs");
for (const length of [173,631,0xf00]) {
  const prior=await issue56(fixture(service,130),v20,length);
  const backup=await archive(prior);
  const plan=await migrationPlan(backup,backup,service,build,true);
  assert(plan.target.subarray(0xb2000,0xbd000).every(v=>v===255));
  if (length!==631) continue;
  const mutate=async change=>{
    const bad=prior.slice();
    change(bad);
    await assert.rejects(migrationSource(await archive(bad),service,true));
  };
  for (const offset of [0xb1000,0xb2000,0xb2004,0xb201f,0xb2021,0xb4015,0xb6fff,0xb7000,
    0xb7010,0xb7eff,0xb7f00,0xb7f58,0xb7f70,0xb8000,0xb8020,0xb9000,0xba030,0xbcf00,0xbd011])
    await mutate(b=>b[offset]^=1);
  for (const a of [8,40,44,72]) await mutate(b=>{
    b[0xb7f00+a]^=1;
    set16(b,0xb7f00,crc16(b.subarray(0xb7f02,0xb7f50)));
  });
  const active=prior.slice(),tag=plan.transfer.slice(0x100420,0x100440);
  const retry=async (bytes,original=backup,pkg=build,writer=service)=>
    migrationPlan(original,await archive(bytes),writer,pkg,true);
  active.set(tag.subarray(0,4),0xbcd00);
  await assert.rejects(retry(active),/pin/);
  assert((await migrationPlan(backup,await archive(active),service,build,true,true,build.sha256)).resume);
  active.set(tag,0xbcd00);
  assert((await retry(active)).resume);
  active.set(tag.map(v=>255-v),0xbcd20);
  for (let a=0xb2000;a<=0xba000;a+=4096) {
    active.fill(255,0xb2000,a);
    assert.deepEqual((await retry(active)).transfer,plan.transfer);
    if (a===0xb7000) {
      assert.deepEqual(active.slice(a,a+4096),prior.slice(a,a+4096));
      const wrong=prior.slice(); wrong[0xc0020]^=1;
      await assert.rejects(retry(active,await archive(wrong)),/pin/);
      await assert.rejects(retry(active,backup,await loadBuild("0.8.9")),/pin/);
      await assert.rejects(retry(active,backup,build,await pinned(lib6Factory)));
      for (const i of [0x100,0xb3000,0xb8001,0xbcd01,0xbd010,0xbe004,0xdf020,0xff040]) {
        const damaged=active.slice(); damaged[i]^=1;
        await assert.rejects(retry(damaged));
      }
    }
    if (a<0xba000) {
      active.fill(255,a,a+2031);
      assert((await retry(active)).resume);
    }
  }
  writeFileSync(dir+"issue56",prior);
  writeFileSync(dir+"issue56-transfer",plan.transfer);
  execFileSync(dir+"factory",[dir+"issue56",dir+"issue56-transfer"],{stdio:"inherit"});
}
console.log("PASS #56 full payload, journals, tamper rejection and erase boundaries");
