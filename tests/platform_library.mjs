// Exercise the distributed image through the unmodified editor protocol.
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {DemoPedal} from "../web/demo-pedal.js";
import {moduleCatalog,downloadModule} from "../web/module-library.js";
import {installedEffects,editorSlot,editorEdit,editorState,editorValues,le32,edit,
        microList,microRequest} from "../web/llfx.js";

const local=new URL("../web/modules/",import.meta.url);
const live=process.argv.includes("--live");
if (!live) globalThis.fetch=async input=>{
  assert(new URL(input).href.startsWith(local.href));
  return new Response(await readFile(new URL(input)));
};
const base=live ? "https://alexknip-volgastimme.github.io/compute-blackbox/modules/" : local;
const row=(await moduleCatalog(new URL("catalog.json",base))).find(m=>m.id===0x504c5446);
assert.equal(row.category,"Amp");
assert.equal(row.panelButton,"AMP");
assert.equal(row.version,1);
const bytes=await downloadModule(row);
assert.deepEqual(bytes,new Uint8Array(await readFile(new URL("pedal-effects-v1/PLATFORM-v1.llfx",local))));
const link=new DemoPedal().link();
await link.installModule(bytes);
const item=(await installedEffects(link)).find(m=>m.id===row.id);
const state=()=>editorState(link,true,true,true,true,null,true);
const rev=async()=>(await state()).rev;
const send=async(op,bytes)=>editorEdit(link,await rev(),op,bytes);
const read=async()=>(await editorValues(link,0,await rev())).values.map(v=>v.value);
await send(edit.add,[...le32(item.id),...le32(item.generation),0]);
const schema=await editorSlot(link,0,await rev(),true,true,true);
assert.deepEqual(schema.params.map(p=>p.name),
  "GAIN VOLUME BASS MIDDLE TREBLE TONESTACK PRESENCE DEPTH PA JAZZ OVERSAMPLE".split(" "));
assert.deepEqual(schema.params[5].choices,["FENDER","MARSHALL","BAXANDALL"]);
for (const i of [8,9]) assert.deepEqual(schema.params[i].choices,["OFF","ON"]);
assert.deepEqual(schema.params[10].choices,["OFF","2X"]);
assert.deepEqual(schema.layout.sections.map(s=>[s.panel,s.title]),[["MORE","MORE"]]);
assert.deepEqual(await read(),[40,50,50,50,50,0,50,50,0,0,0]);
const visibleControls=async group=>{
  const {values}=await editorValues(link,0,await rev());
  return schema.params.filter((p,i)=>schema.layout.fields[i].group===group&&!values[i].hidden)
    .sort((a,b)=>a.order-b.order).map(p=>p.name);
};
assert.deepEqual(await visibleControls(0),["GAIN","VOLUME","BASS","MIDDLE","TREBLE","TONESTACK"]);
assert.deepEqual(await visibleControls(1),["PA","JAZZ","OVERSAMPLE"]);
await send(edit.param,[0,8,1,0]);
assert.deepEqual(await visibleControls(1),["PA","PRESENCE","DEPTH","JAZZ","OVERSAMPLE"]);
await send(edit.param,[0,9,1,0]);
assert.deepEqual(await visibleControls(1),["JAZZ"]);
await send(edit.param,[0,9,0,0]);
const knobs=[93,27,17,42,58,2,68,31,1,0,1];
for (const [i,v] of knobs.entries()) await send(edit.param,[0,i,v,0]);
await microRequest(link,0,await rev(),3,0,[65,0]);
const [[name,id]]=await microList(link,0,await rev());
assert.equal(name,"A");
await send(edit.param,[0,10,0,0]);
await send(edit.param,[0,8,0,0]);
await send(edit.param,[0,9,1,0]);
await microRequest(link,0,await rev(),2,id);
assert.deepEqual(await read(),knobs);
await send(edit.scene,[1]);
await send(edit.enable,[0,0]);
await send(edit.scene,[0]);
await send(edit.enable,[0,1]);
await send(edit.save,[0]);
await send(edit.param,[0,5,0,0]);
await send(edit.param,[0,10,0,0]);
await send(edit.enable,[0,0]);
await send(edit.load,[0]);
assert.deepEqual((await state()).masks.slice(0,2),[1,0]);
assert.deepEqual(await read(),knobs);
console.log("PASS PLATFORM v1 library, install, MORE, preset, scenes, micro preset",row.sha256);
