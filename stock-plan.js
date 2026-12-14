// SPDX-License-Identifier: GPL-3.0-only
import {crc16,enc,logicalImage,productOf,sha256hex,ufwEntries} from "./pxpkg.js?v=recovery-01";
import {inspectDevice} from "./recovery.js?v=1";
import {crc32} from "./stock-assets.js";

export const stockID="BlackBox_020", loaderID="ota-COMPUTE-Stock_020";
export const firmwareURL="https://web.archive.org/web/20260714131521id_/https://yms-file-store.oss-cn-hongkong.aliyuncs.com/software/firmware/BlackBox.fwsc";
const firmwareSHA="c0fef191b860d3b20f77fc492a24986eef2d12df44bb5e38355684820e26cb08";
const serviceSHA="4fd38946eed7b81b3d2ca266bfb52ba3983a671fee042c9551b6544cb5aaac89";
const decoder=new TextDecoder(), ascii=s=>new TextEncoder().encode(s);
const view=b=>new DataView(b.buffer,b.byteOffset,b.byteLength);
const u16=(b,i)=>view(b).getUint16(i,true), u32=(b,i)=>view(b).getUint32(i,true);
const put16=(b,i,x)=>view(b).setUint16(i,x,true), put32=(b,i,x)=>view(b).setUint32(i,x,true);
const equal=(a,b)=>a.length===b.length && a.every((v,i)=>v===b[i]);
const blank=b=>b.every(x=>x===255);
function require(ok,msg) { if (!ok) throw Error(msg); }

function descriptor(bytes,offset,name) {
  const d=bytes.subarray(offset,offset+32);
  require(d.length===32 && crc16(d.subarray(2))===u16(d,0) &&
    decoder.decode(d.subarray(16)).split("\0")[0]===name,"Invalid JLFS "+name+".");
  return [u32(d,4),u32(d,8),u16(d,2)];
}

function partitions(app,base) {
  for (const [i,name,start,size] of [[96,"VM",base,0xbe000-base],[128,"PRCT",0,base],
      [160,"BTIF",0xbe000,4096],[192,"USR",0xbf000,0x40000]]) {
    const [a,n]=descriptor(app,i,name);
    require(a===start && n===size,"Unexpected "+name+" partition.");
  }
}

function application(raw,limit,vm) {
  const app=raw.slice(0x4000,limit);
  for (let i=0;i<app.length;i+=32) enc(app.subarray(i,i+32),0x980f^(i>>2));
  const [entry,end,sum]=descriptor(app,0,"app_area_head");
  const [offset,size,crc]=descriptor(app,32,"app.bin");
  require(entry===0x2000120 && offset===0x120 && size>0 && offset+size<=end && end<=app.length &&
    crc16(app.subarray(32,end))===sum && crc16(app.subarray(offset,offset+size))===crc,
    "Invalid application or chip key.");
  partitions(app,vm);
  return app;
}

export async function officialImage(bytes) {
  const id=productOf(bytes);
  require(id===stockID,"Select BlackBox V20. V22/V23 require a different SPL and cannot be installed here.");
  require(bytes.length===700436 && await sha256hex(bytes)===firmwareSHA,"Unknown or damaged V20 FWSC.");
  const logical=logicalImage(bytes), entries=ufwEntries(logical);
  const flash=entries?.filter(e=>e.type===0);
  require(equal(enc(logical.slice(0,64)).subarray(16,22),ascii("AC791N")) &&
    flash?.length===1 && flash[0].name==="flash.bin" && flash[0].crcOk &&
    flash[0].off===1024 && flash[0].len===0xa5000 &&
    entries.some(e=>e.name==="ota.bin" && e.type===100 && e.crcOk),"Invalid Black Box UFW.");
  const image=logical.slice(1024,1024+0xa5000);
  require(await sha256hex(image)==="a992ac21458b07d3b9591e1f23298326cc8fc03133358cb748aa80bfbbef1aa5",
    "Invalid V20 image.");
  application(image,0xa5000,0xa5000);
  return image;
}

function calibration(raw,base) {
  const vm=raw.subarray(base,base+4096), records=new Map();
  require(u32(vm,0)===0x55aaaa55,"Missing radio calibration at 0x"+base.toString(16)+". V20 could reinitialize Bluetooth.");
  for (let i=4;i+4<=vm.length && u32(vm,i)!==0xffffffff;) {
    const bits=u32(vm,i)>>>8, n=bits>>>12;
    const value=vm.subarray(i+4,i+4+n);
    require(n && value.length===n && (crc16(value)&255)===vm[i],"Invalid RF record.");
    records.set(bits&4095,value);
    i+=4+n;
  }
  for (const [key,n] of [[106,2],[107,7],[108,20],[187,68]])
    require(records.get(key)?.length===n,"Incomplete RF calibration.");
  const trims=records.get(187);
  require(crc16(trims.subarray(0,64))===u16(trims,64),"RF checksum failed.");
}

function settings(raw) {
  const log=raw.subarray(0xfd000,0xfe000);
  if (blank(log)) return; // V20 initializes an empty log on its first boot.
  require(equal(log.subarray(0,5),ascii("save\0")),"Unrecognized V20 settings sector.");
  let i=5;
  while (i+5<=log.length && !log[i]) {
    require(log[i+1]<80 && log[i+2]<80 && log[i+3]<=100 && ((log[i+4]+10)&255)<=20,
      "Out-of-range V20 settings.");
    i+=5;
  }
  require(i>=10 && blank(log.subarray(i)),"Invalid V20 settings log.");
}

