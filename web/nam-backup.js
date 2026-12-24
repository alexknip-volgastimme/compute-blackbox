// SPDX-License-Identifier: GPL-3.0-only
import {parseBackup} from "./storage.js?v=memory-077";
import {namTemplate,upgradeNamBank,crc32} from "./nam.js?v=editor-081";
import {sha256hex} from "./pxpkg.js";

const view=b=>new DataView(b.buffer,b.byteOffset,b.byteLength);
const checksum=b=>view(b).getUint32(b.length-4,true);

// Always produce a separate file. A device update cannot atomically commit
// several LLFX images and the shared Micro Presets object.
export async function upgradeNamBackup(file) {
  const archive=await parseBackup(file);
  const {content}=JSON.parse(await file.text());
  const template=await namTemplate(), changes=new Map();
  async function replace(i,bytes) {
    let binary="";
    for (const byte of bytes) binary+=String.fromCharCode(byte);
    Object.assign(content.files[i],{data:btoa(binary),sha256:await sha256hex(bytes)});
  }
  for (const [i,f] of archive.files.entries()) {
    if (f.kind!=="fx") continue;
    const next=await upgradeNamBank(f.bytes,template);
    if (!next) continue;
    changes.set(f.id,{before:checksum(f.bytes),after:checksum(next)});
    await replace(i,next);
    content.files[i].version=view(next).getUint32(16,true);
  }
  if (!changes.size) throw Error("No NAM DUAL v1–v4 banks in this backup.");
  const i=archive.files.findIndex(f=>f.kind==="micro");
  if (i>=0) {
    // parseBackup already checked MPU1/MPU2 sizes and record widths.
    const bytes=archive.files[i].bytes, v=view(bytes);
    if (checksum(bytes)!==crc32(bytes.subarray(0,-4))) throw Error("Micro Preset CRC mismatch.");
    for (let p=8;p<bytes.length-4;p+=bytes[p+15] ? 64 : 56) {
      const match=changes.get(v.getUint32(p,true));
      if (match && bytes[p+13]===2 && v.getUint32(p+8,true)===match.before)
        v.setUint32(p+8,match.after,true);
    }
    v.setUint32(bytes.length-4,crc32(bytes.subarray(0,-4)),true);
    await replace(i,bytes);
  }
  const sha256=await sha256hex(new TextEncoder().encode(JSON.stringify(content)));
  const copy=new Blob([JSON.stringify({content,sha256})],{type:"application/json"});
  await parseBackup(copy);
  return {copy,count:changes.size};
}
