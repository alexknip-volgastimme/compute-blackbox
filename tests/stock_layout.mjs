// SPDX-License-Identifier: GPL-3.0-only
// Run after stock.mjs and build-stock.sh for layout, layout-modern and layout-factory.
// Optional Legacy and Modern emulator paths enable the two real factory OTA guests.
import assert from "node:assert/strict";
import {readFileSync,writeFileSync} from "node:fs";
import {execFileSync as run} from "node:child_process";
import {guest} from "./ota_guest.mjs";
import {deviceArchive} from "../web/recovery.js";
import {layoutDiagnostics,directOriginal,matchOriginal,layoutPlan,layoutLegacy,layoutModern,layoutFactory,serviceImage,readSnapshot,
  officialImage,targetFor} from "../web/stock-plan.js";
import {loadBuild,defaultVersion} from "../web/catalog.js";
import {crc16,sha256hex,ufwEntries} from "../web/pxpkg.js";
import {expandLibrary} from "../web/unified.js";
import {originals} from "../web/stock.js";

const dir="build/stock-test/", read=p=>new Uint8Array(readFileSync(p));
const write=(name,bytes)=>writeFileSync(dir+name,bytes);
const archive=async bytes=>deviceArchive({bytes,jedec:0x856014,sha256:await sha256hex(bytes)});
const [, ,v20,v23,zip,legacy,modern]=process.argv;
const paths={20:v20,23:v23}, emu={20:legacy,23:modern};
const service=(variant,id)=>serviceImage(read("build/layout"+variant+"/stock-020.bin"),id);
const factory=await service("-factory",layoutFactory);
write("layout-ufw",factory);
const elements={}, ui=originals(name=>elements[name]??={files:[]});
const calls=[];
globalThis.fetch=async url=>{
  if (!url.startsWith("https:")) return new Response(read("web/"+url));
  calls.push(url);
  return new Response(read(url===targetFor(20).url?v20:url===targetFor(23).url?v23:zip));
};
const assets={};
for (const version of [20,23,20]) assets[version]={...await ui.prepare(()=>{},version),version};
assert.equal(calls.length,3);
await assert.rejects(officialImage(read(v23),20));
// The manufacturer's file can change without notice. A good ZIP must
// survive the failed attempt, and only the missing FWSC may be requested.
const defaults=globalThis.fetch;
let archiveAvailable=false;
const fallback=originals(name=>elements[name]??={files:[]});
globalThis.fetch=async url=>{
  if (url===targetFor(23).url) return new Response(read(v20));
  if (url===targetFor(23).archive)
    return archiveAvailable ? new Response(read(v23)) : new Response(null,{status:503});
  return defaults(url);
};
await assert.rejects(fallback.prepare(()=>{},23),/BlackBox.fwsc/);
assert(!elements["stock-fw-field"].hidden && elements["stock-am4-field"].hidden);
archiveAvailable=true;
assert.deepEqual((await fallback.prepare(()=>{},23)).image,assets[23].image);
assert.equal(calls.length,4);
globalThis.fetch=defaults;
const seed=read(dir+"out");
const compile=(variant,flags)=>{
  const bin=dir+"layout"+variant;
  run("cc",["-O2","-std=c11","-DCOMPUTE_LAYOUT=1","-DCOMPUTE_STOCK=2","-DCOMPUTE_M6=1",
    "-DCOMPUTE_SERVICE_V3=1","-DCOMPUTE_SERVICE_V4=1",...flags,"tests/stock.c","-o",bin]);
  return (source,ufw,transfer,stageFile)=>{
    write("in",source); write("ufw",ufw); write("plan",transfer);
    run(bin,["in","ufw","plan","result",...(stageFile?[stageFile]:[])].map(name=>dir+name),{stdio:"inherit"});
    return read(dir+"result");
  };
};
const factoryRun=compile("factory",["-DFROM_V20=1","-DCOMPUTE_MODERN=1"]);
const snapshots={};
for (const version of [20,23]) {
  const {start}=targetFor(version);
  const pkg=await loadBuild(defaultVersion,version===23);
  const flash=ufwEntries(pkg.image).find(e=>!e.type);
  const raw=expandLibrary(seed,false,true);
  raw.set(assets[version].image.subarray(0,start));
  raw.set(pkg.image.subarray(flash.off+start,flash.off+flash.len),start);
  raw.fill(255,0xa5000,0xbd000);
  raw.fill(255,0xe0000,0xe5000);
  if (version===23) raw.fill(255,0xa3000,0xa4000);
  snapshots[version]=await readSnapshot(await archive(raw),"",[]);
}
for (const from of [20,23]) {
  const to=43-from, {vm}=targetFor(to), options=assets[to];
  const raw=snapshots[from].raw;
  const ufw=from===20 ? await service("",layoutLegacy) : await service("-modern",layoutModern);
  const execute=compile(String(from),["-DCOMPUTE_UNIFIED=1","-DCOMPUTE_MODERN="+Number(from===23)]);
  const copy=await archive(raw);
  const initial=await directOriginal(copy);
  await matchOriginal(initial,copy);
  const stagedCopy=raw.slice();
  stagedCopy[0xe0000]=0;
  await assert.rejects(directOriginal(await archive(stagedCopy)),/OTA/);
  const unrelated=raw.slice();
  unrelated[0xff040]^=1;
  await assert.rejects(matchOriginal(initial,await archive(unrelated)),/does not match/);
  const badHash=copy.slice();
  badHash[100]^=1;
  await assert.rejects(directOriginal(badHash));
  const plan=await layoutPlan(copy,ufw,options);
  assert(plan.subarray(0xbd000,0xbf000).every(x=>!x) && plan.subarray(0xfd000,0x100000).every(x=>!x));
  const result=execute(raw,ufw,plan);
  const want=raw.slice();
  want.set(options.image);
  want.fill(255,vm,0xbd000);
  want.copyWithin(vm,0xbd000,0xbe000);
  want.set(options.bank,0xbf000);
  assert.deepEqual(result,want);
  assert.match(await layoutDiagnostics(copy,to,true),/key_mac: present/);
  const empty=raw.slice();
  empty.fill(255,0xff000);
  const emptyCopy=await archive(empty);
  const report=await layoutDiagnostics(emptyCopy,to,true);
  assert.match(report,/RF journal: 0xBD000\nRF checksums: valid\nBTIF: valid\nkey_mac: empty$/);
  await matchOriginal(await directOriginal(emptyCopy),emptyCopy);
  await assert.rejects(matchOriginal(initial,emptyCopy),/does not match/);
  const emptyPlan=await layoutPlan(emptyCopy,ufw,options);
  const emptyWant=want.slice(); emptyWant.fill(255,0xff000);
  assert.deepEqual(execute(empty,ufw,emptyPlan,"direct"+from+"stage"),emptyWant);
  write("direct"+from+"plan",emptyPlan);
  write("direct"+from+"service",ufw);
  write("direct"+from,empty);
  write("empty"+to,emptyWant);
  write("empty"+from+".compute-device",emptyCopy);
  const missing=empty.slice(); missing.fill(255,0xbd000,0xbe000);
  await assert.rejects(layoutPlan(await archive(missing),ufw,options),/radio calibration/);
  const badBT=empty.slice(); badBT[0xbe004]^=1;
  await assert.rejects(layoutPlan(await archive(badBT),ufw,options),/BTIF/);
  if (from===20) {
    const conflicting=empty.slice();
    conflicting.copyWithin(0xa3000,0xbd000,0xbe000);
    conflicting[0xa3008]^=1;
    conflicting[0xa3004]=crc16(conflicting.subarray(0xa3008,0xa300a))&255;
    await assert.rejects(layoutPlan(await archive(conflicting),ufw,options),/Conflicting radio/);
    for (const a of [0xa3000,0xa5000]) {
      const moved=missing.slice(); moved.set(raw.subarray(0xbd000,0xbe000),a);
      const movedCopy=await archive(moved);
      await matchOriginal(await directOriginal(emptyCopy),movedCopy);
      const movedPlan=await layoutPlan(movedCopy,ufw,options);
      const expected=emptyWant.slice(); expected.fill(255,0xbd000,0xbe000);
      assert.deepEqual(execute(moved,ufw,movedPlan),expected);
      write("moved"+a.toString(16),moved);
      write("moved"+a.toString(16)+".tr",movedPlan);
    }
  }
  console.log("PASS direct",from,"→",to,"empty/present key_mac, protected sectors and RF checks");
  if (from===23) {
    for (const a of ["a3000","a5000"]) {
      const own=await readSnapshot(await archive(read(dir+"moved"+a)),"",[]);
      const restored=execute(empty,ufw,await layoutPlan(emptyCopy,ufw,{snapshot:own}));
      const expected=own.raw.slice();
      expected.fill(255,0xa3000,0xa4000);
      expected.fill(255,0xa5000,0xa6000);
      expected.set(empty.subarray(0xbd000,0xbe000),0xbd000);
      assert.deepEqual(restored,expected);
    }
  }
  const damaged=raw.slice(); damaged[0xbd013]^=1;
  const damagedCopy=await archive(damaged);
  await assert.rejects(layoutPlan(damagedCopy,ufw,options),/RF/);
  assert.match(await layoutDiagnostics(damagedCopy,to,true),/RF checksums: failed/);
  await assert.rejects(layoutPlan(copy,ufw,assets[from]),/unchanged/);
  const snapshot=snapshots[to];
  const other=snapshot.raw.slice(); other[0xff040]^=1;
  await assert.rejects(layoutPlan(copy,ufw,{snapshot:{...snapshot,raw:other}}),/identity/);
  await assert.rejects(layoutPlan(copy,ufw,{snapshot:{...snapshot,staged:true}}),/direct/);
  const restored=execute(raw,ufw,await layoutPlan(copy,ufw,{snapshot}));
  const own=snapshot.raw.slice();
  own.fill(255,0xa3000,0xa4000);
  assert.deepEqual(restored,own);
  console.log("PASS COMPUTE",from,"→",to,"stock, own LIB4 rollback, identity and interrupted writes");
  if (!emu[from]) continue;
  const firmware=paths[from], path="lay"+from;
  const {stage,handoff}=guest(emu[from],firmware,dir);
  const source=seed.slice();
  source.set(assets[from].image);
  source.fill(255,0xff000);
  source.fill(255,targetFor(from).vm,0xbd000);
  source.copyWithin(targetFor(from).vm,0xbd000,0xbe000);
  write(path+"-input",source);
  await stage("BlackBox_0"+from,{firmware,flash_in:dir+path+"-input",stock_probe:dir+path},factory,0xe0000000);
  const staged=read(dir+path);
  await assert.rejects(directOriginal(await archive(staged)));
  await matchOriginal(await directOriginal(emptyCopy),await archive(staged));
  await matchOriginal(await directOriginal(await archive(source)),await archive(staged));
  const transfer=await layoutPlan(await archive(staged),factory,options);
  write(path+".tr",transfer);
  const expected=factoryRun(staged,factory,transfer);
  await stage(layoutFactory,{firmware,flash_in:dir+path,ram_service:handoff(path,0xbcf00,factory),
    stock_probe:dir+path+"out"},transfer,0xf0000000);
  assert.deepEqual(read(dir+path+"out"),expected);
  assert.deepEqual(expected.slice(0,vm),options.image);
  assert.deepEqual(expected.slice(vm,vm+4096),staged.slice(0xbd000,0xbe000));
  assert.deepEqual(expected.slice(0xbd000,0xbf000),staged.slice(0xbd000,0xbf000));
  assert.deepEqual(expected.slice(0xfd000),staged.slice(0xfd000));
  await guest(emu[to],paths[to],dir).stage("BlackBox_0"+to,{firmware:paths[to],
    flash_in:dir+path+"out",stock_probe:dir+path+"boot"});
  console.log("PASS factory guest",from,"→",to,"physical NOR and MIDI restart");
}
