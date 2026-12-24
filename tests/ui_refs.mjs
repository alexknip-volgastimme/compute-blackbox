// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {describeModule} from "../web/demo-pedal.js";
import {checkModule,requiresReferences} from "../web/module-library.js";
import {upload,validateResource} from "../web/llfx.js";
import {crc32} from "../web/stock-assets.js";
const file=await readFile("build/host/ui-refs.llfx");
const {layout,params}=describeModule(file);
assert.equal(layout.version,3);
assert.equal(params.length,3);
assert.deepEqual(layout.placements.map(p=>p.field),[0,2,1]);
assert.ok(requiresReferences(file));
const end=68+24*3+file.readUInt32LE(64);
const at=end-2-file.readUInt16LE(end-4)+22+6+17;
for (const [offset,value] of [[0,3],[2,2],[2,0],[3,4],[4,1],[8,0],[11,1]]) {
  const bad=Buffer.from(file);
  bad[at+offset]=value;
  bad.writeUInt32LE(crc32(bad.subarray(0,-4)),bad.length-4);
  assert.throws(()=>checkModule(bad),/reference/);
}
let capable=false, writes=0;
const link={exchange:async header=>{
  if (header[0]===9) return Uint8Array.of(0,1,header[5]===2?255:+capable);
  ++writes;
  return Uint8Array.of(0);
}};
await assert.rejects(upload(link,file),/0.8.1/);
await assert.rejects(validateResource(link,file,false),/0.8.1/);
assert.equal(writes,0);
capable=true;
await upload(link,file);
assert.ok(writes>0);
console.log("PASS UI 3 field references, invalid rows, upload and restore preflight");
