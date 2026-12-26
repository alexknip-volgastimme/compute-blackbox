// SPDX-License-Identifier: GPL-3.0-only
// Run after lib6_transition.mjs, using the migrated fixture for each profile.
import {readFileSync as file,writeFileSync as save} from "node:fs";
import {execFileSync as run} from "node:child_process";
import assert from "node:assert/strict";
import {loadBuild} from "../web/catalog.js";
import {deviceArchive} from "../web/recovery.js";
import {sha256hex,verifyPackage,ufwEntries} from "../web/pxpkg.js";
import {readSnapshot,backupPlan,down6,serviceImage} from "../web/stock-plan.js";
const load=path=>Uint8Array.from(file(path));
globalThis.fetch=async path=>new Response(file("web/"+path));
for(const modern of [0,1]) {
  const name=modern?"modern":"v4",path="build/lib6-test/",base=path+"ota-"+name;
  const target=await loadBuild("0.8.6-lib6",modern);
  const bytes=load(path+"up"+name+"-3");
  const archive=await deviceArchive({bytes,jedec:0x856014,sha256:await sha256hex(bytes)});
  const snapshot=await readSnapshot(archive,"",[]);
  assert.equal(snapshot.product,target.product);
  const service=await serviceImage(load("web/down6-"+name+".bin"),down6[modern]);
  const restore=await backupPlan(snapshot,archive,service);
  assert(restore.transfer.length>1048576);
  save(base+".plan",restore.transfer);
  run(path+"down"+name,[path+"up"+name+"-3",path+"down"+name+"-1",base+".plan",path+"up"+name+"-3"],{stdio:"inherit"});
  run("cc",["-O2","-std=c11","-DCOMPUTE_M6=1","-DCOMPUTE_UNIFIED=1","-DCOMPUTE_MODERN="+modern,
    "-DCOMPUTE_LIB6=1","-DCOMPUTE_DUAL=1","-DMODEL_PROFILE="+modern,"tests/stock.c","-o",base],{stdio:"inherit"});
  const exec=(...args)=>run(base,args,{stdio:"inherit",env:{...process.env,STOCK_FOCUSED:"1"}});
  save(base+".nor",bytes);
  for(const incompatible of [await loadBuild("0.8.6-lib6",!modern),await loadBuild("0.8.5-lib6-proxy",modern)]) {
    save(base+".wrong",incompatible.image);
    exec(base+".nor",base+".wrong");
  }
  save(base+".image",target.image);
  exec(base+".nor",base+".image","retry",base+".result");
  exec(base+".nor",base+".image","bridge",base+".result");
  assert.deepEqual(load(base+".result"),bytes);
  const dir="web/firmware/0.8.6-lib6/";
  const prior=JSON.parse(file(dir+"manifest-4b63ff3348ca.json")).packages[modern];
  const old=await verifyPackage(load(dir+prior.file),prior);
  const flash=ufwEntries(old.image).find(o=>o.type===0);
  const previous=bytes.slice();
  previous.set(old.image.subarray(flash.off+prior.appStart,flash.off+flash.len),prior.appStart);
  assert.notDeepEqual(previous,bytes);
  save(base+".prior",previous);
  exec(base+".prior",base+".image","bridge",base+".refreshed");
  assert.deepEqual(load(base+".refreshed"),bytes);
  console.log("PASS 4b63ff3348ca to "+target.build+" with exact final NOR",name);
  console.log("PASS LIB6 OTA, same-device restore, mismatched layout and profile",name);
}
