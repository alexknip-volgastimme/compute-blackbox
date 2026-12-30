// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {readdir,readFile} from "node:fs/promises";
import {orderedModules,moduleCatalog, downloadModule, checkModule, catalogURL, panelButton, categoryName, categoryColor, moduleMemory, memoryDetails, libraryName} from "../web/module-library.js";

import {supported,splitAt,room,insert,before,insertion,transfer,mergePosition} from "../web/split-merge.js";
import {matrixFields} from "../web/editor-layout.js";
import {midiPage} from "../web/llfx.js";
import {supportedFirmware} from "../web/editor-firmware.js";

for (const version of [undefined,"unknown","0.7.15-ble","0.7.100","0.8","0.8.0-","0.8.0.1"])
  assert.equal(supportedFirmware(version),false,version);
for (const version of ["0.8.0-alpha","0.8.0","0.8.1","0.10.0","1.0.0-rc.1+build.2"])
  assert.equal(supportedFirmware(version),true,version);

// Only share headings for repeated selector pairs and a bipolar column.
{
  const params=["From","To","Depth","From","To","Depth"].map(name=>({name}));
  const fields=[2,2,5,2,2,5].map(widget=>({widget}));
  const layout={fields,editor:{blocks:[{table:[[0,1,2],[3,4,5]]}]}};
  const matrix=matrixFields(layout,params);
  assert.equal(matrix.size,6);
  assert.deepEqual(matrix.get(5),{row:2,caption:"Depth"});
  fields[5].widget=4;
  assert.equal(matrixFields(layout,params).size,0);
  fields[5].widget=5;
  params[4].name="Other";
  assert.equal(matrixFields(layout,params).size,0);
}

// Pre-update backup and restore checks remain independent of live editing.

for (const version of ["0.6.0-parallel","0.6.1-parallel","0.6.2-ui","0.6.3-ui","0.7.0-midi","0.7.1-usbdma","0.7.2","0.7.3","0.7.4","0.7.5","0.7.6","0.7.7-memory"])
  assert.equal(supported({firmwareInfo:{version}}),true);
assert.equal(midiPage("0.7.6"),11);
for (const [page,versions] of [
  [0,[undefined,"","unknown","0.7","0.7.x","0.6.99","0.7.4-"]],
  [9,["0.7.0-midi","0.7.0","0.7.1-usbdma","0.7.2"]],
  [10,["0.7.3","0.7.3-rc.1"]],
  [11,["0.7.4","0.7.7-memory","0.7.8","0.7.10","0.8.0-beta.1+build.2","0.8.9"]],
  [13,["0.9.0","0.10.0","1.0.0"]]
]) for (const version of versions) assert.equal(midiPage(version),page,version);
assert.equal(supported({firmwareInfo:{version:"0.5.2-dma3"}}),false);
assert.equal(supported({}),false);
for (const version of ["0.6.0","0.6.1-parallel"]) {
  const device={firmwareInfo:{version}};
  assert.equal(supported(device),true);
}
for (const version of ["0.6.2","0.6.3-unknown","0.7.8","0.7.9","0.7.11-ble","0.10.0","1.0.0-rc.1+build.2"]) {
  const device={firmwareInfo:{version}};
  assert.equal(supported(device),true,version);
}
for (const version of ["0.5.99","0.7.x","unknown","0.7.9-"])
  assert.equal(supported({firmwareInfo:{version}}),false,version);
