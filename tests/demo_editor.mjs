// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {presetColor,presetColorNames,presetColorWords,setPresetColor} from "../web/preset-colors.js";
import {makeLLB,parseLLB,readBanks,exportPositions,importPositions,selectBank} from "../web/preset-banks.js";
import {controlCache,controlKey,controlRecord} from "../web/control-cache.js";
import {DemoPedal,describeModule} from "../web/demo-pedal.js";
import {liveState,effectCapabilities,editorState,editorSlot,editorDefinition,editorValues,editorEdit,microList,microRequest,editorNames,editorColors,readPreset,writePreset,installedEffects,instanceLimits,storageRequest,removeEffect,editorNamModels,uploadImpulse,le32,edit} from "../web/llfx.js?v=demo-1";

import {localModule} from "../web/nam.js";
import {encodeCab} from "../web/cab-wav.js";

import {applyPresetBank,planPresetWrites,readPresetBank,renameRecord,renameSavedPreset} from "../web/demo-preset-manager.js";
import {presetFile} from "../web/lib6.js";

{
  const pedal=new DemoPedal(), link=pedal.link();
  const read=l=>liveState(l);
  const snapshot=()=>readPresetBank(link,read);
  const raw=pedal.encode(pedal.working);
  raw.set([0x51,0x52,0x53,0x54],32); // Unknown LLFX.
  raw.set([91,0,90,52],52); // Wide opaque snapshot.
  raw[491]=173;
  raw.set([2,62,0,250],0);
  raw.set([3,5,16,96],1212);
  raw[1244]=1;
  raw[416]=raw[420]=1;
  raw.set([7,161,0,68,1,73,13,13,48,0,45,138],424); // Scene, routing, Gate, USB, color.
  raw.set([103,95,111],1245);
  setPresetColor(raw,15);
  const record=renameRecord(raw,"Original");
  const save=async (slot,bytes)=>writePreset(link,slot+1,(await read(link)).bank,presetFile(bytes));
  await save(0,record);
  await editorEdit(link,(await read(link)).rev,edit.load,[0]);
  const working=await read(link);
  await editorEdit(link,working.rev,edit.bpm,[150]);
  await renameSavedPreset(link,read,await read(link),0,"Renamed",{fromTitle:true});
  const renamed=renameRecord(record,"Renamed");
  const afterRename=await snapshot();
  assert.deepEqual(afterRename.positions[0],renamed);
  assert.equal(afterRename.state.bpm,150);
  assert.equal(afterRename.state.color,15);
  assert(afterRename.state.dirty);
  await editorEdit(link,(await read(link)).rev,edit.load,[0]);

  const holes=await snapshot();
  const move=holes.positions.slice();
  move[39]=move[0];move[0]=null;
  await applyPresetBank(link,read,holes,move,39,{relocated:true});
  assert.equal((await read(link)).active,39);
  assert.deepEqual((await snapshot()).positions,move);

  const full=move.map((row,i)=>row??renameRecord(record,"Preset "+i));
  await applyPresetBank(link,read,await snapshot(),full,39);
  const savedFull=await snapshot();
  assert.equal(savedFull.positions.filter(Boolean).length,40);
  assert.deepEqual(savedFull.positions,full);
  assert.deepEqual(planPresetWrites(savedFull.row,full,full),[]);
  Object.defineProperty(pedal,"free",{value:0});
  const reordered=full.slice();
  [reordered[0],reordered[39]]=[full[39],full[0]];
  assert.deepEqual(planPresetWrites({...savedFull.row,free:0},full,reordered),[0,39]);
  await applyPresetBank(link,read,savedFull,reordered,0,{relocated:true});
  assert.equal((await read(link)).active,0);
  assert.deepEqual((await snapshot()).positions,reordered);

  const sparse=reordered.map((row,i)=>[0,3,7].includes(i)?row:null);
  await applyPresetBank(link,read,await snapshot(),sparse,0);
  const freeLimit=await snapshot();
  const tooLarge=sparse.slice();
  tooLarge[8]=sparse[7];
  await assert.rejects(applyPresetBank(link,read,freeLimit,tooLarge,0),/Not enough free memory/);
  assert.deepEqual((await snapshot()).positions,sparse);
  const compacted=Array.from({length:40},(_,i)=>sparse.filter(Boolean)[i]??null);
  await applyPresetBank(link,read,freeLimit,compacted,0);
  assert.deepEqual((await snapshot()).positions,compacted);
  const backup=await makeLLB("DEFAULT",reordered);
  assert.deepEqual((await parseLLB(backup)).positions,reordered);

  console.log("PASS all 40 slots, opaque LLP6 bytes, active relocation, zero-space swap and compact");
}

