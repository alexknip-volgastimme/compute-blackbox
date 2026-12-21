// SPDX-License-Identifier: GPL-3.0-only
// A2-Lite shape and row layout adapted from OpenPocket (see NOTICE.md).
import {checkModule} from "./module-library.js?v=midi-list-072";
import {sha256hex} from "./pxpkg.js";

const GROUP=[1,3,7,17,41,101,239];
const D=[...GROUP,...GROUP,1,13,...GROUP];
const K=D.map((_,i)=>i===14 || i===15 ? 15 : 6);
const FILM=["conv_pre","conv_post","input_mixin_pre","input_mixin_post","activation_pre",
  "activation_post","layer1x1_post","head1x1_post"];
const WORDS=1871, STRIDE=1872*4;
const FACTORY_HASH="9c2dcd0b6d65d8144c82d77e3d4188cbbfbf9a9253fb3cd5b9fea7f8fd83663a";
const shapeError=()=>new Error("This capture requires a mono NAM A2-Lite submodel at 48 kHz.");
const equal=(a,b)=>Array.isArray(a) && a.length===b.length && b.every((v,i)=>a[i]===v);
const everyLayer=(value,test)=>Array.isArray(value) ? value.length===23 && value.every(test) : test(value);

function isLite(m) {
  const c=m?.config, l=c?.layers?.[0];
  return m?.architecture==="WaveNet" && c?.layers?.length===1 && l &&
    (c.in_channels??1)===1 && c.head==null && c.condition_dsp==null &&
    l.channels===3 && (l.bottleneck??3)===3 && l.input_size===1 && l.condition_size===1 &&
    equal(l.dilations,D) && equal(l.kernel_sizes,K) && l.head?.kernel_size===16 &&
    l.head.out_channels===1 && l.head.bias===true && (l.groups_input??1)===1 &&
    (l.groups_input_mixin??1)===1 && (l.layer1x1?.active??true)===true &&
    (l.layer1x1?.groups??1)===1 && !l.head1x1?.active && !l.gated && l.slimmable==null &&
    everyLayer(l.gating_mode??"none",g=>g==="none") &&
    everyLayer(l.activation,a=>a==="LeakyReLU" || (a?.type==="LeakyReLU" &&
      Math.fround(a.negative_slope??0.01)===Math.fround(0.01))) &&
    FILM.every(key=>{const f=l[key+"_film"]; return f==null || f===false || f.active===false;});
}

export function crc32(bytes,skipChecksum=false) {
  let crc=-1;
  for (let i=0;i<bytes.length;i++) {
    if (skipChecksum && i>=24 && i<28) continue;
    crc^=bytes[i];
    for (let bit=0;bit<8;bit++) crc=(crc>>>1)^((crc&1) ? 0xedb88320 : 0);
  }
  return ~crc>>>0;
}

// NAMB v1, as serialized by TONE3000 nam2namb. Walk the variable-length
// activation records as well as the layer geometry before accepting the weights.
function binaryWeights(bytes) {
  const v=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  const u16=i=>v.getUint16(i,true), u32=i=>v.getUint32(i,true);
  if (bytes.length<84 || u32(0)!==0x4e414d42 || u16(4)!==1 ||
      u32(8)!==bytes.length || u32(16)!==WORDS || v.getFloat64(36,true)!==48000 ||
      u32(12)%4 || u32(12)+4*WORDS!==bytes.length || u32(20)+80>u32(12) ||
      u32(20)!==4+u16(82) || bytes[80]!==3) throw shapeError();
  if (crc32(bytes,true)!==u32(24)) throw new Error("NAMB checksum mismatch.");
  let p=84;
  function expect(actual,wanted) {if (actual!==wanted) throw shapeError();}
  const byte=()=>v.getUint8(p++);
  function word() {p+=2; return u16(p-2);}
  for (const n of [1,0,1,0]) expect(byte(),n);
  for (const n of [1,1,1,3,3,16]) expect(word(),n);
  expect(byte(),1); expect(byte(),23);
  expect(word(),1); expect(word(),1);
  expect(byte(),1); expect(word(),1); p++;
  expect(byte(),0); p+=5; // disabled head 1x1
  for (let i=0;i<8;i++) {expect(byte()&1,0); p+=3;}
  for (const d of D) {expect(u32(p),d); p+=4;}
  for (const k of K) expect(word(),k);
  for (let i=0;i<23;i++) {
    expect(byte(),4);
    const params=byte();
    if (params===1) {expect(v.getFloat32(p,true),Math.fround(.01)); p+=4;}
    else expect(params,0); // NAMCore's default LeakyReLU slope is 0.01
  }
  for (let i=0;i<23;i++) expect(byte(),0);
  for (let i=0;i<23;i++) {byte(); expect(byte(),0);}
  expect(p,80+u32(20));
  return Array.from({length:WORDS},(_,i)=>v.getFloat32(u32(12)+4*i,true));
}