const empty=()=>({slots:Array(16).fill(null),parallel:0});
assert.deepEqual(splitAt(empty(),0),[1,0,1,1,50]);
const sparse=empty();
sparse.slots[2]={name:"A"};
assert.deepEqual(splitAt(sparse,2),[1,2,3,3,50]);
sparse.slots[6]={name:"B"};
assert.deepEqual(splitAt(sparse,2),[1,2,3,7,50]);
Object.assign(sparse,{parallel:1,pre:2,mid:3,end:7});
assert.equal(insertion(sparse,insert+3).slot,7);
assert.equal(mergePosition(sparse,5,6),8);
const original=sparse.slots[6];
const {from}=insertion(sparse,before+6);
transfer(sparse,from,before+6,{name:"B"});
assert.equal(sparse.slots[7],original);
for (let n=14;n<=16;++n) {
  const full=empty();
  for (let i=0;i<n;++i) full.slots[i]={i};
  assert.equal(room(full),n<16);
  if (n>14) assert.throws(()=>splitAt(full,0));
  else assert.deepEqual(splitAt(full,0),[1,0,1,2,50]);
  Object.assign(full,{parallel:1,pre:0,mid:1,end:3});
  assert.equal(room(full),false);
  assert.throws(()=>insertion(full,insert+2));
  transfer(full,1,insert+1,full.slots[1]);
  assert.equal(full.slots.filter(Boolean).length,n);
  assert.equal(full.mid,2);
}

const root=new URL("../web/modules/",import.meta.url);
const source=new URL(".",catalogURL).href;
const lookedUp=new Set();
const current=JSON.parse(await readFile(new URL("catalog.json",root)));
globalThis.fetch=async url=>{
  const request=new URL(url);
  if (request.href===catalogURL) return Response.json({...current,modules:current.modules.slice(0,5)});
  if (request.pathname.endsWith("/catalog.json")) {
    assert(request.searchParams.has("refresh"));
    assert(!lookedUp.has(request.href),"Refresh reused a cached catalog URL");
    lookedUp.add(request.href);
    return Response.json(current);
  }
  return new Response(await readFile(new URL(request.pathname.slice(new URL(source).pathname.length),root)));
};
const rows=await moduleCatalog();
assert.equal(rows.length,current.modules.length);
assert.equal((await moduleCatalog()).length,current.modules.length);
assert.equal(lookedUp.size,2);
const byId=new Map(rows.map(row=>[row.id,row]));
assert.equal(byId.size,rows.length,"Publish one version per module ID");
const palindrom=byId.get(0x504c4431);
assert.equal(orderedModules([palindrom])[0].name,"PALINDROM DLY");
assert.deepEqual(rows.filter(row=>row.name==="NEBELMASCHINE").map(row=>row.id),[0x4e45424c],
  "NEBEL updates in place under its original module ID");
assert(!byId.has(0x56494245), "LEGACY UNI-VIBE v3 lives in the archive");
assert.deepEqual(rows.filter(row=>row.name==="ROTOVIBE").map(row=>[row.id,row.origin]),
  [[0x55564231,"COMPUTE"]]);
assert.deepEqual(rows.filter(row=>row.name==="SPRING").map(row=>row.id),
  [0x53505231]);
assert(!byId.has(0x53505247), "LEGACY SPRING v3 lives in the archive");
const nebel=byId.get(0x4e45424c);
assert.deepEqual([nebel.category,nebel.panelButton,nebel.origin],["Reverb","REV","COMPUTE"]);
assert.deepEqual(rows.filter(row=>row.name==="DIGITAL DELAY").map(row=>[row.id,row.origin]),
  [[0x44444c32,"COMPUTE"]]);