const root=new URL("../web/modules/",import.meta.url);
const catalog=JSON.parse(await readFile(new URL("catalog.json",root))).modules;
const archive=new URL("../../archive/llfx/legacy/",root);
const retired=JSON.parse(await readFile(new URL("catalog.json",archive))).modules;
const names=["FET COMP","CHORUS ENSEMBLE","SCHWARZLOCH","KENTAUR","PITSCHMASCHINE","GLITSCHMASCHINE","NAM","CAB IR","SYNFORMER24","QUADRAMASCHINE","REPEAT","JVM AMP","SPEKTRALMASCHINE","CABINET","OPTO LA-2","DOPPELFILTER","STRECKWERK","DIGITAL DELAY","USBMASCHINE","NEBELMASCHINE","ANALOG BBD","PITSCHLOCK","ORGANOID"];
{
  const p=new DemoPedal(), l=p.link();
  const legacy=p.encode(p.working);
  legacy[435]=1;
  const old=p.decode(legacy);
  assert.deepEqual([old.bpm,old.usbReturn],[120,2]);
  old.usbReturn=0;
  assert.equal(p.decode(p.encode(old)).usbReturn,0);
  const route=async()=>liveState(l);
  const write=async(op,data)=>editorEdit(l,(await route()).rev,op,data);
  for (const send of [0,1,2]) for (const ret of [0,1,2]) {
    const before=await route();
    await write(edit.usbRoutes,[send,ret]);
    const now=await liveState(l,before), decoded=p.decode(p.encode(p.working));
    for (const s of [now,decoded]) assert.deepEqual([s.usbSend,s.usbReturn],[send,ret]);
  }
  await write(edit.save,[0]);
  await write(edit.temp,[]);
  assert.equal((await route()).usbSend,0);
  await write(edit.load,[0]);
  const device={...l,demo:false};
  for (const version of ["0.9.6","0.8.1",undefined])
    assert.equal((await liveState(device,null,version==="0.9.6",version)).usbReturn,undefined);
  const saved=await liveState(device,null,true,"0.9.7");
  assert.deepEqual([saved.usbSend,saved.usbReturn],[2,2]);
}
{
  const pedal=new DemoPedal(), link=pedal.link();
  const firmware=await readFile(new URL("../firmware/core/m7_store.h",import.meta.url),"utf8");
  const words=firmware.match(/preset_palette\[PRESET_COLORS\]=\{([^}]+)\}/)[1].match(/0x[0-9a-f]+/g).map(Number);
  assert.deepEqual(presetColorWords,words);
  const names=firmware.match(/preset_colors\[PRESET_COLORS\]=\{([^}]+)\}/)[1].match(/"[^"]+"/g).map(JSON.parse);
  assert.deepEqual(presetColorNames,names);
  const sceneColors=[words[10],words[6],words[9],words[15]];
  for (const [scene,word] of sceneColors.entries())
    await editorEdit(link,pedal.rev,edit.sceneColor,[scene,word&255,word>>8]);
  assert.deepEqual((await liveState(link)).sceneColors,sceneColors);
  for (let i=0;i<16;++i) {
    await editorEdit(link,pedal.rev,edit.saveAs,[i+1,i,65+i]);
    await editorEdit(link,pedal.rev,edit.presetColor,[i^8]);
    await editorEdit(link,pedal.rev,edit.presetColor,[i]);
    await editorEdit(link,pedal.rev,edit.save,[i+1]);
  }
  const extended=await editorColors(link,pedal.rev), fallback=await editorColors(link,pedal.rev,false);
  assert.equal(extended.palette.length,16);
  assert.deepEqual([...extended.slots.slice(1,17)],Array.from({length:16},(_,i)=>i));
  assert.deepEqual([...fallback.slots.slice(1,17)],Array.from({length:16},(_,i)=>i&7));
  for (let i=0;i<16;++i) {
    await editorEdit(link,pedal.rev,edit.load,[i+1]);
    assert.equal((await liveState(link)).color,i);
    assert.equal((await liveState(link,null,true,"0.9.9g",false)).color,i&7);
    const file=await readPreset(link,i+2,pedal.bank,33,true);
    assert.equal(presetColor(file.slice(8,-4)),i);
    await writePreset(link,20+i,pedal.bank,file);
  }
  const banks=await readBanks(link);
  const rows=await exportPositions(link,banks[0]);
  const bank=await makeLLB("ALL COLORS",rows);
  assert.equal(bank.bank.colorHigh.length,16);
  const decoded=await parseLLB(bank);
  assert.deepEqual(decoded.positions,rows);
  await importPositions(link,banks[1],decoded.name,decoded.positions);
  await selectBank(link,(await readBanks(link))[1]);
  for (let i=0;i<16;++i) {
    await editorEdit(link,pedal.rev,edit.load,[19+i]);
    const state=await liveState(link);
    assert.equal(state.color,i);
    assert.deepEqual(state.sceneColors,sceneColors);
  }
  console.log("PASS 16 demo colors, old wire fallback, LLP transfer, LLB and bank recall");
}
const pedal=new DemoPedal(), link=pedal.link();
const caps=await effectCapabilities(link);
assert(caps.editor&&caps.incremental&&caps.moduleUI&&caps.snapshot32);
const state=()=>editorState(link,true,true,true,true,null,true);
const add=async (m,slot)=>editorEdit(link,(await state()).rev,edit.add,[...le32(m.id),...le32(m.generation),slot]);
const command=async (op,data)=>editorEdit(link,(await state()).rev,op,data);
const modules=[];
globalThis.fetch=()=>{throw Error("Demo installation must not call network or telemetry");};
for(const name of names) {
  const legacy=["OPTO LA-2","ANALOG BBD"].includes(name);
  const row=(legacy ? retired : catalog).find(m=>m.name===name);
  assert(row,"Catalog module missing: "+name);
  const bytes=new Uint8Array(await readFile(new URL(row.file,legacy ? archive : root)));
  const definition=describeModule(bytes);
  assert.equal(definition.id,row.id);
  // Demo-only virtual installation; real editor read and edit clients.
  await link.installModule(bytes);
  const m=(await installedEffects(link)).find(x=>x.id===row.id);
  assert(m);
  assert.equal(m.version,row.version,name);
  await add(m,0);
  const snap=await state();
  const schema=await editorSlot(link,0,snap.rev,true,true,true);
  const sample=await editorValues(link,0,snap.rev);
  if (row.id===0x50323431) {
    assert.equal(m.name,name);
    assert.equal(schema.name,name);
  }
  assert.equal(schema.params.length,definition.params.length,name);
  assert.equal(sample.values.length,schema.params.length,name);
  assert.equal(schema.params.length,bytes[32],name);
  assert.equal(schema.layout?.version,definition.layout?.version,name);
  for(const [i,p] of schema.params.entries()) {
    assert(p.step>0 && sample.values[i].value>=p.min && sample.values[i].value<=p.max,name+" "+p.name);
    if(p.choices) assert.equal(p.choices.length,definition.params[i].choices.length);
  }
  await command(edit.remove,[0]);
  modules.push(m);
}
// A pre-drive MOD keeps its expression assignment on manual moves.
{
  const demo=new DemoPedal(), client=demo.link();
  async function insert(name) {
    const row=catalog.find(m=>m.name===name);
    const m=demo.install(await readFile(new URL(row.file,root)));
    await editorEdit(client,demo.rev,edit.add,[...le32(m.id),...le32(m.generation),64]);
    return m.id;
  }
  const amp=await insert("JVM AMP"),drive=await insert("KENTAUR");
  const gate=await insert("HARD GATE"),wah=await insert("WAH");
  assert.deepEqual(demo.working.slots.slice(0,4).map(s=>s.id),[gate,wah,drive,amp]);
  demo.working.maps[0]=[1,0,11];
  for (const [from,to] of [[1,3],[3,0],[0,2],[2,1]]) {
    await editorEdit(client,demo.rev,edit.move,[from,to]);
    assert.equal(demo.working.slots[to].id,wah);
    assert.deepEqual(demo.working.maps[0],[to,0,11]);
  }
}
// Changing factory defaults must preserve saved and working v1 settings.
{
  const demo=new DemoPedal();
  const prior=await readFile(new URL("../../archive/llfx/rockman-dist/rockman-dist-v1.llfx",root));
  demo.seed([demo.install(prior)]);
  demo.working.slots[0].values=[2,18,72,0,45];
  const current=demo.install(await readFile(new URL("../../archive/llfx/rockman-dist/rockman-dist-v6.llfx",root)));
  assert.deepEqual(demo.presets[0].slots[0].values,[0,50,50,1,50]);
  assert.deepEqual(demo.working.slots[0].values,[2,18,72,0,45]);
  const factory=await microList(demo.link(),0,demo.rev);
  assert.deepEqual(factory[0],["Factory Default",0]);
  await microRequest(demo.link(),0,demo.rev,2,0);
  assert.deepEqual(demo.working.slots[0].values,[3,50,50,1,30]);
  assert.deepEqual(demo.presets[0].slots[0].values,[0,50,50,1,50]);
  demo.seed([current]);
  assert.deepEqual(demo.working.slots[0].values,[3,50,50,1,30]);
  assert.equal(current.params[0].choices[3],"DIST");
}
const [a,b]=modules;
const extended=()=>editorState(pedal.link(),true,true,true,true,null,true,false,true);
await add(a,0);
await command(edit.route,[1,0,1,1,37]);
await add(b,20); // append B from Dry
await add(modules[3],2);
await command(edit.route,[2,2]); // B follows growing A
let route=await extended();
assert.deepEqual([route.pre,route.mid,route.end,route.balance],[0,2,3,37]);
assert.deepEqual(route.ids.slice(0,3),[a.id,modules[3].id,b.id]);
await command(edit.save,[0]);
await command(edit.move,[0,20]);
assert.deepEqual((await extended()).ids.slice(0,3),[modules[3].id,b.id,a.id]);
await command(edit.load,[0]);
route=await extended();
assert.deepEqual(route.ids.slice(0,3),[a.id,modules[3].id,b.id]);
assert.deepEqual([route.pre,route.mid,route.end,route.balance],[0,2,3,37]);
await assert.rejects(command(edit.route,[1,4,0,2,50]),/Invalid/);
assert.equal((await extended()).rev,route.rev);
await command(edit.route,[0]);
assert.deepEqual((await extended()).ids,route.ids);
for (let i=0;i<3;i++) await command(edit.remove,[i]);
await command(edit.save,[0]);
await add(a,0);await add(b,4);
let s=await state();
assert.deepEqual([s.ids[0],s.ids[4]],[a.id,b.id]);
const p=(await editorSlot(link,0,s.rev,true,true,true)).params[0];
const value=p.value===p.max?p.min:p.max;
await command(edit.param,[0,0,value&255,value>>8]);
assert.equal((await editorValues(link,0,(await state()).rev)).values[0].value,value);
await command(edit.enable,[0,0]);
assert.equal((await state()).masks[0]&1,0);
await command(edit.scene,[1]);
assert.equal((await state()).masks[1]&1,1);
await command(edit.move,[4,1]);
s=await state();assert.equal(s.ids[1],b.id);
await command(edit.saveAs,[1,2,...new TextEncoder().encode("My Demo")]);
assert.equal((await editorNames(link,(await state()).rev,true))[1],"My Demo");
assert.equal((await editorColors(link,(await state()).rev)).slots[1],2);
await command(edit.temp,[]);
assert.equal((await state()).active,254);
await command(edit.load,[1]);
assert.equal((await state()).ids[0],a.id);
assert.equal((await state()).ids[1],b.id);
assert.equal((await editorValues(link,0,(await state()).rev)).values[0].value,value);
assert.equal((await instanceLimits(link,(await state()).rev)).length,16);
await removeEffect(link,b);
assert(!(await installedEffects(link)).some(m=>m.id===b.id));
assert.equal((await state()).ids[1],b.id);
assert((await state()).missing&2);
const usage=await storageRequest(link,5,0,[1]);
assert.equal(usage[4],148);assert(usage[5]<usage[4]);
// Use the real capture converter and the same virtual upload/edit path as TONE3000.
const template=await readFile(new URL("pedal-effects-v1/NAM-DUAL.llfx",root));
globalThis.fetch=async url=>{
  assert.equal(String(url),String(new URL("pedal-effects-v1/NAM-DUAL.llfx",root)));
  return new Response(template);
};
const group=[1,3,7,17,41,101,239], dilations=[...group,...group,1,13,...group];
const capture=name=>new File([JSON.stringify({architecture:"WaveNet",sample_rate:48000,
  metadata:{name},config:{layers:[{channels:3,input_size:1,condition_size:1,dilations,
    kernel_sizes:dilations.map((_,i)=>i===14||i===15?15:6),head:{kernel_size:16,out_channels:1,bias:true},
    activation:"LeakyReLU"}]},weights:Array(1871).fill(0)})],name+".nam");
