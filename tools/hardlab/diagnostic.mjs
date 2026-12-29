// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {storageRequest,le32} from "../../web/llfx.js";
import {num} from "./controls.mjs";
const MAGIC=0x31424c48;
export const request=(link,op,data=[])=>storageRequest(link,58,0x4800+op,data,1);
export async function info(link) {
  const b=Buffer.from(await request(link,0));
  assert(b.length===24 && b.readUInt32LE()===MAGIC && b.readUInt32LE(4)===1172 &&
    b.readUInt32LE(8)===24,"Expected HARDLAB v1");
  return {state:b.readUInt32LE(12),playbackRate:b.readUInt32LE(16),captureRate:b.readUInt32LE(20)};
}
export function waveform(signal) {
  if(signal==="physical") return [];
  const {type,level=512,length=96,frequency=500,seed=1,pcm}=signal;
  num(level,4096); num(length,128,16);
  if(type==="sine") assert(frequency>0 && frequency<24000 && Number.isInteger(length*frequency/48000),
    "Sine must contain whole cycles in the table");
  let x=num(seed,0xffffffff,1);
  if(type==="di") assert.equal(pcm.length,length);
  return Array.from({length},(_,i)=>{
    const phase=i/length;
    switch(type) {
    case "silence": return 0;
    case "impulse": return i===0 ? level : 0;
    case "noise": x=(Math.imul(x,1664525)+1013904223)>>>0; return Math.round((x/2147483648-1)*level);
    case "sine": return Math.round(Math.sin(2*Math.PI*frequency*i/48000)*level);
    case "burst": return Math.round(Math.sin(6*Math.PI*phase)*(1-phase)*level);
    case "di": return num(pcm[i],4096,-4096);
    default: throw Error("Unknown signal type");
    }
  });
}
export async function arm(link,signal) {
  const pcm=waveform(signal);
  await info(link);
  await request(link,2);
  for(let i=0;i<pcm.length;i+=48)
    await request(link,3,[i,...pcm.slice(i,i+48).flatMap(n=>[n&255,(n>>8)&255])]);
  return pcm;
}
export async function start(link,length,ms) {
  await request(link,4,[num(length,128),...le32(num(ms,60000,1)*48)]);
}
const events=["","begin","graph","admission","result","first","long","dma","refused","worker","fault","scene","bypass","mute","ready","usb","stop","edit","restart"];
const fields="start end irqs pairs frames sum low high first free late faults sourceTicks output dspFrames period changes service head trigger firstTick shift blocks started stopped mutes usbChanges goal overhead reserved have firstService".split(" ");
const counters="jobTicks jobs rejected wetMisses splitMisses splitDrops splitOverruns namMisses captureUnder captureOver playbackUnder playbackOver missedIn captureStalls badPackets deadlineMisses".split(" ");
export function decode(data) {
  const b=Buffer.from(data);
  assert.equal(b.length,1172);
  const u=i=>b.readUInt32LE(i*4);
  const h=Object.fromEntries(fields.map((f,i)=>[f,u(i)]));
  const stats=Object.fromEntries(counters.map((f,i)=>[f,(u(277+i)-u(261+i))>>>0]));
  const hist=Array.from({length:128},(_,i)=>u(32+i));
  assert.equal(hist.reduce((a,b)=>a+b,0),h.irqs);
  assert(h.shift<=12);
  const binUs=(1<<h.shift)/24;
  function quantile(p,min) {
    if(h.irqs<min) return null;
    let n=Math.ceil(p*h.irqs);
    const index=hist.findIndex(count=>(n-=count)<=0);
    return {fromUs:index*binUs,toUs:index===127?null:(index+1)*binUs};
  }
  const ring=[];
  for(let i=Math.max(0,h.head-32);i<h.head;i++) {
    const off=160+(i%32)*3;
    ring.push({serial:i+1,relativeUs:((u(off)-h.start)|0)/24,code:u(off+1)&65535,
      name:events[u(off+1)&65535],value:u(off+1)>>>16,detail:u(off+2)});
  }
  const trials=[];
  let pending;
  for(const event of ring) {
    if(event.name==="admission") pending={frames:event.value,limit:event.detail,atUs:event.relativeUs};
    if(event.name==="result") {
      if(pending) trials.push({...pending,code:event.value,durationUs:event.detail/24});
      pending=undefined;
    }
  }
  const duration=(h.end-h.start)>>>0;
  return {header:h,trials,counters:stats,events:ring,hist,binUs,elapsedUs:duration/24,
    trialUs:[8,16,32,64,128].map((frames,i)=>({frames,lastUs:u(256+i)?u(256+i)/24:null})),
    irq:{minUs:h.irqs?h.low/24:null,maxUs:h.high/24,meanUs:h.irqs?h.sum/h.irqs/24:null,
      firstAfterStartUs:h.first/24,p95:quantile(.95,200),p99:quantile(.99,1000),p999:quantile(.999,10000),
      dutyPercent:duration?100*h.sum/duration:null},
    pairedGapProxyUs:h.free===0xffffffff?null:h.free/24,pairedServicePeakUs:h.service/24,
    cpu1CompletedDutyEstimate:duration?100*stats.jobTicks/duration:null,
    sourceFetchUsPerBlock:h.pairs?h.sourceTicks/h.pairs/24:null,
    recorderUsPerIRQ:h.irqs?h.overhead/h.irqs/24:null};
}
export function decodePhase(data) {
  const b=Buffer.from(data);
  assert.equal(b.length,128);
  const tags=["lateRx","lateTx","repeatRx","repeatTx","unpaired","expired","address","active","slice","reclaimed","service","irq"];
  const rows=Array.from({length:6},(_,i)=>{
    const at=i*20, gap=b.readInt32LE(at), u=k=>b.readUInt16LE(at+k);
    const value=b.readUInt32LE(at+16);
    return {epoch:u(4),frames:u(6),splitTicks:gap===-2147483648?null:gap,
      causes:tags.filter((_,k)=>u(8)&1<<k),result:u(10),peak:b.readUInt32LE(at+12),
      ...(i?{window:value}:{gapProxy:value===0xffffffff?null:value})};
  });
  return {attempt:b.readUInt32LE(120),reference:b.readUInt32LE(124),
    current:rows[0],trials:rows.slice(1).filter(r=>r.result).sort((a,b)=>a.epoch-b.epoch)};
}
export async function phase(link) {
  const page=await request(link,35);
  const state=decodePhase(page);
  if(process.env.HARDLAB_PHASE==="2") {
    const real=Buffer.from(await request(link,37));
    assert(real.length===20 || real.length===36);
    if(real.length===36) state.late=Object.fromEntries(["observed","attributed","bursts","pending"].map(
      (key,i)=>[key,real.readUInt32LE(20+4*i)]));
    const row=decodePhase(Buffer.concat([real.subarray(0,20),Buffer.alloc(108)])).current;
    state.selected=row.result?row:null;
  }
  return state;
}
export async function download(link) {
  const {state}=await info(link);
  assert.equal(state,3,"Measurement is not frozen");
  const parts=[];
  for(let i=0;i<10;i++) parts.push(Buffer.from(await request(link,16+i)));
  const record=decode(Buffer.concat(parts));
  if(["1","2"].includes(process.env.HARDLAB_PHASE)) record.phase=await phase(link);
  if(process.env.HARDLAB_PROBE==="1") {
    const b=Buffer.from(await request(link,34));
    assert.equal(b.length,48);
    record.slots=Array.from({length:4},(_,i)=>{
      const calls=b.readUInt32LE(12*i);
      return {calls,meanUs:calls?b.readUInt32LE(12*i+4)/calls/24:null,peakUs:b.readUInt32LE(12*i+8)/24};
    });
  }
  return record;
}
export async function reboot(link) {
  await info(link);
  try { await request(link,6,le32(MAGIC)); }
  catch(e) { if(e.pedalStatus || !e.message.includes("acknowledgement")) throw e; }
}
