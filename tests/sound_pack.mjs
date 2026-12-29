// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {DemoPedal} from "../web/demo-pedal.js";
import {readUsage,availableAfterRemoval} from "../web/memory.js";
import {sectorBytes} from "../web/lib5-space.js";
import {parsePack,makePack,readObject,plan,inspect} from "../web/sound-pack.js";
import {execute} from "../web/memory-transfer.js";
import {readBanks,exportPositions,makeLLB,parseLLB,importPositions} from "../web/preset-banks.js";
import {edit,readPreset,writePreset,presetBank,removeEffect,microRequest,upload,uploadImpulse} from "../web/llfx.js";
import {crc32} from "../web/stock-assets.js";
const image=async path=>new Uint8Array(await readFile("web/"+path));
const file=(blob,name="Library.compute-pack")=>new File([blob],name);
const bytes=async blob=>new Uint8Array(await blob.arrayBuffer());
{
  const a={kind:"llfx",size:sectorBytes+100,tail:3},b={kind:"llfx",size:220,tail:3};
  const bank={kind:"bank",allocated:sectorBytes*2};
  const usage={entries:[a,b,bank],total:sectorBytes*8,transaction:sectorBytes};
  assert.equal(availableAfterRemoval(usage,[b]),sectorBytes*3);
  assert.equal(availableAfterRemoval(usage,[a]),sectorBytes*4);
  assert.equal(availableAfterRemoval(usage,[a,b]),sectorBytes*5);
  assert.equal(availableAfterRemoval(usage,[a,b,bank]),sectorBytes*7);
  assert.equal(availableAfterRemoval({entries:[a,b],total:2*sectorBytes},[a]),0);
}
const source=new DemoPedal(),link=source.link();
const fx=await image("basic/fet-comp.llfx"), other=await image("basic/orange-squeezer.llfx");
const comp=source.install(fx);
source.seed([comp,source.install(other)]);
source.edit(edit.map,[0,0,0,66,1,1,0,30,0]);
source.edit(edit.route,[2,0,1,2,100,0,100,200,1]);
source.edit(edit.enable,[0,0]);
source.edit(edit.save,[0]);
const initial=await readPreset(link,1,source.bank);
await removeEffect(link,comp);
assert.deepEqual(await readPreset(link,1,source.bank),initial);
source.install(fx);
assert.deepEqual(await readPreset(link,1,source.bank),initial);
source.edit(edit.param,[0,0,100,0]);
assert.equal(source.decode(source.encode(source.working)).slots[0].values[0],100);
await microRequest(link,0,source.rev,3,0,[...new TextEncoder().encode("My FX"),...Array(11).fill(0)]);
await uploadImpulse(link,await image("modules/pedal-effects-v1/ir/Atlanta.llir"));
const settings={device:{demo:true},cache:{},valid:()=>true,report:()=>{},ask:async()=>true,
  bankName:async(name,proposed)=>({name:proposed}),conflicts:async()=>[],
  send:(l,b)=>l.demo?l.installModule(b):upload(l,b,1,false,true)};
