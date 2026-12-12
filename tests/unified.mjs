// SPDX-License-Identifier: GPL-3.0-only
// Never check in a NOR image. With an optional private BIN, run the complete
// USB MIDI service against the supplied image inside a disposable simulator.
import {execFileSync} from "node:child_process";
import assert from "node:assert/strict";
import {readFileSync,writeFileSync,mkdtempSync,rmSync} from "node:fs";
import {tmpdir} from "node:os";
import {Updater,m6SourceOK,matchingLoader,UPGRADE} from "../web/pxota.js?v=web-recovery-1";
import {expandLibrary,migrationPlan,restoreDevice,restorePlan,deviceArchive,inspectDevice} from "../web/recovery.js";
import {crc16,sha256hex,logicalImage} from "../web/pxpkg.js";
import {simAccess} from "./simpedal.mjs";

const v1="BlackBox_972", v2="BlackBox_973";
assert.ok(!m6SourceOK({text:v1},v2) && !m6SourceOK({text:v2},v1) && m6SourceOK({text:v2},v2));
assert.ok(!matchingLoader({text:"ota-OpenPocket_902"},v2));
const full=Buffer.alloc(1<<20,255);
const dir=full.subarray(0x40000,0x40000+3216);
dir.fill(0);
dir.write("LIB2");
dir.writeUInt32LE(27,4);
dir.writeInt32LE(~27,8);
const file=readFileSync("web/modules/pedal-effects-v1/KENTAUR.llfx");
assert.ok(file.length<=3840);
function seal(b){
  let crc=-1;
  for (const x of b.subarray(0,-4)) {
    crc^=x;
    for(let i=0;i<8;i++) crc=(crc>>>1)^((crc&1)?0xedb88320:0);
  }
  b.writeUInt32LE(~crc>>>0,b.length-4);
}
for (let i=0;i<78;i++) {
  const offset=12+40*i;
  const id=0x74000001+i;
  file.writeUInt32LE(id,12);
  seal(file);
  file.copy(full,0x42000+4096*i);
  dir.writeUInt32LE(id,offset);
  dir.writeUInt32LE(file.readUInt32LE(16),offset+4);
  dir.writeUInt32LE(27,offset+8);
  dir.writeUInt32LE(file.readUInt32LE(file.length-4),offset+12);
  dir.writeUInt16LE(file.length,offset+16);
  dir[3134+i]=i+1;
}
dir.writeUInt32LE(crc16(dir.subarray(4,-4)),3212);
const copy=Buffer.from(expandLibrary(full));
assert.deepEqual(copy.subarray(0x48000,0xa3000),full.subarray(0x48000,0xa3000));
assert.deepEqual(copy.subarray(0xc1000,0xc7000),full.subarray(0x42000,0x48000));
assert.deepEqual(copy.subarray(0xbf000,0xc0000),copy.subarray(0xc0000,0xc1000));
full[0x42800]^=1;
assert.throws(()=>expandLibrary(full),/checksum/);
console.log("PASS full LIB2 migration, object validation and version gates");
if (!process.argv[2]) process.exit(0);
const raw=readFileSync(process.argv[2]);
assert.equal(raw.length,1<<20);
const tmp=mkdtempSync(tmpdir()+"/unified-");
globalThis.fetch=async url=>new Response(readFileSync("build/web-recovery/"+url.split("/").pop()));
const input=tmp+"/nor", cut=tmp+"/cut", output=tmp+"/out";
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
  for(const mode of ["V1","V2","OTA"])
    execFileSync("cc",["-O2","-DCOMPUTE_M6=1","-DRECOVERY_RESTORE="+Number(mode!=="OTA"),
        "-DCOMPUTE_UNIFIED="+Number(mode!=="V1"),"tests/devsim.c","-o",tmp+"/"+mode]);
  const safety=await archive(raw);
  const plan=await migrationPlan(safety);
  const invalid=Buffer.from(raw);
  invalid[0xdd010]^=1;
  await assert.rejects(migrationPlan(await archive(invalid)),/Unqualified/);
  const expected=Buffer.from(raw);
  for (const pos of plan.changes) {
    assert.ok((pos>=0x4000 && pos<0x48000)||(pos>=0xbf000 && pos<0xdf000)||
      (pos>=0xe7000 && pos<0xee000)||(pos>=0xf6000 && pos<0xfb000));
    expected.set(plan.image.subarray(pos+4096,pos+8192),pos);
  }
  const check=path=>assert.equal(Buffer.compare(readFileSync(path),expected),0);
  const write=pl=>(u,s,p)=>restoreDevice(u,s,p,pl,()=>{});
  writeFileSync(input,raw);
  process.env.CUT_USER="1";
  await assert.rejects(run("V1",[input,"--cut",cut],write(plan)),/USB disconnected/);
  assert.notEqual(Buffer.compare(readFileSync(cut).subarray(0xbf000,0xdf000),raw.subarray(0xbf000,0xdf000)),0);
  await run("V1",[cut,"--resume","--dump",output],write(await migrationPlan(safety)));
  check(output);
  const updated=await archive(expected);
  assert.ok((await inspectDevice(updated)).unified);
  assert.equal((await migrationPlan(updated)).changes.length,0);
  const back=await restorePlan(safety,updated);
  console.log("PASS interrupted upgrade, verified replay,",plan.summary);
  writeFileSync(input,expected);
  // Even an old browser which omits product gating cannot stage a legacy loader.
  const legacy=JSON.parse(readFileSync("build/m12-nor-dump-01/manifest.json")).packages[0];
  const old=logicalImage(readFileSync("build/m12-nor-dump-01/"+legacy.file));
  await run("OTA",[input,"--dump",output],async(u,s,p)=>{
    const link=await s.selectedLink(p);
    link.send(UPGRADE);
    assert.ok(!(await u.serve(link,old,0xe0000000,150)).finished);
    link.close();
  });
  check(output);
  const current=logicalImage(readFileSync("build/web-recovery/UNIFIED.fwsc"));
  const stale=Buffer.from(expected);
  stale[0x42000]^=1;
  writeFileSync(input,stale);
  await run("OTA",[input,"--dump",output],async u=>assert.equal(await u.install(current,v2),v2));
  check(output);
  console.log("PASS old writer refused and V2 OTA repaired a changed sector");
  writeFileSync(input,expected);
  await assert.rejects(run("V2",[input,"--cut",cut],write(back)),/USB disconnected/);
  await run("V2",[cut,"--resume","--dump",output],write(back));
  assert.equal(Buffer.compare(readFileSync(output),raw),0);
  console.log("PASS interrupted downgrade and exact 1 MiB legacy restore");
} finally {rmSync(tmp,{recursive:true,force:true});}