const captures=[];
for(const name of ["Demo A","Demo B"]){
  const bytes=await localModule([capture(name)]);
  const entry=await link.installModule(bytes);
  captures.push(entry);
}
await add(captures[0],2);
const models=await editorNamModels(link,(await state()).library);
for(const [i,name] of ["Demo A","Demo B"].entries())
  assert(models.some(m=>m.id===captures[i].id&&m.name===name));
await command(edit.namModel,[2,...le32(captures[1].id),0]);
assert.equal((await state()).ids[2],captures[1].id);
await uploadImpulse(link,encodeCab(Float64Array.of(1,.1),3,"Demo cabinet"));
const cab=(await installedEffects(link,true,12)).find(m=>m.id===3);
assert.equal(cab.name,"DEMO CABINET");
assert.equal((new DemoPedal()).modules.size,0);
assert.equal((new DemoPedal()).impulses.size,0);
console.log("PASS virtual transport, actual LLFX descriptors ("+names.length+"), upload, add/remove/move, controls, scenes, save/recall, uninstall, memory and isolated session");

// A published UI 4 definition must retain the grid and the reset values
// even when a cache hit skips the connected editor's definition request.
const definitions=JSON.parse(await readFile(new URL("controls.json",root)));
for (const row of catalog.filter(m=>m.uiVersion===4)) {
  const virtual=new DemoPedal();
  const fx=virtual.install(await readFile(new URL(row.file,root)));
  virtual.seed([fx]);
  const slot=await editorDefinition(virtual.link(),0,virtual.rev);
  const key=controlKey(row.id,fx.crc);
  assert(slot.layout.editor?.blocks.length,row.name);
  assert.deepEqual(slot.params.map(p=>p.initial),fx.params.map(p=>p.initial));
  assert.deepEqual(definitions[key],JSON.parse(JSON.stringify(controlRecord(key,slot))),row.name);
}

