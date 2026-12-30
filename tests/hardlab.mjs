// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {test} from "node:test";
import {join} from "node:path";
import {readdirSync} from "node:fs";
import {locked} from "../tools/hardlab/device.mjs";
import {validate} from "../tools/hardlab/argv.mjs";
import {candidatePair} from "../tools/hardlab/safety.mjs";
import {checkBoot} from "../tools/hardlab/ota.mjs";
import {check,checkWindow,checkAction,scenario,requireResources} from "../tools/hardlab/run.mjs";
import {decision,delta} from "../tools/hardlab/telemetry.mjs";
import {waveform,decode,decodePhase} from "../tools/hardlab/diagnostic.mjs";
import {events,pages} from "../tools/hardlab/model.mjs";

test("trial phase keeps signed order, absent samples, faults and distinct gap units",()=>{
  const page=Buffer.alloc(128);
  page.writeUInt16LE(18,4);
  page.writeInt32LE(-70,0);
  page.writeUInt32LE(555,16);
  page.writeInt32LE(-2147483648,20);
  page.writeUInt16LE(17,24);
  page.writeUInt16LE(8,26);
  page.writeUInt16LE(0xa00,28);
  page.writeUInt16LE(4,30);
  page.writeUInt32LE(3994,36);
  const {current,trials:[trial]}=decodePhase(page);
  assert.equal(current.gapProxy,555);
  assert.equal(current.splitTicks,-70);
  assert.equal(trial.window,3994);
  assert.equal(trial.splitTicks,null);
  assert.deepEqual(trial.causes,["reclaimed","irq"]);
  assert.throws(()=>decodePhase(page.slice(1)));
  validate("phase",[]);
  validate("reference",["1"]);
});
import {read,root} from "../tools/hardlab/safety.mjs";
import {services} from "../tools/hardlab/audio.mjs";
import {unpack7} from "../web/pxota.js";

test("reject unknown flags before opening MIDI",()=>{
  validate("flash",["diagnostic","--dry-run"]);
  validate("flash",["candidate","--dry-run"]);
  validate("bare",["run","--dry-run"]);
  validate("bare",["rollback"]);
  assert.throws(()=>validate("bare",["rollback","--dry-run"]));
  assert.throws(()=>validate("flash",["bare"]));
  assert.throws(()=>validate("flash",["candidate","unsafe"]));
  for(const [cmd,args] of [["restore",["--replace-library","--dry-run"]],["flash",["diagnostic","--dryrun"]],
    ["install",["1","a","--dry-run"]],["reboot",["--dry-run"]],["temp",["typo"]]])
    assert.throws(()=>validate(cmd,args));
});
test("reject changed mask, RAW fallback and incorrect profile",()=>{
  const firmware={version:"0.9.7",profile:"Legacy",abi:"1.6",layout:"LIB6",build:"81f842bcca1b"};
  const identity={firmware,protocol:"BlackBox_976"};
  const state={ids:[1],masks:[1,0],scene:0,active:19,dma:8,rev:4,bank:1,library:9};
  const orig={state,identity};
  checkBoot(identity,firmware,orig,state);
  assert.throws(()=>checkBoot(identity,firmware,orig,{...state,ids:[0]}));
  assert.throws(()=>checkBoot({...identity,firmware:{...firmware,profile:"Modern"}},firmware,orig,state));
  checkAction(state,{...state,scene:1},{args:["scene",1],mask:0});
  assert.throws(()=>checkAction(state,{...state,scene:1},{args:["scene",1],mask:1}));
  assert.throws(()=>checkAction(state,{...state,masks:[0,0]},{args:["parameter",1,0,45]}));
});

