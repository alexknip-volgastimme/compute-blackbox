// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {checkModule,minimumDmaDeclared} from "../web/module-library.js";
import {executionCapabilities,dmaMinimumStats,upload} from "../web/llfx.js";
import {crc32} from "../web/stock-assets.js";

const file=await readFile("build/host/dma-conditional.llfx");
assert.ok(minimumDmaDeclared(file));
assert.deepEqual(checkModule(file),{id:0x444d4132,version:1});
const damaged=Buffer.from(file);
const end=68+24*file[32]+file.readUInt32LE(64);
damaged[end-2-2-10]=7; // static floor in the LMD1 record
damaged.writeUInt32LE(crc32(damaged.subarray(0,-4)),damaged.length-4);
assert.throws(()=>checkModule(damaged),/minimum DMA/);
let flags=1;
const link={exchange:async header=>{
  if (header[0]===9 && header[5]===2) return Uint8Array.of(0,1,flags);
  assert.deepEqual([header[0],header[5]],[13,1]);
  return Uint8Array.of(0,32,16,0x31,0x41,0x4d,0x44);
}};
await assert.rejects(upload(link,file),/minimum DMA support/);
flags=3;
assert.ok((await executionCapabilities(link)).minimumDma);
assert.deepEqual(await dmaMinimumStats(link),{frames:32,minimum:16,moduleId:0x444d4131});
console.log("PASS browser LLFX minimum DMA validation, capability and diagnostics");

const current=await readFile("web/modules/pedal-effects-v1/KENTAUR.llfx");
await assert.rejects(upload(link,current),/0.4.5 or later/);
flags=7;
await assert.rejects(upload(link,await readFile("web/modules/pedal-effects-v1/ritmik-amp.llfx")),/0.4.6 or later/);
await assert.rejects(upload(link,await readFile("web/modules/pedal-effects-v1/midimaschine.llfx")),/0.4.6 or later/);
flags=15;
assert.deepEqual(await executionCapabilities(link),{spl2:true,minimumDma:true,menuUI:true,panelUI:true,realFft2048:false,asyncDuck:false});
console.log("PASS UI 2 requires host capability before transfer");