// Optional wire comparison against the same C register model as effect_menu_browser.py.
if (process.env.MENU_MODEL) {
  const {spawn}=await import("node:child_process");
  const index=definitions;
  assert.equal(Object.keys(index).length,catalog.length);
  globalThis.fetch=async()=>Response.json(index);
  const published=controlCache();
  await published.refresh();
  for (const row of catalog) {
    const file=new URL(row.file,root), bytes=await readFile(file);
    const child=spawn(process.env.MENU_MODEL,["--effect-menu",file.pathname],
      {env:{...process.env,LLFX_WIRE:"1"},stdio:["pipe","pipe","inherit"]});
    let requests=0, gatt=0;
    const replies=child.stdout[Symbol.asyncIterator]();
    const wire={async exchange(header,data) {
      const n=header.length+data.length;
      child.stdin.write(Buffer.from([n,...header,...data]));
      let reply=(await replies.next()).value;
      while (reply.length<1+reply[0]) reply=Buffer.concat([reply,(await replies.next()).value]);
      const size=8+reply[0];
      gatt+=n+size+6*(Math.ceil(n/14)+Math.ceil(size/14));
      ++requests;
      return Uint8Array.from([0,...reply.subarray(1)]);
    }};
    try {
      const values=await editorValues(wire,0,1,null,[...le32(row.id),0,0]);
      const cached=await published.resolve({...caps,firmwareInfo:{version:row.uiVersion===3 ? "0.8.1" : "0.8.0-alpha"}},row.id,values,
        ()=>assert.fail("Unexpected descriptor read for "+row.name));
      const after=[requests,gatt];
      assert.equal(values.crc,bytes.readUInt32LE(bytes.length-4));
      assert.equal(requests,Math.max(1,Math.ceil(values.values.length/24)));
      const slot=bytes[6]===6 ? await editorDefinition(wire,0,1) : await editorSlot(wire,0,1,true,true,true);
      const key=controlKey(row.id,values.crc);
      assert.equal(slot.params.length,values.values.length);
      assert.equal(JSON.stringify(controlRecord(key,slot)),JSON.stringify(index[key]),row.name);
      assert.deepEqual(cached,index[key][1]);
      console.log(row.name,"slot requests / GATT bytes (MTU 23)",[requests,gatt],"→",after);
    } finally {child.stdin.end();}
  }
}

