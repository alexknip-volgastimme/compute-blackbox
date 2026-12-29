// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {mkdirSync,readFileSync,writeFileSync,statSync} from "node:fs";
import {join,resolve,dirname} from "node:path";
import {createHash} from "node:crypto";
import {pack7,unpack7} from "../../web/pxota.js";
import {binary} from "./controls.mjs";
import {read,save,root,stamp} from "./safety.mjs";
import {decode,waveform} from "./diagnostic.mjs";

export function commands() {
  const events=[];
  function send(frame,op,payload=[]) {
    const body=[58,events.length+1,0,0,0,op,72,...payload];
    const checksum=~body.reduce((a,b)=>a+b,0)&255;
    const midi=Buffer.from([240,...pack7([0,89,72,body.length,0,0,...body,checksum]),247]);
    events.push({frame,midi:midi.toString("hex")});
  }
  return {send,events};
}
export function events(pcm,n) {
  const {send,events}=commands();
  send(240,2);
  for(let i=0;i<pcm.length;i+=48)
    send(720+i*10,3,[i,...pcm.slice(i,i+48).flatMap(v=>[v&255,(v>>8)&255])]);
  send(2304,4,[pcm.length,n&255,(n>>8)&255,(n>>16)&255,0]);
  send(n+3200,5);
  for(let i=0;i<10;i++) send(n+3800+i*288,16+i);
  return events;
}
export function* responses(messages) {
  for(const msg of messages) {
    if(msg[0]!==240 || msg.at(-1)!==247) continue;
    const b=Buffer.from(unpack7(msg.slice(1,-1)));
    if(b[1]!==89 || b[2]!==73 || b[6]!==58 || b[12]!==72) continue;
    assert.equal(b.length,b.readUInt16LE(3)+7);
    assert.equal(b.subarray(6).reduce((a,c)=>a+c,0)&255,255);
    assert.equal(b[13],0,"Rejected model request");
    yield {op:b[11],seq:b.readUInt32LE(7),data:b.subarray(14,-1)};
  }
}
export function pages(messages) {
  const pages=new Map();
  for(const {op,data} of responses(messages)) pages.set(op,data);
  return decode(Buffer.concat(Array.from({length:10},(_,i)=>{
    assert(pages.has(16+i),"Missing frozen page "+i);
    return pages.get(16+i);
  })));
}
export function silence(frames) {
  const wav=Buffer.alloc(44+frames*4);
  wav.write("RIFF"); wav.writeUInt32LE(wav.length-8,4);
  wav.write("WAVEfmt ",8); wav.writeUInt32LE(16,16);
  wav.writeUInt16LE(1,20); wav.writeUInt16LE(2,22);
  wav.writeUInt32LE(48000,24); wav.writeUInt32LE(192000,28);
  wav.writeUInt16LE(4,32); wav.writeUInt16LE(16,34);
  wav.write("data",36); wav.writeUInt32LE(wav.length-44,40);
  return wav;
}
const load=p=>read(statSync(p).isDirectory()?join(p,"result.json"):p);
export function model(file) {
  const {spec,runs,identity,dir}=load(file);
  const {pcm,start,measurement}=runs[0];
  assert(!spec.actions?.length && pcm.length && measurement && !spec.audio);
  assert.deepEqual(pcm,waveform(spec.signal).map(x=>x||0));
  const variant=identity.firmware.profile==="Legacy"?"m12-unified":"m12-modern";
  const build=join(root,"build/hardlab/hardlab",variant);
  const manifest=read(join(build,"manifest.json"));
  assert.equal(manifest.build,spec.build);
  const fw=join(build,"HARDLAB-BlackBox.fwsc");
  const sha=createHash("sha256").update(readFileSync(fw)).digest("hex");
  assert.equal(sha,manifest.packages[0].sha256);
  const modules=spec.packages.map(m=>{
    const f=resolve(dirname(spec.file),m.path);
    assert.equal(binary(f).sha256,m.sha256);
    return f;
  });
  const out=join(dir,"strict-"+stamp());
  mkdirSync(out);
  const input=join(out,"input.wav"), scenario=join(out,"scenario.json"), capture=join(out,"capture");
  const n=spec.durationMs*48;
  writeFileSync(input,silence(n+7680));
  const {dma,dsp_limit,overclock,parallel,parameters}=spec;
  const ir=spec.ir?resolve(dirname(spec.file),spec.ir):undefined;
  if(ir) assert.equal(createHash("sha256").update(readFileSync(ir)).digest("hex"),spec.irHash);
  save(scenario,{modules,ir,dma,dsp_limit,overclock,parallel,parameters,events:events(pcm,n)});
  const args=["tools/compumulator/cli.py","run","--firmware",fw,"--scenario",scenario,"--input",input,
    "--mode","strict","--warmup-ms",String(spec.warmupMs??(dma==="minimal"?2600:1500)),"--out",capture];
  const proc=spawnSync(process.env.HARDLAB_PYTHON||"python",args,{cwd:root,encoding:"utf8",timeout:600000});
  if(proc.error) throw proc.error;
  if(proc.status) throw Error(proc.stderr.slice(-1500)||proc.stdout.slice(-1000));
  const r=read(join(capture,"report.json"));
  assert.equal(r.after.amp_state,2);
  if(ir) assert(r.after["spl.bound"] && !r.after["spl.long_on"],"CAB binding");
  if(spec.requireWorker) assert(r.after["nam_lane.jobs"]>r.before["nam_lane.jobs"] || !ir);
  assert.equal(r.after.llp_missing,0);
  assert.equal(r.after["fx_live.enabled"],(1<<modules.length)-1);
  assert.equal(!!r.after["fx_live.parallel"],!!parallel);
  assert.equal(r.last_dma_frames,start.current.frames);
  assert.equal(r.capture_clock_mhz,start.current.mhz);
  const sample=pages(r.usb.midi_received);
  assert(sample.header.frames>=n && sample.header.goal===n && !sample.header.changes);
  assert(sample.header.period===r.last_dma_frames*500);
  if(spec.requireWorker) assert(sample.counters.jobs,"No CPU1 work");
  if(modules.length) assert.equal(sample.header.dspFrames,sample.header.frames);
  if(pcm.some(Boolean)) assert(sample.header.output);
  save(join(out,"result.json"),{dir:out,model:true,spec,sha,late:r.late_blocks,overwritten:r.overwritten_blocks,
    runs:[{pcm,measurement:sample,clock:r.capture_clock_mhz,dma:r.last_dma_frames}]});
  return compare(file,out);
}
function metrics(m) {
  const h=m.header;
  return {irqDutyPercent:m.irq.dutyPercent,handlerUsPerPair:h.sum/h.pairs/24,
    pairedServicePeakUs:m.pairedServicePeakUs,firstServiceUs:h.firstService/24,
    deadlineMisses:m.counters.deadlineMisses,workerJobs:m.counters.jobs,irqPerPair:h.irqs/h.pairs};
}
export function compare(hardware,other) {
  const a=load(hardware), b=load(other), x=a.runs[0], y=b.runs[0];
  assert(!a.model && x.summary && (b.model || y.summary),"Missing hardware summary");
  if(!b.model) {
    assert.equal(x.start.radio,y.start.radio,"Radio differs");
    assert.equal(x.start.current.services,y.start.current.services,"Services differ");
  }
  for(const k of ["signal","durationMs","parallel","parameters","actions","audio","dma","dsp_limit","warmupMs","irHash"])
    assert.deepEqual(a.spec[k],b.spec[k],k+" differs");
  const packages=r=>r.spec.packages.map(m=>[m.sha256,m.controls]);
  assert.deepEqual(packages(a),packages(b));
  assert.deepEqual(x.pcm,y.pcm);
  assert.equal(x.start.current.frames,b.model?y.dma:y.start.current.frames);
  assert.equal(x.start.current.mhz,b.model?y.clock:y.start.current.mhz);
  if(b.model) assert.equal(a.spec.build,b.spec.build);
  const detailed=!!(x.measurement && y.measurement);
  for(const m of [x.measurement,y.measurement].filter(Boolean))
    assert(m.header.frames>=m.header.goal && !m.header.changes && !m.header.usbChanges && m.header.pairs,"Incomplete or mixed window");
  const values=row=>{
    if(detailed) return metrics(row.measurement);
    assert(!b.model && row.summary.pairs>0 && row.summary.cpu0LastSecond!=null && row.start.current.frames===row.end.current.frames);
    return {cpu0LastSecond:row.summary.cpu0LastSecond,deadlineMisses:row.summary.deadlineMisses};
  };
  const first=values(x), second=values(y);
  const ref=b.model?"COMPUMULATOR":"baseline";
  const rows=Object.entries(first).map(([metric,v])=>({metric,hardware:v,[ref]:second[metric],
    difference:v-second[metric],absolute:Math.abs(v-second[metric]),
    relativePercent:second[metric]?100*(v-second[metric])/second[metric]:null}));
  const output=join(b.dir,"comparison-"+stamp());
  const report={output,build:a.spec.build,referenceBuild:b.spec.build,rows,
    hardware:{window:1,windows:a.runs.length,status:a.status,error:a.error},
    reference:{window:1,windows:b.runs.length,status:b.status,error:b.error},
    notes:!detailed?["Firmware interval counters only. Physical input and interval lengths may differ."]:b.model?["Physical hot graph vs model cold boot. BLE and XIP state may differ.",
      "Model controls are requested inputs. No independent model control readback.",
      "Check IRQ per pair before interpreting peaks. First service is after warmup."]:[]};
  save(output+".json",report);
  writeFileSync(output+".csv",[Object.keys(rows[0]),...rows.map(Object.values)].join("\n")+"\n");
  return report;
}
