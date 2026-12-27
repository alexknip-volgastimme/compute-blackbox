// SPDX-License-Identifier: GPL-3.0-only
import {crc16, enc, sha256hex, productOf, logicalImage, ufwEntries} from "./pxpkg.js";
import {dumpNor, effectCapabilities} from "./llfx.js?v=editor-081";

const size = 1 << 20;
const magic = new TextEncoder().encode("CNOR0001");
const text = new TextDecoder();
const profiles = new Map([
  ["BlackBox_021", "1dc7bc50db2b8ac3468509a8c43eb871fead262ebe7727e28e4df882fad5bb87"]
]);

function check(condition, message) {
  if (!condition) throw new Error(message);
}

function layout(raw) {
  check(raw.length === size, "Expected a full 1 MiB dump.");
  const entry = enc(new Uint8Array(raw.subarray(96,128)));
  const view = new DataView(entry.buffer);
  const start=view.getUint32(4,true);
  check(crc16(entry.subarray(2)) === view.getUint16(0,true) &&
        text.decode(entry.subarray(16,28)) === "app_dir_head" && [0x4000,0x6000].includes(start),
        "Unsupported boot layout. Use the read-only ROM inspection tool.");
  // Decode a temporary copy of the JLFS directory, leaving the backup physical.
  const boot = enc(new Uint8Array(raw.subarray(64,96)));
  const cfg = new DataView(boot.buffer).getUint32(4,true);
  check(cfg >= 160 && cfg+34 <= start, "Invalid configuration bounds.");
  const key = raw.subarray(cfg,cfg+32);
  let sum = key.subarray(0,16).reduce((a,b)=>a+b,0) & 255;
  if (sum >= 224) sum = 170;
  else if (sum <= 16) sum = 85;
  let seed = 0;
  for (let i=0; i<16; i++) if ((key[16+i] ^ key[15-i]) < sum) seed |= 1 << i;
  const app = new Uint8Array(raw.subarray(start,0xa3000));
  for (let i=0; i<app.length; i+=32) enc(app.subarray(i,i+32),seed ^ (i>>2));
  const dir = new DataView(app.buffer);
  const end = dir.getUint32(8,true);
  if (end < 64 || end > app.length || crc16(app.subarray(32,end)) !== dir.getUint16(2,true))
    return {kind:"unknown", info:"Unknown or interrupted firmware. Use a known good backup for recovery."};
  const contents = text.decode(app.subarray(0,end));
  if (!contents.includes("OP-PRODUCT:")) return {kind:"stock", info:"Possible stock firmware. Verify with official FWSC."};
  const identity = contents.match(/COMPUTE\|([^|\0]+)\|(?:Legacy|Modern)\|(LIB[456])\|[0-9.]+\|[a-f0-9]{12,40}\0/);
  const build = identity?.[1] ?? contents.match(/m\d+-[a-z0-9-]+-\d+\0/)?.[0].slice(0,-1);
  const slot = dir.getUint32(40,true);
  const modern=start===0x6000, packed=identity?.[2]==="LIB5";
  if (identity?.[2]==="LIB6" && slot===(modern?0x4d740:0x4f740) && contents.includes(modern?"UFS8":"UFS7"))
    return {kind:"unified",layout:"LIB6",info:"COMPUTE LIB6 · "+(modern?"Modern":"Legacy")+" · "+build};
  const marker=packed ? (modern ? "UFS6" : "UFS5") : (modern ? "UFS4" : "UFS3");
  if (slot===(modern ? 0x41740 : 0x43740) && contents.includes(marker))
    return {kind:"unified",layout:identity?.[2] ?? "LIB4",info:"COMPUTE "+(identity?.[2] ?? "LIB4")+" · "+(start===0x6000?"Modern":"Legacy")+" · "+(build || "unknown build")};
  const legacy = /OP-PRODUCT:BlackBox_97[012]\0/.test(contents) && contents.includes("COMPUTE ") &&
    [0x3a740,0x3b740,0x9d740].includes(slot);
  if (legacy) {
    const limit = slot === 0x9d740 ? app.length : 0x3c000;
    check(end+64 <= limit, "Invalid configuration offset.");
    const n = dir.getUint32(end+8,true);
    check(n>=64 && end+n<=limit &&
          dir.getUint16(end,true)===crc16(app.subarray(end+2,end+32)) &&
          dir.getUint16(end+2,true)===crc16(app.subarray(end+32,end+n)),
          "Damaged nested configuration.");
  }
  return {kind:legacy ? "legacy" : "unknown", info:"Custom firmware · "+(build || "unknown build")+" · "+(legacy ? "legacy-1" : "unknown layout")+
    ". Factory sounds may be incomplete."};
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

export async function inspectDevice(data, originalHash) {
  if (data.length === size) {
    check(originalHash && await sha256hex(data) === originalHash.trim().toLowerCase(),
      "Original capture SHA-256 required for a raw BIN.");
    return layout(data);
  }
  return layout(await verifiedArchive(data));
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
  check((await effectCapabilities(link))?.norDump,
    "NOR read access unavailable. Reconnect the pedal and retry Full Backup.");
  const previous=archive && {bytes:await verifiedArchive(archive),
    jedec:new DataView(archive.buffer,archive.byteOffset).getUint32(8,true)};
  let capture;
  try { capture=await dumpNor(link,progress,previous); }
  catch (error) {
    if (error.capture) error.backup=await deviceArchive(error.capture);
    throw error;
  }
  const bytes = await deviceArchive(capture);
  // Always allow saving a complete, verified capture, even for a damaged image.
  let info;
  try { info = layout(capture.bytes).info; }
  catch (error) { info = error.message+" For diagnosis only."; }
  return {bytes, info, hash:capture.sha256};
}