// Actual File input, including a failed recovery after a sealed write.
for (const count of [1,2,3]) {
  const virtual=new DemoPedal();
  const files=[file(fx,"one.llfx"),file(other,"two.llfx"),
    file(await image("basic/chorus-bbd.llfx"),"three.llfx")].slice(0,count);
  let busy=false;
  await execute(virtual.link(),"import",files,{...settings,cache:{},send:async(l,b)=>{
    assert(!busy);busy=true;
    await l.installModule(b);
    busy=false;
  }});
  assert.equal(virtual.modules.size,count);
  if(count===3) {
    let calls=0;
    await assert.rejects(execute(new DemoPedal().link(),"import",files,{...settings,cache:{},send:async(l,b)=>{
      await l.installModule(b);
      if(++calls===2) throw Object.assign(Error("Recovery failed"),{pedalStatus:24});
    }}),/2 \/ 3 confirmed.*Recovery failed/);
    assert.equal(calls,2);
  }
}
const bank={id:1,name:"DEFAULT",kind:"bank"};
async function download(l,items,action="with",ctx=settings) {
  let blob;
  await execute(l,action,items,{...ctx,save:b=>{blob=b;}});
  return blob;
}
const entries=(await readUsage(link)).entries.filter(x=>x.kind!=="banks");
const pack=await download(link,[bank]);
assert.equal((await parsePack(await bytes(pack))).length,3);
const all=await download(link,[bank,...entries]);
const objects=await parsePack(await bytes(all));
assert.equal(objects.length,5);
for(const e of entries)assert.deepEqual((await readObject(link,e)).bytes,source.objects().find(x=>x.id===e.id).bytes);
const target=new DemoPedal(),to=target.link();
target.presets.fill(null);
await execute(to,"import",[file(all)],settings);
assert.equal(target.modules.size,2);
assert.deepEqual(target.microStorage.bytes,source.microStorage.bytes);
assert.deepEqual(target.banks[1].presets.map(p=>p&&target.encode(p)),source.presets.map(p=>p&&source.encode(p)));
const revision=target.library;
await execute(to,"import",[file(pack)],{...settings,bankName:async()=>null});
assert.equal(target.library,revision);
// Missing modules remain referenced. An incomplete pack needs explicit consent.
await removeEffect(to,target.modules.get(comp.id));
const copyBank={...bank,id:target.banks[1].uid,name:target.banks[1].name};
// A missed bank switch must not discard the new working preset on deletion.
const savedRow=(await readBanks(to))[1];
const stale={...copyBank,count:savedRow.count,active:savedRow.index!==savedRow.active};
await assert.rejects(execute(to,"delete",[stale],{...settings,ask:()=>assert.fail("Stale bank offered for deletion")}),/Memory changed/);
assert.equal((await readBanks(to))[1].uid,copyBank.id);
let warnings=0;
assert.equal(await download(to,[copyBank],"with",{...settings,ask:async(title,problem)=>{
  assert.equal(title,"Incomplete export");
  assert.match(problem,/Missing dependencies/);warnings++;return false;
}}),undefined);
assert.equal(warnings,1);
target.install(fx);
assert.deepEqual(target.encode(target.banks[1].presets[0]),initial.slice(8,-4));
const unchanged=target.library;
const damage=await bytes(pack);
damage[70]^=1;
await assert.rejects(execute(to,"import",[file(fx,"ok.llfx"),file(damage)],settings));
await assert.rejects(parsePack(damage.subarray(0,200)));
assert.equal(target.library,unchanged);
const forged=fx.slice(),v=new DataView(forged.buffer);
v.setUint32(16,comp.version+1,true);v.setUint32(forged.length-4,crc32(forged.subarray(0,-4)),true);
let conflicts=0;
await execute(to,"import",[file(forged,"conflict.llfx")],{...settings,cache:{},ask:()=>assert.fail("Second install prompt"),conflicts:async(items,wireless,review)=>{
  conflicts++;
  assert.equal(review([]).list.length,1);
  assert.equal(review(items).list.length,0);
  assert.equal(review(items).order.length,0);
  return items;
}});
assert.equal(conflicts,1);assert.equal(target.library,unchanged);
const free=target.free;
for(let i=0;i<10;i++) {
  await execute(to,"import",[file(await download(to,[copyBank]))],settings);
  assert.equal(target.library,unchanged);
  assert.equal(target.free,free);
}
const full=plan({entries:[],free:0},[],[await inspect("llfx",fx)]);
assert.equal(full.required,Math.ceil(fx.length/3840)*3840);
const broken={...link,exchange:(h,d)=>h[0]===44 && h[5]+256*h[6]===128?Uint8Array.of(5):link.exchange(h,d)};
await assert.rejects(readObject(broken,entries[0]));
const partial=new DemoPedal();
partial.install(fx);
let n=0;
await assert.rejects(execute(partial.link(),"import",[file(pack)],{...settings,send:()=>{n++;throw Error("Disconnected");}}),/Disconnected/);
assert.equal(n,1);assert(!partial.banks[1]);assert.deepEqual(partial.modules.get(comp.id).bytes,fx);
await execute(partial.link(),"import",[file(pack)],settings);
assert(partial.banks[1]);
console.log("PASS portable pack, opaque MIDI, bypass, IR, micro, corruption, interruption, retry, conflict and COW preflight");

// Called from storage.mjs with the production USB SysEx transport and C model.
export async function interop(usb) {
  const hardware={...settings,device:{firmwareInfo:{abi:"1.6"}},cache:{}};
  await execute(usb,"import",[file(all)],hardware);
  const rows=await readBanks(usb),row=rows.find(b=>b.name==="DEFAULT 2");
  assert(row);
  const objects=(await readUsage(usb)).entries.filter(e=>e.kind!=="banks");
  for(const entry of entries) {
    const installed=objects.find(e=>e.id===entry.id && e.kind===entry.kind);
    assert.deepEqual((await readObject(usb,installed)).bytes,(await readObject(link,entry)).bytes);
  }
  const bankEntry={...bank,id:row.uid,name:row.name};
  const real=await download(usb,[bankEntry],"download",hardware);
  const copied=await parseLLB(JSON.parse(new TextDecoder().decode(real)));
  assert.deepEqual(copied.positions,await exportPositions(link,(await readBanks(link))[0]));
  const again=new DemoPedal();
  const back=await download(usb,[bankEntry,...objects],"with",hardware);
  await execute(again.link(),"import",[file(back)],{...settings,cache:{}});
  assert.deepEqual(again.encode(again.banks[1].presets[0]),initial.slice(8,-4));
  await writePreset(usb,3,(await presetBank(usb)).generation,initial);
  const saved=await readPreset(usb,3,(await presetBank(usb)).generation);
  await writePreset(to,3,target.bank,saved);
  assert.deepEqual(await readPreset(to,3,target.bank),saved);
  console.log("PASS Demo ↔ LIB6 C model via USB · LLP6, LLB, COMPUTE pack and exact binary reads");
}