function noRequests(raw) {
  for (let p=0x1f00;p<0xff000;p+=4096)
    require(u16(raw,p+6)!==0x5441 || u16(raw,p)!==crc16(raw.subarray(p+2,p+80)),
      "Pending or ambiguous update at 0x"+p.toString(16)+".");
}

// Source admission stays separate from the stock destination. A future
// layout must supply its own checks before it can enter this transaction.
async function legacySource(archive,image) {
  require(archive.length===0x10002c && (await inspectDevice(archive)).kind==="legacy",
    "Select the verified COMPUTE device backup from this restore.");
  const raw=archive.subarray(12,-32);
  require(equal(raw.subarray(0,0x4000),image.subarray(0,0x4000)),"SPL or configuration differs from V20.");
  require(equal(raw.subarray(0xa3000,0xa5000),image.subarray(0xa3000)),
    "V20 needs two sectors in the protected area. They do not match the original V20 image.");
  const app=application(raw,0x40000,0xa3000);
  require(decoder.decode(app).includes("OP-PRODUCT:BlackBox_972\0"),"Unsupported COMPUTE source.");
  // The official OTA moves V20's own VM to the last sector before BTIF.
  // Never synthesize records. A nonempty VM must be valid in its own right.
  calibration(raw,0xbd000);
  if (!blank(raw.subarray(0xa5000,0xa6000))) calibration(raw,0xa5000);
  const mac=raw.subarray(0xbe004,0xbe00a);
  require(u32(raw,0xbe000)>>>8===0x6066 && (crc16(mac)&255)===raw[0xbe000] &&
    new Set(mac).size>1,"Invalid BTIF Bluetooth address. V20 could replace it.");
  settings(raw);
  for (const a of [0xe7000,0xe8000]) require(u32(raw,a)!==0x55aaaa55,"Alternate RF layout.");
  require(blank(raw.subarray(0xb5000,0xb9000)),"No empty space for the temporary update service.");
  require(decoder.decode(raw.subarray(0xbc000,0xbc004))!=="P4JR","Pending factory sound upload.");
  noRequests(raw);
  return raw;
}

// The regular COMPUTE OTA entry accepts a single type-100 file. No flash.bin,
// no vendor updater, and no new entry in the ordinary Install/Resume catalog.
export async function serviceImage(bytes) {
  require(bytes.length<=0x3000 && await sha256hex(bytes)===serviceSHA &&
    u32(bytes,8)+32===bytes.length && u32(bytes,40)===0x1c0a800 &&
    crc16(bytes.subarray(2,32))===u16(bytes,0) && crc16(bytes.subarray(32))===u16(bytes,2),
    "Recovery service checksum failed.");
  const ufw=new Uint8Array(1024+bytes.length);
  const entry=ufw.subarray(64,144), h=ufw.subarray(0,64);
  put16(entry,0,100); put16(entry,4,crc16(bytes)); put32(entry,8,1024);
  put32(entry,12,bytes.length); put32(entry,16,(bytes.length+31)&~31);
  entry.set(ascii("ota.bin"),64); enc(entry);
  put16(h,2,crc16(entry)); put32(h,4,ufw.length); put16(h,8,1);
  put16(h,10,4); put16(h,12,512); h.set(ascii("AC791N"),16);
  put16(h,0,crc16(h.subarray(2))); enc(h);
  ufw.set(bytes,1024);
  require(ufwEntries(ufw)?.[0].crcOk,"Invalid service UFW.");
  return ufw;
}

function relocated(ufw) {
  const stage=new Uint8Array(0x4000).fill(255);
  stage.set(ufw.subarray(1024));
  stage.fill(0,0,32); put16(stage,2,65535); put32(stage,4,0xb5000);
  put32(stage,8,ufw.length-1024); stage.set([65,255,255,255],12);
  stage.set(ascii("LOADER.BIN"),16); put16(stage,0,crc16(stage.subarray(2,32)));
  const r=stage.subarray(0x3f00,0x3f00+112);
  r.fill(0); put16(r,2,0x5a0d); put16(r,4,0x5a01); put16(r,6,0x5441);
  r.set(ascii("ota-FM-1_015"),8); put32(r,72,0xb5000);
  put16(r,0,crc16(r.subarray(2,80)));
  require(u16(r,0),"Invalid service record.");
  return stage;
}

export async function stockPlan(archive,image,bank,ufw) {
  const raw=await legacySource(archive,image);
  require(bank.length===253130 && crc32(bank)===0x178e91dc,"Incomplete factory sounds.");
  const target=raw.slice();
  target.set(image.subarray(0x4000,0xa3000),0x4000);
  target.set(bank,0xbf000);
  const mirror=blank(raw.subarray(0xa5000,0xa6000));
  if (mirror) target.copyWithin(0xa5000,0xbd000,0xbe000);
  noRequests(target);
  const stage=relocated(ufw);
  const transfer=new Uint8Array(0x100000+1056+stage.length);
  // Never send RF, BTIF, key_mac or private backup sectors on the wire.
  transfer.set(target.subarray(0x4000,0xa3000),0x4000);
  transfer.set(target.subarray(0xbf000,0xfd000),0xbf000);
  const meta=transfer.subarray(0x100000,0x100000+1056);
  meta[20]=Number(mirror);
  meta.set(ascii("CSTK0020")); put32(meta,8,u32(archive,8));
  for (let i=0;i<256;i++) put32(meta,32+i*4,crc32(target.subarray(i*4096,(i+1)*4096)));
  put32(meta,12,crc32(meta.subarray(32))); put32(meta,16,crc32(stage));
  transfer.set(stage,0x100000+1056);
  return transfer;
}
