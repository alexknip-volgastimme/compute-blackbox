// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {controlCache,controlKey,controlRecord} from "../web/control-cache.js";
import {DemoPedal,describeModule} from "../web/demo-pedal.js";
import {effectCapabilities,editorState,editorSlot,editorValues,editorEdit,editorNames,editorColors,installedEffects,instanceLimits,storageRequest,removeEffect,editorNamModels,uploadImpulse,le32,edit} from "../web/llfx.js?v=demo-1";

import {localModule} from "../web/nam.js";
import {encodeCab} from "../web/cab-wav.js";

const root=new URL("../web/modules/",import.meta.url);
const catalog=JSON.parse(await readFile(new URL("catalog.json",root))).modules;
const names=["FET COMP","CHORUS ENSEMBLE","SCHWARZLOCH","KENTAUR","PITSCHMASCHINE","GLITSCHMASCHINE","NAM","CAB IR","POLY24","QUADRAMASCHINE","REPEAT","JVM AMP","SPEKTRALMASCHINE","CABINET","OPTO LA-2","DOPPELFILTER","STRECKWERK","DIGITAL DELAY","USBMASCHINE","NEBELMASCHINE","ANALOG BBD","PITSCHLOCK","ORGANOID"];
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

// Optional wire comparison against the same C register model as effect_menu_browser.py.
if (process.env.MENU_MODEL) {
  const {spawn}=await import("node:child_process");
  const index=JSON.parse(await readFile(new URL("controls.json",root)));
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
      const slot=await editorSlot(wire,0,1,true,true,true);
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
