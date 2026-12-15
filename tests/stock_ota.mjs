// SPDX-License-Identifier: GPL-3.0-only
// Full physical NOR, PI32V2 guests, USB MIDI traffic driven by Updater.
// Run after stock.mjs with the same external V20 file.
import assert from "node:assert/strict";
import {guest} from "./ota_guest.mjs";
import {execFileSync} from "node:child_process";
import {readFileSync,writeFileSync} from "node:fs";
import {storageRequest,dumpNor} from "../web/llfx.js";
import {writerID as backupID,readerID as usbID,serviceImage} from "../web/stock-plan.js";
import {deviceArchive} from "../web/recovery.js";
import {loaderID,stockPlan} from "../web/stock-plan.js";
import {logicalImage,ufwEntries,sha256hex} from "../web/pxpkg.js";

const backup=process.argv[3]==="--backup";
const dir=backup ? "build/usb-test/" : "build/stock-test/";
const packagePath=id=>"web/firmware/"+id+"/COMPUTE-0.2.2-"+id+"-BlackBox.fwsc";
const m12=packagePath("m12-nor-dump-02"), m5=packagePath("m5-dma16-01");
const read=name=>new Uint8Array(readFileSync(dir+name));
const [emu,v20]=process.argv.slice(2);
const {stage,handoff}=guest(emu,v20,dir,backup || process.argv[4]==="--usb");
async function update(firmware,before,after,source,loader,image,addr=0xe4f00) {
  const data=read(image), staged=after+"-stage";
  await stage(source,{firmware,flash_in:dir+before,stock_probe:dir+staged},data,0xe0000000);
  const ram_service=handoff(staged,addr,data);
  await stage(loader,{firmware,flash_in:dir+staged,stock_probe:dir+after,ram_service},data,0xf0000000);
}
// The public build lacks command 61. Exercise the normal updater first.
const current=packagePath("m12-dma-live-04");
if (backup) {
  const ufw=read("service");
  await stage("BlackBox_972",{firmware:current,flash_in:dir+"input",stock_probe:dir+"guest-stage"},ufw,0xe0000000);
  const ram_service=handoff("guest-stage",0xe4f00,ufw);
  await stage(backupID,{firmware:current,flash_in:dir+"guest-stage",stock_probe:dir+"written",ram_service},
    read("transfer"),0xf0000000);
  const actual=read("written"),expected=read("target");
  actual.fill(255,0xe0000,0xe5000);
  assert(actual.every((x,i)=>x===expected[i]));
  await stage("BlackBox_970",{firmware:m5,flash_in:dir+"written",stock_probe:dir+"restart"});
  console.log("PASS guest M12 → backup service → M5 MIDI handshake");
  process.exit(0);
}
const src=logicalImage(new Uint8Array(readFileSync(current)));
const entry=ufwEntries(src).find(e=>e.type===0);
assert(entry.crcOk && entry.len===0x40000);
const initial=read(process.argv[4]==="--usb" ? "short" : "input");
initial.set(src.subarray(entry.off+0x4000,entry.off+entry.len),0x4000);
writeFileSync(dir+"public",initial);
if (process.argv[4]==="--usb") {
  const ufw=await serviceImage(new Uint8Array(readFileSync("web/usb-v4.bin")),usbID);
  await stage("BlackBox_972",{firmware:current,flash_in:dir+"public",stock_probe:dir+"usb-stage"},ufw,0xe0000000);
  const ram_service=handoff("usb-stage",0xe4f00,ufw);
  const guest={firmware:current,flash_in:dir+"usb-stage",ram_service};
  await stage(usbID,{...guest,stock_probe:dir+"cancel"},null,null,async link=>{
    assert.equal((await storageRequest(link,9))[6],64);
    await storageRequest(link,62,0x5354);
  });
  const cancelled=read("usb-stage");
  cancelled.fill(0,0xe4f00,0xe4f02);
  assert.deepEqual(read("cancel"),cancelled);
  console.log("PASS guest pre-write cancel retires only the scratch record");
  await stage(usbID,{...guest,stock_probe:dir+"usb-out"},null,0xf0000000,async link=>{
    const snapshot=await dumpNor(link,(_,size,pass,n)=>{if(n===size) console.log("read pass",pass+1);});
    assert.deepEqual(snapshot.bytes,read("usb-stage"));
    const out=read("out");
    return stockPlan(await deviceArchive(snapshot),out.slice(0,0xa5000),out.slice(0xbf000,0xbf000+253130),ufw);
  });
  assert.deepEqual(read("usb-out"),read("out"));
  writeFileSync(dir+"usb-job",JSON.stringify({firmware:v20,flash_in:dir+"usb-out",stock_probe:dir+"usb-boot"}));
  execFileSync("node",["tests/stock_probe.mjs",emu,dir+"usb-job"],{stdio:"inherit"});
  assert.deepEqual(read("usb-boot"),read("after"));
  console.log("PASS guest public → USB service → V20 without preparation firmware");
  process.exit(0);
}
await update(current,"public","prepared","BlackBox_972","ota-OpenPocket_902","m12");
const prepared=read("prepared");
assert.deepEqual(prepared.slice(0,0xe0000),read("input").slice(0,0xe0000));
assert.deepEqual(prepared.slice(0xe5000),read("input").slice(0xe5000));
console.log("PASS guest current M12 → backup-capable M12");
await stage("BlackBox_972",{firmware:m12,flash_in:dir+"prepared",stock_probe:dir+"staged"},read("service"),0xe0000000);
const ram_service=handoff("staged",0xe4f00,read("service"));
await stage(loaderID,{firmware:m12,flash_in:dir+"staged",stock_probe:dir+"written",ram_service},
  read("transfer"),0xf0000000);