assert(!byId.has(0x44444c59), "Legacy DIGITAL DELAY is archived");
// Publication is defined by the catalog. For active identities, match the
// checked-in source descriptors to the distributed library.
const sources=new URL("../modules/",import.meta.url);
const activeSources=new Map();
for (const file of await readdir(sources,{recursive:true})) {
  if (!file.endsWith(".json")) continue;
  const spec=JSON.parse(await readFile(new URL(file,sources),"utf8"));
  const id=Number(spec.id);
  if (!spec.parameters || !byId.has(id)) continue;
  assert(!activeSources.has(id),file+" repeats an active module ID");
  activeSources.set(id,spec);
}
for (const {id,version,name,distribution="source",license,abi} of rows) {
  const spec=activeSources.get(id);
  if (distribution==="prebuilt") {
    assert(!spec && license && abi,"Invalid prebuilt listing for "+name);
    continue;
  }
  assert.equal(distribution,"source");
  assert(spec,`Missing active LLFX source for ${name}`);
  assert.equal(version,spec.version,name);
  assert.equal(name,libraryName(spec.name),name);
}
const archivedPitch=await readFile(new URL("../../archive/llfx/poly-pitch/poly-pitch-v5.llfx",root));
assert.throws(()=>checkModule(archivedPitch,true,true,true,true,true,true,false),/Pitch display/);
assert(!byId.has(0x504f4c50));
for (const row of rows) {
  const bytes=await downloadModule(row);
  assert.deepEqual(moduleMemory(bytes),{
    packageBytes:row.packageBytes,stateBytes:row.stateBytes,splitStateBytes:row.splitStateBytes
  },row.name+" catalog memory sizes");
  const tag=new TextDecoder().decode(bytes.slice(40,60)).split("\0")[1];
  assert.equal(current.modules.find(entry=>entry.id===row.id).panelButton,panelButton(tag),row.name);
  assert.equal(row.panelButton,({Amp:"AMP",Cab:"CAB",Delay:"DLY",Modulation:"MOD",Reverb:"REV"})[row.category] || "FX");
  assert.equal(row.category,categoryName(tag),row.name);
  assert.deepEqual(checkModule(bytes),{id:row.id,version:row.version});
  if (row.name==="SPRING") {
    const {decodeModuleUI}=await import("../web/module-ui.js");
    const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
    const count=bytes[32], end=68+24*count+view.getUint32(64,true);
    const ui=decodeModuleUI(bytes.subarray(end-2-view.getUint16(end-4,true),end-4),count);
    assert.deepEqual(ui.sections,[]);
    assert.deepEqual(ui.fields.map(f=>f.group),[0,0,0,0,0,62,0,63,62,62]);
    assert.deepEqual(ui.fields.slice(0,5).map(f=>f.widget),[1,1,1,1,1]);
  }
  if (["ORGANOID","COMPUTRESSOR"].includes(row.name)) {
    const {decodeModuleUI}=await import("../web/module-ui.js");
    const v=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
    const count=bytes[32], end=68+24*count+v.getUint32(64,true);
    assert(bytes[4]&128,row.name+" has UI metadata");
    const meta=end-v.getUint16(end-2,true), size=v.getUint16(end-4,true);
    assert(bytes[meta+9]&16,row.name+" has declarative UI");
    const ui=decodeModuleUI(bytes.subarray(end-2-size,end-4),count);
    const index=row.name==="ORGANOID"?6:0, at=68+24*index;
    assert.equal(ui.fields[index].widget,1,row.name+" threshold is a slider");
    assert.equal(v.getUint16(at+12,true),0);
    assert.equal(v.getUint16(at+14,true),45);
    assert.equal(v.getUint16(at+16,true),25);
  }
  if (row.name==="USBMASCHINE") {
    assert.throws(()=>checkModule(bytes,...Array(18).fill(true),false),/resource declarations/);
  }
  if (row.name==="ROTORMASCHINE" && row.version>=2) assert.throws(()=>checkModule(bytes,...Array(24).fill(true),false),/retained bypass state/);
  if (row.name==="CAB IR") assert.throws(()=>checkModule(bytes,...Array(19).fill(true),false),/RAW INPUT for SPL1/);
  if (row.name==="POLYPITCH" || row.name==="TRANSPOSE") {
    const {decodeModuleUI}=await import("../web/module-ui.js");
    const v=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
    const count=bytes[32], end=68+24*count+v.getUint32(64,true);
    const ui=decodeModuleUI(bytes.subarray(end-2-v.getUint16(end-4,true),end-4),count);
    assert.deepEqual(ui.fields.map(f=>f.widget),row.name==="POLYPITCH" ? [3,0,0] : [1,1,1,1,1,0]);
    if (row.name==="TRANSPOSE") {
      const old=await readFile(new URL("../archive/llfx/transpose/transpose-v1.llfx",import.meta.url));
      assert.deepEqual(checkModule(old),{id:row.id,version:1});
      for (let i=0;i<5;i++) {
        const at=68+i*24;
        assert.deepEqual([...bytes.subarray(at,at+22)],[...old.subarray(at,at+22)]);
      }
      assert.equal(bytes[68+5*24+20],40);
      assert.deepEqual(ui.sections.map(s=>s.panel),["MORE"]);
      assert.deepEqual(ui.fields.map(f=>f.group),[0,0,0,1,1,1]);
      const meta=end-v.getUint16(end-2,true);
      assert.deepEqual(ui.fields.map((_,i)=>bytes[meta+10+14*i+2]),[0,1,2,4,5,3]);
    }
  }
  if (row===nebel) {
    // The granular engine keeps its original controls without a Tails switch.
    assert.equal(bytes[32],27);
    assert.doesNotThrow(()=>checkModule(bytes,true,true,true,true,true,false));
  } else if (["Reverb","Delay"].includes(row.category)) {
    assert.throws(()=>checkModule(bytes,true,true,true,true,true,false),/Tails/);
    const packed=bytes[6]>=4, units=new Map();
    for (let k=0;k<bytes[32];++k) {
      const at=(packed ? 68 : 64)+k*(packed ? 24 : 16), values=at+(packed ? 12 : 8);
      const role=bytes[values+7];
      if (role>=2 && role<=4) units.set(role,bytes[values+4]);
    }
    assert.equal(units.get(4),1,row.name+" tails on by default");
    if (units.has(2) || units.has(3)) {
      assert.throws(()=>checkModule(bytes,true,true,true,true,false),/Dry.Wet/);
      assert.equal(units.get(2),61,row.name+" unity dry default");
      assert(units.get(3)>0 && units.get(3)<=54,row.name+" wet default");
    } else assert.doesNotThrow(()=>checkModule(bytes,true,true,true,true,false));
  }
  if (bytes[33]===3) assert.throws(()=>checkModule(bytes,true,true,true,true,true,true,true,false),/profile/);
  if (bytes[33]===2) assert.throws(()=>checkModule(bytes,true,true,true,false),/profile/);
  if (bytes[35]) assert.throws(()=>checkModule(bytes,false),/profile/);
  bytes[40]^=1;
  assert.throws(()=>checkModule(bytes),/CRC/);
  await assert.rejects(downloadModule({...row,sha256:"0".repeat(64)}),/SHA-256/);
}
assert.equal(memoryDetails({packageBytes:3174,stateBytes:4040}), "File 3.1 KiB · State 3.9 KiB");
assert.equal(memoryDetails({}), "");
const matching=orderedModules([{id:rows[0].id,version:rows[0].version,name:"Installed"}],rows)[0];
assert.equal(matching.stateBytes,rows[0].stateBytes);
assert.equal(orderedModules([{id:rows[0].id,version:999,name:"Unknown"}],rows)[0].stateBytes,undefined);
const unordered=[
  {id:4,name:"B",category:"SFX",version:1}, {id:3,name:"JCM2000",category:"AMP",version:1},
  {id:2,name:"Glitsch",category:"SFX",version:1}, {id:1,name:"jcm900",category:"AMP",version:1}];
