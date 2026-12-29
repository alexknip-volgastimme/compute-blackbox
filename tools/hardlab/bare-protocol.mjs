// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {pack7,unpack7} from "../../web/pxota.js";
import {kernels} from "./probe.mjs";

let seq=0;
const groups=["sram","xip-code","xip-data","xip-both","dma","irq","cpu1"];
const sum=body=>body.reduce((a,b)=>(a+b)&255,0);
async function request(link,op,index=0) {
  seq=(seq+1)&65535;
  const body=[66,1,op,index,seq&255,seq>>8];
  assert(link.send([240,...pack7([0,89,105,6,0,0,...body,255-sum(body)]),247]));
  const frame=await link.read(3000);
  assert(frame && frame[0]===240 && frame.at(-1)===247,"No bare probe response");
  const reply=unpack7(frame.slice(1,-1));
  assert.deepEqual(reply.slice(0,6),[0,89,106,reply.length-7,0,0]);
  assert.equal(sum(reply.slice(6)),255);
  assert.deepEqual(reply.slice(6,12),body);
  return Buffer.from(reply.slice(12,-1));
}

export async function inspect(link,run=false) {
  const b=await request(link,Number(run));
  const [product,version,profile,layout,abi,build]=b.toString("ascii",34,b.length-1).split("|");
  assert.equal(product,"COMPUTE");
  assert.equal(profile,"Legacy");
  assert.equal(b.readUInt32LE(2),1,"Flash unavailable");
  assert.equal(b.readUInt32LE(6),0,"Not a Legacy slot");
  const [mhz,size,changed,rx,tx,sink]=Array.from({length:6},(_,i)=>b.readUInt32LE(10+4*i));
  return {firmware:{version,profile,layout,abi,build},done:b[0],rc:b[1],mhz,size,changed,rx,tx,sink};
}
export async function sweep(link) {
  const meta=await inspect(link,true);
  const rows=[];
  if(!meta.size) {
    for(let i=0;i<3*meta.changed;i++) {
      const b=await request(link,2,i);
      assert.equal(b.length,130);
      rows.push(Array.from({length:32},(_,j)=>b.readUInt32LE(2+j*4)));
    }
    return {meta,rows};
  }
  for(const group of groups) for(const kernel of kernels) {
    const b=await request(link,2,rows.length);
    assert.equal(b.length,110);
    const u=i=>b.readUInt32LE(2+4*i);
    const samples=Array.from({length:4},(_,j)=>{
      const i=7+5*j;
      return {timer:u(i),ticks:u(i+1),check:u(i+2),irqs:u(i+3),handler:u(i+4),overlap:!!(u(6)&1<<j)};
    });
    rows.push({kernel,group,code:u(0),data:u(1),irq:u(2),handler:u(3),rx:u(4),tx:u(5),samples});
  }
  return {meta,rows};
}
export function check({meta,rows},expected,model) {
  assert.equal(meta.firmware.build,expected);
  if(!meta.size) {
    assert(meta.done && !meta.rc && meta.changed===32 && rows.length===96 && meta.mhz===360);
    for(let i=0;i<rows.length;i+=3) {
      const period=500*rows[i][28];
      for(const row of [rows[i],rows[i+2]]) {
        assert(row[24]===12 && row[25]===12,"No bank edges");
        for(let j=1;j<24;++j) if(j!==12)
          assert(Math.abs(((row[j]-row[j-1])>>>0)-period)<period/50,"Discontinuous banks");
      }
      const irq=rows[i+1];
      assert(irq[24]===12 && irq[25] && irq[26] && !irq[27],"IRQ or ownership failure");
      assert(Math.abs(irq[25]-irq[26])<=1,"Unbalanced callbacks");
      for(let j=1;j<24;j+=2) assert((irq[j]&3) && irq[j]>>>8,"Empty IRQ");
      if(model) assert.deepEqual(rows[i].slice(28,31),model.rows[i].slice(28,31));
    }
    return;
  }
  assert(meta.done && !meta.rc && meta.size>0 && meta.rx>3 && meta.tx>3 && meta.changed===3 && meta.sink);
  assert(Math.abs(meta.mhz-360)<=3);
  // Same PI32 results as the 512-iteration full-engine suite.
  const checks=[1067450881,2010335628,1084489213,1086324219,1073545744,1127956993,
    1127956993,1072207717,2582791169,1119657444,1121690113,1125773825];
  assert.equal(rows.length,kernels.length*groups.length);
  for(const [i,r] of rows.entries()) {
    assert.equal(r.kernel,kernels[i%12]);
    assert.equal(r.group,groups[Math.floor(i/12)]);
    assert.equal(r.code>=0x2000000,[1,3].includes(Math.floor(i/12)));
    assert.equal(r.data>=0x2000000,[2,3].includes(Math.floor(i/12)));
    if(i<60) assert(!r.irq && !r.rx && !r.tx);
    else assert(r.irq && r.rx && r.tx && r.handler);
    if(i>=72) assert(r.samples.some(s=>s.overlap));
    for(const s of r.samples) assert(s.ticks && s.check===checks[i%12],r.kernel);
    if(model) {
      assert.equal(r.code,model.rows[i].code);
      assert.equal(r.data,model.rows[i].data);
      assert.equal(meta.sink,model.meta.sink);
    }
  }
}
