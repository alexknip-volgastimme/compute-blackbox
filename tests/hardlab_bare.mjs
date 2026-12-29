// SPDX-License-Identifier: GPL-3.0-only
// Execute the actual package and both OTA stages in COMPUMULATOR.
import assert from "node:assert/strict";
import {mkdtempSync,readFileSync,writeFileSync} from "node:fs";
import {execFileSync} from "node:child_process";
import {join} from "node:path";
import {guest} from "./ota_guest.mjs";
import {ufwEntries} from "../web/pxpkg.js";
import {safety,packageFor,read,save} from "../tools/hardlab/safety.mjs";
import {inspect,sweep,check} from "../tools/hardlab/bare-protocol.mjs";

const base="build/hardlab/bare/m12-unified/";
if(!process.argv.includes("--alnk")) execFileSync("python3",["-c","import sys; sys.path.insert(0,'tests'); from hardlab_probe import validate,Path; validate(Path(sys.argv[1]))",base]);
const backup=process.env.HARDLAB_BACKUP;
const {identity}=read(join(backup,"baseline.json"));
const {rollback,ready}=await safety({identity},backup);
const next=await packageFor(base+"manifest.json",identity);
const dir=mkdtempSync(base+"proof-")+"/";
const {stage,handoff}=guest(process.env.COMPUMULATOR_LEGACY,null,dir,false,0x856014);
const load=p=>new Uint8Array(readFileSync(p));
function app(pkg) {
  const f=ufwEntries(pkg.image).find(o=>o.type===0);
  assert(f.crcOk && f.len===0x54000);
  return pkg.image.subarray(f.off+0x4000,f.off+f.len);
}
const original=load(join(backup,"COMPUTE-NOR-original.bin"));
assert.equal(original.length,1<<20);
assert.deepEqual(original.slice(0x4000,0x54000),app(rollback.pkg));
const firmware=base+next.entry.file;
const start=original.slice();
start.set(app(next.pkg),0x4000);
writeFileSync(dir+"start",start);
const mode="strict";
await stage("BlackBox_976",{firmware,mode,flash_in:dir+"start",stock_probe:dir+"staged",
    elf_image:base+"COMPUTE-0.9.7.bin"},rollback.pkg.image,0xe0000000,async link=>{
  const before=await inspect(link);
  assert(!before.done);
  const result=await sweep(link);
  console.log(result.meta,dir);
  save(dir+"model.json",result);
  assert.equal(!result.meta.size,process.argv.includes("--alnk"));
  check(result,next.manifest.build);
  assert.deepEqual(await inspect(link),result.meta);
  return rollback.pkg.image;
});
// Timing overrides only apply to the strict application run.
delete process.env.COMPUMULATOR_PI32;
delete process.env.COMPUMULATOR_ALNK_TICKS;
const ram_service=handoff("staged",0xe4f00,rollback.pkg.image);
await stage("ota-OpenPocket_906",{firmware,ram_service,flash_in:dir+"staged",stock_probe:dir+"restored"},
  rollback.pkg.image,0xf0000000);
const restored=load(dir+"restored");
for(const file of ["staged","restored"]) {
  const bytes=load(dir+file);
  for(const [a,b] of [[0,0x4000],[0x54000,0xe0000],[0xe5000,0x100000]])
    assert.deepEqual(bytes.slice(a,b),original.slice(a,b));
}
assert.deepEqual(restored.slice(0x4000,0x54000),app(rollback.pkg));
await stage("BlackBox_976",{firmware:join(backup,rollback.entry.file),flash_in:dir+"restored",stock_probe:dir+"boot"});
const gate={status:"PASS",build:next.manifest.build,sha256:next.entry.sha256,original:ready.rollback,
  backup:ready.sha256,evidence:dir};
writeFileSync(base+"preflight.json",JSON.stringify(gate,null,2));
console.log("PASS",gate.build,dir);