assert.deepEqual(orderedModules(unordered,[{id:2,category:"Glitch"}]).map(row=>row.id),[1,3,4,2]);
assert.deepEqual(unordered.map(row=>row.id),[4,3,2,1]);
assert.deepEqual(["COMP","CMP","Dynamics","PITCH","PIT","Glitch","Cabinet"].map(categoryName),
                 ["Comp","Comp","Comp","Pitch","Pitch","SFX","Cab"]);
assert.equal(categoryColor("COMP"),categoryColor("CMP"));
assert.equal(categoryColor("CMP"),"rgb(82 125 239)");
assert.equal(categoryColor("MOD"),"rgb(0 239 255)");
const sorted=orderedModules(rows);
assert.deepEqual([...new Set(sorted.map(row=>row.category))],
                 ["Comp","Drive","Amp","Cab","EQ","Pitch","Modulation","Delay","Reverb","Synth","SFX","Other"]);
assert.equal(sorted.find(row=>row.name==="COMPUTRESSOR").category,"Comp");
assert(!sorted.some(row=>row.name==="STUDIO" || row.origin==="LEGACY"));
const fetchPackage=globalThis.fetch;
// Publishing another manifest entry is sufficient for discovery.
globalThis.fetch=async()=>Response.json({format:1,modules:[{...rows[0],name:"Published later",version:20}]});
assert.equal((await moduleCatalog())[0].name,"PUBLISHED LATER");
console.log("PASS dynamic GitHub catalog, every published LLFX, CRC, SHA-256 and wet compatibility");

