// SPDX-License-Identifier: GPL-3.0-only
import {crc16, enc, sha256hex, productOf, logicalImage, ufwEntries} from "./pxpkg.js";
import {dumpNor, storageRequest} from "./llfx.js?v=editor-081";

import {snapshotDirectory} from "./unified.js";
import {snapshotPresets,presetFile} from "./lib6.js";
import {makeLLB} from "./preset-banks.js";

const size = 1 << 20;
const magic = new TextEncoder().encode("CNOR0001");
const text = new TextDecoder();
const profiles = new Map([
  ["BlackBox_021", "1dc7bc50db2b8ac3468509a8c43eb871fead262ebe7727e28e4df882fad5bb87"]
]);

function check(condition, message) {
  if (!condition) throw new Error(message);
}

function applicationInfo(raw) {
  check(raw.length === size, "Expected a full 1 MiB dump.");
  const entry = enc(new Uint8Array(raw.subarray(96,128)));
  const view = new DataView(entry.buffer);
  const start=view.getUint32(4,true);
  check(crc16(entry.subarray(2)) === view.getUint16(0,true) &&
        text.decode(entry.subarray(16,29)) === "app_dir_head\0" &&
        start>=4096 && start%4096===0 && start<=size-64,
        "Unrecognized application boundary.");
  // Decode a temporary copy of the JLFS directory, leaving the backup physical.
  const boot = enc(new Uint8Array(raw.subarray(64,96)));
  const config=new DataView(boot.buffer), cfg=config.getUint32(4,true), length=config.getUint32(8,true);
  check(crc16(boot.subarray(2))===config.getUint16(0,true) && text.decode(boot.subarray(16,31))==="isd_config.ini\0" &&
    cfg>=160 && length>=34 && cfg+length<=start && crc16(raw.subarray(cfg,cfg+length))===config.getUint16(2,true),
    "Unrecognized JLFS configuration.");
  const key = raw.subarray(cfg,cfg+32);
  let sum = key.subarray(0,16).reduce((a,b)=>a+b,0) & 255;
  if (sum >= 224) sum = 170;
  else if (sum <= 16) sum = 85;
  let seed = 0;
  for (let i=0; i<16; i++) if ((key[16+i] ^ key[15-i]) < sum) seed |= 1 << i;
  const app = new Uint8Array(raw.subarray(start));
  for (let i=0; i<app.length; i+=32) enc(app.subarray(i,i+32),seed ^ (i>>2));
  const dir = new DataView(app.buffer);
  const end = dir.getUint32(8,true);
  const offset=dir.getUint32(36,true), slot=dir.getUint32(40,true);
  if (end<64 || end>app.length || offset<64 || !slot || offset+slot>end ||
      text.decode(app.subarray(16,30))!=="app_area_head\0" || text.decode(app.subarray(48,56))!=="app.bin\0" ||
      crc16(app.subarray(2,32))!==dir.getUint16(0,true) || crc16(app.subarray(34,64))!==dir.getUint16(32,true) ||
      crc16(app.subarray(32,end))!==dir.getUint16(2,true) || crc16(app.subarray(offset,offset+slot))!==dir.getUint16(34,true))
    return {kind:"unknown", info:"Unknown or interrupted application."};
  const contents = text.decode(app.subarray(offset,offset+slot));
  if (!contents.includes("OP-PRODUCT:")) return {kind:"stock", info:"Possible stock firmware. Verify with official FWSC."};
  const build=contents.match(/m\d+-[a-z0-9-]+-\d+\0/)?.[0].slice(0,-1);
  const legacy = start===0x4000 && offset===0x120 &&
    contents.includes("COMPUTE ") && [0x3a740,0x3b740,0x9d740].includes(slot);
  if (legacy) {
    const regions=[["VM",0xa3000,0x1b000],["PRCT",0,0xa3000],["BTIF",0xbe000,0x1000],["USR",0xbf000,0x40000]];
    regions.forEach(([name,base,length],index)=>{
      const at=96+32*index;
      check(text.decode(app.subarray(at+16,at+17+name.length))===name+"\0" &&
        dir.getUint32(at+4,true)===base && dir.getUint32(at+8,true)===length &&
        dir.getUint16(at,true)===crc16(app.subarray(at+2,at+32)),"Unrecognized legacy partition map.");
    });
    const limit = slot === 0x9d740 ? 0xa3000-start : 0x3c000;
    check(end+64 <= limit, "Invalid configuration offset.");
    const n = dir.getUint32(end+8,true);
    check(n>=64 && end+n<=limit &&
          dir.getUint16(end,true)===crc16(app.subarray(end+2,end+32)) &&
          dir.getUint16(end+2,true)===crc16(app.subarray(end+32,end+n)),
          "Damaged nested configuration.");
  }
  return {kind:legacy ? "legacy" : "unknown", info:"Application at 0x"+start.toString(16)+
    (legacy ? " · legacy-1" : "")+(build ? " · "+build : "")};
}

