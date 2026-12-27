// SPDX-License-Identifier: GPL-3.0-only
// After lib6_transition.mjs, run both native updaters on the same occupied NOR.
import assert from "node:assert/strict";
import {mkdirSync,readFileSync,writeFileSync} from "node:fs";
import {guest} from "./ota_guest.mjs";
import {loadBuild} from "../web/catalog.js";
import {ufwEntries} from "../web/pxpkg.js";
import {readLibrary,encodeLibrary} from "../web/lib6.js";
import {checkImpulse} from "../web/llfx.js";
import {packNamBank} from "../web/nam.js";

const [emu,profile]=process.argv.slice(2);
assert(emu && ["Legacy","Modern"].includes(profile));
const modern=profile==="Modern", start=modern ? 0x6000 : 0x4000;
const dir="build/lib6-roundtrip-"+profile+"/";
mkdirSync(dir,{recursive:true});
const read=p=>new Uint8Array(readFileSync(p));
globalThis.fetch=async p=>new Response(read("web/"+p));
const base=await loadBuild("0.9.4",modern), test=await loadBuild("0.9.5-fix",modern);
const original=read("build/lib6-test/llp6-"+(modern?"modern":"v4"));
const lib=readLibrary(original,"LIB6");
assert.equal(lib.banks[0].positions.filter(Boolean).length,40);
assert(lib.work);

function installFile(file,ir=false) {
  const view=new DataView(file.buffer,file.byteOffset,file.length);
  const id=ir ? checkImpulse(file)+1 : view.getUint32(12,true);
  const key=Number(ir)+"/"+id;
  const occupied=new Set([...lib.files.values()].map(item=>item.i));
  let i=lib.files.get(key)?.i ?? 0;
  if (!lib.files.has(key)) while (occupied.has(i)) ++i;
  const entry=new Uint8Array(20), header=new DataView(entry.buffer);
  header.setUint32(0,id,true);
  header.setUint32(4,ir ? 1 : view.getUint32(16,true),true);
  header.setUint32(8,ir ? 0x40000001 : 1,true);
  header.setUint32(12,view.getUint32(file.length-4,true),true);
  header.setUint16(16,file.length,true);
  lib.files.set(key,{entry,file,i});
}
const modules="web/modules/pedal-effects-v1/";
installFile(packNamBank(read(modules+"NAM-DUAL.llfx"),[{name:"Verify",weights:new Array(1871).fill(0)}]));
installFile(read(modules+"ir/Atlanta.llir"),true);
const source=encodeLibrary(original,lib,"LIB6",lib.active,true).target;
function application(pkg) {
  const flash=ufwEntries(pkg.image).find(o=>o.type===0);
  return pkg.image.subarray(flash.off+start,flash.off+flash.len);
}
source.set(application(base),start);
writeFileSync(dir+"initial",source);
const {stage,handoff}=guest(emu,null,dir,false,0x856014);
let input="initial";
for (const [from,to] of [[base,test],[test,base]]) {
  const firmware="web/firmware/"+from.version+"/"+from.file;
  const staged="stage-"+to.version, updated="updated-"+to.version;
  await stage(from.product,{firmware,flash_in:dir+input,stock_probe:dir+staged},to.image,0xe0000000);
  const ram_service=handoff(staged,0xe4f00,to.image);
  await stage(modern?"ota-OpenPocket_907":"ota-OpenPocket_906",
    {firmware,ram_service,flash_in:dir+staged,stock_probe:dir+updated},to.image,0xf0000000);
  const before=read(dir+staged), after=read(dir+updated);
  for (const [lo,hi] of [[0,start],[0x54000,0xe0000],[0xe5000,0x100000]])
    assert.deepEqual(after.subarray(lo,hi),before.subarray(lo,hi));
  assert.deepEqual(after.subarray(start,0x54000),application(to));
  const next=readLibrary(after,"LIB6");
  assert.deepEqual(next.banks,lib.banks);
  assert.deepEqual(next.work,lib.work);
  assert.equal(next.files.size,lib.files.size);
  for (const [id,obj] of lib.files) assert.deepEqual(next.files.get(id).file,obj.file);
  console.log("PASS",profile,from.version,"→",to.version,next.files.size,"files including IR and NAM");
  input=updated;
}
await stage(base.product,{firmware:"web/firmware/"+base.version+"/"+base.file,
  flash_in:dir+input,stock_probe:dir+"reboot"});
console.log("PASS",profile,"reboot after rollback");