// Exercise paging over actual SysEx frames, including choice names on the last page.
const {editorSlot,editorState,editorColors,editorEdit,edit,presetNumber,copilotState,copilotAction}=await import("../web/llfx.js");
{
  const {historyShortcut,historyStep,removedStep,replay,stamp}=await import("../web/sound-history.js");
  assert.equal(historyShortcut({ctrlKey:true,key:"я",code:"KeyZ"}),"toggle");
  assert.equal(historyShortcut({metaKey:true,code:"KeyZ"}),"toggle");
  assert.equal(historyShortcut({ctrlKey:true,code:"KeyY"}),"redo");
  assert.equal(historyShortcut({metaKey:true,shiftKey:true,code:"KeyZ"}),"redo");
  assert.equal(historyShortcut({ctrlKey:true,code:"KeyZ",target:{isContentEditable:true}}),undefined);
  const s={rev:100,active:3,scene:0,bank:1,library:9,dirty:true,ids:[27],masks:[1,1,0,0]};
  const before=stamp(s);
  const ui={maps:[],learn:0,recallScene:0};
  const entry={id:27,generation:4};
  const clean=await removedStep(null,{...s,dirty:false},edit.remove,[0],entry,ui,13);
  assert.deepEqual(clean.undo,[edit.load,[3]]);
  assert.deepEqual(historyStep(s,edit.param,[0,0,2,0],{params:[{value:500}]}).undo,
    [edit.param,[0,0,244,1]]);
  let value=42;
  const ops=[];
  const link={exchange:async (header,bytes)=>{
    assert.equal(new DataView(Uint8Array.from(bytes).buffer).getUint32(0,true),s.rev);
    if(header[0]===36)
      return Uint8Array.of(0,12,0,0,0,value,0,0,0,1,value,0,100,0,0);
    assert.equal(header[0],38);
    const op=header[5];
    ops.push(op);
    if(op===edit.remove) {
      s.ids[0]=0;s.masks.fill(0);s.rev=101;return Uint8Array.of(0);
    }
    if(op===edit.add) {
      assert.deepEqual(bytes.slice(4),[27,0,0,0,4,0,0,0,0]);
      s.ids[0]=27;s.masks[0]=1;value=10;s.rev=102;return Uint8Array.of(0);
    }
    assert.equal(header[6],128);
    if(op===edit.param) value=bytes[6];
    if(op===edit.scene) s.scene=bytes[4];
    if(op===edit.enable) s.masks[s.scene]=bytes[5];
    s.rev=s.scene===0 && s.masks[1] && value===42 ? 100 : s.rev+1;
    return Uint8Array.of(0,s.rev,0,0,0,s.masks[s.scene],0,s.scene,...(op===edit.param?[value,0]:[]));
  }};
  const step=await removedStep(link,s,edit.remove,[0],entry,ui,13);
  await editorEdit(link,s.rev,edit.remove,[0]);
  step.after=step.expected=stamp(s);
  const read=async()=>structuredClone(s);
  const run=direction=>replay(link,step,direction,read,()=>true);
  ++s.rev;
  await assert.rejects(run("undo"),/Pedal changed/);
  assert.deepEqual(ops,[edit.remove]);
  --s.rev;
  step.expected=await run("undo");
  assert.deepEqual(step.expected,before);
  assert.deepEqual(s.masks,[1,1,0,0]);
  assert.equal(value,42);
  assert.deepEqual(await run("redo"),step.after);
  assert.deepEqual(ops,[edit.remove,edit.add,edit.param,edit.scene,edit.enable,edit.scene,edit.remove]);
  console.log("PASS one-step undo/redo, guarded revisions, removals, scene masks and control restoration");
}
const {pack7,unpack7}=await import("../web/pxota.js");
// USB uses send/read rather than the Bluetooth exchange method.
{
  const {effectCapabilities,quickEdit,edit}=await import("../web/llfx.js");
  let answer, sends=0;
  const link={send(frame) {
    ++sends;
    const request=unpack7(frame.slice(1,-1));
    const header=request.slice(6,13);
    const body=header[0]===9 ? [...header,0,16,255,1,255,255,16] : [...header,1];
    answer=[0xf0,...pack7([0,0x59,0x49,body.length,0,0,...body,~body.reduce((sum,n)=>sum+n,0)&255]),0xf7];
    return true;
  },async read() {return answer;}};
  assert.equal((await effectCapabilities(link)).incremental,true);
  await assert.rejects(quickEdit(link,1,edit.param,[0,0,42,0]),/invalid LLFX format/);
  assert.equal(sends,2);
}
// Read the reason with the failing transaction token, including on legacy ACKs.
for (const legacy of [false,true]) {
  const {activateEffect}=await import("../web/llfx.js");
  let failed;
  const link={async exchange(header) {
    if (header[0]===7) {failed=header.slice(1,5); return Uint8Array.of(6);}
    assert.deepEqual(header,[35,...failed,7,0]);
    return legacy ? Uint8Array.of(1) : Uint8Array.of(0,...new TextEncoder().encode("Wet lane occupied"));
  }};
  await assert.rejects(activateEffect(link,{id:5,generation:1},1,false),
    e=>e.pedalStatus===6 && e.message===(legacy ? "Audio configuration rejected" : "Wet lane occupied"));
}
let image=await readFile(new URL("../archive/llfx/ritmik-amp/RITMIK-AMP-v6.llfx",import.meta.url));
assert.throws(()=>checkModule(image,true,true,false),/profile/);
let spec=JSON.parse(await readFile(new URL("pedal-effects/ritmik-amp/module.json",sources)));
const encode=new TextEncoder();
const pages=[];
let answer, signedShift=false;
const link={
  send(frame) {
    const d=unpack7(frame.slice(1,-1)), field=d[17];
    assert.equal(d[11],3);
    let data;
    if (d[6]===36) {
      const part=spec.parameters.slice(field,field+4);
      data=new Uint8Array(21+22*part.length);
      data.set(image.slice(40,60)); data[20]=spec.parameters.length;
      const view=new DataView(data.buffer);
      part.forEach((p,k)=>{
        const at=21+22*k;
        data.set(encode.encode(p.name),at);
        [p.min,p.max,p.step,p.default].forEach((value,j)=>view.setUint16(at+12+2*j,value,true));
        data[at+20]=signedShift && !k && !field ? 128 : p.unit==="pitch_st" ? 5 : p.unit==="ms" ? 1 : 0;
        data[at+21]=p.choices?.length || 0;
      });
    } else {
      assert.equal(d[6],39);
      const labels=spec.parameters[field].choices.slice(d[18],d[18]+8);
      data=new Uint8Array(12*labels.length);
      labels.forEach((label,i)=>data.set(encode.encode(label),12*i));
    }
    pages.push([d[6],field]);
    const body=[...d.slice(6,13),0,...data];
    answer=[0xf0,...pack7([0,0x59,0x49,body.length,0,0,...body,~body.reduce((s,v)=>s+v,0)&255]),0xf7];
    return true;
  },
  async read() { return answer; }
};
const slot=await editorSlot(link,3,17);
assert.deepEqual(pages,[[36,0],[39,0],[36,4],[36,8],[39,8]]);
assert.deepEqual(slot.params.map(p=>p.name),spec.parameters.map(p=>p.name));
assert.deepEqual(slot.params[0].choices,["CLEAN","BREAKUP","CRUNCH","LEAD"]);
assert.deepEqual(slot.params[8].choices,["OFF","ON"]);
console.log("PASS named Web MIDI channel and Stomp controls across three pages");

