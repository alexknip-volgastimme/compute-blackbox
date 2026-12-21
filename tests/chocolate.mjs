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