assert.deepEqual(read("written"),read("out"));
console.log("PASS guest OTA: compiled preparation and RAM service match host NOR");
if (v20) {
  await update(v20,"after","bridge","BlackBox_020","ota-OpenPocket_900","m5",0xbcf00);
  const original=read("after"), staged=read("bridge-stage");
  assert.deepEqual(staged.slice(0xbd000,0xbe000),original.slice(0xa5000,0xa6000));
  assert(staged.subarray(0xa5000,0xa6000).every(b=>b===255));
  await update(m5,"bridge","returned","BlackBox_970","ota-OpenPocket_902","m12");
  const returned=read("returned");
  assert.deepEqual(returned.slice(0x4000,0x40000),read("input").slice(0x4000,0x40000));
  assert.deepEqual(returned.slice(0xbe000,0xbf000),original.slice(0xbe000,0xbf000));
  assert.deepEqual(returned.slice(0xff000),original.slice(0xff000));
  console.log("PASS guest V20 → M5 → COMPUTE");
  const backup=await deviceArchive({bytes:returned,jedec:0x856014,sha256:await sha256hex(returned)});
  const transfer=await stockPlan(backup,original.slice(0,0xa5000),original.slice(0xbf000,0xbf000+253130),read("service"));
  await stage("BlackBox_972",{firmware:m12,flash_in:dir+"returned",stock_probe:dir+"restaged"},read("service"),0xe0000000);
  await stage(loaderID,{firmware:m12,flash_in:dir+"restaged",stock_probe:dir+"againV20",
    ram_service:handoff("restaged",0xe4f00,read("service"))},transfer,0xf0000000);
  const again=read("againV20");
  assert.deepEqual(again.slice(0,0xa6000),original.slice(0,0xa6000));
  assert.deepEqual(again.slice(0xbd000,0xbe000),returned.slice(0xbd000,0xbe000));
  assert.deepEqual(again.slice(0xbe000),original.slice(0xbe000));
  writeFileSync(dir+"reboot",JSON.stringify({firmware:v20,flash_in:dir+"againV20",stock_probe:dir+"verified"}));
  execFileSync("node",["tests/stock_probe.mjs",emu,dir+"reboot"],{stdio:"inherit"});
  assert.deepEqual(read("verified"),again);
  console.log("PASS repeated guest restore and V20 boot with original RF and BTIF");
}
