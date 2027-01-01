// SPDX-License-Identifier: GPL-3.0-only
// Compile experimental preset JSON against exact published LLFX descriptors.
import {validateRoute} from "./split-merge.js?v=editor-081";
import {moduleCatalog,downloadModule,checkModule} from "./module-library.js?v=ui-081";
export const devPresetURL="https://raw.githubusercontent.com/alexknip-volgastimme/compute-blackbox/dev-preset/dev-preset.json";
const fail=message=>{throw Error("Dev preset: "+message);};
const integer=(v,min,max)=>Number.isInteger(v)&&v>=min&&v<=max;
const object=v=>v!==null&&typeof v==="object"&&!Array.isArray(v);
function keys(obj,allowed) {
  if(!object(obj)||Object.keys(obj).some(k=>!allowed.includes(k))) fail("Invalid or unknown field");
}
function bits(bytes,offset,width,value) {
  if(!integer(width,1,16)||!integer(offset,0,bytes.length*8-width)||!integer(value,0,2**width-1))
    fail("Invalid snapshot field");
  for(let i=0;i<width;i++) if(value&(1<<i)) bytes[(offset+i)>>3]|=1<<((offset+i)&7);
}
export function llpCRC(bytes) {
  let crc=0;
  for(const b of bytes.subarray(4,bytes.length-4)) {
    crc^=b<<8;
    for(let i=0;i<8;i++) crc=((crc<<1)^((crc&0x8000)?0x1021:0))&65535;
  }
  return crc;
}
function validateSpec(spec) {
  keys(spec,["format","name","chain","scene","bpm","dma","limit","parallel","gate"]);
  if(spec.format!==1||typeof spec.name!=="string"||!/^[ -~]{1,16}$/.test(spec.name)||
     !Array.isArray(spec.chain)||spec.chain.length>16) fail("Invalid name, format or chain");
  if(!["A","B","C","D"].includes(spec.scene??"A")||!integer(spec.bpm??120,30,250)||
     !["MINIMAL",8,16,32,64,128].includes(spec.dma??"MINIMAL")||
     !integer(spec.limit??80,50,90)) fail("Invalid preset settings");
  if(Array.isArray(spec.parallel)) {
    if(spec.parallel.length!==4 || spec.parallel[2]>spec.chain.length) fail("Invalid Split/Merge route");
    validateRoute(...spec.parallel);
  } else if(typeof (spec.parallel??false)!=="boolean" || (spec.parallel&&spec.chain.length>2))
    fail("Invalid preset settings");
  if(spec.gate!==undefined) {
    keys(spec.gate,["enabled","threshold","attack","release"]);
    if(typeof (spec.gate.enabled??false)!=="boolean"||!integer(spec.gate.threshold??0,0,73)||
       !integer(spec.gate.attack??0,0,7)||!integer(spec.gate.release??0,0,7)) fail("Invalid gate");
  }
  for(const entry of spec.chain) {
    keys(entry,["id","version","values","scenes"]);
    if(!integer(entry.id,1,0xffffffff)||!integer(entry.version,1,0xffffffff)||
       !object(entry.values??{})||typeof (entry.scenes??"ABCD")!=="string"||
       !/^A?B?C?D?$/.test(entry.scenes??"ABCD")) fail("Invalid effect entry");
    for(const [key,value] of Object.entries(entry.values??{}))
      if(!/^(0|[1-9][0-9]*)$/.test(key)||!integer(Number(key),0,254)||!integer(value,0,65535))
        fail("Invalid raw parameter value");
  }
}
function snapshot(entry,image) {
  const {id,version}=checkModule(image);
  if(id!==entry.id||version!==entry.version) fail("LLFX identity/version mismatch");
  const v=new DataView(image.buffer,image.byteOffset,image.byteLength);
  const count=image[32], packed=image[6]>=4, wide=!!(image[4]&64), sequence=[4,6].includes(image[33]);
  const start=packed?68:64, stride=packed?24:16, labelEnd=packed?start+stride*count+v.getUint32(64,true):0;
  const meta=(image[4]&128)?labelEnd-v.getUint16(labelEnd-2,true):0;
  const stable=!!(meta&&count&&image[meta+11]);
  const schema=stable&&wide?image[meta+10+14*count]:0;
  const data=new Uint8Array(64), d=new DataView(data.buffer);
  const overrides=entry.values??{};
  for(const key of Object.keys(overrides)) if(Number(key)>=count) fail("Unknown control "+key);
  for(let i=0;i<count;i++) {
    const off=start+stride*i, valueOffset=off+(packed||image[6]===1?12:8);
    const [min,max,initial,step]=image[6]===1?Array.from(image.subarray(valueOffset,valueOffset+4)):
      [v.getUint16(valueOffset,true),v.getUint16(valueOffset+2,true),v.getUint16(valueOffset+4,true),image[valueOffset+6]];
    const value=overrides[i]??initial;
    if(!integer(value,min,max)||(value-min)%step) fail("Control "+i+" outside LLFX range");
    if(stable) {
      const field=meta+10+14*i;
      bits(data,image[field]|((image[field+1]&224)<<3),image[field+1]&31,value+Number(!schema));
    } else if(packed) bits(data,image[off+20]|((image[off+21]&224)<<3),image[off+21]&31,value);
    else d.setUint16(2*i,value,true);
  }
  const tag=stable?(schema?"Y":sequence?"Q":"S"):packed?(image[4]&32?"Z":wide?"X":sequence?"W":image[33]===3?"N":"P"):"";
  const used=image[4]&32?64:wide?32:sequence?24:16;
  if(data.subarray(used).some(Boolean)) fail("Snapshot overflow");
  return {data,count:schema||count,tag,used};
}
export function compileDevPreset(spec,images) {
  validateSpec(spec);
  const large=spec.gate?.threshold>25 || spec.gate?.attack>4 || spec.gate?.release>4 || spec.chain.some(e=>images.get(e.id)?.[4]&32);
  const bytes=new Uint8Array(large?1260:712), v=new DataView(bytes.buffer);
  bytes.set([76,76,80,large?54:52]); v.setUint32(4,bytes.length,true);
  const masks=[0,0,0,0];
  for(let i=0;i<16;i++) bytes[40+24*i+21]=spec.name.charCodeAt(i)||0;
  for(const [i,entry] of spec.chain.entries()) {
    const image=images.get(entry.id);
    if(!image) fail("Missing LLFX descriptor: "+entry.id);
    const {data,count,tag,used}=snapshot(entry,image);
    const at=40+24*i;
    v.setUint32(at,entry.id,true);
    bytes.set(data.subarray(0,16),at+4);
    bytes[at+20]=count;
    if(tag) {bytes[at+22]=tag.charCodeAt(0);bytes[at+23]=52;}
    bytes.set(data.subarray(16,used),452+(large?48:16)*i);
    for(let s=0;s<4;s++) if((entry.scenes??"ABCD").includes("ABCD"[s])) masks[s]|=1<<i;
  }
  masks.forEach((mask,i)=>v.setUint16(424+2*i,mask,true));
  const gate=spec.gate??{};
  bytes.set(["ABCD".indexOf(spec.scene??"A"),Number(!!spec.parallel),
    ["MINIMAL",8,16,32,64,128].indexOf(spec.dma??"MINIMAL"),spec.limit??80,
    Number(gate.enabled??false),gate.threshold??0,gate.attack??0,gate.release??0,
    128,16,0,spec.bpm??120],432);
  if(Array.isArray(spec.parallel)) {
    const [pre,mid,end,balance]=spec.parallel;
    bytes[433]|=(balance+1)<<1;
    bytes[434]|=pre<<3;
    bytes[438]|=mid<<3;
    bytes[439]|=end<<3;
  }
  [0x47ff,0xfb20,0x8fe0,0xc31f].forEach((color,i)=>v.setUint16(444+2*i,color,true));
  v.setUint32(bytes.length-4,llpCRC(bytes),true);
  return bytes;
}
export async function fetchDevPreset(installed) {
  if (globalThis.navigator?.onLine===false) throw Error("Dev Preset requires an internet connection.");
  const url=new URL(devPresetURL);
  url.searchParams.set("refresh",crypto.randomUUID());
  const response=await fetch(url,{cache:"no-store"});
  if(!response.ok) fail("GitHub file unavailable");
  const spec=await response.json();
  validateSpec(spec);
  const catalog=await moduleCatalog(), images=new Map();
  const unique=new Map();
  for(const entry of spec.chain) {
    if(unique.has(entry.id)&&unique.get(entry.id)!==entry.version) fail("Conflicting LLFX versions");
    unique.set(entry.id,entry.version);
  }
  await Promise.all([...unique].map(async ([id,version])=>{
    const row=catalog.find(x=>x.id===id&&x.version===version);
    const local=installed.find(x=>x.id===id);
    if(!row) fail("LLFX version not in current catalog: "+id+" v"+version);
    if(!local||local.version!==version||local.damaged||local.incompatible)
      fail("Install/update "+row.name+" v"+version+" first");
    images.set(id,await downloadModule(row));
  }));
  return {name:spec.name,file:compileDevPreset(spec,images)};
}
