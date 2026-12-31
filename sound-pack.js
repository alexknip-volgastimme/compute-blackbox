// SPDX-License-Identifier: GPL-3.0-only
// v1 uses canonical ZIP STORE. No paths come from user-entered names,
// no decompression, descriptors, ZIP64, extra fields or ambiguous directory.
import {crc32} from "./stock-assets.js?v=native-5";
import {sha256hex} from "./pxpkg.js";
import {checkModule} from "./module-library.js?v=ui-081";
import {checkImpulse,resourceReader} from "./llfx.js?v=editor-081";
import {parseLLB} from "./preset-banks.js";
import {validMicroBank} from "./lib6.js";
import {sectorBytes,planPacked,freePages} from "./lib5-space.js";
import {planPacking} from "./packing.js";

const encode=s=>new TextEncoder().encode(s);
const decode=b=>new TextDecoder("utf-8",{fatal:true}).decode(b);
const json=x=>encode(JSON.stringify(x));
const word=n=>[n&255,n>>>8&255];
const long=n=>[...word(n),...word(n>>>16)];
const limit=2*1024*1024;
const check=(ok,message="Invalid or damaged COMPUTE pack.")=>{if(!ok)throw Error(message);};
export const key=e=>(e.kind==="nam"?"llfx":e.kind)+"/"+(e.kind==="bank"?e.name.toUpperCase():e.id);
export const portable=e=>["llfx","nam","ir","micro","bank"].includes(e.kind);
const path=(kind,i)=>({llfx:"effects/"+i+".llfx",ir:"ir/"+i+".lir",micro:"micro/"+i+".mpu",bank:"banks/"+i+".llb"})[kind];

export function zipFiles(files) {
  const local=[],central=[];
  let offset=0,size=0;
  for(const [name,data] of files) {
    const n=encode(name);
    const fields=[...word(20),0,0,0,0,0,0,33,0,...long(crc32(data)),...long(data.length),...long(data.length),...word(n.length),0,0];
    const head=Uint8Array.of(...long(0x04034b50),...fields,...n);
    const dir=Uint8Array.of(...long(0x02014b50),20,0,...fields,0,0,0,0,0,0,0,0,0,0,...long(offset),...n);
    local.push(head,data);
    central.push(dir);
    offset+=head.length+data.length;
    size+=dir.length;
  }
  const end=Uint8Array.of(...long(0x06054b50),0,0,0,0,...word(files.size),...word(files.size),...long(size),...long(offset),0,0);
  check(offset+size+22<=limit);
  return new Blob([...local,...central,end],{type:"application/zip"});
}
async function unzip(bytes) {
  const v=new DataView(bytes.buffer,bytes.byteOffset,bytes.length);
  const files=new Map();
  let at=0;
  check(bytes.length<=limit);
  while(at+30<=bytes.length && v.getUint32(at,true)===0x04034b50) {
    const length=v.getUint32(at+18,true), n=v.getUint16(at+26,true);
    check(files.size<153 && n<=64 && length<=73728 && at+30+n+length<=bytes.length);
    check(!v.getUint16(at+8,true) && length===v.getUint32(at+22,true) && !v.getUint16(at+28,true));
    const name=decode(bytes.subarray(at+30,at+30+n));
    check(!files.has(name) && /^(manifest\.json|(?:effects|banks|ir|micro)\/\d+\.(?:llfx|llb|lir|mpu))$/.test(name));
    at+=30+n;
    files.set(name,bytes.subarray(at,at+length));
    at+=length;
  }
  // Also checks every local CRC, central offset, flag, length and end marker.
  const canonical=new Uint8Array(await zipFiles(files).arrayBuffer());
  check(bytes.length===canonical.length && bytes.every((b,i)=>canonical[i]===b));
  return files;
}

export async function inspect(kind,bytes,archive=false) {
  check(bytes.length<=73728);
  if(kind==="bank") {
    const bank=await parseLLB(JSON.parse(decode(bytes)));
    return {...bank,kind,bytes,version:bank.positions.some(p=>p?.length===1248)?2:1};
  }
  if(kind==="llfx" || kind==="nam") {
    const {id,version}=archive ? checkModule(bytes,...Array(26).fill(true)) : checkModule(bytes);
    return {kind:"llfx",bytes,id,version,name:decode(bytes.subarray(40,60)).split("\0")[0]};
  }
  if(kind==="ir") {
    const id=checkImpulse(bytes);
    check(id<32 && bytes.length<=33112,"Unsupported CAB IR slot or size.");
    return {kind,bytes,id,version:1,name:"IR "+id};
  }
  const version=bytes[3]-48;
  check(kind==="micro" && validMicroBank(bytes,version),"Invalid Micro Preset bank.");
  return {kind,bytes,id:1,version,name:"Micro Presets"};
}