export function readCapture(bytes,fileName) {
  let weights, name=fileName.replace(/\.namb?$/i,"");
  if (/\.namb$/i.test(fileName)) weights=binaryWeights(bytes);
  else {
    const j=JSON.parse(new TextDecoder().decode(bytes));
    const models=j?.architecture==="SlimmableContainer" ? j.config?.submodels?.map(s=>s.model) : [j];
    const m=models?.find(m=>isLite(m) && (m.sample_rate??j.sample_rate)===48000);
    if (!m) throw shapeError();
    weights=m.weights;
    name=m.metadata?.name || j.metadata?.name || name;
  }
  if (!Array.isArray(weights) || weights.length!==WORDS || !weights.every(Number.isFinite))
    throw new Error("Expected 1871 finite A2-Lite weights.");
  return {name:String(name).replace(/[^ -~]/g," ").trim().slice(0,11)||"Model",weights};
}

// OpenPocket's rdm rows start with input mix and bias, then [tap][in].
// post5 takes its residual matrix by input channel and its three biases in Q20.
function packWeights(weights,v,offset) {
  let i=0, p=offset;
  function put(x,bits=24) {
    const q=Math.round(Math.fround(x)*2**bits);
    if (q< -2147483648 || q>2147483647 || !Number.isFinite(q))
      throw new Error("Coefficient outside the fixed-point range.");
    v.setInt32(p,q,true); p+=4;
  }
  for (let c=0;c<3;c++) put(weights[i++]);
  for (const k of K) {
    const conv=i, bias=i+9*k, mix=bias+3, residual=mix+3;
    for (let o=0;o<3;o++) {
      put(weights[mix+o]); put(weights[bias+o]);
      for (let t=0;t<k;t++) for (let c=0;c<3;c++) put(weights[conv+(3*o+c)*k+t]);
    }
    for (let c=0;c<3;c++) for (let o=0;o<3;o++) put(weights[residual+3*o+c]);
    i=residual+9;
    for (let o=0;o<3;o++) put(weights[i++],20);
  }
  put(0); put(weights[i+48]);
  for (let t=0;t<16;t++) for (let c=0;c<3;c++) put(weights[i+16*c+t]);
  const scale=Math.fround(weights[i+49]);
  if (!Number.isFinite(scale)) throw new Error("Invalid output scale.");
  v.setFloat32(p,scale,true);
}

export function packNamBank(template,models,{factory=false}={}) {
  return assembleBank(template,models,factory);
}

function assembleBank(template,models,factory,packed) {
  checkModule(template);
  const header=new DataView(template.buffer,template.byteOffset,template.byteLength);
  // The factory compiler supplies bare code. The downloadable factory LLFX
  // has one packed capture and its geometry before that same code.
  const codeBytes=header.getUint16(28,true)-(factory ? 0 : STRIDE+32);
  const code=template.subarray(-4-codeBytes,-4);
  const entry=header.getUint16(30,true)-(factory ? 0 : STRIDE+32);
  const labelStart=68+template[32]*24, count=models.length;
  // LMD1 follows the original Model label. Keep the executable aligned
  // and exclude the UI from the bank identity used by existing presets.
  const meta=template.subarray(labelStart+12,labelStart+header.getUint32(64,true));
  const labels=12*count+meta.length;
  const payload=Math.ceil((labelStart+labels)/16)*16;
  const prefix=STRIDE*count+32;
  const size=payload+prefix+code.length+4;
  if (!count || size>65534) throw new Error("Select between one and seven A2-Lite models.");
  const out=new Uint8Array(size), v=new DataView(out.buffer);
  out.set(template.subarray(0,labelStart));
  v.setUint32(8,size,true);
  v.setUint16(28,prefix+code.length,true);
  v.setUint16(30,prefix+entry,true);
  v.setUint32(64,labels,true);
  out.set(meta,labelStart+12*count);
  for (let field=1;field<template[32];++field) {
    const at=68+24*field+22, offset=v.getUint16(at,true);
    if (offset>12) v.setUint16(at,offset+12*(count-1),true);
  }
  v.setUint16(68+14,count-1,true);
  models.forEach(({name,weights},i)=>{
    out.set(new TextEncoder().encode(name),labelStart+12*i);
    if (!packed) packWeights(weights,v,payload+STRIDE*(count-1-i));
  });
  if (packed) out.set(packed,payload);
  out.set([...D,1,count],payload+STRIDE*count);
  out.set(code,payload+prefix);
  if (!factory) {
    // Stable per ordered bank. Installing another capture leaves saved presets
    // attached to the bank and model indices they were created with.
    const identity=new Uint8Array(Math.ceil((140+12*count)/16)*16-140+prefix);
    identity.set(out.subarray(labelStart,labelStart+12*count));
    identity.set(out.subarray(payload,payload+prefix),identity.length-prefix);
    v.setUint32(12,(crc32(identity) & 0x0fffffff) | 0x30000000,true);
    out.fill(0,40,60);
    out.set(new TextEncoder().encode("NAM "+models[0].name+"\0AMP"),40);
  }
  v.setUint32(size-4,crc32(out.subarray(0,-4)),true);
  return out;
}

