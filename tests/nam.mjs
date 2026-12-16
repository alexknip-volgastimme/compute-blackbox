// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {readFile,writeFile} from "node:fs/promises";
import {readCapture,localModule} from "../web/nam.js";
import {checkModule} from "../web/module-library.js";

const input=await readFile(new URL("../modules/nam/reference.namb",import.meta.url));
const stock=await readFile(new URL("../web/modules/pedal-effects-v1/NAM-DUAL.llfx",import.meta.url));
const binary=new File([input],"Reference.namb");
globalThis.fetch=async url=>{
  assert(url.pathname.endsWith("/modules/pedal-effects-v1/NAM-DUAL.llfx"));
  return new Response(stock);
};
const reference=readCapture(input,binary.name);
const d=[1,3,7,17,41,101,239];
const layer={input_size:1,condition_size:1,channels:3,bottleneck:3,
  head:{kernel_size:16,out_channels:1,bias:true},dilations:[...d,...d,1,13,...d],
  kernel_sizes:Array.from({length:23},(_,i)=>i===14 || i===15 ? 15 : 6),
  activation:{type:"LeakyReLU",negative_slope:.01}};
const lite={architecture:"WaveNet",config:{layers:[layer]},weights:reference.weights};
const full={...lite,config:{layers:[{...layer,channels:8,bottleneck:8}]}};
const container={architecture:"SlimmableContainer",sample_rate:48000,
  config:{submodels:[{model:full},{model:lite}]}};
const jsonFile=j=>new File([JSON.stringify(j)],"Reference.nam");
const single=await localModule([binary]);
assert.deepEqual(single,await localModule([jsonFile(container)]));
assert.deepEqual(single,await localModule([jsonFile({...lite,sample_rate:48000})]));
for (const bad of [{...container,sample_rate:44100},{...full,sample_rate:48000},
    {...lite,sample_rate:48000,weights:[]},{...lite,sample_rate:48000,weights:[null,...lite.weights.slice(1)]},
    {...lite,sample_rate:48000,config:{layers:[{...layer,gated:true}]}},{architecture:"LSTM"}])
  await assert.rejects(localModule([jsonFile(bad)]));
const damaged=Buffer.from(input); damaged[500]^=1;
assert.throws(()=>readCapture(damaged,"x.namb"),/checksum/);
assert.throws(()=>readCapture(input.subarray(0,-4),"x.namb"));
await assert.rejects(localModule(Array(8).fill(binary)));
assert.equal(checkModule(stock).version,5);
assert.equal(checkModule(single).version,5);
assert.throws(()=>checkModule(stock,true,true,true,true,true,true,true,true,true,true,false),/profile/);
assert.equal(stock.readUInt16LE(36),8);
const archived=await readFile(new URL("../archive/nam-legacy/NAM.llfx",import.meta.url));
assert.notEqual(checkModule(stock).id,checkModule(archived).id);
assert.equal(checkModule(single).id>>>28,3);
checkModule(await localModule(Array(7).fill(binary)));

// A second capture implements y = input + 0.125 over the fixture range.
// Its first layer always stays on the positive branch of LeakyReLU.
const affine=Array(1871).fill(0);
affine[3+54]=.5;    // first layer, output 0 bias
affine[3+54+3]=1;   // condition mix from the mono input
affine[1821+15]=1;  // head, channel 0, current sample
affine[1869]=-.375;
affine[1870]=1;
const second=new File([JSON.stringify({...lite,sample_rate:48000,weights:affine})],"Affine.nam");
const bank=await localModule([binary,second]);
assert.notEqual(checkModule(bank).id,checkModule(single).id);
assert.equal(new DataView(bank.buffer).getUint16(82,true),1);
if (process.argv[2]) await writeFile(process.argv[2],bank);
if (process.argv[3])
  await writeFile(process.argv[3],await localModule(Array.from({length:7},(_,i)=>
    new File([input],"Test "+i+".namb"))));
if (process.argv[4]) {
  // Leave the full boosted range observable without output clipping.
  affine[3+54+3]=1/32;
  affine[1869]=-.5;
  const probe=new File([JSON.stringify({...lite,sample_rate:48000,weights:affine})],"Gain.nam");
  await writeFile(process.argv[4],await localModule([probe]));
}
console.log("PASS NAM import, binary/JSON equivalence, Lite selection and bank packaging");
