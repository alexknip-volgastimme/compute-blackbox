// SPDX-License-Identifier: GPL-3.0-only
// Run the native LIB5 routes in COMPUMULATOR with hash-checked factory inputs.
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {once} from "node:events";
import {mkdirSync,readFileSync,writeFileSync} from "node:fs";
import {guest} from "./ota_guest.mjs";
import {loadBuild,defaultVersion} from "../web/catalog.js";
import {deviceArchive,inspectDevice} from "../web/recovery.js";
import {sha256hex,ufwEntries} from "../web/pxpkg.js";
import {backupPlan,lib5Factory,lib5ModernStock,lib5ModernWriter,lib5Stock,lib5Writer,
  migrationPlan,officialImage,readSnapshot,serviceImage,stockPlan} from "../web/stock-plan.js";
import {factoryBank} from "../web/stock-assets.js";
import {readDirectory} from "../web/unified.js";

const [emu,stock,assets,profile,phase]=process.argv.slice(2);
assert(["Legacy","Modern"].includes(profile));
const modern=profile==="Modern", version=modern ? 23 : 20, from=modern ? 0x6000 : 0x4000;
const dir="build/lib5-migration-"+profile.toLowerCase()+"/";
mkdirSync(dir,{recursive:true});
const read=path=>new Uint8Array(readFileSync(path));
const data=name=>read(dir+name), save=(name,bytes)=>writeFileSync(dir+name,bytes);
const archive=async bytes=>deviceArchive({bytes,jedec:0x856014,sha256:await sha256hex(bytes)});
globalThis.fetch=async path=>new Response(read("web/"+path));
const build=await loadBuild("0.5.1-memory",modern), previous=await loadBuild(defaultVersion,modern);
const firmware="web/firmware/0.5.1-memory/"+build.file;
const stockID="BlackBox_0"+version;
const {stage,handoff}=guest(emu,stock,dir);
const ota=guest(emu,stock,dir,false);
const image=await officialImage(read(stock),version);
const bank=await factoryBank([new Blob([read(assets)])]);
const factory=await serviceImage(read("web/factory-lib5-modern.bin"),lib5Factory);
const writerID=modern ? lib5ModernWriter : lib5Writer, restoreID=modern ? lib5ModernStock : lib5Stock;
const writer=await serviceImage(read("web/unified-lib5-"+(modern?"modern":"v4")+".bin"),writerID);
const rollback=await serviceImage(read("web/rollback-lib5-"+(modern?"modern":"v4")+".bin"),restoreID);

async function enter(app,source,target,product,ufw,host=stage) {
  await host(product,{firmware:app,flash_in:dir+source,stock_probe:dir+target},ufw,0xe0000000);
  return {firmware:app,flash_in:dir+target,ram_service:handoff(target,app===stock ? 0xbcf00 : 0xe4f00,ufw)};
}
async function write(id,job,target,transfer) {
  await stage(id,{...job,stock_probe:dir+target},transfer,0xf0000000);
}
function protect(a,b) {
  for (const [lo,hi] of [[0,from],[0xbd000,0xbf000],[0xfd000,0x100000]])
    assert.deepEqual(a.slice(lo,hi),b.slice(lo,hi),"protected range "+lo.toString(16));
}
if (phase!=="--after-install") {
  if (modern) {
    await stage(stockID,{firmware:stock,stock_probe:dir+"factory-boot"});
    const source=data("factory-boot");
    source.set(bank,0xbf000);
    source.fill(0x62,0xff000);
    save("stock",source);
  } else save("stock",read("build/stock-test/out"));

  const install=await enter(stock,"stock","factory-stage",stockID,factory);
  const source=await archive(data("factory-stage"));
  const clean=await migrationPlan(source,source,factory,build,true);
  await write(lib5Factory,install,"clean",clean.transfer);
  protect(data("factory-stage"),data("clean"));
  assert.equal(readDirectory(data("clean"),true,true,true).files.size,0);
}
const generator=spawn("python3",["-c",`
import sys
sys.path.insert(0,"tools/compumulator")
from fixture import prepare, unified_fixture
p="web/modules/pedal-effects-v1/"
nor=prepare([p+"KENTAUR.llfx"],16,ir=p+"ir/Atlanta.llir",library_modules=[p+"NAM-DUAL.llfx"])
from pathlib import Path
Path(sys.argv[1]).write_bytes(unified_fixture(nor,True,True))
`,dir+"fixture"],{stdio:"inherit"});
assert.equal((await once(generator,"exit"))[0],0);
const fixture=data("fixture");
const packed=data("clean");
for (const [lo,hi] of [[0x48000,0xa3000],[0xa4000,0xa5000],[0xa6000,0xba000],
    [0xbf000,0xdf000],[0xe5000,0xe6000],[0xe7000,0xee000],[0xf0000,0xfd000]])
  packed.set(fixture.subarray(lo-0x48000,hi-0x48000),lo);
save("packed",packed);
assert.equal(readDirectory(packed,true,true,true).files.size,3);
assert.equal((await inspectDevice(await archive(packed))).layout,"LIB5");
const updating=await enter(firmware,"packed","ota-stage",build.product,build.image,ota.stage);
await write(modern ? "ota-OpenPocket_905" : "ota-OpenPocket_904",updating,"updated",build.image);
for (const [lo,hi] of [[0,from],[0x48000,0xe0000],[0xe5000,0x100000]])
  assert.deepEqual(data("updated").slice(lo,hi),packed.slice(lo,hi));
console.log("PASS",profile,"factory Clean Install, packed fixture and same-format OTA");

const cleanAgain=await enter(firmware,"updated","clean-stage",build.product,writer);
const live=await archive(data("clean-stage"));
await assert.rejects(migrationPlan(live,live,writer,previous,false),/Clean Install/);
const downgrade=await migrationPlan(live,live,writer,previous,false,true);
const previousApp=ufwEntries(previous.image).find(e=>e.type===0);
assert.deepEqual(downgrade.transfer.slice(from,0x48000),previous.image.slice(previousApp.off+from,previousApp.off+0x48000));
assert.equal(readDirectory(downgrade.transfer,true,true).files.size,0);
const again=await migrationPlan(live,live,writer,build,false,true);
await write(writerID,cleanAgain,"empty",again.transfer);
assert.equal(readDirectory(data("empty"),true,true,true).files.size,0);

const restoring=await enter(firmware,"empty","restore-stage",build.product,writer);
const snapshot=await readSnapshot(await archive(packed),"",[writer]);
const transfer=await backupPlan(snapshot,await archive(data("restore-stage")),writer,true);
await write(writerID,restoring,"restored",transfer.transfer);
assert.equal(readDirectory(data("restored"),true,true,true).files.size,3);
protect(packed,data("restored"));
console.log("PASS",profile,"reinstall, downgrade plan, same-device LIB5 backup and restore");

const stockJob=await enter(firmware,"restored","stock-stage",build.product,rollback);
const stockTransfer=await stockPlan(await archive(data("stock-stage")),image,bank,rollback,version,true);
await write(restoreID,stockJob,"returned",stockTransfer);
protect(packed,data("returned"));
assert.deepEqual(data("returned").slice(0,image.length),image);
assert.deepEqual(data("returned").slice(0xbf000,0xbf000+bank.length),bank);
await stage(stockID,{firmware:stock,flash_in:dir+"returned",stock_probe:dir+"stock-verified"});
console.log("PASS",profile,"native Restore Stock, application and factory bank");
