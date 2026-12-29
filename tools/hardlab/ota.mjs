// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {setTimeout as wait} from "node:timers/promises";
import {join,resolve} from "node:path";
import {ufwEntries} from "../../web/pxpkg.js";
import {checkRefresh} from "../../web/storage.js";
import {connect,live} from "./device.mjs";
import {packageFor,root,read} from "./safety.mjs";
import {info,reboot} from "./diagnostic.mjs";
import {snapshot} from "./telemetry.mjs";

function section(pkg,type) {
  const e=ufwEntries(pkg.image).find(e=>e.type===type);
  assert(e && e.crcOk);
  return pkg.image.subarray(e.off,e.off+e.len);
}

export function checkBoot(next,expected,original,state) {
  assert.equal(next.protocol,original.identity.protocol);
  for(const k of ["profile","abi","layout"])
    assert.equal(next.firmware[k],original.identity.firmware[k]);
  for(const k of ["version","build"]) assert.equal(next.firmware[k],expected[k]);
  assert(state.dma && !state.missing,"Verify audio and preset after reboot");
  for(const k of ["rev","active","scene","masks","ids","bank","library"])
    assert.deepEqual(state[k],original.state[k],"Booted but configuration changed: "+k);
}

export async function reconnect(expected,experimental,original) {
  let last;
  for(let i=0;i<20;i++) {
    await wait(750);
    let next;
    try { next=await connect(); }
    catch(e) { last=e; continue; }
    try {
      if(next.identity.loader) throw Error("Loader active. No automatic reflash.");
      const state=await live(next);
      checkBoot(next.identity,expected,original,state);
      if(experimental) await info(next.link);
      return {identity:next.identity,state};
    } finally { next.close(); }
  }
  throw last || Error("No handshake after reboot");
}

export async function update(d,b,target,dry=false) {
  const {identity}=d;
  const current=await snapshot(d);
  assert(!(current.current.services&12),"Close USB Audio before OTA");
  const temporary=target==="reboot" && current.state.active===254 && !current.state.ids.some(Boolean);
  assert(!current.state.dirty && (temporary || current.state.active<40) && !b.baseline.state.dirty);
  if(!temporary) assert.equal(current.state.rev,b.baseline.state.rev,"Recall original configuration first");
  assert.equal(current.state.library,b.baseline.state.library);
  assert.equal(current.state.bank,b.baseline.state.bank);
  if(target==="reboot") {
    assert(!dry);
    await reboot(d.link);
    d.close();
    return reconnect(identity.firmware,true,b.baseline);
  }
  const back=target==="rollback",candidate=target==="candidate";
  const variant=identity.firmware.profile==="Legacy"?"m12-unified":"m12-modern";
  const dir=resolve(root,"build/hardlab",candidate?"control":"hardlab",variant);
  const next=back?b.rollback:await packageFor(join(dir,"manifest.json"),identity);
  const {manifest,pkg,entry}=next;
  assert(back || candidate || target==="diagnostic","Unknown local package");
  assert.equal(manifest.version,b.rollback.manifest.version);
  assert.equal(pkg.product,identity.protocol);
  assert.deepEqual(section(pkg,100),section(b.rollback.pkg,100),"Loader differs from rollback");
  if(!back) {
    assert.notEqual(manifest.build,b.rollback.manifest.build);
    assert.equal(entry.file,candidate?"CONTROL-BlackBox.fwsc":"HARDLAB-BlackBox.fwsc");
    const report=read(join(dir,"preflight.json"));
    assert(report.sha256===entry.sha256 && report.original===b.rollback.entry.sha256 &&
           report.backup===b.ready.sha256 && report.build===manifest.build && report.status==="PASS","Run preflight for this pair");
  }
  if(manifest.build===identity.firmware.build || dry)
    return {written:false,target:manifest.build,sha256:entry.sha256};
  await checkRefresh(d.link);
  const after=await live(d);
  assert(after.dma && !after.dirty && after.rev===current.state.rev && after.bank===current.state.bank &&
    after.library===current.state.library,"State changed during storage check");
  try {
    await d.updater.installOn(d.dev,pkg.image,pkg.product,(step,n)=>{
      if(step==="loader" || step==="reboot") d.close();
      if(!n || typeof n!=="number" || n%250===0) console.error(step,n??"");
    });
  } catch(e) {
    d.close();
    await wait(1500);
    const probe=await connect().catch(()=>null);
    const state=probe?.identity;
    probe?.close();
    throw Error(e.message+" Current state "+JSON.stringify(state??"unknown")+". No automatic retry.");
  }
  d.close();
  return reconnect(manifest,!back && !candidate,b.baseline);
}
