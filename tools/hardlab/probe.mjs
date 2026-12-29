// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {setTimeout as wait} from "node:timers/promises";
import {join} from "node:path";
import {writeFileSync,mkdirSync} from "node:fs";
import {storageRequest} from "../../web/llfx.js";
import {action,recall} from "./controls.mjs";
import {info,request} from "./diagnostic.mjs";
import {snapshot,summarize} from "./telemetry.mjs";
import {commands,responses,silence} from "./model.mjs";
import {read,save} from "./safety.mjs";

export const kernels=["empty","integer","dependent","independent4","conversion","linear",
  "stride17","mix","call","biquad","fir","nonlinear"];
export function suite() {
  const tests=[];
  for(const mode of [0,1,2]) {
    for(const kind of kernels.keys()) {
      if(mode && ![0,2,7,9,10].includes(kind)) continue;
      for(const flags of [5,6,9,10].includes(kind)?[0,1,2,3]:[0,1])
        tests.push([kind,mode,flags,0,2]); // 512 iterations
    }
  }
  return tests;
}
export function unpack([kind,mode,flags,lo,hi],data) {
  const b=Buffer.from(data);
  assert.equal(b.length,100);
  const u=i=>b.readUInt32LE(4*i);
  assert.equal(u(0),360);
  assert.equal(u(1),mode?8:0);
  const samples=Array.from({length:4},(_,j)=>{
    const i=5+5*j;
    return {timer:u(i),ticks:u(i+1),check:u(i+2),audio:u(i+3),timerIRQ:u(i+4),
      overlap:mode===2?!!(u(4)&1<<j):null};
  });
  assert(samples.every(s=>s.check===samples[0].check && s.ticks));
  return {kernel:kernels[kind],mode,flags,n:hi*256+lo,address:u(2),bytes:u(3),samples};
}
function verify(rows) {
  for(const row of rows)
    assert.equal(row.samples[0].check,rows.find(r=>r.kernel===row.kernel).samples[0].check,row.kernel);
  return rows;
}
export function prepare(dir) {
  mkdirSync(dir,{recursive:true});
  const {send,events}=commands();
  for(const test of suite()) send(960+events.length*1920,32,test);
  save(join(dir,"scenario.json"),{modules:[],dma:8,dsp_limit:80,overclock:"off",events});
  writeFileSync(join(dir,"input.wav"),silence((events.length+1)*1920));
}
export function decodeProbe(dir) {
  const r=read(join(dir,"capture/report.json"));
  const replies=[...responses(r.usb.midi_received)];
  assert.equal(replies.length,suite().length);
  const rows=suite().map((test,i)=>{
    const {seq,op,data}=replies[i];
    assert.equal(seq,i+1);
    assert.equal(op,32);
    return unpack(test,data);
  });
  save(join(dir,"model.json"),verify(rows));
}
function baseline(a,b) {
  assert(!(a.current.services&12) && !a.state.dirty && a.state.dma);
  for(const k of ["rev","active","scene","bank","library"]) assert.equal(a.state[k],b.baseline.state[k],k);
}
export async function resume(d,b) {
  const before=await snapshot(d);
  baseline(before,b);
  let error;
  try { await storageRequest(d.link,43,0,[],1); } catch(e) { error=e.message; }
  const immediate=await snapshot(d);
  await wait(1400);
  const after=await snapshot(d);
  const summary=summarize(immediate,after);
  const ok=!error && after.state.rev===before.state.rev && after.state.dma && summary.pairs && !after.state.missing;
  return {status:ok?"OBSERVED":"FAIL",error,before,immediate,after,summary};
}
export async function probe(d,b,empty=false) {
  const before=await snapshot(d);
  if(empty) {
    const s=before.state;
    assert(!(before.current.services&12) && !s.dirty && s.active===254 && s.dma && !s.ids.some(Boolean));
    for(const k of ["bank","library"]) assert.equal(s[k],b.baseline.state[k],k);
  } else baseline(before,b);
  await info(d.link);
  await request(d.link,1);
  const traces=[],rows=[];
  try {
    let state=empty?before.state:await action(d,before.state,["temp"]);
    for(const frames of [16,8]) {
      state=await action(d,state,["dma",frames,80]);
      for(let j=0;j<4;j++) {
        await request(d.link,33);
        await wait(35);
        const pages=[];
        for(let i=0;i<8;i++) pages.push(Buffer.from(await request(d.link,40+i)));
        const buf=Buffer.concat(pages);
        assert.equal(buf.length,1024);
        const irq=Array.from({length:32},(_,k)=>Array.from({length:8},(_,m)=>buf.readUInt32LE(32*k+4*m)));
        assert(irq.every(q=>q[3] && !(q[7]&2)),"Missing callback or DMA fault");
        traces.push({frames,irq});
      }
    }
    for(const test of suite()) {
      try { rows.push(unpack(test,await request(d.link,32,test))); }
      catch(e) {throw Error(test.join(",")+" "+e.message);}
    }
    return {build:before.buildId,traces,rows:verify(rows),after:await snapshot(d)};
  } finally {
    if(empty) await action(d,(await snapshot(d)).state,["dma",["minimal",8,16,32,64,128][before.state.latency],before.state.limit]);
    else await recall(d,b);
  }
}