for (const [name,manifest] of [["POLYHARM","polyharm/module.json"],["TRANSPOSE","transpose.json"],["POLYPITCH","poly-pitch-st.json"]]) {
  image=await readFile(new URL(rows.find(row=>row.name===name).file,root));
  spec=JSON.parse(await readFile(new URL("pedal-effects/"+manifest,sources)));
  signedShift=name==="POLYPITCH";
  const slot=await editorSlot(link,3,17);
  signedShift=false;
  assert.equal(slot.name,name);
  if (name==="POLYPITCH") {
    const p=slot.params[0];
    assert.deepEqual([p.min,p.max,p.step,p.value,p.semitones],[0,48,1,24,true]);
  } else if (name==="TRANSPOSE") {
    assert.deepEqual(slot.params.map(p=>p.choices[p.value]),["-2 st","50%","0 dB","100%","0 ct","GUITAR"]);
    spec.parameters.forEach((p,i)=>assert.deepEqual(slot.params[i].choices,p.choices));
  }
  else {
    spec.parameters.forEach((p,i)=>assert.deepEqual(slot.params[i].choices,p.choices));
    assert(slot.params[5].ms);
  }
}

// Extended reads are negotiated. The original 128-byte state remains usable.
const presetLink={
  send(frame) {
    const d=unpack7(frame.slice(1,-1));
    let data=[];
    if (d[6]===35) {
      data=new Uint8Array(128+d[11]);
      if (d[11]>=1) data[128]=5;
      if (d[11]>=2) data[129]=2;
      if (d[11]>=3) data[130]=1;
      if (d[11]===4) data[131]=0x80|16;
    } else if (d[6]===40 || d[6]===42) {
      assert.equal(d[6]===40 ? d[11] : d[12],1);
      data=new Uint8Array(40);
      data[5]=d[6]===40 ? 254 : 39;
      if (d[6]===42) data[39]=1;
    } else if (d[6]===37) {
      assert.equal(d[11],40);
      data=new Uint8Array(56);
      new DataView(data.buffer).setUint16(2,0xfd20,true);
      for (let i=0;i<40;++i) data[16+i]=i%8;
    } else {
      assert.equal(d[6],38);
      assert.equal(d[11],19);
      assert.deepEqual([...d.slice(17,-1)],[39,3,...encode.encode("1234567890123456")]);
    }
    const body=[...d.slice(6,13),0,...data];
    answer=[0xf0,...pack7([0,0x59,0x49,body.length,0,0,...body,~body.reduce((s,v)=>s+v,0)&255]),0xf7];
    return true;
  },
  async read() {return answer;}
};
assert.equal((await editorState(presetLink)).color,undefined);
assert.equal((await editorState(presetLink,true)).color,5);
assert.equal((await editorState(presetLink,true)).overclock,undefined);
assert.equal((await editorState(presetLink,true,true)).overclock,2);
assert.equal((await editorState(presetLink,true,true)).longTapMute,undefined);
assert.equal((await editorState(presetLink,true,true,true)).longTapMute,1);
const modern=await editorState(presetLink,true,true,true,true);
assert.equal(modern.sceneCc,16);
assert.equal(modern.dirty,true);
assert.deepEqual([0,1,39,254,255].map(presetNumber),["00","01","39","--","--"]);
assert.equal((await copilotState(presetLink)).slot,254);
assert.equal((await copilotAction(presetLink,1,0,39)).dirty,true);
const bankColors=await editorColors(presetLink,17);
assert.equal(bankColors.palette[1],"rgb(255,166,0)");
assert.equal(bankColors.slots[39],7);
await editorEdit(presetLink,17,edit.saveAs,[39,3,...encode.encode("1234567890123456")]);
console.log("PASS old and extended preset state, device palette, slot 39 and atomic Save As request");

