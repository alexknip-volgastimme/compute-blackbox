// SPDX-License-Identifier: GPL-3.0-only
// Run after lib6_transition.mjs, using the migrated fixture for each profile.
import {readFileSync as file,writeFileSync as save} from "node:fs";
import {execFileSync as run} from "node:child_process";
import assert from "node:assert/strict";
import {loadBuild,defaultVersion,previousVersion,installerChoices} from "../web/catalog.js";
import {deviceArchive} from "../web/recovery.js";
import {sha256hex,verifyPackage,ufwEntries} from "../web/pxpkg.js";
import {checkNativeBackup,readSnapshot,backupPlan,down6,serviceImage,revisionPaths,currentService} from "../web/stock-plan.js";
const load=path=>Uint8Array.from(file(path));
globalThis.fetch=async path=>new Response(file("web/"+path));
for(const modern of [0,1]) {
  const name=modern?"modern":"v4",path="build/lib6-test/",base=path+"ota-"+name;
  const target=await loadBuild("0.8.6-lib6",modern);
  const migrated=load(path+"up"+name+"-3"), start=modern ? 0x6000 : 0x4000;
  function withApplication(pkg,source=migrated) {
    const bytes=source.slice(), flash=ufwEntries(pkg.image).find(o=>o.type===0);
    bytes.set(pkg.image.subarray(flash.off+start,flash.off+flash.len),start);
    return bytes;
  }
  const bytes=withApplication(target);
  const archive=await deviceArchive({bytes:migrated,jedec:0x856014,sha256:await sha256hex(migrated)});
  const snapshot=await readSnapshot(archive,"",[]);
  assert.equal(snapshot.product,target.product);
  const id=currentService(down6[modern]);
  const service=await serviceImage(load("web/"+revisionPaths[id]),id);
  assert.deepEqual(service,load(path+"down"+name+"-1"));
  const restore=await backupPlan(snapshot,archive,service);
  assert(restore.transfer.length>1048576);
  save(base+".plan",restore.transfer);
  run(path+"down"+name,[path+"up"+name+"-3",path+"down"+name+"-1",base+".plan",path+"up"+name+"-3"],{stdio:"inherit"});
  run("cc",["-O2","-std=c11","-DCOMPUTE_M6=1","-DCOMPUTE_UNIFIED=1","-DCOMPUTE_MODERN="+modern,
    "-DCOMPUTE_LIB6=1","-DCOMPUTE_DUAL=1","-DMODEL_PROFILE="+modern,"tests/stock.c","-o",base],{stdio:"inherit"});
  const exec=(...args)=>run(base,args,{stdio:"inherit",env:{...process.env,STOCK_FOCUSED:"1"}});
  const current=await loadBuild("0.9.4",modern),wide=load(path+"llp6-"+name);
  for(const previous of [0,1]) {
    const from=await loadBuild("0.9.3",modern,previous);
    save(base+".nor",withApplication(from,wide));
    save(base+".image",current.image);
    exec(base+".nor",base+".image","bridge",base+".result");
    assert.deepEqual(load(base+".result"),withApplication(current,wide));
    console.log("PASS occupied LIB6",name,from.build,"→",current.build);
  }
  const cached=await loadBuild("0.9.5-fix",modern);
  const named=await loadBuild("0.9.6",modern), archived=await loadBuild("0.9.7",modern);
  const active=await loadBuild(defaultVersion,modern), second=await loadBuild(previousVersion,modern);
  const routes=[[current,cached],[cached,current],[named,archived],[archived,named]];
  const dev=await loadBuild(installerChoices.current,modern);
  for (const old of [active,await loadBuild("0.9.9e",modern),await loadBuild("0.9.9f",modern)]) {
    routes.push([old,dev],[dev,old]);
    save(base+".nor",withApplication(old,wide));
    save(base+".image",dev.image);
    exec(base+".nor",base+".image","recover",base+".result");
  }
  if(active.version!==archived.version) routes.push([named,active],[second,active],[active,second]);
  for(const [from,to] of routes) {
    save(base+".nor",withApplication(from,wide));
    save(base+".image",to.image);
    exec(base+".nor",base+".image","bridge",base+".result");
    const updated=load(base+".result");
    assert.deepEqual(updated,withApplication(to,wide));
    const capture=async()=>deviceArchive({bytes:updated,jedec:0x856014,sha256:await sha256hex(updated)});
    assert.equal(await checkNativeBackup(await capture(),loadBuild),to.version);
    updated[start+0x180]^=1;
    await assert.rejects(checkNativeBackup(await capture(),loadBuild));
    console.log("PASS occupied LLP6",name,from.build,"→",to.build);
  }
  const next=await loadBuild("0.8.8",modern);
  for(const old of [target,await loadBuild("0.8.7-switching",modern)]) {
    for(const [from,to] of [[old,next],[next,old]]) {
      save(base+".nor",withApplication(from));
      save(base+".image",to.image);
      exec(base+".nor",base+".image","bridge",base+".result");
      assert.deepEqual(load(base+".result"),withApplication(to));
      console.log("PASS occupied LIB6",name,from.version,"→",to.version);
    }
  }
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
