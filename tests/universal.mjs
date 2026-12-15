// SPDX-License-Identifier: GPL-3.0-only
// Run after the Unified guest fixtures. Optional external Black Box OP images.
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {parseBackup} from "../web/storage.js";
import {crc16,sha256hex,ufwEntries,logicalImage} from "../web/pxpkg.js";
import {deviceArchive} from "../web/recovery.js";
import {loadBuild} from "../web/catalog.js";
import {migrationPlan,writerID,serviceImage} from "../web/stock-plan.js";
import {readDirectory} from "../web/unified.js";

const read=p=>new Uint8Array(readFileSync(p));
globalThis.fetch=async p=>new Response(read("web/"+p));
const dest=await loadBuild("m12-unified-03");
const writer=await serviceImage(read("web/unified-v4.bin"),writerID);
const staged=read("build/stock-test/972-stage");
const wrap=async bytes=>deviceArchive({bytes,jedec:0x856014,sha256:await sha256hex(bytes)});
async function migrate(raw,reset=false) {
  const snapshot=await wrap(raw);
  const {transfer}=await migrationPlan(snapshot,snapshot,writer,dest,false,reset);
  for (const [a,b] of [[0,0x4000],[0xa3000,0xa4000],[0xa5000,0xa6000],[0xba000,0xbf000],[0xfd000,0x100000]])
    assert(transfer.subarray(a,b).every(b=>!b));
  return transfer.subarray(0,0x100000);
}
const content={format:1,compute:"legacy",llfx:"1.4",created:new Date().toISOString(),prefs:1101054192,files:[],active:null};
const sha256=await sha256hex(new TextEncoder().encode(JSON.stringify(content)));
const backup=await parseBackup(new Blob([JSON.stringify({content,sha256})]));
assert.equal(backup.sourcePrefs,0x41a0c0f0);
assert.equal(backup.prefs,0xffffffff);
const bad=staged.slice();
bad.set([240,192,160,65,123],0x9a000);
bad[0x40004]^=1;
await assert.rejects(migrate(bad),{state:"damaged"});
const fresh=await migrate(bad,true);
assert.equal(readDirectory(fresh,true,true).files.size,0);
assert(fresh.subarray(0x90000,0x9a004).every(x=>x===255));
assert.equal(fresh[0x9a004],123);
bad.fill(255,0x40000,0x42000);
assert.throws(()=>readDirectory(bad,false),{state:"missing"});
bad[0x40000]=1;
assert.throws(()=>readDirectory(bad,false),{state:"unknown"});
bad.fill(255,0x40000,0x90000);
assert.equal(readDirectory(bad,false).state,"uninitialized");
bad[0xa7001]=1;
await assert.rejects(migrate(bad,true),/VM/);
const pairs=staged.slice();
pairs.fill(255,0x40000,0x90000);
const module=read("web/modules/pedal-effects-v1/KENTAUR.llfx");
const word=(b,i)=>new DataView(b.buffer,b.byteOffset).getUint32(i,true);
const header=new Uint32Array([0x3646584c,7,~7,word(module,12),word(module,16),module.length,word(module,module.length-4),0]);
header[7]=crc16(new Uint8Array(header.buffer,4,24));
pairs.set(new Uint8Array(header.buffer),0x82000);
pairs.set(module,0x82100);
assert.equal(readDirectory(pairs,false).state,"legacy");
function installApp(raw,image) {
  const app=ufwEntries(image).find(e=>e.type===0);
  raw.set(image.subarray(app.off+0x4000,app.off+app.len),0x4000);
}
installApp(pairs,(await loadBuild("m6-store-01")).image);
assert.deepEqual([...readDirectory(await migrate(pairs),true,true).files.values()][0].file,module);
console.log("PASS raw prefs, directory diagnostics, clean LIB4, protected VM and 971 import");
for (const path of process.argv.slice(2)) {
  const custom=staged.slice();
  installApp(custom,logicalImage(read(path)));
  await assert.rejects(migrate(custom),{state:"incompatible"});
  assert.equal(readDirectory(await migrate(custom,true),true,true).files.size,0);
  console.log("PASS custom app + staged clean plan",path);
}