test("one controller across clients, including error exits",async()=>{
  await locked(async()=>assert.rejects(locked(async()=>{}),/EADDRINUSE/));
  await assert.rejects(locked(async()=>{throw Error("abort");}),/abort/);
  await locked(async()=>{});
});
test("scenarios bind LLFX hashes, controls and bounded events",()=>{
  const dir=join(root,"tools/hardlab/scenarios");
  for(const f of readdirSync(dir)) {
    const s=scenario(join(dir,f));
    assert.deepEqual(s.packages.map(m=>m.sha256),s.hashes??[]);
  }
  for(const name of ["nam","vibe"]) {
    const nam=scenario(join(dir,name+".json"));
    assert.equal(nam.impulse.bytes,29500);
    assert.throws(()=>requireResources(nam,[]));
    assert.throws(()=>requireResources(nam,[{kind:"ir",id:0,sha256:"bad"}]));
    requireResources(nam,[{kind:"ir",id:0,sha256:nam.irHash}]);
  }
  const f=join(dir,"platform.json");
  assert.equal(scenario(f,{cycles:{kind:"bypass"}}).actions.length,20);
  for(const option of [{packages:[]},{dma:12},{durationMs:-1},{dsp_limit:91},{dma:"minimal"},
    {actions:[{ms:100,args:["install"]}]},{actions:[{ms:5000,args:["scene",1]}]}])
    assert.throws(()=>scenario(f,option));
});
test("reproducible PCM and USB MIDI replay",()=>{
  const noise=waveform({type:"noise",seed:76,level:128,length:128});
  assert.deepEqual(noise,waveform({type:"noise",seed:76,level:128,length:128}));
  assert(noise.every(n=>Math.abs(n)<=128));
  assert.throws(()=>waveform({type:"sine",frequency:501}));
  assert.throws(()=>waveform({type:"di",length:16,pcm:Array(16).fill(-4097)}));
  assert(waveform({type:"silence"}).every(n=>!n));
  assert.equal(waveform({type:"impulse"}).filter(Boolean).length,1);
  const bytes=events(noise,240000).map(e=>{
    const midi=Buffer.from(e.midi,"hex");
    const b=Buffer.from(unpack7(midi.subarray(1,-1)));
    assert.equal(b.subarray(6).reduce((a,n)=>a+n,0)&255,255);
    return b;
  });
  assert.equal(bytes[4][11],4);
  assert.equal(bytes[4].readUInt32LE(14),240000);
  assert.throws(()=>pages([]),/Missing frozen page/);
  assert.equal(services({mode:"duplex",rate:44100}),332);
  assert.throws(()=>services({mode:"playback",rate:96000}));
});
test("TIMER4 wrap, histogram tails and bounded event chronology",()=>{
  const b=Buffer.alloc(1172);
  const set=(i,x)=>b.writeUInt32LE(x,i*4);
  set(0,0xfffffff0);set(1,8);set(2,10000);set(5,10000);set(18,34);set(21,5);
  set(33,9989);set(159,11);
  set(160,8);set(161,3+(16<<16));set(162,90);
  set(163,32);set(164,4+(7<<16));set(165,24000);
  const r=decode(b);
  assert.equal(r.events.length,32);
  assert.equal(r.events[0].serial,3);
  assert.equal(r.trials[0].durationUs,1000);
  assert.equal(r.elapsedUs,1);
  assert.equal(r.irq.p999.toUs,null);
  assert.equal(r.irq.p99.fromUs,32/24);
  assert.equal(delta(0xfffffff0,8),24);
  set(2,9999);
  assert.throws(()=>decode(b));
});
test("distinguish temporary floor from an actual admission trial",()=>{
  const b=Buffer.alloc(124);
  b[36]=12;
  b[48]=6;b[49]=12;b[50]=90;b[24]=1;
  b.writeUInt16LE(7950,44);b.writeUInt16LE(7987,46);
  const [a,c]=decision(b).candidates;
  assert(!a.tested && a.reason==="temporary floor" && a.trialBudget===null);
  assert(c.valid && c.tested && c.eqReserve===816 && c.trialBudget===7188);
});
test("reject inactive graph, silent output, incomplete capture and restart",()=>{
  const spec={durationMs:5000,packages:[{}],dsp_limit:80,dma:8,overclock:"off"};
  const state={rev:1,ids:[1],masks:[1],scene:0,limit:80,latency:1,dma:8};
  const snap={state,recall:{frames:8,amp:2,gain:1,target:1},minimum:{frames:8},cpu:{online:1},
    current:{frames:8,enabled:1,mhz:360,services:0}};
  check(snap,spec,state);
  assert.throws(()=>check(snap,{...spec,expectedDma:16},state));
  assert.throws(()=>check({...snap,recall:{...snap.recall,amp:0}},spec,state));
  const header={goal:240000,frames:240000,period:4000,pairs:30000,irqs:60000,blocks:30000,
    dspFrames:240000,output:1,late:0,faults:0,mutes:0,stopped:0,started:0,changes:0,usbChanges:0};
  const validate=(data={},counters={})=>checkWindow({start:snap,pcm:[1],measurement:{header:{...header,...data},counters}},spec);
  validate();
  for(const data of [{frames:239992},{dspFrames:0},{mutes:1},{started:1},{output:0},{changes:1}])
    assert.throws(()=>validate(data));
  assert.throws(()=>validate({},{wetMisses:1}));
});

if(process.env.HARDLAB_REPLAY) test("recheck local hardware windows offline",()=>{
  let pass=0, rejected=0;
  for(const dir of readdirSync(process.env.HARDLAB_REPLAY).filter(n=>/^20.*Z$/.test(n))) {
    const r=read(join(process.env.HARDLAB_REPLAY,dir,"result.json"));
    for(const row of r.runs) {
      if(!row.measurement) continue;
      if(r.status==="FAIL") {
        assert.throws(()=>checkWindow(row,r.spec));
        rejected++;
      } else {
        check(row.start,r.spec,row.start.state);
        check(row.end,r.spec,row.end.state);
        checkWindow(row,r.spec);
        pass++;
      }
    }
  }
  console.log({pass,rejected});
  assert(pass+rejected);
});

test("native .8 candidate requires a matching profile and .7 rollback",()=>{
  const manifest={product:"COMPUTE",version:"0.9.8"};
  for(const profile of ["Legacy","Modern"]) {
    const entry={profile,file:"COMPUTE-0.9.8-"+profile+"-BlackBox.fwsc"};
    assert(candidatePair(manifest,entry,"0.9.7"));
    assert(!candidatePair(manifest,entry,"0.9.6"));
    assert(!candidatePair(manifest,entry));
    assert(!candidatePair({...manifest,version:"0.9.9"},entry,"0.9.7"));
    assert(!candidatePair(manifest,{...entry,file:"HARDLAB-BlackBox.fwsc"},"0.9.7"));
    assert(!candidatePair(manifest,{...entry,profile:"Other"},"0.9.7"));
  }
});
