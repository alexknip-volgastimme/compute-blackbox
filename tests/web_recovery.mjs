// SPDX-License-Identifier: GPL-3.0-only
import {execFileSync} from "node:child_process";
import assert from "node:assert/strict";
import {readFileSync,writeFileSync,mkdtempSync,rmSync} from "node:fs";
import {tmpdir} from "node:os";
import {Updater} from "../web/pxota.js?v=web-recovery-1";
import {captureDevice,restoreDevice,restorePlan,requireMigrationBackup,deviceArchive,inspectDevice} from "../web/recovery.js";
import {sha256hex} from "../web/pxpkg.js";
import {simAccess} from "./simpedal.mjs";

const tmp=mkdtempSync(tmpdir()+"/usb-recovery-");
globalThis.fetch=async url=>new Response(readFileSync("build/web-recovery/"+url.split("/").pop()));
const input=tmp+"/nor", cut=tmp+"/cut", output=tmp+"/out";
const raw=execFileSync("python3",["-c","import sys;sys.path.insert(0,'tests');import rom_recovery as r;sys.stdout.buffer.write(r.fixture())"],{maxBuffer:2**21});
const archive=async bytes=>deviceArchive({bytes,sha256:await sha256hex(bytes),jedec:0x856014});
const timing={afterUpgrade:15,afterStep1:5,loaderWait:3000,step1Idle:1500,step2Idle:1500,afterWrite:10,backWait:3000,perRequest:0,poll:10};
async function run(mode,args,work){
  const sim=simAccess(args,tmp+"/"+mode);
  try {
    await sim.ready;
    const u=new Updater(sim.access,null,timing);
    const selected=await u.identify();
    await work(u,{selectedLink:async s=>(await u.find(id=>id.text===s.id.text)).link},selected);
  } finally { assert.equal(await sim.end(),0); }
}

try {
  for(const mode of ["CAPTURE","RESTORE"])
    execFileSync("cc",["-O2","-DCOMPUTE_M6=1","-DRECOVERY_"+mode+"=1","tests/devsim.c","-o",tmp+"/"+mode]);
  const before=Buffer.from(raw);
  before[0x90001]^=1;
  writeFileSync(input,before);
  let safety;
  await run("CAPTURE",[input,"--dump",output],async(u,s,p)=>{
    const original=s.selectedLink;
    let first=true;
    s.selectedLink=async dev=>{
      if(!first)return original(dev);
      first=false;
      return {exchange:async()=>[0,16,0,1,0,0,64,0],close(){}};
    };
    safety=(await captureDevice(u,s,p,()=>{},()=>true)).bytes;
    assert.deepEqual(Buffer.from(safety.subarray(12,-32)),before);
  });
  assert.deepEqual(readFileSync(output),before);
  const target=await archive(raw);
  await requireMigrationBackup(safety.slice(),safety);
  await assert.rejects(requireMigrationBackup(target,safety),/just downloaded/);
  const boot=Buffer.from(raw);
  boot[0x110]^=1;
  await assert.rejects(restorePlan(await archive(boot),safety),/SPL/);
  const plan=await restorePlan(target,safety);
  assert.deepEqual(plan.changes,[0x90000]);
  assert.ok(plan.image.subarray(4096,4096+16384).every(x=>!x));
  const other=Buffer.from(raw);
  other[0xbe001]^=1;
  await assert.rejects(restorePlan(await archive(other),safety),/different device/);
  const bad=Buffer.from(raw);
  bad[0x4000+0x120+0x3b740+4]^=1;
  await assert.rejects(inspectDevice(await archive(bad)),/Damaged/);
  const write=pl=>(u,s,p)=>restoreDevice(u,s,p,pl,()=>{});
  const corrupt={...plan,image:plan.image.slice()};
  corrupt.image[4096+0x90001]^=1;
  await assert.rejects(run("RESTORE",[input,"--dump",output],write(corrupt)),/checksum/);
  assert.equal(readFileSync(output)[0x90001],before[0x90001]);
  await assert.rejects(run("RESTORE",[input,"--cut",cut],write(plan)),/USB disconnected/);
  await run("RESTORE",[cut,"--resume","--dump",output],write(plan));
  assert.deepEqual(readFileSync(output),raw);
  process.env.CUT_USER="1";
  const old=execFileSync("python3",["-c","import sys;sys.path.insert(0,'tests');import rom_recovery as r;sys.stdout.buffer.write(r.fixture(0x3a740))"],{maxBuffer:2**21});
  // Fixture generator may vary the config seed. Keep the physical head.
  raw.copy(old,0,0,0x4000);
  old.fill(21,0x90000,0x91000);
  const rollback=await restorePlan(await archive(old),safety);
  assert.ok(rollback.changes.includes(0x4000));
  await assert.rejects(run("RESTORE",[input,"--cut",cut],write(rollback)),/USB disconnected/);
  assert.equal(readFileSync(cut)[0x90000],21);
  assert.equal(readFileSync(cut)[0x90100],255);
  await assert.rejects(run("RESTORE",[cut,"--resume"],write(plan)),/Different recovery/);
  await run("RESTORE",[cut,"--resume","--dump",output],write(rollback));
  assert.deepEqual(readFileSync(output),old);
  console.log("PASS RAM services: staged capture, safe restore, interrupted write and restart");
} finally {rmSync(tmp,{recursive:true,force:true});}