export async function localModule(files) {
  if (files.length===1 && /\.llfx$/i.test(files[0].name)) {
    if (files[0].size>65534) throw new Error("LLFX file exceeds 65534 bytes.");
    return new Uint8Array(await files[0].arrayBuffer());
  }
  if (!files.length || files.length>7 || !files.every(f=>/\.namb?$/i.test(f.name)))
    throw new Error("Select one LLFX file or up to seven NAM captures.");
  const template=await namTemplate();
  const models=[];
  for (const file of files) models.push(readCapture(new Uint8Array(await file.arrayBuffer()),file.name));
  return packNamBank(template,models);
}

export async function namTemplate() {
  const response=await fetch(new URL("./modules/pedal-effects-v1/NAM-DUAL.llfx",import.meta.url),{cache:"no-store"});
  if (!response.ok) throw new Error("Could not load the NAM A2-Lite engine.");
  const template=new Uint8Array(await response.arrayBuffer());
  if (await sha256hex(template)!==FACTORY_HASH) throw new Error("NAM engine checksum mismatch.");
  return template;
}

// Accept released engines and preserve their quantized weights verbatim.
const DUAL_ID=0x4e414d44;
const OLD_DSP="eb3b8d64164d3f80ec69f35470baacb1fc5035740c841c3153a4c4d98a240d6f";
const V3_DSP="5b2c5d159bfcc0b73ccb80d4f2bcbe51ae127e266f8f0f97e442f383415f99c8";
const V4_DSP="bdfabe860c600482737f49479d64bb1140945be0ff96b67cb21b1af58a0bd33f";
const OLD_FACTORY=["","1cb6ec4ad859129d715d4ff9ac718d64ac53c851c3a5650fe29a650fdf58dc01",
  "9339e2aa7544251787615cb1101b727a7302acbabacfbce7060d490b6a950fd8",
  "5e42cbbca880171369bac373e89979162809aaf66ac16d879e3341d1515c6f29",
  "09e10a2eef1c64a9f68b159baec0a537c94278b4d99cb8c9490d44bd0b146c09"];

export async function upgradeNamBank(old,template) {
  const {id,version}=checkModule(old);
  const eq=version===4;
  if (old[33]!==(eq ? 7 : 5) || ![1,2,3,4].includes(version) || (id!==DUAL_ID && id>>>28!==3)) return null;
  const fail=()=>{throw Error("Unrecognized NAM DUAL bank. Original backup unchanged.");};
  if (id===DUAL_ID) {
    if (await sha256hex(old)!==OLD_FACTORY[version]) fail();
    return template;
  }
  const v=new DataView(old.buffer,old.byteOffset,old.byteLength);
  const count=v.getUint16(82,true)+1, labelStart=68+24*old[32], code=v.getUint16(28,true);
  // Only accept the exact published engine for this layout.
  const [state,size,entry,meta,dsp]=eq ? [84708,10304,8676,1032,V4_DSP] :
    version===3 ? [84556,9190,7764,84,V3_DSP] : [89452,9318,7972,version===1 ? 0 : 84,OLD_DSP];
  const start=old.length-code-4, end=start+STRIDE*count;
  if (count>7 || old[4]!==(version===1 ? 1 : 129) || old[32]!==(eq ? 6 : 3) || old[34]!==1 ||
      v.getUint16(26,true)+65536*v.getUint16(38,true)!==state ||
      ![5,6,7,20,21,22,23,24,25,35,36,37].every(i=>old[i]===template[i]) ||
      code!==STRIDE*count+32+size ||
      v.getUint16(30,true)!==STRIDE*count+32+entry ||
      v.getUint32(64,true)!==12*count+meta ||
      ![...D,1,count,0,0,0,0,0,0,0].every((x,i)=>old[end+i]===x) ||
      await sha256hex(old.subarray(end+32,-4))!==dsp) fail();
  const names=Array.from({length:count},(_,i)=>{
    const at=labelStart+i*12;
    const name=new TextDecoder().decode(old.subarray(at,at+12)).split("\0")[0];
    if (!/^[ -~]{1,11}$/.test(name) || !Number.isFinite(v.getFloat32(start+(i+1)*STRIDE-4,true))) fail();
    return {name};
  });
  const result=assembleBank(template,names,false,old.subarray(start,end));
  // Stable ID covers the ordered labels, zero padding, geometry and weights.
  // Also compare all controls and all bytes of the names, including padding.
  const namesStart=68+24*result[32];
  // v4 and v5 share the complete parameter, EQ table and UI layout.
  if (eq && (start!==Math.ceil((labelStart+12*count+meta)/16)*16 ||
      !old.subarray(64,start).every((x,i)=>result[64+i]===x))) fail();
  if (checkModule(result).id!==id || !old.subarray(40,64).every((x,i)=>result[40+i]===x) ||
      !old.subarray(68,labelStart).every((x,i)=>result[68+i]===x) ||
      !old.subarray(labelStart,labelStart+12*count).every((x,i)=>result[namesStart+i]===x)) fail();
  return result;
}
