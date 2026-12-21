import assert from "node:assert/strict";
import {midiDefaults} from "../web/midi-defaults.js";
import {ID,SIZE,ADV,END,Draft,actions,at,slot,payload,assigned,sequence,loadSettings,parseSysEx} from "../web/chocolate/settings.js";
import {encode,decode,identify,readDevice,writeDevice,plan} from "../web/chocolate/protocol.js";
import {openUSB} from "../web/chocolate/usb.js";

// Observed CoreMIDI channel-roundtrip.json vectors, Chocolate Studio 2b21211
// (MIT, Matheus Monteiro and contributors, see web/NOTICE.txt). Other data synthetic.
for (const [value,hex] of [[1,"f000320949000000020200000010000000016e03f7"],
                            [0,"f000320949000000020200000010000000007003f7"]]) {
  const request=encode(34,[4,2,0,0,0,1,0,0,value]);
  assert.equal(Buffer.from(request).toString("hex"),hex);
  request[10]^=1;
  assert.equal(decode(request),null);
}
assert.deepEqual(decode(Buffer.from("f000320108000000007f01f7","hex")),{cmd:0,body:[0]});
assert.deepEqual(midiDefaults,[0,16,20,21,22,23,17,24]);
const original=new Uint8Array(SIZE);
original[11]=247;
original.fill(165,END,0x5c55);
original[at(7,3)+61]=1;
original[at(7,3)+65]=255; // PC spare
original[payload(ADV,0)+17]=212;
const one=new Draft();
one.template("Performance",0);
const existing=original.slice();
existing.set([7,6],0x5c57);
assert.deepEqual([...one.merge(existing).slice(0x5c57,0x5c59)],[7,6]);
one.put(0x5c57,2);
assert.deepEqual([...one.merge(existing).slice(0x5c57,0x5c59)],[2,0]);
const draft=new Draft();
draft.template("All",0);
const all=draft.merge(original);
assert.deepEqual([...all.slice(0,3)],[3,0,0]);
assert.deepEqual([...all.slice(12,18)],[11,1,0,11,0,127]);
assert.deepEqual([...all.slice(0x5c57,0x5c59)],[2,0]);
for (const [index,cc] of [16,16,16,16,20,21,18,19,22,23,17,24].entries()) {
  const s=at(index>>2,index%4);
  assert.equal(all[s],index<4 ? 0 : 2);
  assert.deepEqual([...all.slice(s+1,s+6)],[1,0,1,cc,index<4 ? index : 127]);
  assert.equal(sequence(all,s,1).length,index<4 ? 0 : 1);
  if (index>=4) assert.deepEqual([...all.slice(s+81,s+86)],[1,0,1,cc,0]);
  assert.equal(assigned(all,s),actions[index]);
}
assert.deepEqual(all.slice(at(3,0),0x5c55),original.slice(at(3,0),0x5c55));
assert.equal(all[11],247);
assert.equal(all[payload(ADV,0)+17],212);
const json=d=>new TextEncoder().encode(d.save());
assert.deepEqual(loadSettings(json(draft)).merge(original),all);
assert.deepEqual(loadSettings(json(new Draft(all))).bytes,all);
const full=loadSettings(all,true);
assert.deepEqual(full.bytes,all);
full.template("Presets",1);
assert.deepEqual(full.bytes.slice(ADV,at(1,0)),all.slice(ADV,at(1,0)));
assert.deepEqual(full.bytes.slice(at(2,0)),all.slice(at(2,0)));
assert.throws(()=>loadSettings(json(full).slice(0,200)));
assert.throws(()=>loadSettings(all.slice(1),true));
assert.throws(()=>loadSettings(new Uint8Array(SIZE).fill(255),true));
const invalid=all.slice();
invalid[11]=0;
assert.throws(()=>plan(all,invalid));
assert.equal(loadSettings(invalid,true).merge(all)[11],247);
for (let i=0;i<40;i++) {
  full.assign(ADV,actions.at(i-40));
  assert.deepEqual([...full.bytes.slice(ADV,ADV+5)],[0,1,0,0,i]);
}
for (const bad of ["F0 80 F7","F0 12","00 12 F7","F0 "+"00 ".repeat(126)+"F7"]) assert.throws(()=>parseSysEx(bad));
full.sysex(ADV,0,"F0 7D 20 F7");
assert.deepEqual([...full.merge(all).slice(ADV+161,ADV+166)],[4,240,125,32,247]);
const custom=full.merge(all);
custom.set([1,255],payload(ADV,0));
assert.throws(()=>plan(all,custom),/SysEx/);
const channelOnly=custom.slice();
channelOnly[2]=1;
assert.deepEqual(plan(custom,channelOnly),[[2,1]]);
assert.deepEqual(plan(original,all),[[13,80],[ADV,END-ADV],[12,1],[0x5c57,1],[0,1]]);
let device=original.slice(),writes=0,backup,corrupt=false,reject=false;
const fake={name:ID,async exchange(frame,cmd) {
  const packet=decode(frame), body=packet.body;
  if (packet.cmd===17) return Array.from(Buffer.from(this.name+"\0"));
  const p=body[1]+256*body[2], n=body[5]+256*body[6];
  assert.ok(body[0]===4 && p+n<=SIZE && n<=1024);
  if (cmd===35) return body.concat([...device.slice(p,p+n)]);
  assert.ok(backup);
  writes++;
  if (reject) return [1];
  device.set(body.slice(8),p);
  if (corrupt) device[11]^=1;
  return [0];
}};
for (const name of ["FootCtrl_030","BlackBox_972","FootCtrlPlus_016x","FootCtrlPlus_012"]) {
  fake.name=name;
  await assert.rejects(writeDevice(fake,original,all,()=>assert.fail()));
}
fake.name=ID;
assert.equal(await identify(fake),ID);
device[11]++;
await assert.rejects(writeDevice(fake,original,all,()=>assert.fail()),/changed/);
device=original.slice();
await assert.rejects(writeDevice(fake,original,all,()=>{throw Error("storage");}),/storage/);
assert.equal(writes,0);
assert.deepEqual(await writeDevice(fake,original,all,b=>backup=b),all);
assert.deepEqual(backup,original);
assert.equal(writes,18);
assert.deepEqual(await readDevice(fake),all);
const changed=all.slice();
changed[2]=15;
reject=true;
await assert.rejects(writeDevice(fake,all,changed,()=>{}),/rejected/);
assert.equal(writes,19);
reject=false;
corrupt=true;
await assert.rejects(writeDevice(fake,all,changed,()=>{}),/readback/);
const input={state:"connected",open(){},close(){}};
const usb=await openUSB(input,{...input,send(){}},()=>{},10);
const stalled=identify(usb);
await assert.rejects(identify(usb),/busy/);
await assert.rejects(stalled,/No valid reply/);
await assert.rejects(identify(usb),/disconnected/);
console.log("PASS Chocolate Plus vectors, templates, files, preservation, device checks, verified writes and timeout");