// Run the editor batch against a paged pedal directory and the real catalog bytes.
const {updateInstalled,pitchText}=await import("../web/editor.js");
assert.deepEqual([0,1,25,49,50,51,75,100].map(pitchText),
  ["-24 ST","-23.52 ST","-12 ST","-0.48 ST","0 ST","+0.48 ST","+12 ST","+24 ST"]);
globalThis.fetch=fetchPackage;
const [pitch,harmony,octave]=["POLYPITCH","POLYHARM","POLYOCTAVE"].map(name=>rows.find(row=>row.name===name));
const local={id:1,version:99};
const directory=[{...pitch,version:pitch.version-1},{...harmony,version:harmony.version-1},
  {...octave,version:octave.version+1},local];
let commitError=8, buffer, response;
const written=[];
const store={
  send(frame) {
    const d=unpack7(frame.slice(1,-1)), op=d[6], offset=d[11]+256*d[12];
    let data=[], code=0;
    if (op===9 && offset===0) data=[0,0,0,0,0,0,128];
    else if (op===9 && offset===1) data=encode.encode("COMPUTE|0.8.8|Legacy|LIB6|1.5|abcdef123456");
    else if (op===9 && offset===2) data=[1,15];
    else if (op===5) {
      data=new Uint8Array(33*Math.min(4,directory.length-offset));
      const view=new DataView(data.buffer);
      directory.slice(offset,offset+4).forEach((row,i)=>{
        view.setUint32(33*i,row.id,true); view.setUint32(33*i+4,row.version,true);
        data[33*i+12]=Number(!!row.damaged);
      });
    } else if (op===1) buffer=new Uint8Array(offset);
    else if (op===2) buffer.set(d.slice(13,-1),offset);
    else {
      assert.equal(op,4);
      const item=checkModule(buffer);
      const target=directory.find(row=>row.id===item.id);
      assert(target && (target.version<item.version || (target.damaged && target.version===item.version)));
      if (commitError && commitError!==17 && item.id===harmony.id) code=commitError;
      else {
        target.version=item.version; target.damaged=false; written.push(item.id);
        if ([17,24,25].includes(commitError) && item.id===pitch.id) code=commitError;
      }
    }
    const body=[...d.slice(6,13),code,...data];
    response=[0xf0,...pack7([0,0x59,0x49,body.length,0,0,...body,~body.reduce((s,v)=>s+v,0)&255]),0xf7];
    return true;
  },
  async read() {return response;}
};
const batch=()=>updateInstalled(store,[pitch,harmony,octave,...rows.filter(row=>row.category!=="Pitch")],
()=>{});
const item=row=>`• ${row.name} v${row.version}`;
await assert.rejects(batch(),error=>{
  const [message,...completed]=error.message.split("\n");
  assert.match(message,/Updated 1\/2.*storage I\/O error/);
  assert.deepEqual(completed,[item(pitch)]);
  return true;
});
assert.deepEqual(written,[pitch.id]);
commitError=7;
await assert.rejects(batch(),/Pedal storage is full.*Remove an unused module or impulse/);
assert.deepEqual(written,[pitch.id]);
commitError=0;
assert.equal(await batch(),`Updated 1 of 1 modules.\n${item(harmony)}`);
assert.equal(await batch(),"All installed modules are up to date.");
assert.deepEqual(written,[pitch.id,harmony.id]);
directory[0].damaged=true;
directory[2].damaged=true; // even a damaged newer version must not be downgraded
assert.match(await batch(),/Updated 1 of 1/);
assert.deepEqual(written,[pitch.id,harmony.id,pitch.id]);
directory[0].version--;
directory[1].version--;
commitError=17;
assert.deepEqual((await batch()).split("\n"),["Updated 2 of 2 modules.",item(pitch)+" · Reload preset to apply",item(harmony)]);
for (const code of [24,25]) {
  directory[0].version=pitch.version-1;
  directory[1].version=harmony.version-1;
  commitError=code;
  await assert.rejects(batch(),/Updated 1\/2.*LLFX installed/);
  assert.equal(directory[0].version,pitch.version);
  assert.equal(directory[1].version,harmony.version-1);
}
directory.length=0;
assert.match(await batch(),/No modules installed/);
console.log("PASS Update all over USB-MIDI model, partial failure and retry");

await import("./dev-preset.mjs");
