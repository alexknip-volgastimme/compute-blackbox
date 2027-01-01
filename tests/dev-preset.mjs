// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {compileDevPreset,llpCRC} from "../web/dev-preset.js";
const spec={"format":1,"name":"E MINOR 7","chain":[{"id":1129337427,"version":6},{"id":1364541764,"version":14,"values":{"1":1,"2":4,"3":1,"6":51,"8":16,"14":51,"16":18,"22":51,"24":20}}]};
const images=new Map();
for(const [i,name] of ["computressor","quadramaschine"].entries())
  images.set(spec.chain[i].id,new Uint8Array(await readFile(new URL((i ? "../archive/llfx/quadramaschine/v14/" : "../web/modules/pedal-effects-v1/")+name+".llfx",import.meta.url))));
const extended=compileDevPreset({...spec,parallel:[1,2,2,37],dma:16,gate:{attack:3,release:1}},images);
assert.deepEqual([433,434,438,439].map(i=>extended[i]),[77,10,19,17]);
assert.equal(new DataView(extended.buffer).getUint32(708,true),llpCRC(extended));
for(const parallel of [[0,0,0,50],[0,2,1,50],[0,2,3,50],[0,1,2,101]])
  assert.throws(()=>compileDevPreset({...spec,parallel},images),/Split/);
const {writePreset,validatePreset,writeWorkingPreset}=await import("../web/llfx.js");
const probes=[];
const oldLink={exchange:async header=>{probes.push(header[0]);return new Uint8Array(7);}};
await assert.rejects(writePreset(oldLink,1,1,extended),/require firmware/);
await assert.rejects(validatePreset(oldLink,extended),/require firmware/);
await assert.rejects(writeWorkingPreset(oldLink,extended,0,1),/require firmware/);
assert.deepEqual(probes,[9,9,9]); // No BEGIN or editor write to an older device.
const {gateThresholds,olderGatePreset,upgradeLLP}=await import("../web/lib6.js");
assert.deepEqual(gateThresholds.slice(1).sort((a,b)=>a-b),Array.from({length:73},(_,i)=>i-84));
for (let threshold=0;threshold<74;threshold++) {
  const gate={threshold,attack:threshold%8,release:7-threshold%8};
  const source=compileDevPreset({...spec,parallel:[1,2,2,37],gate},images);
  const bytes=upgradeLLP(source), before=bytes.slice();
  assert.deepEqual([...bytes.slice(437,440)],[threshold,16|gate.attack,16|gate.release]);
  const older=olderGatePreset(bytes);
  assert.deepEqual([...older.slice(437,440)],[
    threshold ? Math.round((gateThresholds[threshold]+84)/3)+1 : 0,
    16|(gate.attack>4?1:gate.attack),16|(gate.release>4?1:gate.release)]);
  assert.deepEqual(upgradeLLP(older),older);
  assert.deepEqual(before,bytes);
  if (threshold===73) await assert.rejects(writeWorkingPreset(oldLink,compileDevPreset({...spec,gate},images),0,1),/Extended Smart Gate/);
}
for (const gate of [{threshold:74},{attack:8},{release:8}]) assert.throws(()=>compileDevPreset({...spec,gate},images));
const file=compileDevPreset(spec,images), v=new DataView(file.buffer);
assert.equal(file.length,712);
assert.equal(v.getUint32(0,true),0x34504c4c);
assert.equal(v.getUint32(4,true),712);
assert.equal(v.getUint32(708,true),llpCRC(file));
assert.deepEqual([0,1,2,3].map(i=>v.getUint16(424+2*i,true)),[3,3,3,3]);
assert.equal(v.getUint32(40,true),spec.chain[0].id);
assert.equal(v.getUint32(64,true),spec.chain[1].id);
assert.equal(file[62],80);
assert.equal(file[84],7);
assert.equal(file[86],89);
const snapshot=new Uint8Array(32);
snapshot.set(file.subarray(68,84)); snapshot.set(file.subarray(468,484),16);
function raw(offset,width) {
  let n=0;
  for(let i=0;i<width;i++) n|=((snapshot[(offset+i)>>3]>>((offset+i)&7))&1)<<i;
  return n;
}
for(const [offset,width,value] of [[1,1,1],[2,4,4],[6,4,1],[52,6,51],[64,5,16],[103,6,51],[115,5,18],[199,6,51],[166,5,20],[205,6,0],[28,7,61],[46,6,61]]) assert.equal(raw(offset,width),value);
assert.throws(()=>compileDevPreset({...spec,chain:[{...spec.chain[1],values:{"8":99}}]},images),/outside LLFX range/);
assert.throws(()=>compileDevPreset({...spec,chain:[{...spec.chain[1],values:{"99":1}}]},images),/Unknown control/);
assert.throws(()=>compileDevPreset({...spec,chain:[{...spec.chain[1],version:99}]},images),/identity\/version mismatch/);
assert.throws(()=>compileDevPreset({...spec,parallel:true,chain:[...spec.chain,spec.chain[0]]},images),/Invalid preset settings/);
assert.deepEqual(Array.from(compileDevPreset({...spec,chain:[{...spec.chain[0],scenes:"BD"}]},images).slice(424,432)),[0,0,1,0,0,0,1,0]);
console.log("PASS dev preset LLP4, stable schema, raw fields, scenes and invalid input");