export async function readObject(link,e,progress=()=>{}) {
  check(portable(e) && e.kind!=="bank" && e.size>0 && e.size<=65534);
  const read=resourceReader(link,e), bytes=new Uint8Array(e.size);
  for(let offset=0;offset<bytes.length;offset+=128) {
    const part=await read(offset);
    check(part[0]+256*part[1]===bytes.length && part.length===2+Math.min(128,bytes.length-offset),"Incomplete read of "+e.name);
    bytes.set(part.subarray(2),offset);
    if(!(offset%4096)) progress(offset,bytes.length);
  }
  const result=await inspect(e.kind,bytes,true);
  check(key(e)===key(result) && (e.kind==="micro" || result.version===e.version),"Directory changed. Retry.");
  return result;
}

export function unique(items) {
  const keys=new Set(items.map(key));
  check(keys.size===items.length && items.length<=152 && items.filter(e=>e.kind==="bank").length<=8,
    "Duplicate object, conflicting bank name or too many items.");
  return items;
}
export async function makePack(items,missing=[]) {
  const files=new Map(), entries=[];
  for(const e of unique(items)) {
    const file=path(e.kind,entries.length);
    files.set(file,e.bytes);
    entries.push({file,kind:e.kind,id:e.id,name:e.name,version:e.version,size:e.bytes.length,sha256:await sha256hex(e.bytes)});
  }
  files.set("manifest.json",json({format:"COMPUTE",version:1,layout:"LIB6",abi:"1.6",missing,entries}));
  return zipFiles(files);
}
export async function parsePack(bytes) {
  const files=await unzip(bytes);
  const doc=JSON.parse(decode(files.get("manifest.json")));
  check(doc.format==="COMPUTE" && doc.version===1 && doc.layout==="LIB6" && doc.abi==="1.6" &&
    Array.isArray(doc.entries) && doc.entries.length===files.size-1 && doc.entries.length>0);
  const items=[];
  for(const e of doc.entries) {
    const data=files.get(e.file);
    check(data && e.file===path(e.kind,items.length) && data.length===e.size && await sha256hex(data)===e.sha256);
    const item=await inspect(e.kind,data);
    check(e.name===item.name && e.id===item.id && e.version===item.version && e.kind===item.kind);
    items.push(item);
  }
  return unique(items);
}
export async function localItems(files) {
  check(files.length && files.length<=152 && files.reduce((s,f)=>s+f.size,0)<=limit,"Selection exceeds 2 MiB.");
  const items=[];
  for(const file of files) {
    const ext=file.name.split(".").pop().toLowerCase();
    check(["compute-pack","llb","llfx","llir","lir","mpu"].includes(ext),"Choose LLFX, LIR, MPU, LLB or COMPUTE pack files.");
    const bytes=new Uint8Array(await file.arrayBuffer());
    if(ext==="compute-pack") items.push(...await parsePack(bytes));
    else items.push(await inspect(({llb:"bank",llir:"ir",lir:"ir",mpu:"micro"})[ext]||"llfx",bytes));
  }
  return unique(items);
}

// Peak free-page requirement includes staging before releasing the old file,
// shared tails, the permanent bank spare and three LLP6 rows per bank page.
export function plan(usage,banks,items) {
  const records=items.filter(e=>e.kind==="bank");
  check(records.length<=banks.filter(b=>!b.uid).length,"No free bank slot. Keep DEFAULT and free a user bank slot first.");
  const resources=items.filter(e=>e.kind!=="bank");
  const order=planPacking(resources.map(e=>e.bytes.length)).map(i=>resources[i]);
  let entries=usage.entries.filter(e=>e.kind!=="bank" && e.kind!=="banks");
  const capacity=-freePages(entries,0);
  let peak=0;
  for(const e of order) {
    const old=entries.find(x=>key(x)===key(e));
    const delta=-freePages(entries,capacity);
    peak=Math.max(peak,delta+Math.ceil(e.bytes.length/sectorBytes));
    // Simulate with headroom so the deficit remains measurable even when full.
    entries=planPacked(entries,4096,e.bytes.length,old,0,144);
    check(entries,"LIB6 allows 144 installed objects.");
    Object.assign(entries.at(-1),{id:e.id,kind:e.kind});
  }
  const pages=records.reduce((n,b)=>n+Math.ceil(b.positions.filter(Boolean).length/3),0);
  const required=Math.max(peak,pages-freePages(entries,capacity))*sectorBytes;
  return {required,available:usage.free,order:[...order,...records]};
}
