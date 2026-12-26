// SPDX-License-Identifier: GPL-3.0-only
// Real guest control run with COMPUMULATOR's default Puya, NOT EB6014.
import {guest} from "../../tests/ota_guest.mjs";
import {readFileSync,writeFileSync,mkdirSync} from "node:fs";
import assert from "node:assert/strict";
import {loadBuild} from "../../web/catalog.js";
import {serviceImage,nativeFactory,lib5Factory,lib5Stock,officialImage,migrationPlan,stockPlan} from "../../web/stock-plan.js";
import {deviceArchive} from "../../web/recovery.js";
import {sha256hex,logicalImage} from "../../web/pxpkg.js";
import {factoryBank} from "../../web/stock-assets.js";
const [emu,v20,assets,v23]=process.argv.slice(2), dir="build/eb-guest/";
mkdirSync(dir,{recursive:true});
const read=p=>new Uint8Array(readFileSync(p)), data=p=>read(dir+p);
globalThis.fetch=async path=>new Response(read("web/"+path));
const build=await loadBuild("0.8.2-dma");
const firmware="web/firmware/"+build.version+"/"+build.file;
const image=await officialImage(read(v20));
const bank=await factoryBank([new Blob([read(assets)])]);
const factory=await serviceImage(read("web/factory-lib5-modern.bin"),lib5Factory);
const rollback=await serviceImage(read("web/rollback-lib5-v4.bin"),lib5Stock);
const {stage,handoff}=guest(emu,v20,dir);
const source=read("build/stock-test/out");
assert.deepEqual(source.slice(0,image.length),image);
writeFileSync(dir+"initial",source);
// Full Backup on V20 uses Factory_005. Capture it independently of Factory_010.
const reader=await serviceImage(read("web/factory-v5.bin"),nativeFactory);
await stage("BlackBox_020",{firmware:v20,flash_in:dir+"initial",stock_probe:dir+"reader"},reader,0xe0000000);
assert.equal(await sha256hex(data("reader").subarray(0xba000,0xbd000)),
  "da97cebbf398144a75e66afec41ae29086287d6d4902db3fd73afeac08ec470b");
if(process.argv[6]==="--reader-only") process.exit(0);
await officialImage(read(v23),23);
// Only exercise vendor staging. No execution of the second stage or SPL change.
await guest(emu,v20,dir,false).stage("BlackBox_020",
  {firmware:v20,flash_in:dir+"initial",stock_probe:dir+"vendor"},logicalImage(read(v23)),0xe0000000);
async function run(input,output,install) {
  const app=install?v20:firmware, service=install?factory:rollback, name=output+"-stage";
  await stage(install?"BlackBox_020":build.product,
    {firmware:app,flash_in:dir+input,stock_probe:dir+name},service,0xe0000000);
  const bytes=data(name), archive=await deviceArchive({bytes,jedec:0x856014,sha256:await sha256hex(bytes)});
  const transfer=install?(await migrationPlan(archive,archive,factory,build,true)).transfer:
    await stockPlan(archive,image,bank,rollback,20,true);
  const ram_service=handoff(name,install?0xbcf00:0xe4f00,service);
  await stage(install?lib5Factory:lib5Stock,{firmware:app,flash_in:dir+name,ram_service,stock_probe:dir+output},transfer,0xf0000000);
  const end=data(output);
  for(const [a,b] of [[0,0x4000],[0xbd000,0xbf000],[0xfd000,0x100000]])
    assert.deepEqual(end.slice(a,b),bytes.slice(a,b));
  if(!install) {
    assert.deepEqual(end.slice(0,image.length),image);
    assert.deepEqual(end.slice(0xbf000,0xbf000+bank.length),bank);
    assert.deepEqual(end.slice(0xa5000,0xa6000),bytes.slice(0xbd000,0xbe000));
  }
  console.log("PASS guest",input,"→",output);
}
await run("initial","clean",true);
await run("clean","returned",false);
await run("returned","again",true);
await stage(build.product,{firmware,flash_in:dir+"again",stock_probe:dir+"boot"});
