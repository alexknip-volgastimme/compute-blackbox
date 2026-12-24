// SPDX-License-Identifier: GPL-3.0-only
// Arguments are the released v1, v2, v3 and v4 LLFX files. See modules/nam/README.md.
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {compileDevPreset} from "../web/dev-preset.js";
import {checkModule} from "../web/module-library.js";
import {sha256hex} from "../web/pxpkg.js";
import {parseBackup} from "../web/storage.js";
import {packNamBank,readCapture,upgradeNamBank,crc32} from "../web/nam.js";
import {upgradeNamBackup} from "../web/nam-backup.js";

const current=await readFile("web/modules/pedal-effects-v1/NAM-DUAL.llfx");
const legacy=await readFile("archive/nam-legacy/NAM.llfx");
const reference=readCapture(await readFile("modules/nam/reference.namb"),"Reference.namb");
globalThis.fetch=async (url,options)=>{
  assert(url.pathname.endsWith("/NAM-DUAL.llfx"));
  assert.equal(options.cache,"no-store");
  return new Response(current);
};
const crc=b=>Buffer.from(b).readUInt32LE(b.length-4);
function seal(b) { b.writeUInt32LE(crc32(b.subarray(0,-4)),b.length-4); return b; }
async function entry(kind,id,version,b) {
  return {kind,id,version,sha256:await sha256hex(b),data:Buffer.from(b).toString("base64")};
}
async function backup(files) {
  const content={format:1,llfx:"1.4",compute:"test",created:new Date().toISOString(),
    active:1,prefs:0xffffffff,files};
  return new Blob([JSON.stringify({content,sha256:await sha256hex(Buffer.from(JSON.stringify(content)))})]);
}
// Same packed control schema as firmware/core/micro_presets.h.
function schema(b,n,count) {
  let hash=2166136261;
  function feed(bytes) { for (const x of bytes) hash=Math.imul(hash^x,16777619)>>>0; }
  feed([b[6]]);
  for (let p=68;p<68+24*count;p+=24) {
    feed(b.subarray(p,p+16)); feed(b.subarray(p+18,p+22));
    const offset=new DataView(b.buffer,b.byteOffset).getUint16(p+22,true);
    const start=68+24*b[32]+offset-1;
    if (offset) feed(b.subarray(start,start+12*(p===68 ? n : 25)));
  }
  return hash;
}
for (const version of [1,2,3,4]) {
  const prev=await readFile(process.argv[version+1]);
  assert.equal(checkModule(prev).version,version);
  for (const n of [1,2,7]) {
    const models=Array.from({length:n},(_,i)=>({name:"Amp "+i,
      weights:reference.weights.map((x,j)=>j===0 ? x+i : x)}));
    const bank=packNamBank(prev,models), next=packNamBank(current,models);
    const {id}=checkModule(bank);
    assert.deepEqual(await upgradeNamBank(bank,current),next);
    assert.equal(checkModule(next).id,id);
    assert.equal(await upgradeNamBank(next,current),null);
    const damaged=Buffer.from(bank);
    damaged[12]^=1;
    await assert.rejects(upgradeNamBank(damaged,current),/CRC/);
    await assert.rejects(upgradeNamBank(seal(damaged),current),/Unrecognized/);
    for (const at of [26,34,bank.length-8,bank.length-8-2000]) {
      const b=Buffer.from(bank); b[at]^=at===34 ? 128 : 1;
      await assert.rejects(upgradeNamBank(seal(b),current),/Unrecognized/);
    }
    const presetFor=(image,version)=>compileDevPreset({format:1,name:"NAM",
      chain:[{id,version,values:{0:n-1,1:84,2:57},scenes:"BD"}]},new Map([[id,image]]));
    const preset=presetFor(bank,version);
    const presetV5=presetFor(next,5);
    assert.deepEqual(preset.slice(40,47),presetV5.slice(40,47));
    assert.equal(presetV5[60],6);
    const fields=bank[32];
    assert.equal(schema(bank,n,fields),schema(next,n,fields));
    const wide=version>1;
    const micro=Buffer.alloc(12+56+(wide ? 64 : 56));
    micro.writeUInt32LE(wide ? 0x3255504d : 0x3155504d); micro.writeUInt32LE(2,4);
    for (const p of [8,64]) {
      micro.writeUInt32LE(id,p); micro.writeUInt32LE(crc(bank),p+8);
      micro.writeUInt32LE(schema(bank,n,fields),p+4);
      micro.write("Test "+p,p+16);
      micro.set(preset.subarray(44,60),p+32);
      micro[p+12]=fields; micro[p+13]=2;
    }
    micro[64+15]=Number(wide); micro[64+8]^=1; // unrelated old resource
    const files=[await entry("fx",id,version,bank),await entry("fx",checkModule(prev).id,version,prev),
      await entry("fx",checkModule(legacy).id,checkModule(legacy).version,legacy),
      await entry("micro",1,wide ? 2 : 1,seal(micro)),await entry("preset",1,4,preset)];
    const original=await backup(files), text=await original.text();
    const {copy,count}=await upgradeNamBackup(original,parseBackup);
    assert.equal(count,2); assert.equal(await original.text(),text);
    const out=(await parseBackup(copy)).files;
    assert.deepEqual(out[0].bytes,next);
    assert.deepEqual(Buffer.from(out[1].bytes),current);
    assert.deepEqual(Buffer.from(out[2].bytes),legacy);
    micro.writeUInt32LE(crc(next),16);
    assert.deepEqual(Buffer.from(out[3].bytes),seal(micro));
    assert.deepEqual(out[4].bytes,preset);
    await assert.rejects(upgradeNamBackup(copy,parseBackup),/No NAM/);
    micro[17]^=1;
    files[3]=await entry("micro",1,wide ? 2 : 1,micro);
    await assert.rejects(upgradeNamBackup(await backup(files),parseBackup),/CRC/);
  }
}
console.log("PASS offline NAM DUAL upgrade, v1/v2/v3/v4, 1/2/7 captures, original IDs, presets, micro links and CRC rejection");
