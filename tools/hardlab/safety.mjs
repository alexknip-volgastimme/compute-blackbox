// SPDX-License-Identifier: GPL-3.0-only
import {mkdirSync,readFileSync,writeFileSync} from "node:fs";
import {resolve,dirname,join,basename} from "node:path";
import {fileURLToPath} from "node:url";
import {makeBackup,parseBackup,verifyRestore,prepareRestore,restore} from "../../web/storage.js";
import {verifyPackage} from "../../web/pxpkg.js";
import assert from "node:assert/strict";
import {setTimeout as wait} from "node:timers/promises";
import {installedEffects,presetBank} from "../../web/llfx.js";
import {snapshot} from "./telemetry.mjs";
import {action,recall} from "./controls.mjs";
import {live,status} from "./device.mjs";

export const root=fileURLToPath(new URL("../../",import.meta.url));
export const read=file=>JSON.parse(readFileSync(file,"utf8"));
export const save=(file,data)=>writeFileSync(file,JSON.stringify(data,null,2)+"\n",{flag:"wx"});
export const stamp=()=>new Date().toISOString().replaceAll(":","-");
const log=msg=>console.error(msg);
// Only the stock Linux candidate pair may advance from a verified 0.9.7
// rollback. Diagnostic images and backup sources keep their existing gate.
export function candidatePair(manifest,entry,rollbackVersion) {
  return rollbackVersion==="0.9.7" && manifest.version==="0.9.8" &&
    manifest.product==="COMPUTE" && entry.file==="COMPUTE-0.9.8-"+entry.profile+"-BlackBox.fwsc";
}
export async function packageFor(path,identity,candidateFrom) {
  const manifest=read(path);
  const {firmware,protocol}=identity;
  const entry=manifest.packages.find(e=>e.profile===firmware.profile && e.protocolId===protocol);
  if(!entry || entry.layout!=="LIB6" || entry.layout!==firmware.layout || firmware.abi!=="1.6" ||
     manifest.llfxAbi!==firmware.abi || (!/^0\.9\.[67]$/.test(manifest.version) && !candidatePair(manifest,entry,candidateFrom)) ||
     !/^[a-f0-9]{12}$/.test(manifest.build) || basename(entry.file)!==entry.file)
    throw Error("Incompatible firmware, ABI, layout or protocol");
  const file=join(dirname(path),entry.file);
  const bytes=new Uint8Array(readFileSync(file));
  const pkg=await verifyPackage(bytes,entry);
  return {manifest,entry,pkg,bytes};
}
export async function backup(d,source) {
  const {firmware}=d.identity;
  const path=source || resolve(root,"web/firmware",firmware.version,"manifest.json");
  const {manifest,entry,bytes}=await packageFor(path,d.identity);
  if(manifest.build!==firmware.build || manifest.version!==firmware.version) throw Error("Missing exact rollback");
  const dir=resolve(root,"device-backups",stamp());
  mkdirSync(dir,{recursive:true});
  const baseline=await status(d);
  save(join(dir,"baseline.json"),baseline);
  save(join(dir,"manifest.json"),{...manifest,packages:[entry]});
  writeFileSync(join(dir,entry.file),bytes,{flag:"wx"});
  const data=await makeBackup(d.link,log);
  const file=join(dir,"user.json");
  writeFileSync(file,new Uint8Array(await data.arrayBuffer()),{flag:"wx"});
  const b=await parseBackup(new Blob([readFileSync(file)]));
  if((await live(d)).rev!==baseline.state.rev) throw Error("State changed during export");
  save(join(dir,"ready.json"),{sha256:read(file).sha256,build:firmware.build,rollback:entry.sha256});
  return {dir,files:b.files.length,banks:b.banks.length,rollback:entry.file};
}
export async function safety(d,dir) {
  if(!dir) throw Error("Set HARDLAB_BACKUP to a verified backup directory");
  const baseline=read(join(dir,"baseline.json")), ready=read(join(dir,"ready.json"));
  const file=join(dir,"user.json");
  const content=await parseBackup(new Blob([readFileSync(file)]));
  const rollback=await packageFor(join(dir,"manifest.json"),d.identity);
  const published=read(join(root,"web/firmware",rollback.manifest.version,"manifest.json"));
  assert(published.build===ready.build && published.packages.some(p=>p.profile===rollback.entry.profile &&
    p.sha256===rollback.entry.sha256 && p.protocolId===d.identity.protocol),"Rollback must match the pinned repository image");
  if(read(file).sha256!==ready.sha256 || ready.build!==baseline.identity.firmware.build ||
     rollback.manifest.build!==ready.build || ready.rollback!==rollback.entry.sha256 ||
     baseline.identity.protocol!==d.identity.protocol || content.layout!==d.identity.firmware.layout ||
     content.llfx!==d.identity.firmware.abi) throw Error("Backup / rollback identity mismatch");
  return {baseline,content,rollback,ready};
}
export async function verify(d,b,idle=false) {
  const initial=await live(d);
  let expected=b.content;
  if(idle) {
    const s=b.baseline.state;
    assert(!initial.dirty && !s.dirty && s.active<40 && initial.bank===s.bank && initial.library===s.library);
    assert(initial.rev===s.rev || initial.active===254 && !initial.ids.some(Boolean));
    assert(!expected.files.some(f=>f.kind==="working"),"Working preset needs direct verification");
    // STORAGE_INFO pauses and reopens DMA. Verify the full persistent store
    // on an empty RAM graph, and verify the live cursor after recall.
    expected={...expected,active:undefined,scene:undefined,banks:expected.banks.map(row=>
      row.index===expected.activeBank?{...row,selected:undefined}:row)};
  }
  try {
    if(idle && initial.active!==254) await action(d,initial,["temp"]);
    await verifyRestore(d.link,expected,log);
    for(const [kind,op] of [["fx",5],["ir",12]])
      assert.equal((await installedEffects(d.link,true,op)).length,expected.files.filter(f=>f.kind===kind).length);
    if(idle) log("Persistent content verified ("+b.content.files.length+" files). Recalling live preset.");
  } finally {
    if(idle) await recall(d,b);
  }
  await wait(2600);
  const bank=await presetBank(d.link);
  assert.equal(bank.active,b.content.active);
  assert.equal(bank.scene,b.content.scene);
  const final=await live(d);
  assert(final.dma && !final.missing,"Audio stopped during verification");
  if(idle) assert.equal(final.rev,b.baseline.state.rev);
  return {verified:true,files:b.content.files.length,idle,active:final.active,scene:final.scene,dma:final.dma};
}
export async function recover(d,b) {
  assert.equal(d.identity.firmware.build,b.ready.build,"Return to the source firmware first");
  const before=await snapshot(d);
  assert(!before.state.dirty && before.state.active<40 && before.state.dma && !(before.current.services&12));
  const current=await backup(d);
  log("Saved pre-replacement backup "+current.dir);
  await prepareRestore(d.link,b.content,log);
  const after=await snapshot(d);
  for(const key of ["rev","bank","library"]) assert.equal(before.state[key],after.state[key]);
  assert(!after.state.dirty && after.state.dma && !(after.current.services&12));
  await restore(d.link,b.content,log);
  return verify(d,b);
}
