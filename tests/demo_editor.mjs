// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {DemoPedal,describeModule} from "../web/demo-pedal.js";
import {effectCapabilities,editorState,editorSlot,editorValues,editorEdit,editorNames,editorColors,installedEffects,instanceLimits,storageRequest,upload,removeEffect,le32,edit} from "../web/llfx.js?v=demo-1";

const root=new URL("../web/modules/",import.meta.url);
const catalog=JSON.parse(await readFile(new URL("catalog.json",root))).modules;
const names=["FET COMP","CHORUS ENSEMBLE","SCHWARZLOCH","KENTAUR","PITSCHMASCHINE","GLITSCHMASCHINE","NAM","CAB IR","POLY24","QUADRAMASCHINE","REPEAT","5150","OPTO LA-2","DOPPELFILTER","STRECKWERK","DDLY","USBMASCHINE","NEBELMASCHINE","ANALOG BBD","PITSCHLOCK","ORGANOID"];
const pedal=new DemoPedal(), link=pedal.link();
const caps=await effectCapabilities(link);
assert(caps.editor&&caps.incremental&&caps.moduleUI&&caps.snapshot32);
const state=()=>editorState(link,true,true,true,true,null,true);
const add=async (m,slot)=>editorEdit(link,(await state()).rev,edit.add,[...le32(m.id),...le32(m.generation),slot]);
const command=async (op,data)=>editorEdit(link,(await state()).rev,op,data);
const modules=[];
globalThis.fetch=()=>{throw Error("Demo upload must not call network or telemetry");};
for(const name of names) {
  const row=catalog.find(m=>m.name===name);
  assert(row,"Catalog module missing: "+name);
  const bytes=new Uint8Array(await readFile(new URL(row.file,root)));
  const definition=describeModule(bytes);
  assert.equal(definition.id,row.id);
  // Real upload and editor read clients against the virtual peer.
  await upload(link,bytes,1,false,true);
  const m=(await installedEffects(link)).find(x=>x.id===row.id);
  assert(m);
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
assert.equal((new DemoPedal()).modules.size,0);
console.log("PASS virtual transport, actual LLFX descriptors ("+names.length+"), upload, add/remove/move, controls, scenes, save/recall, uninstall, memory and isolated session");
