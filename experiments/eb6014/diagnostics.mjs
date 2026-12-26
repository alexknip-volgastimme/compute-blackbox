// SPDX-License-Identifier: GPL-3.0-only
// Targeted Check Backup regression using the pinned V20 FWSC and synthetic NOR.
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {mkdirSync,readFileSync,writeFileSync} from "node:fs";
import {crc16,logicalImage,sha256hex,ufwEntries} from "../../web/pxpkg.js";
import {deviceArchive} from "../../web/recovery.js";
import {lib5Factory,nativeFactory,officialImage,serviceImage} from "../../web/stock-plan.js";

execFileSync("python3",["experiments/eb6014/build.py"]);
const {EB,analyze,inspectV20}=await import("../../build/previews/eb6014/diagnose.js");
const dir="build/eb-diagnostics";
mkdirSync(dir,{recursive:true});
const read=p=>new Uint8Array(readFileSync(p));
const ascii=s=>new TextEncoder().encode(s);
const view=p=>new DataView(p.buffer,p.byteOffset,p.byteLength);
const set16=(p,i,n)=>view(p).setUint16(i,n,true);
const set32=(p,i,n)=>view(p).setUint32(i,n,true);
const archive=async bytes=>deviceArchive({bytes,jedec:EB,sha256:await sha256hex(bytes)});
const v20=read(process.argv[2]), image=await officialImage(v20,20);
const v20Logical=logicalImage(v20);
const otaEntry=ufwEntries(v20Logical).find(e=>e.type===100);
assert(otaEntry.crcOk);
const ota=v20Logical.subarray(otaEntry.off,otaEntry.off+otaEntry.len);
const saved=0xbd000, restart=0xbcf00, factory=0xba000;

function sealRestart(raw,length) {
  set32(raw,restart+0x2c,length);
  set16(raw,restart,crc16(raw.subarray(restart+2,restart+80)));
}

function header(raw,address,length) {
  set16(raw,address+2,0xffff);
  set32(raw,address+4,address);
  set32(raw,address+8,length);
  set32(raw,address+12,0xffffff41);
  raw.set(ascii("LOADER.BIN\0SHA-2"),address+16);
  set16(raw,address,crc16(raw.subarray(address+2,address+32)));
}

function journal(raw,length,address=saved) {
  raw.fill(255,address,address+4096);
  set32(raw,address,0x55aaaa55);
  let end=address+4;
  for (const [key,size] of [[106,2],[107,7],[108,20],[187,68],[321,length-121]]) {
    const data=new Uint8Array(size).fill(0xff);
    data[0]=(key+1)&255;
    if(key===187) set16(data,64,crc16(data.subarray(0,64)));
    set32(raw,end,(size<<20)|(key<<8)|(crc16(data)&255));
    raw.set(data,end+4);
    end+=4+size;
  }
  assert.equal(end-address,length);
}

const direct=new Uint8Array(0x100000).fill(255);
direct.set(image);
journal(direct,173,0xa5000);
const btif=ascii("MockBT");
direct.set([crc16(btif)&255,0x66,0x60,0,...btif],0xbe000);
assert.deepEqual(await inspectV20(direct),{service:undefined,fragments:false,vm:0xa5000});

