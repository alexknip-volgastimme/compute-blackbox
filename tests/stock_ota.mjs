// SPDX-License-Identifier: GPL-3.0-only
// Full physical NOR, PI32V2 guests, USB MIDI traffic driven by Updater.
// Run after stock.mjs with the same external V20 file.
import assert from "node:assert/strict";
import {spawn,execFileSync} from "node:child_process";
import {createInterface} from "node:readline";
import {once} from "node:events";
import {readFileSync,writeFileSync} from "node:fs";
import {Updater,UPGRADE,parseIdentity} from "../web/pxota.js";
import {stageGuard} from "../web/stock.js";
import {storageRequest,dumpNor} from "../web/llfx.js";
import {backupID,usbID,serviceImage} from "../web/stock-plan.js";
import {deviceArchive} from "../web/recovery.js";
import {loaderID,stockPlan} from "../web/stock-plan.js";
import {crc16,logicalImage,ufwEntries,sha256hex} from "../web/pxpkg.js";

const backup=process.argv[3]==="--backup";
const dir=backup ? "build/usb-test/" : "build/stock-test/";
const packagePath=id=>"web/firmware/"+id+"/COMPUTE-0.2.2-"+id+"-BlackBox.fwsc";
const m12=packagePath("m12-nor-dump-02"), m5=packagePath("m5-dma16-01");
const read=name=>new Uint8Array(readFileSync(dir+name));
const [emu,v20]=process.argv.slice(2);
async function stage(id,job,data,finish,before) {
  writeFileSync(dir+"ota.json",JSON.stringify({verified_spl:job.firmware!==v20,update_probe:true,...job}));
  const proc=spawn(emu,[dir+"ota.json"],{stdio:["pipe","pipe","inherit"]});
  const done=once(proc,"exit");
  const replies=createInterface({input:proc.stdout})[Symbol.asyncIterator]();
  const link={
    send(frame) {
      proc.stdin.write(JSON.stringify(frame)+"\n");
      return true;
    },
    async read() {
      const {value,done}=await replies.next();
      assert(!done,"guest stopped");
      return JSON.parse(value);
    }
  };
  try {
    assert((await link.read()).product);
    link.send([240,0,50,69,0,0,0,64,127,247]);
    assert.equal(parseIdentity(await link.read()).text,id);
    if (before) data=await before(link);
    else if (!data) return; // restart probe
    if (!data) {
      link.send([240,0,50,69,0,0,0,64,127,247]);
      assert((await link.read()).reset_requested);
      return;
    }
    link.send(UPGRADE);
    const updater=new Updater({},null,{perRequest:0});
    const result=await updater.serve(link,data,finish,10000,n=>{if(n%500===0) console.log(n);},finish===0xe0000000 && (backup || process.argv[4]==="--usb") ? stageGuard(data.length) : undefined);
    console.log(id,result);
    assert(result.finished);
    assert((await link.read()).reset_requested);
  } finally {
    proc.stdin.end();
    assert.equal((await done)[0],0);
  }
}

// Reproduce the handoff, including reading and decompressing the actual
// staged loader. The emulator does not execute the mask ROM or vendor SPL.
function handoff(id,addr,data) {
  const flash=read(id), v=new DataView(flash.buffer);
  const u32=i=>v.getUint32(i,true), u16=i=>v.getUint16(i,true);
  assert.equal(u16(addr+6),0x5441);
  assert.equal(u16(addr),crc16(flash.subarray(addr+2,addr+80)));
  const base=u32(addr+72), length=u32(base+8);
  assert.equal(u32(base+4),base);
  assert.equal(u16(base),crc16(flash.subarray(base+2,base+32)));
  const ota=ufwEntries(data).find(e=>e.type===100);
  assert(ota.crcOk && length===ota.len && base+length<=addr);
  const bytes=flash.slice(base+32,base+length);
  assert.deepEqual(bytes,data.slice(ota.off+32,ota.off+length));
  const path=dir+id+".bin";
  writeFileSync(path,bytes);
  execFileSync("python3",["-c",`
import sys,struct
sys.path.insert(0,"tools")
from pathlib import Path
from lz4blk import decompress
from pxpkg import crc16
path=Path(sys.argv[1])
b=path.read_bytes()
header,crc,size,entry=struct.unpack_from("<HHII",b)
assert header==crc16(b[2:32]) and entry==0x1c0a800 and size<=0x14000
i=32
code=bytearray()
while i<len(b):
    n,m=struct.unpack_from("<II",b,i)
    assert 0<n<=4096 and 0<m<=4096
    block=decompress(b[i+8:i+8+n])
    assert len(block)==m
    code.extend(block)
    i+=8+n
assert i==len(b) and len(code)==size and crc16(code)==crc
path.write_bytes(code)
`,path],{stdio:"inherit"});
  return path;
}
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
  const ufw=await serviceImage(new Uint8Array(readFileSync("web/stock-usb-v2.bin")),usbID);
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
