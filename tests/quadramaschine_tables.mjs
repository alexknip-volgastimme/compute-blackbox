// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { decodeModuleUI } from "../web/module-ui.js";
import { checkModule } from "../web/module-library.js";

const bytes=await readFile(new URL("../web/modules/pedal-effects-v1/quadramaschine.llfx",import.meta.url));
const manifest=JSON.parse(await readFile(new URL("../modules/pedal-effects/quadramaschine/module.json",import.meta.url)));
assert.equal(checkModule(bytes).version,manifest.version);
const count=bytes[32], labels=68+24*count, end=labels+bytes.readUInt32LE(64);
const meta=end-bytes.readUInt16LE(end-2);
const uiSize=bytes.readUInt16LE(end-4);
const ui=decodeModuleUI(bytes.subarray(end-2-uiSize,end-4),count);
assert.deepEqual(ui.sections.map(s=>s.title),["VOICE A","VOICE B","VOICE C","VOICE D","OUTPUT"]);
const name=i=>bytes.toString("ascii",68+24*i,80+24*i).split("\0")[0];
const rank=i=>bytes[meta+10+14*i+2];
const globals=ui.fields.map(({group},i)=>group===5 ? i : -1)
  .filter(i=>i>=0).sort((a,b)=>rank(a)-rank(b)).map(name);
assert.deepEqual(globals.slice(-3),["DRIVE","DRY","WET"]);

assert.throws(()=>checkModule(bytes,...Array(23).fill(true),false),/shared LLFX tables/i);
const offset=i=>68+24*i+22;
const first=bytes.readUInt16LE(offset(6));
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
