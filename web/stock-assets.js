// SPDX-License-Identifier: GPL-3.0-only
// Only the two verified M-EFCS assets enter the plan. No archive paths are extracted.
import {sha256hex} from "./pxpkg.js";

export const editorURL = "https://yms-file-store.oss-cn-hongkong.aliyuncs.com/software/pc/M-EFCS.zip?x-oss-traffic-limit=5192000";
const assets = [
  ["blackbox_am4_ampCab.bin", 0x3c000, "7e77ce724e53b8880415b5f3c40e60b5760a49ea110012931beeab6b93e7ec0d"],
  ["blackbox_am4_preset.bin", 7370, "a76c5a3b710b38ee0d3859977987ebb29d50dee3e10527ef73c09accc9194467"]
];
const maxZip = 256 << 20;
const dataView = b => new DataView(b.buffer,b.byteOffset,b.length);
const u16 = (b,p) => dataView(b).getUint16(p,true);
const u32 = (b,p) => dataView(b).getUint32(p,true);
const nameAt = (b,p,n) => new TextDecoder().decode(b.subarray(p,p+n));
function check(ok) {
  if (!ok) throw Error("Damaged or unsupported M-EFCS ZIP. Choose the original archive or both AM4 files.");
}

async function bounded(stream, limit, exact) {
  const reader = stream.getReader(), chunks = [];
  let size = 0;
  try {
    for (;;) {
      const {value,done} = await reader.read();
      if (done) break;
      size += value.length;
      check(size <= limit);
      chunks.push(value);
    }
    check(!exact || size === limit);
    return new Blob(chunks);
  } finally { await reader.cancel(); }
}

export async function fetchEditor(signal) {
  const response = await fetch(editorURL,{credentials:"omit",referrerPolicy:"no-referrer",
    signal:signal ? AbortSignal.any([signal,AbortSignal.timeout(30000)]) : AbortSignal.timeout(30000)});
  check(response.ok && Number(response.headers.get("content-length")) <= maxZip);
  return bounded(response.body,maxZip,false);
}

async function range(blob,start,length) {
  check(start >= 0 && length >= 0 && start+length <= blob.size);
  return new Uint8Array(await blob.slice(start,start+length).arrayBuffer());
}

export function crc32(bytes) {
  let c = -1;
  for (const byte of bytes) {
    c ^= byte;
    for (let i=0;i<8;i++) c = (c>>>1) ^ ((c&1) ? 0xedb88320 : 0);
  }
  return ~c >>> 0;
}

async function directory(zip) {
  check(zip.size <= maxZip && zip.size >= 22);
  const tail = await range(zip,Math.max(0,zip.size-65557),Math.min(65557,zip.size));
  let p = tail.length-22;
  while (p>=0 && (u32(tail,p)!==0x06054b50 || p+22+u16(tail,p+20)!==tail.length)) p--;
  check(p>=0 && !u32(tail,p+4) && u16(tail,p+8)===u16(tail,p+10));
  const size=u32(tail,p+12), start=u32(tail,p+16), count=u16(tail,p+10);
  check(size <= 8<<20 && start+size===zip.size-tail.length+p && count<65535);
  const d=await range(zip,start,size), entries=[];
  let i=0;
  for (let j=0;j<count;j++) {
    check(i+46<=size && u32(d,i)===0x02014b50);
    const n=u16(d,i+28), next=i+46+n+u16(d,i+30)+u16(d,i+32);
    check(next<=size);
    const path=nameAt(d,i+46,n);
    entries.push({name:path.split(/[\\/]/).pop(),path,method:u16(d,i+10),flags:u16(d,i+8),
      crc:u32(d,i+16),packed:u32(d,i+20),size:u32(d,i+24),offset:u32(d,i+42),start});
    i=next;
  }
  check(i===size);
  return entries;
}

async function extract(zip,e) {
  check(!(e.flags&1) && [0,8].includes(e.method) && e.packed<=e.size+4096);
  const h=await range(zip,e.offset,30), n=u16(h,26);
  const pos=e.offset+30+n+u16(h,28);
  check(u32(h,0)===0x04034b50 && u16(h,6)===e.flags && u16(h,8)===e.method &&
    pos+e.packed<=e.start && nameAt(await range(zip,e.offset+30,n),0,n)===e.path);
  let stream=zip.slice(pos,pos+e.packed).stream();
  if (e.method===8) stream=stream.pipeThrough(new DecompressionStream("deflate-raw"));
  const bytes=new Uint8Array(await (await bounded(stream,e.size,true)).arrayBuffer());
  check(crc32(bytes)===e.crc);
  return bytes;
}

export async function factoryBank(files) {
  const zip=files.length===1 ? files[0] : null;
  const entries=zip ? await directory(zip) : Array.from(files);
  const bank=new Uint8Array(0x3c000+7370);
  for (const [name,size,hash] of assets) {
    const matches=entries.filter(e=>e.name===name);
    if (matches.length!==1 || matches[0].size!==size) throw Error("Expected one original "+name+" in M-EFCS.");
    const bytes=zip ? await extract(zip,matches[0]) : new Uint8Array(await matches[0].arrayBuffer());
    if (await sha256hex(bytes)!==hash) throw Error("Unknown AM4 version or damaged "+name+".");
    bank.set(bytes,name===assets[0][0] ? 0 : 0x3c000);
  }
  return bank;
}
