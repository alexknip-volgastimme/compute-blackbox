// SPDX-License-Identifier: GPL-3.0-only
// Native SPL/config, RF and BTIF fixtures are synthetic. Run both production
// writers against the real, versioned packages through the OTA wire model.
import {crc32} from "../web/stock-assets.js";
import {saveTransition,recoverTransition,verifyTransition} from "../web/transition.js";
import assert from "node:assert/strict";
import {readFileSync as file,writeFileSync,mkdirSync} from "node:fs";
import {execFileSync as run} from "node:child_process";
import {crc16,sha256hex,ufwEntries,verifyPackage} from "../web/pxpkg.js";
import {deviceArchive,inspectDevice} from "../web/recovery.js";
import {checkNativeBackup,up6,down6,transitionPlan,serviceImage} from "../web/stock-plan.js";
import {encodeLibrary,readLibrary} from "../web/lib6.js";
const path="build/lib6-test/";
mkdirSync(path,{recursive:true});
const save=(name,data)=>writeFileSync(path+name,data);
const load=name=>Uint8Array.from(file(name));
const archive=async bytes=>deviceArchive({bytes,jedec:0x856014,sha256:await sha256hex(bytes)});
async function build(profile,version) {
  const root=version ? "web/firmware/"+version+"/" :
    (process.env.LIB6_TREE??".")+"/build/m12-"+(profile?"modern":"unified")+"/";
  const meta=JSON.parse(file(root+"manifest.json")),entry=meta.packages[version?profile:0];
  return {...await verifyPackage(load(root+entry.file),entry),build:meta.build,version:meta.version,sha256:entry.sha256,profile:entry.profile};
}
for(const modern of [0,1]) {
  const suffix=modern?"modern":"v4";
  const raw=new Uint8Array(run("python3",["-c",
    'import sys;sys.path.insert(0,"tests");from rom_recovery import fixture;sys.stdout.buffer.write(fixture('+(modern?"0x41740":"0x43740")+'))'],{maxBuffer:2<<20}));
  const mac=Uint8Array.of(10,11,12,13,14,15);
  raw.set([crc16(mac)&255,102,96,0,...mac],0xbe000);
  raw.fill(42,0xff000);
  raw.set([77,73,68,49,1,7,8,9,10,11,12,13,3,0,0,0,1,0,0,0],0x9af00);
  new DataView(raw.buffer).setUint32(0x9af14,crc32(raw.subarray(0x9af00,0x9af14)),true);
  const a=await build(modern,"0.8.5-lib6-proxy"),e=await build(modern);
  const start=modern?0x6000:0x4000;
  const fl=ufwEntries(a.image).find(o=>o.type===0);
  raw.set(a.image.subarray(fl.off+start,fl.off+fl.len),start);
  const state=readLibrary(load("build/host/lib6.nor"),"LIB6");
  state.banks=state.banks.slice(0,1);
  const old=encodeLibrary(raw,state,"LIB5").target;
  const up=await serviceImage(load("web/up6-"+suffix+".bin"),up6[modern]);
  const down=await serviceImage(load("web/down6-"+suffix+".bin"),down6[modern]);
  const before=await archive(old);
  const lookup=(version,m)=>build(+m,version);
  assert.equal(await checkNativeBackup(before,lookup),"0.8.5-lib6-proxy");
  const unknown=old.slice();unknown[0x47fff]^=1;
  await assert.rejects(checkNativeBackup(await archive(unknown),lookup));
  const next=await transitionPlan(before,before,up,e);
  const newArchive=await archive(next.target);
  assert.equal((await inspectDevice(newArchive)).layout,"LIB6");
  assert.equal(await checkNativeBackup(newArchive,lookup),"0.8.6-lib6");
  await assert.rejects(transitionPlan(before,before,down,e));
  await assert.rejects(transitionPlan(before,before,up,await build(1-modern)));
  const other=old.slice();other[0xff006]^=1;
  await assert.rejects(transitionPlan(before,await archive(other),up,e));
  for(const s of [0xdf,0xe6,0xee,0xef,0x9a,0xa3,0xa5,0xba,0xbb,0xbc,0xbd,0xbe,0xfd,0xfe,0xff])
    assert.deepEqual(next.target.slice(s*4096,s*4096+4096),old.slice(s*4096,s*4096+4096));
  const check=async(name,src,service,plan,pkg)=>{
    verifyTransition(plan.target,plan,pkg.layout);
    for (const address of [start+257,pkg.layout==="LIB6"?0x53fff:0x47fff,0xe3d00,0xe4f00]) {
      const bad=plan.target.slice();bad[address]^=1;
      assert.throws(()=>verifyTransition(bad,plan,pkg.layout));
    }
    const entries=new Map();
    const folder={entries:()=>entries.entries(),getFileHandle:async name=>({name,getFile:async()=>entries.get(name).getFile()})};
    await saveTransition(folder,"original",await archive(src),plan,pkg,async({name},data)=>{
      entries.set(name,{kind:"file",getFile:async()=>new Blob([data])});
    });
    const files=[src,service,plan.transfer,plan.target].map((data,i)=>{
      const f=name+suffix+"-"+i;save(f,data);return path+f;
    });
    if(process.env.PLAN_ONLY) return;
    const cut=path+name+suffix+".torn";
    run(path+name+suffix,files,{stdio:"inherit",env:{...process.env,UNIFIED_CUT:cut}});
    const interrupted=await archive(load(cut));
    const retry=await recoverTransition(folder,interrupted,service,pkg);
    assert(retry.resume);assert.deepEqual(retry.transfer,plan.transfer);
    await assert.rejects(recoverTransition(folder,interrupted,service,{...pkg,sha256:"wrong"}));
    entries.delete("original.compute-device");
    await assert.rejects(recoverTransition(folder,interrupted,service,pkg));
  };
  for(const v of ["0.8.5-lib6-proxy","0.8.4-dma","0.8.3-fix"]) {
    const b=await build(modern,v);
    const prev=await transitionPlan(newArchive,newArchive,down,b);
    assert.deepEqual(prev.target.slice(0x48000),old.slice(0x48000));
    assert.equal(await checkNativeBackup(await archive(prev.target),lookup),v);
    await check("down",next.target,down,prev,b);
    const again=await archive(prev.target);
    const replay=await transitionPlan(again,again,up,e);
    verifyTransition(replay.target,next,"LIB6");
    if(v!==a.version) await check("up",prev.target,up,replay,e);
  }
  // Leave the original 0.8.5 source for the exhaustive and ROM fixtures.
  await check("up",old,up,next,e);
  console.log("PASS native LIB6 plan and rollback",suffix);
}
