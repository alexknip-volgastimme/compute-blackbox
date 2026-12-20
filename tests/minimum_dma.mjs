// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {checkModule,minimumDmaDeclared,realFft2048Declared,splitFft256Declared,asyncDuckDeclared} from "../web/module-library.js";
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
assert.deepEqual(await executionCapabilities(link),{spl2:true,minimumDma:true,menuUI:true,panelUI:true,realFft2048:false,asyncDuck:false,splitFft256:false,namModels:false});
console.log("PASS UI 2 requires host capability before transfer");

const spectral=await readFile("web/modules/pedal-effects-v1/spektralmaschine.llfx");
assert.ok(realFft2048Declared(spectral) && asyncDuckDeclared(spectral));
let writes=0;
const spectralLink={exchange:async header=>{
  if (header[0]===9 && header[5]===2) return Uint8Array.of(0,1,flags);
  ++writes;
  return Uint8Array.of(0);
}};
await assert.rejects(upload(spectralLink,spectral),/hardware real FFT2048/);
flags|=16;
await assert.rejects(upload(spectralLink,spectral),/async DUCK/);
assert.equal(writes,0);
flags|=32;
await upload(spectralLink,spectral);
assert.ok(writes>0);
console.log("PASS hardware FFT and async DUCK capability checks before transfer");

const cab=await readFile("web/modules/pedal-effects-v1/CAB-IR.llfx");
assert.ok(splitFft256Declared(cab) && !realFft2048Declared(cab));
assert.deepEqual(checkModule(cab),{id:0x43414231,version:8});
const before=writes;
await assert.rejects(upload(spectralLink,cab),/SPL1 real FFT256/);
assert.equal(writes,before);
flags|=64;
await upload(spectralLink,cab);
assert.ok(writes>before);
console.log("PASS SPL1 real FFT256 capability check before transfer");

flags|=128;
assert.equal((await executionCapabilities(link)).namModels,true);
