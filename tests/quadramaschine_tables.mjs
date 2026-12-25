// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { decodeModuleUI } from "../web/module-ui.js";
import { checkModule } from "../web/module-library.js";

const bytes=await readFile(new URL("../web/modules/pedal-effects-v1/quadramaschine.llfx",import.meta.url));
const manifest=JSON.parse(await readFile(new URL("../modules/pedal-effects/quadramaschine/v1.json",import.meta.url)));
assert.equal(checkModule(bytes).version,manifest.version);
const count=bytes[32], labels=68+24*count, end=labels+bytes.readUInt32LE(64);
const meta=end-bytes.readUInt16LE(end-2);
const uiSize=bytes.readUInt16LE(end-4);
const ui=decodeModuleUI(bytes.subarray(end-2-uiSize,end-4),count);
assert.equal(ui.version,3);
assert.equal(count,22);
assert.deepEqual(ui.sections.map(s=>s.title),["HARMONY","VOICE A","VOICE B","VOICE C","VOICE D","DISTORTION"]);
assert.deepEqual(ui.placements,[{field:2,group:0,rank:2}]);
assert.equal(bytes[meta+10+14*2+2],19);
assert.deepEqual([2,4,3].map(i=>bytes[meta+10+14*i+2]),[19,20,21]);
assert.deepEqual(ui.fields.slice(2,5).map(f=>f.group),[6,6,6]);
assert.equal(manifest.parameters[2].name,"DRIVE");
for (const k of [10,13,16,19]) {
  const group=2+(k-10)/3;
  assert.equal(ui.sections[group-1].kind,1);
  assert.deepEqual(ui.fields.slice(k,k+3).map(f=>f.group),[group,group,group]);
  assert.equal(ui.fields[k].alternate,5);
  const labels=manifest.parameters[k].choices;
  assert.equal(labels.length,50);
  for (let i=1;i<50;i++) {
    const st=i-25, degree=Math.sign(st)*Math.round(Math.abs(st)*7/12);
    assert.deepEqual(labels[i].split("|").map(x=>Number.parseInt(x)),[st,degree||0]);
  }
}

assert.throws(()=>checkModule(bytes,...Array(23).fill(true),false),/shared LLFX tables/i);
const offset=i=>68+24*i+22;
const first=bytes.readUInt16LE(offset(11));
assert.equal(bytes.readUInt16LE(offset(14)),first);
for (const bad of [first+1,bytes.readUInt16LE(offset(0)),65535]) {
  const damaged=Buffer.from(bytes);
  damaged.writeUInt16LE(bad,offset(14));
  let crc=0xffffffff;
  for (const byte of damaged.subarray(0,-4)) {
    crc^=byte;
    for (let bit=0;bit<8;++bit) crc=(crc>>>1)^((crc&1) ? 0xedb88320 : 0);
  }
  damaged.writeUInt32LE(~crc>>>0,damaged.length-4);
  assert.throws(()=>checkModule(damaged),/choice table reference/);
}
console.log("PASS shared LLFX tables, device capability and malformed aliases");