// An unpublished image must survive an offline reload without retaining live flags.
const memory={getItem:k=>memory[k]??null,setItem:(k,v)=>memory[k]=v,removeItem:k=>delete memory[k]};
Object.defineProperty(globalThis,"localStorage",{value:memory,configurable:true});
const sample={crc:7,values:[{}]}, id=123;
let reads=0;
const fallback=async()=>{
  ++reads;
  return {name:"CUSTOM",features:0,params:[{name:"A",min:0,max:100,step:1,value:8,hidden:true,readOnly:true}]};
};
globalThis.fetch=async()=>{throw Error("offline");};
const cache=controlCache();
await cache.refresh();
const base=await cache.resolve(caps,id,sample,fallback);
assert.deepEqual(base.params,[{name:"A",min:0,max:100,step:1}]);
assert.equal(await cache.resolve(caps,id,sample,fallback),base);
assert.deepEqual((await controlCache().resolve(caps,id,sample,fallback)).params,base.params);
assert.equal(reads,1);
const key=Object.keys(memory).find(k=>k.endsWith(controlKey(id,sample.crc)));
memory[key]=memory[key].replace("CUSTOM","CORRUPT");
assert.equal((await controlCache().resolve(caps,id,sample,fallback)).name,"CUSTOM");
await cache.resolve(caps,id+1,sample,fallback);
await cache.resolve(caps,id,{...sample,crc:8},fallback);
await assert.rejects(cache.resolve(caps,id,{...sample,values:[]},fallback),/definition changed/);
assert.equal(reads,5);
delete globalThis.localStorage;
console.log("PASS static controls cache, offline reload, corruption, ID, CRC and count mismatch");
