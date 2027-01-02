// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {readFileSync as read,mkdtempSync,writeFileSync,rmSync} from "node:fs";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {createHash} from "node:crypto";
import {describeModule,DemoPedal} from "../web/demo-pedal.js";
import {edit,liveState,editorEdit,le32,upload} from "../web/llfx.js";
import {checkModule} from "../web/module-library.js";
import {checkPreset} from "../web/lib6.js";

const dir="web/modules/",archive="web/compat/abi14/";
const catalog=root=>JSON.parse(read(root+"catalog.json")).modules;
const current=catalog(dir),previous=catalog(archive),images=new Map(),files=[],expected=[];
const dsp=b=>{
  const code=Math.ceil((68+24*b[32]+b.readUInt32LE(64))/16)*16+(b[35]>=2?16:0);
  return b.subarray(code,code+b.readUInt16LE(28));
};
let count=0,labels=0;
// Compare the ABI-only builds even after a later sound release replaces the active binary.
const temp=mkdtempSync(join(tmpdir(),"abi15-"));
process.on("exit",()=>rmSync(temp,{recursive:true,force:true}));
function abi15File(name,hash) {
  const path="web/modules/pedal-effects-v1/"+name;
  const image=execFileSync("git",["show","e8e465483ed380c0d4ee36ecf6849e6e967ea808:"+path]);
  assert.equal(createHash("sha256").update(image).digest("hex"),hash,name);
  const file=join(temp,name);
  writeFileSync(file,image);
  return file;
}
const abiOnly={
  GLITSCHMASCHINE:abi15File("glitschmaschine.llfx","be5a2e26bf1ae751753ebad011bbd310bb7bc0fb7d09f981d911e2ef8ffa3d5f"),
  PLATFORM:abi15File("PLATFORM-v1.llfx","0c707cf53a21826657a98d39df59aac84aee44d0951066ded278749c2ff66a71"),
  TRANSPOSE:abi15File("transpose.llfx","260209024924d623651c951eab1022c33b9152cadcca2e94e5ee54eefbe59b86"),
  "FLÜRESCENT MICRO":abi15File("fluerescent-micro.llfx","ad848ed759d9dc29757ff991b253426bc653e7e3d06b0b261964160480d91605"),
  CABINET:abi15File("CABINET.llfx","b185db38c6f9e3e153241743af194d138c6a008a38074377c3c2ae8faf0d481d"),
  SCHWARZLOCH:"archive/llfx/schwarzloch/SCHWARZLOCH-v11.llfx",
  "MIC PRE":"web/basic/mic-pre.llfx",
};
for (const row of previous) {
  assert.equal(row.origin,"COMPUTE");
  assert.ok(Number.isFinite(Date.parse(row.addedAt)));
  const prior=read((row.archived?archive:dir)+row.file);
  assert.equal(createHash("sha256").update(prior).digest("hex"),row.sha256);
  assert(prior[6]<5 && row.name!=="MIDIMASCHINE");
  const latest=current.find(x=>x.id===row.id),active=dir+latest.file,image=read(active);
  images.set(row.name,image);
  const file=abiOnly[row.name] ?? active;
  const b=file===active ? image : read(file);
  if (row.name==="GLITSCHMASCHINE") {
    const next=describeModule(image);
    assert.deepEqual([next.params[12].name,next.params[15].name],["WET","DRY"]);
    for (const source of [prior,b]) {
      const pedal=new DemoPedal();
      pedal.seed([pedal.install(source)]);
      const slot=pedal.working.slots[0];
      slot.values=[1,1,3,23,20,72,36,24,15,92,54,1,50,112,1,2,87];
      pedal.install(image);
      assert.deepEqual(slot.values,[1,1,3,23,20,72,36,24,15,92,54,1,61,112,1,0,2,87]);
      slot.values[12]=49;
      slot.values[15]=55;
      assert.deepEqual(pedal.decode(pedal.encode(pedal.working)).slots[0].values,slot.values);
    }
    files.push(active);
    expected.push(String(next.schema));
    for (const p of next.params) {
      expected.push(...p.choices);
      labels+=p.choices.length;
    }
  }
  if (row.name==="SCHWARZLOCH") {
    const next=describeModule(image);
    assert.equal(next.params[9].name,"LOW CUT");
    assert.deepEqual(next.params[9].choices,Array.from({length:97},(_,i)=>(20+5*i).toFixed(2)+" Hz"));
    for (const source of [prior,b]) for (const sync of [0,1]) {
      const pedal=new DemoPedal();
      pedal.seed([pedal.install(source)]);
      const values=pedal.working.slots[0].values;
      values[9]=1-sync;
      values[10]=source===b ? 14 : sync*14;
      if (source===b) values[11]=sync;
      pedal.install(image);
      assert.deepEqual(pedal.working.slots[0].values,
        [...values.slice(0,9),120,1-sync,values[10]||1,sync]);
    }
    files.push(active);
    expected.push(String(next.schema));
    for (const p of next.params) {
      expected.push(...p.choices);
      labels+=p.choices.length;
    }
  }
  if (row.name==="NEBELMASCHINE") {
    const v18=read("archive/llfx/nebelmaschine/nebelmaschine-v18.llfx");
    const old=describeModule(v18), next=describeModule(image);
    assert.deepEqual([old.version,next.version,next.id],[18,19,0x4e45424c]);
    assert.deepEqual(next.params,old.params);
    assert.deepEqual(next.layout,old.layout);
    const pedal=new DemoPedal();
    pedal.seed([pedal.install(v18)]);
    const p=pedal.working, slot=p.slots[0];
    slot.values[0]=758;
    slot.values[1]=46; // Free DENSITY shares a knob with the stored tempo division.
    slot.values[23]=87; // SIZE VAR crosses the first 128 bits.
    slot.enabled=[true,false,true,false];
    p.maps[0]=[0,1,55,0,0,0,0,0];
    const preset=pedal.encode(p);
    assert.deepEqual([...preset.slice(0,4)],[2,55,0,10]); // CC 55, stable bit 10
    pedal.install(image);
    assert.deepEqual(pedal.encode(p),preset);
    const restored=pedal.decode(preset);
    assert.deepEqual(restored.slots[0].values,slot.values);
    assert.deepEqual(restored.slots[0].enabled,slot.enabled);
    assert.deepEqual(restored.maps[0],p.maps[0]);
  }
  if (row.name==="PLATFORM" || row.name==="TRANSPOSE") {
    assert.deepEqual(describeModule(image).params,describeModule(b).params);
    assert.equal(describeModule(image).schema,describeModule(b).schema);
  }
  if (row.name==="MIC PRE") {
    assert.equal(image[6],b[6]);
    assert.deepEqual(describeModule(image).params,describeModule(b).params);
    const pedal=new DemoPedal();
    pedal.seed([pedal.install(b)]);
    pedal.working.slots[0].values=[23,47,81];
    pedal.install(image);
    assert.deepEqual(pedal.working.slots[0].values,[23,47,81]);
  }
  if (!row.archived) continue;
  assert.equal(b[6],5);
  const old=describeModule(prior),m=describeModule(b);
  if (m.params.at(-1)?.unit===12) {
    const clock=old.params.findIndex(p=>p.unit===6);
    assert.equal(m.params[clock].min,1);
    assert.deepEqual(m.params[clock].choices,old.params[clock].choices.slice(1));
    for (const value of [0,5]) {
      const pedal=new DemoPedal();
      pedal.seed([pedal.install(prior)]);
      pedal.working.slots[0].values[clock]=value;
      pedal.install(b);
      const next=pedal.working.slots[0].values;
      assert.equal(next.at(-1),Number(!!value));
      assert.equal(next[clock],value||4);
    }
  } else {
    assert.equal(m.schema,old.schema,row.name);
    assert.deepEqual(m.params,old.params,row.name);
  }
  if (row.name!=="NEBELMASCHINE") assert.deepEqual(dsp(b),dsp(prior),row.name);
  for (const [image,path] of [[old,(row.archived?archive:dir)+row.file],[m,file]]) {
    files.push(path);
    expected.push(String(image.schema));
    for (const p of image.params) {
      expected.push(...p.choices);
      labels+=p.choices.length;
    }
  }
  ++count;
}
if (process.argv[2]) {
  const lines=execFileSync(process.argv[2],["--labels",...files],{encoding:"utf8",maxBuffer:4000000}).trimEnd().split("\n");
  assert.equal(lines.length,expected.length);
  expected.forEach((v,i)=>assert.equal(lines[i],v,"pedal/editor label "+i));
}
assert.throws(()=>checkModule(read("archive/llfx/midimaschine-v5.llfx")),/mono/);
const oldLink={exchange:async header=>{assert.equal(header[0],9);return new Uint8Array(7);}};
await assert.rejects(upload(oldLink,images.get("MIC PRE")),/1.5/);
const pedal=new DemoPedal(),link=pedal.link();
async function add(name,pos=64) {
  const m=pedal.install(images.get(name));
  await editorEdit(link,pedal.rev,edit.add,[...le32(m.id),...le32(m.generation),pos]);
  return m.id;
}
const delay=await add("PALINDROM DLY");
pedal.working.maps[0]=[0,2,7];
pedal.working.slots[0].enabled=[false,true,false,true];
const amp=await add("JVM AMP"),cab=await add("CABINET"),drive=await add("BLUES DRIVER");
let state=await liveState(link);
assert.deepEqual(state.ids.slice(0,4),[drive,amp,cab,delay]);
assert.deepEqual(pedal.working.maps[0],[3,2,7]);
assert.deepEqual(state.masks,[7,15,7,15]);
for (const [mode,mix,manual] of [[1,[50,100,50,100],0],[2,[100,0,100,200],0],[3,[200,7,99,160],1],[1,[200,7,99,160],1]]) {
  await editorEdit(link,pedal.rev,edit.route,[mode,1,2,3,...mix,manual]);
  state=await liveState(link);
  assert.deepEqual(state.mix,mix);
  assert.equal(state.mode,mode);
  assert.equal(state.free,pedal.free*3840);
}
const mic=await add("MIC PRE",66);
state=await liveState(link);
assert.deepEqual(state.ids.slice(0,5),[drive,amp,mic,cab,delay]);
assert.deepEqual([state.pre,state.mid,state.end],[1,2,4]);
const raw=new Uint8Array(736);
raw.set([52,145,8,80,0,0,16,24,0,0,0,120],424);
raw.set([100,100,200],733);
checkPreset(raw);
raw[735]=201;
assert.throws(()=>checkPreset(raw));
console.log("PASS ABI 1.5",count,"upgrades,",labels,"before/after labels, schemas, DSP, SYNC, routing, placement, old firmware refusal");
