// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {DemoPedal,describeModule} from "../web/demo-pedal.js";
import {effectCapabilities,editorState,editorSlot,editorValues,editorEdit,editorNames,editorColors,installedEffects,instanceLimits,storageRequest,removeEffect,editorNamModels,uploadImpulse,le32,edit} from "../web/llfx.js?v=demo-1";

import {localModule} from "../web/nam.js";
import {encodeCab} from "../web/cab-wav.js";

const root=new URL("../web/modules/",import.meta.url);
const catalog=JSON.parse(await readFile(new URL("catalog.json",root))).modules;
const names=["FET COMP","CHORUS ENSEMBLE","SCHWARZLOCH","KENTAUR","PITSCHMASCHINE","GLITSCHMASCHINE","NAM","CAB IR","POLY24","QUADRAMASCHINE","REPEAT","5150","OPTO LA-2","DOPPELFILTER","STRECKWERK","DIGITAL DELAY","USBMASCHINE","NEBELMASCHINE","ANALOG BBD","PITSCHLOCK","ORGANOID"];
const pedal=new DemoPedal(), link=pedal.link();
const caps=await effectCapabilities(link);
assert(caps.editor&&caps.incremental&&caps.moduleUI&&caps.snapshot32);
const state=()=>editorState(link,true,true,true,true,null,true);
const add=async (m,slot)=>editorEdit(link,(await state()).rev,edit.add,[...le32(m.id),...le32(m.generation),slot]);
const command=async (op,data)=>editorEdit(link,(await state()).rev,op,data);
const modules=[];
globalThis.fetch=()=>{throw Error("Demo installation must not call network or telemetry");};
for(const name of names) {
  const row=catalog.find(m=>m.name===name);
  assert(row,"Catalog module missing: "+name);
  const bytes=new Uint8Array(await readFile(new URL(row.file,root)));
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
assert.equal((await state()).ids[1],0);
const usage=await storageRequest(link,5,0,[1]);
assert.equal(usage[4],144);assert(usage[5]<usage[4]);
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
