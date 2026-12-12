// SPDX-License-Identifier: GPL-3.0-only
// Never check in a NOR image. With an optional private BIN, run the complete
// USB MIDI service against the supplied image inside a disposable simulator.
import {execFileSync} from "node:child_process";
import assert from "node:assert/strict";
import {existsSync,readFileSync,writeFileSync,mkdtempSync,rmSync} from "node:fs";
import {tmpdir} from "node:os";
import {Updater,m6SourceOK,matchingLoader,UPGRADE} from "../web/pxota.js?v=web-recovery-1";
import {expandLibrary,migrationPlan,restoreDevice,restorePlan,deviceArchive,inspectDevice} from "../web/recovery.js";
import {crc16,sha256hex,ufwEntries,logicalImage} from "../web/pxpkg.js";
import {simAccess} from "./simpedal.mjs";

const v1="BlackBox_972", v2="BlackBox_974";
assert.ok(!m6SourceOK({text:v1},v2) && !m6SourceOK({text:v2},v1) && m6SourceOK({text:v2},v2));
assert.ok(!matchingLoader({text:"ota-OpenPocket_902"},v2));
assert.ok(!m6SourceOK({text:"BlackBox_973"},v2) && !m6SourceOK({text:v2},"BlackBox_973"));
assert.ok(!matchingLoader({text:"ota-OpenPocket_903"},v2));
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
// Construct a full LIB3 directory. The old logical mapping must not shift.
const v20=Buffer.from(copy);
const oldDir=Buffer.alloc(2412);
copy.copy(oldDir,0,0xbf000,0xbf000+12+78*20);
oldDir.write("LIB3");
for (let i=0;i<114;i++) {
  oldDir[2294+i]=i+1;
  if (i<78) continue;
  const offset=12+20*i, id=0x74000001+i;
  const physical=i<102 ? 0xc7+i-78 : i<109 ? 0xe7+i-102 : 0xf6+i-109;
  file.writeUInt32LE(id,12);
  seal(file);
  file.copy(v20,physical*4096);
  oldDir.copy(oldDir,offset,12,32);
  oldDir.writeUInt32LE(id,offset);
  oldDir.writeUInt32LE(file.readUInt32LE(file.length-4),offset+12);
}
oldDir.writeUInt32LE(crc16(oldDir.subarray(4,-4)),2408);
for (const base of [0xbf000,0xc0000]) oldDir.copy(v20,base);
const converted=Buffer.from(expandLibrary(v20,true));
assert.deepEqual(converted.subarray(0xbf000+2892,0xbf000+2892+116),oldDir.subarray(2292,2408));
for(const i of [0xa4,...Array.from({length:20},(_,i)=>0xa6+i)]) {
  v20[i*4096+2]=0;
  assert.throws(()=>expandLibrary(v20,true),/Unexpected VM/);
  v20[i*4096+2]=255;
}
console.log("PASS full LIB3 migration, non-empty VM veto on all 21 sectors");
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
      (pos>=0xe7000 && pos<0xee000)||pos===0xe5000||(pos>=0xf0000 && pos<0xfd000));
    expected.set(plan.image.subarray(pos+4096,pos+8192),pos);
  }
  const check=path=>assert.equal(Buffer.compare(readFileSync(path),expected),0);
  const write=pl=>(u,s,p)=>restoreDevice(u,s,p,pl,()=>{});
  writeFileSync(input,raw);
  // A valid envelope with an incorrect source claim must still fail
  // before the loader erases any application or library sector.
  const forged={...plan,image:Buffer.from(plan.image)};
  forged.image.writeUInt32LE(3,48);
  seal(forged.image.subarray(0,4096));
  await assert.rejects(run("V1",[input,"--dump",output],write(forged)),/Protected data mismatch/);
  const rejected=readFileSync(output);
  for (const [a,b] of [[0,0xe0000],[0xe5000,0x100000]])
    assert.equal(Buffer.compare(raw.subarray(a,b),rejected.subarray(a,b)),0);
  process.env.CUT_USER="1";
  await assert.rejects(run("V1",[input,"--cut",cut],write(plan)),/USB disconnected/);
  assert.notEqual(Buffer.compare(readFileSync(cut).subarray(0xbf000,0xdf000),raw.subarray(0xbf000,0xdf000)),0);
  await assert.rejects(run("V1",[cut,"--resume"],write(forged)),/Different recovery/);
  await run("V1",[cut,"--resume","--dump",output],write(await migrationPlan(safety)));
  check(output);
  const updated=await archive(expected);
  assert.ok((await inspectDevice(updated)).expanded);
  const oldBinary="build/m12-unified-01/COMPUTE-0.2.2-m12-unified-01-BlackBox.fwsc";
  if (existsSync(oldBinary)) {
    const prior=Buffer.from(raw);
    const image=logicalImage(readFileSync(oldBinary));
    const app=ufwEntries(image).find(e=>e.name==="flash.bin");
    prior.set(image.subarray(app.off+0x4000,app.off+0x48000),0x4000);
    for(const [a,b] of [[0x48000,0x90000],[0xbf000,0xdf000],[0xe7000,0xee000],[0xf6000,0xfb000]])
      prior.set(v20.subarray(a,b),a);
    const upgrade=await migrationPlan(await archive(prior));
    assert.match(upgrade.summary,/114 objects/);
    const migrated=Buffer.from(prior);
    for (const pos of upgrade.changes) migrated.set(upgrade.image.subarray(pos+4096,pos+8192),pos);
    const reverse=await restorePlan(await archive(prior),await archive(migrated));
    assert.equal(reverse.product,"BlackBox_973");
    for (const pos of reverse.changes) migrated.set(reverse.image.subarray(pos+4096,pos+8192),pos);
    assert.deepEqual(migrated,prior);
    console.log("PASS 973 → 974 → 973 plan round trip");
  }
  assert.equal((await migrationPlan(updated)).changes.length,0);
  // Fill all 30 new sectors with distinct valid objects. Migration itself
  // would otherwise leave every VM page erased, hiding a broken downgrade.
  const filled=Buffer.from(expected);
  for(const [a,b] of [[0x48000,0x90000],[0xbf000,0xdf000],[0xe7000,0xee000],[0xf6000,0xfb000]])
    filled.set(converted.subarray(a,b),a);
  const added=[0xe5,0xf0,0xf1,0xf2,0xf3,0xf4,0xf5,0xfb,0xfc,0xa4,...Array.from({length:20},(_,i)=>0xa6+i)];
  const directory=filled.subarray(0xbf000,0xbf000+3044);
  for (const [k,page] of added.entries()) {
    const i=114+k, offset=12+20*i, id=0x74000001+i;
    file.writeUInt32LE(id,12);
    seal(file);
    file.copy(filled,page*4096);
    directory.copy(directory,offset,12,32);
    directory.writeUInt32LE(id,offset);
    directory.writeUInt32LE(file.readUInt32LE(file.length-4),offset+12);
    directory[2892+i+2]=i+1;
  }
  directory.writeUInt32LE(crc16(directory.subarray(4,-4)),3040);
  directory.copy(filled,0xc0000);
  const saturated=await archive(filled);
  assert.match((await migrationPlan(saturated)).summary,/144 objects.*0 KiB free/);
  const back=await restorePlan(safety,saturated);
  for (const page of added) assert.ok(back.changes.includes(page*4096));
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
  writeFileSync(input,filled);
  process.env.CUT_VM="1";
  await assert.rejects(run("V2",[input,"--cut",cut],write(back)),/USB disconnected/);
  assert.ok(readFileSync(cut).subarray(0xb9000,0xba000).every(x=>x===255));
  assert.ok(!readFileSync(cut).subarray(0xb8000,0xb9000).every(x=>x===255));
  delete process.env.CUT_VM;
  await run("V2",[cut,"--resume","--dump",output],write(back));
  assert.equal(Buffer.compare(readFileSync(output),raw),0);
  console.log("PASS full LIB4 downgrade interrupted in VM at B9000 and exact 1 MiB legacy restore");
} finally {rmSync(tmp,{recursive:true,force:true});}