// Original Chocolate. Optionally check the public capture in place without
// redistributing it: node tests/chocolate.mjs path/to/mvave-chocolate-sysex/README.md
import {original as classic,validMidi,validate} from "../web/chocolate/settings.js";
import {readFileSync} from "node:fs";
import {createHash} from "node:crypto";
const sample=new Uint8Array(1858);
sample.set([7,0,32,1,33,1,34,1,35,1,44,0,1]);
sample[1842]=17;
if (process.argv[2]) {
  const capture=readFileSync(process.argv[2],"utf8");
  let offset=0,revision;
  for (const [hex] of capture.matchAll(/F0 (?:[0-7][A-F0-9]\s+)+F7/g)) {
    const packet=decode(Buffer.from(hex.replace(/\s/g,""),"hex"));
    if (packet?.cmd===17 && packet.body.length) revision=String.fromCharCode(...packet.body).split("\0")[0];
    if (packet?.cmd!==35 || packet.body.length<=8) continue;
    const a=packet.body;
    assert.equal(a[0],4);
    assert.equal(a[1]+256*a[2],offset);
    assert.equal(a[5]+256*a[6],a.length-8);
    sample.set(a.slice(8),offset);
    offset+=a.length-8;
  }
  assert.equal(revision,"FootCtrl_031");
  assert.equal(offset,1858);
  assert.equal(createHash("sha256").update(sample).digest("hex"),"dea579479c4c6f3a50fe7d7889e6e7e90e8dc9dd3713b6db5416ce5e2162505b");
  console.log("PASS cbix 612e107 identify and two offline read replies");
}
validate(sample);
const project=new Draft(null,classic.id);
assert.throws(()=>project.template("All",0));
assert.throws(()=>project.template("Scenes",1));
assert.throws(()=>project.merge(original));
assert.throws(()=>loadSettings(sample,true));
assert.throws(()=>loadSettings(json(new Draft(new Uint8Array(1858)))),/Blank/);
assert.throws(()=>new Draft(sample,ID));
assert.throws(()=>plan(sample,all));
for (const [name,numbers] of Object.entries({Scenes:[16,16,16,16],Performance:[20,21,18,19],Presets:[22,23,17,24]})) {
  project.template(name,0);
  const bytes=loadSettings(json(project)).merge(sample);
  assert.deepEqual([...bytes.slice(0,2)],[9,0]);
  assert.deepEqual(bytes.slice(2,12),sample.slice(2,12));
  assert.equal(bytes[12],0);
  assert.deepEqual([...bytes.slice(658,663)],[1,0,11,0,127]);
  assert.deepEqual(bytes.slice(663),sample.slice(663));
  for (let k=0;k<4;k++) {
    const s=13+k*161,scene=name==="Scenes";
    assert.equal(bytes[s],scene ? 0 : 2);
    assert.deepEqual([...bytes.slice(s+1,s+6)],[1,0,1,numbers[k],scene ? k : 127]);
    assert.deepEqual(sequence(bytes,s,0),[s+1]);
    assert.deepEqual(sequence(bytes,s,1),scene ? [] : [s+81]);
    if (!scene) assert.deepEqual([...bytes.slice(s+81,s+86)],[1,0,1,numbers[k],0]);
  }
}
project.sysex(13,0,"E0 00 50");
project.sysex(13,1,"F0 7D 01 F7");
project.pasteSwitch(496,project.copySwitch(13));
const customImage=project.merge(sample);
assert.deepEqual([...customImage.slice(1202,1206)],[3,224,0,80]);
assert.deepEqual([...customImage.slice(1714,1719)],[4,240,125,1,247]);
assert.deepEqual(customImage.slice(1842),sample.slice(1842));
for (const bad of [[240,247],[128,0],[192,128],[244],[0],[247]]) assert(!validMidi(bad));
for (const id of ["FootCtrl_030","FootCtrl_031"]) {
  let saved=null,flash=sample.slice(),nWrites=0,refuse=false;
  const reads=[];
  const port={async exchange(frame) {
    const {cmd,body:a}=decode(frame);
    if (cmd===17) return [...Buffer.from(id)];
    const p=a[1]+256*a[2],n=a[5]+256*a[6];
    assert.ok(a[0]===4 && !a[3] && !a[4] && !a[7] && n>0 && p+n<=1858);
    if (cmd===35) {
      assert.ok(n<=256);
      reads.push(n);
      return a.concat([...flash.slice(p,p+n)]);
    }
    assert.ok(saved && cmd===34 && n<=128 && a.length===8+n);
    nWrites++;
    if (refuse) return [1];
    flash.set(a.slice(8),p);
    return [0];
  }};
  assert.deepEqual(await readDevice(port),sample);
  assert.deepEqual(reads,[256,256,256,256,256,256,256,66]);
  await assert.rejects(writeDevice(port,original,all,()=>assert.fail()));
  assert.equal(reads.length,8);
  const save=b=>saved=json(new Draft(b,id));
  assert.deepEqual(await writeDevice(port,sample,customImage,save,id),customImage);
  const restore=loadSettings(saved);
  assert.equal(restore.id,id);
  const target=restore.merge(flash);
  assert.deepEqual(await writeDevice(port,flash.slice(),target,()=>{},id),target);
  assert.deepEqual(flash.slice(0,13),sample.slice(0,13));
  assert.deepEqual(flash.slice(1842),sample.slice(1842));
  refuse=true;
  const count=nWrites;
  await assert.rejects(writeDevice(port,flash.slice(),customImage,()=>{},id),/rejected/);
  assert.equal(nWrites,count+1);
  flash.fill(0); flash[1842]=1;
  await assert.rejects(readDevice(port),/Blank/);
  await assert.rejects(writeDevice(port,flash.slice(),project.merge(flash),()=>{},id),/Blank/);
  assert.equal(nWrites,count+1);
}
console.log("PASS original Chocolate templates, custom MIDI, backups, revision guards, bounds, rejection and blank RAM protection");
