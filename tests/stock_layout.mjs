// SPDX-License-Identifier: GPL-3.0-only
// Run after stock.mjs and build-stock.sh for layout, layout-modern and layout-factory.
// Optional Legacy and Modern emulator paths enable the two real factory OTA guests.
import assert from "node:assert/strict";
import {readFileSync,writeFileSync} from "node:fs";
import {execFileSync as run} from "node:child_process";
import {guest} from "./ota_guest.mjs";
import {deviceArchive} from "../web/recovery.js";
import {factoryStage,restartArea,layoutDiagnostics,directOriginal,matchOriginal,layoutPlan,layoutLegacy,layoutModern,layoutFactory,serviceImage,readSnapshot,
  officialImage,targetFor} from "../web/stock-plan.js";
import {loadBuild} from "../web/catalog.js";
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
// A failed official download exposes only the missing input. The verified
// sound bank stays cached while the user supplies the original FWSC.
const defaults=globalThis.fetch;
const fallback=originals(name=>elements[name]??={files:[]});
globalThis.fetch=async url=>{
  if (url===targetFor(23).url) return new Response(read(v20));
  return defaults(url);
};
await assert.rejects(fallback.prepare(()=>{},23),/BlackBox.fwsc/);
assert(!elements["stock-fw-field"].hidden && elements["stock-am4-field"].hidden);
(elements["stock-fw"]??={}).files=[new Blob([read(v23)])];
assert.deepEqual((await fallback.prepare(()=>{},23)).image,assets[23].image);
elements["stock-fw"].files=[];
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
// Stock rewrites the outer JLFS header. OpenPocket/early COMPUTE
// erase just the last 4 KiB sector when retiring BCF00.
function loaderAt(raw,base,bytes) {
  const view=new DataView(raw.buffer,base);
  raw.set(bytes,base);
  view.setUint16(2,65535,true);
  view.setUint32(4,base,true);
  view.setUint32(8,bytes.length,true);
  view.setUint32(12,0xffffff41,true);
  raw.set(new TextEncoder().encode("LOADER.BIN\0"),base+16);
  view.setUint16(0,crc16(raw.subarray(base+2,base+32)),true);
}
// Historical layout services 008/009 require the original LIB4 fixture.
const lib4Version="0.4.9";
const pkg8=(await loadBuild(lib4Version)).image;
const entry8=ufwEntries(pkg8).find(e=>e.type===100);
const oldLoader=pkg8.slice(entry8.off,entry8.off+entry8.len);
const snapshots={};
for (const version of [20,23]) {
  const {start}=targetFor(version);
  const pkg=await loadBuild(lib4Version,version===23);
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
  if (from===20) {
    const retired=empty.slice();
    loaderAt(retired,0xbb000,oldLoader);
    retired.fill(255,0xbc000,0xbd000);
    loaderAt(retired,0xe0000,oldLoader);
    const original=await archive(retired);
    await directOriginal(original);
    assert.match(await layoutDiagnostics(original,to,true),/retired OTA loader at 0xBB000/);
    const plan8=await layoutPlan(original,ufw,options);
    assert.deepEqual(execute(retired,ufw,plan8,"direct20stage"),emptyWant);
    write("direct20",retired);
    write("direct20plan",plan8);
    write("retired.compute-device",original);
    for (const [at,data] of [[0xba000,[1]],[0xbb031,[retired[0xbb031]^1]],[0xbc000,[80,52,74,82]],
        [0xbcd00,[1]],[0xe3d00,[1]],[0xbc000,[85,170,170,85]]]) {
      const bad=retired.slice(); bad.set(data,at);
      const file=await archive(bad);
      await assert.rejects(directOriginal(file));
      await assert.rejects(layoutPlan(file,ufw,options));
    }
    const canceled=empty.slice();
    loaderAt(canceled,0xba000,read("web/factory-v5.bin"));
    const request=canceled.subarray(0xbcf00,0xbcf70);
    request.fill(0);
    request.set([13,90,1,90,65,84],2);
    request.set(new TextEncoder().encode("ota-BlackBox_020"),8);
    request.set([0,208,11,0,173],40);
    request.set([0,160,11],72);
    request.set(new TextEncoder().encode("ota.bin"),88);
    const header=new DataView(request.buffer,request.byteOffset);
    header.setUint16(0,crc16(request.subarray(2,80)),true);
    await assert.rejects(restartArea(canceled),/Active OTA/);
    header.setUint16(0,0,true);
    assert.match(await restartArea(canceled),/retired OTA/);
    request[29]=0x55;
    await assert.rejects(restartArea(canceled),/Unknown/);
    request[29]=0;
    const cancelPlan=await layoutPlan(await archive(canceled),ufw,options);
    assert.deepEqual(execute(canceled,ufw,cancelPlan),emptyWant);
    const mixed=retired.slice();
    mixed.set(canceled.subarray(0xba000,0xbb000),0xba000);
    assert.match(await restartArea(mixed),/0xBA000 and 0xBB000/);
    mixed[0xba050]^=1;
    await assert.rejects(restartArea(mixed),/Unknown/);
    const oldUSB=empty.slice();
    loaderAt(oldUSB,0xe0000,read("web/usb-v4.bin"));
    await directOriginal(await archive(oldUSB));
    oldUSB[0xe0420]^=1;
    await assert.rejects(directOriginal(await archive(oldUSB)),/OTA/);
    const duplicate=empty.slice();
    duplicate.copyWithin(0xbc000,0xbd000,0xbe000);
    assert.match(await restartArea(duplicate),/duplicate of RF/);
    console.log("PASS occupied restart area, canceled loader, primary pin, interrupted preparation and Resume");
  }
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
  const stagedBackup=await archive(staged);
  const product="BlackBox_0"+from;
  await assert.rejects(directOriginal(stagedBackup));
  assert.throws(()=>factoryStage(staged,factory,"BlackBox_019"));
  const old=staged.slice();
  old.set(new TextEncoder().encode("ota-BlackBox_019"),0xbcf08);
  new DataView(old.buffer).setUint16(0xbcf00,crc16(old.subarray(0xbcf02,0xbcf50)),true);
  factoryStage(old,factory,"BlackBox_019");
  const retired=old.slice(); retired.fill(0,0xbcf00,0xbcf02);
  assert.match(await restartArea(retired),/retired OTA/);
  const nativeTransfer=await layoutPlan(stagedBackup,factory,{...assets[from],sourceProduct:product});
  assert.deepEqual(factoryRun(staged,factory,nativeTransfer).slice(0,targetFor(from).start),
    staged.slice(0,targetFor(from).start));
  const transfer=await layoutPlan(stagedBackup,factory,{...options,sourceProduct:product});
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