for (const [id,file,hash] of [
  [nativeFactory,"factory-v5.bin","da97cebbf398144a75e66afec41ae29086287d6d4902db3fd73afeac08ec470b"],
  [lib5Factory,"factory-lib5-modern.bin","75cdd3eb0955630bfa2a4d2b660a7887502d1d3b39ed806819763c8e44ec9b48"],
]) {
  const raw=direct.slice();
  raw.fill(255,0xa5000,0xa6000);
  const service=(await serviceImage(read("web/"+file),id)).subarray(1024);
  raw.set(service,factory);
  header(raw,factory,service.length);
  raw.fill(0,restart,restart+112);
  raw.set([13,90,1,90,65,84],restart+2);
  raw.set(ascii("ota-BlackBox_020"),restart+8);
  set32(raw,restart+40,saved);
  set32(raw,restart+72,factory);
  raw.set(ascii("ota.bin"),restart+88);
  sealRestart(raw,173);
  assert.equal(await sha256hex(raw.subarray(factory,saved)),hash);

  raw.set(ota.subarray(32,4096),0xb7020);
  raw.set(ota.subarray(32,8192),0xb8020);
  header(raw,0xb7000,ota.length);
  header(raw,0xb8000,ota.length);

  for (const n of [173,512,4093,4096]) {
    journal(raw,n);
    sealRestart(raw,n);
    const snapshot=Buffer.from(await archive(raw)), original=Buffer.from(snapshot), log=[];
    assert.deepEqual(await analyze(snapshot,line=>log.push(line)),{service:id,fragments:true,vm:saved});
    assert.deepEqual(snapshot,original,"Check Backup must preserve the input, including a Node Buffer");
    for (const line of ["JEDEC ID · 0xEB6014","NOR size · 1 MiB (CNOR0001 SHA-256 verified)",
      "Factory OS · Stock V20 (Legacy)","Factory service · "+id,
      "VM journal length (bytes) · "+n,"Restart VM length (bytes) · "+n,"Restart CRC16 · valid",
      "OTA fragments · B7000 + B8000 + B9000 match the V20 vendor pattern",
      "Calibration, BTIF and protected layout · valid"]) assert(log.includes(line),line);
    assert(!log.join("\n").includes("MockBT"));
    if(id===nativeFactory && n===512) writeFileSync(dir+"/safety.compute-device",snapshot);
  }

  journal(raw,512);
  sealRestart(raw,512);
  async function refuse(change,reason,verifyLog) {
    const bad=raw.slice(), log=[];
    change(bad);
    await assert.rejects(inspectV20(bad,line=>log.push(line)),reason);
    if(verifyLog) verifyLog(log);
  }
  await refuse(b=>{b[saved+8]^=1;},/journal record checksum/,log=>{
    assert(log.includes("Restart CRC16 · valid"));
    assert(log.some(s=>s.startsWith("OTA fragments · B7000")));
  });
  await refuse(b=>set32(b,saved+117,0xfff00000),/journal record length/);
  await refuse(b=>set32(b,saved+117,0),/journal record length/);
  await refuse(b=>{b[saved+1024]=0;},/Non-erased data after VM journal/);
  await refuse(b=>{
    journal(b,4093);
    sealRestart(b,4093);
    b[saved+4095]=0;
  },/Non-erased data after VM journal/);
  await refuse(b=>sealRestart(b,513),/VM length mismatch/);
  await refuse(b=>sealRestart(b,0x01000200),/VM length mismatch/);
  await refuse(b=>{b[restart]^=1;},/CRC16/,log=>{
    assert(log.includes("Restart VM length match · valid"));
    assert(log.some(s=>s.startsWith("OTA fragments · B7000")));
  });
  await refuse(b=>{
    journal(b,2907);
    sealRestart(b,2907);
    assert.equal(view(b).getUint16(restart,true),0);
  },/Retired restart record/,log=>assert(log.includes("Restart CRC16 · valid")));
  for (const at of [factory+60,0xbcd00,0xbceff,restart+40,restart+72,restart+88,0xbcfff])
    await refuse(b=>{b[at]^=1; sealRestart(b,512);},/Unsupported migration service/);
  for (const at of [0xb701f,0xb7020,0xb801f,0xb8020,0xb9fff])
    await refuse(b=>{
      b[at]^=1;
      const base=at&~4095;
      if(at-base<32) set16(b,base,crc16(b.subarray(base+2,base+32)));
    },/Unknown VM data/);
  await refuse(b=>b.fill(255,0xb8000,0xb9000),/Unknown VM data/);
  await refuse(b=>{b[0xbe004]^=1;},/Invalid BTIF identity/,log=>{
    assert(log.some(s=>s.startsWith("OTA fragments · B7000")));
  });
}
console.log("PASS Factory_005/010, 173 and variable VM lengths, immutable service, CRC16, OTA, calibration and private log");
