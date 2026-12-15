// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {checkModule,moduleMemory} from "../web/module-library.js";
import {executionCapabilities,upload,uploadSerial} from "../web/llfx.js";
import {crc32} from "../web/stock-assets.js";

const file=await readFile("build/host/spl2.llfx");
assert.deepEqual(checkModule(file),{id:0x53503254,version:1});
assert.deepEqual(moduleMemory(file),{packageBytes:file.length,stateBytes:16,splitStateBytes:1120});
const d=Math.ceil((68+24*file[32]+file.readUInt32LE(64))/16)*16;
for (const [at,value] of [[35,2],[d+3,49],[d+13,3],[d+14,9],[d+15,0]]) {
  const b=Buffer.from(file);
  b[at]=value;
  b.writeUInt32LE(crc32(b.subarray(0,-4)),b.length-4);
  assert.throws(()=>checkModule(b),/split|SPL/i);
}
let page=[2];
const link={exchange:async header=>{
  assert.equal(header[0],9);
  assert.equal(header[5],2);
  return new Uint8Array(page);
}};
await assert.rejects(upload(link,file),/SPL2/);
page=[0,1,0];
await assert.rejects(uploadSerial(link,[file]),/SPL2/);
page=[0,1,1];
assert.ok((await executionCapabilities(link)).spl2);
console.log("PASS SPL2 bounds, allocation, capability discovery and old host rejection");