function layout(raw) {
  let app;
  try { app=applicationInfo(raw); }
  catch (error) { app={kind:"unknown",info:error.message}; }
  try {
    const directory=snapshotDirectory(raw);
    if(directory) return {...app,layout:directory.layout,
      info:app.info+" · Verified "+directory.layout+" directory."};
    return {...app,info:app.info+" · No recognized LIB directory."};
  } catch (error) { return {kind:"unknown",info:app.info+" · "+error.message}; }
}

export async function deviceArchive({bytes, jedec, sha256}) {
  check(bytes.length === size && (jedec & 255) === 20 && await sha256hex(bytes) === sha256,
    "NOR size or SHA-256 mismatch.");
  const data = new Uint8Array(size+44);
  data.set(magic);
  new DataView(data.buffer).setUint32(8,jedec,true);
  data.set(bytes,12);
  data.set(new Uint8Array(await crypto.subtle.digest("SHA-256",data.subarray(0,-32))),size+12);
  return data;
}

async function snapshotBytes(data, originalHash) {
  if (data.length === size) {
    check(originalHash && await sha256hex(data) === originalHash.trim().toLowerCase(),
      "Original capture SHA-256 required for a raw BIN.");
    return data;
  }
  return verifiedArchive(data);
}

export async function inspectDevice(data, originalHash) {
  return layout(await snapshotBytes(data,originalHash));
}

export async function extractPresets(data,originalHash) {
  const raw=await snapshotBytes(data,originalHash), directory=snapshotDirectory(raw);
  const {banks,work}=snapshotPresets(raw,directory);
  const files=[];
  for(const bank of banks) {
    const count=bank.positions.filter(Boolean).length;
    if(!count) continue;
    const document=await makeLLB(bank.name,bank.positions);
    files.push({name:"bank-"+(bank.index+1)+".llb",label:bank.name+" · "+count+" presets",
      bytes:new TextEncoder().encode(JSON.stringify(document))});
  }
  if(work) files.push({name:"working-preset.llp",label:"Working preset",bytes:presetFile(work.preset)});
  return {layout:directory?.layout || "Legacy preset records",files};
}

export async function verifiedArchive(data) {
  check(data.length === size+44 && magic.every((v,i)=>v===data[i]) && data[8]===20,
    "Select a .compute-device backup or full raw BIN.");
  const hash = new Uint8Array(await crypto.subtle.digest("SHA-256",data.subarray(0,-32)));
  check(hash.every((v,i)=>v===data[size+12+i]), "Damaged device backup.");
  return data.subarray(12,-32);
}

export async function inspectFactory(bytes) {
  const tag = productOf(bytes);
  check(profiles.has(tag), "Unqualified firmware. A verified BlackBox V21 package is required.");
  check(await sha256hex(bytes) === profiles.get(tag), "Official FWSC checksum mismatch.");
  const entries = ufwEntries(logicalImage(bytes));
  check(entries?.some(e=>e.name==="flash.bin" && e.type===0 && e.crcOk), "Invalid factory image.");
  return tag;
}

export async function backupDevice(link, progress, archive) {
  let caps;
  if (!link.exchange) {
    try { caps=await storageRequest(link,9,0,[],1); }
    catch (error) { if(link.lost) throw error; }
  }
  check(caps?.length>=7 && (caps[6]&64),
    "NOR read access unavailable. Use the temporary reader on a supported installation, or USB ROM backup.");
  const previous=archive && {bytes:await verifiedArchive(archive),
    jedec:new DataView(archive.buffer,archive.byteOffset).getUint32(8,true)};
  let capture;
  try { capture=await dumpNor(link,progress,previous); }
  catch (error) {
    if (error.capture) error.backup=await deviceArchive(error.capture);
    throw error;
  }
  const bytes = await deviceArchive(capture);
  return {bytes, info:layout(capture.bytes).info, hash:capture.sha256};
}
