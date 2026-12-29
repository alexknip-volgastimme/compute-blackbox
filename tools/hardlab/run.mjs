// SPDX-License-Identifier: GPL-3.0-only
import {createHash} from "node:crypto";
import {mkdirSync,readFileSync,writeFileSync} from "node:fs";
import {resolve,dirname,join} from "node:path";
import {setTimeout as wait} from "node:timers/promises";
import assert from "node:assert/strict";
import * as diag from "./diagnostic.mjs";
import {services,stream,checkStream} from "./audio.mjs";
import * as fx from "../../web/llfx.js";
import {live} from "./device.mjs";
import {action,recall,binary,num,modes} from "./controls.mjs";
import {root,read,save,stamp} from "./safety.mjs";
import {snapshot,summarize} from "./telemetry.mjs";

export function scenario(file,options={}) {
  const allowed=["build","diagnostic","durationMs","signal","warmupMs","repeats","modes","expectedDma",
    "dma","actions","audio","parameters","dsp_limit","cycles"];
  for(const key of Object.keys(options)) assert(allowed.includes(key),"Unknown option "+key);
  const spec={...read(file),...options};
  const fields=allowed.concat("modules","hashes","parallel","events","overclock","requireWorker","ir","irHash");
  for(const key of Object.keys(spec)) assert(fields.includes(key),"Unknown scenario field "+key);
  if(spec.audio) {
    services(spec.audio);
    assert(spec.diagnostic && spec.signal==="physical" && !spec.actions?.length);
  }
  if(spec.cycles) {
    const {kind,count=10,slot=1}=spec.cycles;
    assert(["scene","bypass"].includes(kind) && !spec.actions && !spec.audio);
    spec.actions=Array.from({length:2*num(count,100,1)},(_,i)=>({
      ms:200+i*225,mask:kind==="scene"?(i%2?(1<<spec.modules.length)-1:0):undefined,args:kind==="scene"?["scene",1-i%2]:["bypass",slot,1-i%2]}));
  }
  let previous=-1;
  for(const e of spec.actions??[]) {
    num(e.ms,spec.durationMs-1,previous+1);
    previous=e.ms;
    if(e.args[0]==="scene" || e.args[0]==="preset") num(e.mask,65535);
    if(e.args[0]==="preset") assert(Array.isArray(e.ids),"Declare preset ids");
    assert(["parameter","bypass","add","replace","remove","scene","preset","route","dma","gate","temp"].includes(e.args[0]));
  }
  assert(["off","on","auto"].includes(spec.overclock));
  num(spec.dsp_limit,90,50);
  if(spec.dma==="minimal") assert(modes.slice(1).includes(spec.expectedDma),"Declare expectedDma");
  const modules=spec.modules.map((path,i)=>{
    const {bytes,...m}=binary(resolve(dirname(file),path));
    if(spec.hashes) assert.equal(m.sha256,spec.hashes[i],"LLFX SHA-256 changed");
    return {...m,path};
  });
  const cab=modules.findIndex(m=>m.id===0x43414231);
  if(cab>=0 || spec.ir) {
    assert(cab>=0 && spec.ir && spec.irHash,"Pin the CAB Short impulse");
    const bytes=new Uint8Array(readFileSync(resolve(dirname(file),spec.ir)));
    const slot=fx.checkImpulse(bytes);
    assert.equal(createHash("sha256").update(bytes).digest("hex"),spec.irHash,"Impulse hash mismatch");
    assert.equal(spec.parameters?.[cab]?.["#0"],slot,"Declare CAB slot");
    assert.equal(spec.parameters?.[cab]?.["#3"],0,"Declare CAB Short");
    spec.impulse={slot,bytes:bytes.length,sha256:spec.irHash};
  }
  assert(modules.length<=16 && modes.includes(spec.dma));
  assert.equal(spec.events?.length||0,0,"Use actions for hardware events");
  num(spec.durationMs,3600000,250);
  num(spec.warmupMs??1500,60000);
  num(spec.repeats??1,10,1);
  return {...spec,packages:modules};
}
export function requireResources(spec,files) {
  if(spec.impulse) assert(files.some(f=>f.kind==="ir" && f.id===spec.impulse.slot &&
    f.sha256===spec.impulse.sha256),"Missing exact CAB IR in backup. Refusing dry passthrough.");
}
export async function graph(d,b,spec,record) {
  requireResources(spec,b.content.files);
  let s=await live(d);
  const edit=async (...args)=>{
    const start=performance.now();
    s=await action(d,s,args);
    record.push({args,roundTripMs:performance.now()-start,rev:s.rev,dma:s.dma,ids:s.ids,mask:s.masks[s.scene]});
  };
  await edit("temp");
  if(s.overclock!==["off","auto","on"].indexOf(spec.overclock))
    await edit("clock",spec.overclock==="on"?396:spec.overclock==="off"?360:"auto");
  if(s.latency!==modes.indexOf(spec.dma) || s.limit!==spec.dsp_limit) await edit("dma",spec.dma,spec.dsp_limit??80);
  for(const [i,m] of spec.packages.entries()) {
    const installed=b.content.files.some(f=>f.kind==="fx" && f.sha256===m.sha256);
    if(installed) await edit("add",i+1,m.id,m.version);
    else await edit("ram",i+1,resolve(dirname(spec.file),m.path));
    if(!(s.masks[s.scene]&(1<<i))) await edit("bypass",i+1,0);
  }
  if(spec.parallel) {
    const [pre,mid,end,mode,...mix]=spec.parallel;
    await edit("route",{pre,mid,end,mode,mix,manual:1});
  }
  for(const [i,params] of Object.entries(spec.parameters??{}))
    for(const [key,value] of Object.entries(params)) {
      assert(/^#\d+$/.test(key));
      await edit("parameter",+i+1,+key.slice(1),value);
    }
  for(const [i,m] of spec.packages.entries()) {
    const slot=await fx.editorSlot(d.link,i,s.rev,true,true);
    m.controls=slot.params.map(p=>[p.name,p.value]);
  }
  return s;
}
export function check(snap,spec,s) {
  const {current:c,state:t,minimum:m,recall:r}=snap;
  assert.equal(t.rev,s.rev,"Unexpected editor revision");
  assert.deepEqual(t.ids,s.ids);
  assert(!t.missing && t.dma && c.frames===m.frames && t.dma===c.frames && r.frames===c.frames,"Stopped / incoherent audio");
  assert.equal(c.enabled,t.masks[t.scene],"Unexpected enabled mask");
  assert.equal(t.limit,spec.dsp_limit,"Unexpected preset limit");
  assert.equal(!!t.parallel,!!spec.parallel,"Unexpected routing");
  if(spec.overclock==="auto") assert([360,396].includes(c.mhz));
  else assert.equal(c.mhz,spec.overclock==="on"?396:360);
  assert.equal(c.services&(12|64|128|256),spec.audio?services(spec.audio):0,"Unexpected USB Audio route");
  assert.equal(t.latency,modes.indexOf(spec.dma));
  assert.equal(c.frames,spec.expectedDma??spec.dma,"Unexpected DMA");
  assert(r.amp===2 && !r.tuner && r.gain>0 && r.target>0,"Mute or inactive amp");
  if(spec.impulse) assert(snap.split.bound && !snap.split.long,"Missing or incorrect CAB binding");
  assert(snap.cpu.online && !snap.cpu.fatal,"Worker unavailable");
}
export function checkAction(before,after,event) {
  const [cmd,slot,value]=event.args;
  const ids=before.ids.slice();
  if(cmd==="remove") ids[slot-1]=0;
  if(cmd==="add" || cmd==="replace") ids[slot-1]=value;
  if(cmd==="temp") ids.fill(0);
  if(cmd==="preset") assert.deepEqual(after.ids.filter(Boolean),event.ids);
  else assert.deepEqual(after.ids,ids,"Unexpected graph after "+cmd);
  const mask=after.masks[after.scene];
  if(event.mask!==undefined) assert.equal(mask,event.mask,"Unexpected enabled mask after "+cmd);
  if(["parameter","gate","route","dma"].includes(cmd))
    assert.equal(mask,before.masks[before.scene],"Unexpected bypass after "+cmd);
  if(cmd==="bypass") {
    const bit=1<<(slot-1);
    assert.equal(mask,value?before.masks[before.scene]&~bit:before.masks[before.scene]|bit);
  }
  if(event.expectedDma!==undefined) assert.equal(after.dma,event.expectedDma);
}
export function checkWindow(row,spec) {
  const {header:h,counters:c}=row.measurement;
  assert(h.frames>=h.goal && h.goal===spec.durationMs*48 && h.pairs && h.irqs && h.blocks,"Incomplete diagnostic window");
  for(const k of ["late","faults","mutes","stopped","started","changes","usbChanges"])
    assert.equal(h[k],0,"Diagnostic anomaly "+k+"="+h[k]);
  assert.equal(h.period,row.start.current.frames*500);
  assert.equal(h.frames,h.pairs*row.start.current.frames);
  for(const [k,v] of Object.entries(c))
    if(!["jobTicks","jobs"].includes(k)) assert.equal(v,0,"Counter "+k+"="+v);
  const ops=row.operations?.filter(o=>o.atMs!=null);
  const plannedBypass=spec.actions?.some((e,i)=>{
    const [cmd,index]=e.args;
    const expected=e.mask??(cmd==="scene"?row.start.state.masks[index]:undefined);
    return ops[i]?.mask===0 && (expected===0 || ["remove","bypass","temp"].includes(cmd));
  });
  if(spec.packages.length) assert(h.dspFrames && (plannedBypass || h.dspFrames===h.frames),"DSP not executed");
  if(spec.requireWorker) assert(c.jobs && c.jobTicks,"No completed CPU1 work");
  if(row.pcm.some(Boolean)) assert(h.output,"No output activity");
}
export async function run(d,b,file,options={},batch=false) {
  const spec=scenario(file,options);
  requireResources(spec,b.content.files);
  if(spec.build==="diagnostic") {
    await diag.info(d.link);
    spec.build=d.identity.firmware.build;
  }
  spec.file=resolve(file);
  assert.equal(spec.build,d.identity.firmware.build);
  const diagnostic=spec.diagnostic===true || spec.signal!=="physical";
  if(diagnostic) {
    await diag.info(d.link);
    diag.waveform(spec.signal);
    num(spec.durationMs,60000,250);
  }
  const original=await live(d);
  if(!batch) assert.equal(original.rev,b.baseline.state.rev,"Back up current state first");
  assert.equal(original.library,b.baseline.state.library,"Library changed");
  assert.equal(original.bank,b.baseline.state.bank,"Bank changed");
  assert(!b.baseline.state.dirty && b.baseline.state.active<40 && !original.dirty,"Save the original working preset before running");
  const dir=resolve(root,"build/hardlab",stamp());
  mkdirSync(dir,{recursive:true});
  const result={dir,kind:spec.audio?"USB_AUDIO":"MIDI_ONLY",status:"INCOMPLETE",identity:d.identity,spec,runs:[]};
  const rows=[];
  let close;
  try {
    assert.equal((await snapshot(d)).current.services&12,0,"Close USB audio");
    for(let i=0;i<(spec.repeats??1);i++) {
      const row={operations:[]};
      result.runs.push(row);
      if(diagnostic) row.pcm=await diag.arm(d.link,spec.signal);
      let s=await graph(d,b,spec,row.operations);
      assert.deepEqual(s.ids.filter(Boolean),spec.packages.map(m=>m.id));
      assert.equal(s.masks[s.scene],(1<<spec.packages.length)-1);
      row.admission=await snapshot(d);
      if(spec.audio) {
        s=await action(d,s,["usb",2,1]);
        row.closed=await snapshot(d);
        close=await stream(spec.audio,dir);
      }
      await wait(spec.warmupMs??(spec.dma==="minimal"?2600:1500));
      row.start=await snapshot(d);
      if(close) row.open=await checkStream(d,spec.audio);
      check(row.start,spec,s);
      if(diagnostic) await diag.start(d.link,row.pcm.length,spec.durationMs);
      const then=performance.now();
      for(const event of spec.actions??[]) {
        await wait(Math.max(0,event.ms-(performance.now()-then)));
        assert(performance.now()-then<spec.durationMs,"Control event outside window");
        const before=s;
        s=await action(d,s,event.args);
        checkAction(before,s,event);
        row.operations.push({args:event.args,atMs:performance.now()-then,rev:s.rev,dma:s.dma,mask:s.masks[s.scene],ids:s.ids});
        assert(performance.now()-then<spec.durationMs,"Control finished outside window");
      }
      await wait(Math.max(0,spec.durationMs+(diagnostic?50:0)-(performance.now()-then)));
      if(diagnostic) {
        await diag.request(d.link,5);
        row.measurement=await diag.download(d.link);
      }
      row.end=await snapshot(d);
      if(close) {
        row.afterStream=await checkStream(d,spec.audio);
        const finish=close;
        close=null;
        row.host=await finish();
        await wait(600);
        row.afterClose=await snapshot(d);
        assert.equal(row.afterClose.current.services&12,0,"Endpoint still open");
      }
      row.summary=summarize(row.start,row.end);
      const q=row.summary;
      rows.push(q);
      check(row.end,spec,s);
      if(spec.requireWorker) assert(q.cpu1.complete>0,"Worker did not complete jobs");
      if(diagnostic) {
        const {header:h,irq,pairedGapProxyUs}=row.measurement;
        Object.assign(q,{irqMeanUs:irq.meanUs,irqMaxUs:irq.maxUs,irqDuty:irq.dutyPercent,
          measuredPairs:h.pairs,pairedGapProxyUs});
        checkWindow(row,spec);
      }
      if(row.host) {
        assert.equal(row.host.hostXruns,0,"Host XRUN");
        if(spec.audio.mode!=="playback") assert(row.host.frames>=spec.durationMs*spec.audio.rate/1000);
        if(spec.audio.mode==="duplex" && !spec.audio.di) assert(row.host.tone500>1,"No USB return tone");
      }
      assert.equal(s.masks[s.scene],(1<<spec.packages.length)-1,"Unexpected bypass");
      assert.deepEqual(s.ids.filter(Boolean),spec.packages.map(m=>m.id));
      assert(q.pairs>=spec.durationMs*48/q.dma*0.97 && q.pairs<q.elapsedMs*48/q.dma*1.1 && q.cpu0LastSecond!=null,"Insufficient pairs or CPU");
      assert(!q.faults && !q.deadlineMisses && !Object.values(q.causes).some(Boolean) &&
        !Object.values(q.split).some(Boolean) && !q.cpu1.rejected && !q.cpu1.faults,"Fault or worker miss");
    }
    result.status=diagnostic && result.runs.every(r=>r.pcm.some(Boolean) || r.host?.tone500>1 && spec.audio.mode==="duplex" && !spec.audio.di)?"PASS":"OBSERVED";
  } catch(e) {
    result.status="FAIL";
    result.error=e.message;
    if(diagnostic && result.runs.at(-1)?.pcm) {
      await diag.request(d.link,5).catch(()=>{});
      if(!result.runs.at(-1)?.measurement) result.partial=await diag.download(d.link).catch(()=>null);
    }
    result.failure=await snapshot(d).catch(()=>null);
  } finally {
    if(close) await close().catch(e=>{ result.closeError=e.message; });
    try { if(!batch) result.restored=await recall(d,b); }
    catch(e) { result.restoreError=e.message; result.status="FAIL"; }
    save(join(dir,"result.json"),result);
    const keys=["elapsedMs","dma","mhz","pairs","cpu0LastSecond","servicePeakUs","deadlineMisses","faults","measuredPairs","irqMeanUs","irqMaxUs","irqDuty","pairedGapProxyUs"];
    writeFileSync(join(dir,"summary.csv"),[keys,...rows.map(row=>keys.map(k=>row[k]))].join("\n")+"\n");
  }
  return {dir,status:result.status,error:result.error,restoreError:result.restoreError,rows};
}
