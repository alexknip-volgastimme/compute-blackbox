// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {bluetoothDiagnostic} from "../web/llfx.js";
import {formatBluetoothReport} from "../web/bluetooth-report.js";
import {pack7, unpack7} from "../web/pxota.js";

const device={id:{text:"BlackBox_972"},name:"Black Box USB"};
const baseline=[0,11,19,15,3454,0xbbd001,0xbd000,15,0x1c045e8,0,6,0,58,0x20081];
const extra=[3,0x1c045e8,0x1c04004,0x1c045e8,0,0x1c045e8,0x1c04004,0,0x94bde712,0x6b4218ed,
  0x3b372f1f,0x3a39,0x0901,0x20081,0x20081,0x20081,0x40081,0x20081,0x20081,0];

function linkFor(answer) {
  let reply;
  return {
    send(frame) {
      const header=unpack7(frame.slice(1,-1)).slice(6,13);
      assert.equal(header[0],58);
      const {status=0,words=[],bytes=[]}=answer(header[5]);
      const body=[...header,status,...bytes];
      for (const word of words) for (let shift=0;shift<32;shift+=8) body.push((word>>>shift)&255);
      reply=[0xf0,...pack7([0,0x59,0x49,body.length,0,0,...body,~body.reduce((a,b)=>a+b,0)&255]),0xf7];
      return true;
    },
    async read() { return reply; }
  };
}
const modern=await bluetoothDiagnostic(linkFor(page=>{
  assert.equal(page,1);
  return {words:[...baseline,...extra]};
}));
const report=formatBluetoothReport(modern,device);
for (const value of ["E11 · BB END","0x00BBD001","0x0002FCBC","0x01C045E8","Probe 6 · band 58 · 0x00020081 (low)",
                      "Warning · VCO","DMA guard head 0x94BDE712","0x00000000"]) assert.ok(report.includes(value),value);
function calibrated(status) {
  return bluetoothDiagnostic(linkFor(page=>{
    assert.equal(page,1);
    return {words:[...baseline.slice(0,10),0,0x563412ff,0x402f,0x0010020a,1024,
      ...extra.slice(1,10),status,42000,0x0901,40,4000,31000,6000,2408,0x031ffc00,0x80037b7f]};
  }));
}
const measured=formatBluetoothReport(await calibrated(1),device);
assert.match(measured,/RF calibration · dynamic · trim 42000 µs · 2408 estimates/);
assert.match(measured,/18 \/ 52 \/ 86 · TX LO I \/ Q 47 \/ 64/);
assert.match(measured,/RX DC I \/ Q .*10 \/ -16/);
assert.match(measured,/TX gain I \/ Q 127 \/ 123 · phase 3 · DC I \/ Q 0 \/ -1/);
assert.doesNotMatch(measured,/Fixed-divider|Probe 1/);
assert.match(formatBluetoothReport(await calibrated(5),device),/factory VM187 fallback · TX IQ/);
assert.match(formatBluetoothReport(await calibrated(258),device),/neutral TX defaults/);
const pages=[];
const experimental=await bluetoothDiagnostic(linkFor(page=>{
  pages.push(page);
  if (page===1) return {words:[...baseline,7,...extra.slice(1)]};
  return {words:[1,1,7,9,2,2,3,0x94bde712,0x94bde712,0x6b4218ed,0,1,147,63,47,121,33,128,12000,2,...Array(12).fill(0x65646362)]};
}));
assert.deepEqual(pages,[1,2]);
const run=formatBluetoothReport(experimental,device);
for (const value of ["experimental start","event IRQ observed","IRQ45 9 · IRQ29 2","middle 0x94BDE712","calibrated bank fields 128/128","Divider thresholds 98 99 100 101"]) assert.ok(run.includes(value),value);
assert.match(formatBluetoothReport({...experimental,lutSource:1,calibration:2,advEvents:0},device),/using captured channel banks/);
const historyPages=[];
const full=await bluetoothDiagnostic(linkFor(page=>{
  historyPages.push(page);
  if (page===1) return {words:[...baseline,15,...extra.slice(1)]};
  const words=Array([0,0,32,15,23,34,15,23,9][page]).fill(0);
  if (page===4) words[0]=1;
  if (page===5) {words[0]=1;words[1]=13;words[3]=3;words[4]=14;words[6]=0x2fc40;words[14]=0x94bde712;}
  if (page===6) {words[0]=47;words[1]=105;words[2]=0x60081;words[3]=4;words[4]=285;}
  if (page===7) {words[1]=3;words[2]=1;words[16]=0x2050000;words[20]=4;}
  if (page===8) {words[0]=1;words[2]=0xdeadbeef;}
  return {words};
}));
assert.deepEqual(historyPages,[1,2,3,4,5,6,7,8]);
const security=await bluetoothDiagnostic(linkFor(page=>{
  if (page===1) return {words:[...baseline,512,...extra.slice(1)]};
  assert.equal(page,29);
  return {bytes:[2,10,18,0,0,0,0,0,0,1,0,1,0,0,1,0, 1,10,18,1,1,1,1,0,0,0,0,0,1,0,0,8]};
}));
const links=formatBluetoothReport(security,device);
assert.match(links,/Latest peripheral link #2.*[\s\S]*reused 1.*restored 1/);
assert.match(links,/Previous peripheral link #1 · disconnect 0x08[\s\S]*deferred 1 queued 1[\s\S]*key missing 1/);
const timed=await bluetoothDiagnostic(linkFor(page=>{
  if (page===1) return {words:[...baseline,256,...extra.slice(1)]};
  assert.equal(page,28);
  return {words:[35018,24000,1000,12000,45,2, 1,0,0,0,0,0,0,0,0,0,0,0, 1,1,8,1,45]};
}));
const timingText=formatBluetoothReport({...full,timing:timed.timing},device);
assert.match(timingText,/wall 1459.1 µs = BLE 417.4 µs \+ ALNK 1000.0 µs \+ TIMER5 41.7 µs/);
assert.match(timingText,/Maximum BLE own time · 500.0 µs/);
assert.match(timingText,/Last fault · late RX · DMA8 · start\/resume · during BLE IRQ 45/);
const recall=await bluetoothDiagnostic(linkFor(page=>{
  if (page===1) return {words:[...baseline,2048,...extra.slice(1)]};
  assert.equal(page,30);
  return {words:[-1,2,2,11,8510,1792,3,8,8,2,70,100,98,0,3200,3201,3188,1,1,0,-1]};
}));
const recallText=formatBluetoothReport(recall,device);
assert.match(recallText,/working preset → 3 · stage · status 11 · request 8510 · largest 1792 B · original reconstructed · retry status 8/);
assert.match(recallText,/RX \/ TX \/ pairs 3200 \/ 3201 \/ 3188 · PCM pre-DSP \/ output 1 \/ 0/);

const fullText=formatBluetoothReport(full,device);
for (const part of ["CPU1 online","Retained crash snapshot","0x0002FC40","0x94BDE712","before ACK","both comparator bits asserted",
                    "retained BAR","0x02050000","(watchdog)","Warm boot before rollback","0xDEADBEEF","After rollback"])
  assert.ok(fullText.includes(part),part);
assert.doesNotMatch(formatBluetoothReport(full,device,"bluetooth"),/Warm boot/);
assert.match(formatBluetoothReport(full,device,"cpu"),/CPU1 Diagnostics/);
const requests=[];
await assert.rejects(bluetoothDiagnostic(linkFor(page=>{
  requests.push(page);
  return {status:5};
})),error=>error.pedalStatus===5);
assert.deepEqual(requests,[1]);
await assert.rejects(bluetoothDiagnostic(linkFor(()=>({words:baseline}))),/length/);
const empty=formatBluetoothReport({...modern,samples:0,vcoSteps:0},device);
assert.match(empty,/samples unavailable/);
assert.doesNotMatch(empty,/Warning|DMA guard head/);

const journal=await bluetoothDiagnostic(linkFor(page=>{
  if (page===1) return {words:[...baseline,63,...extra.slice(1)]};
  if (page===9) return {words:[0,1,1,2,0,1,0,0]};
  if (page===25) return {bytes:[...new TextEncoder().encode("m9-unified-01")]};
  if (page===24) return {words:[7,1,0x496,...Array(30).fill(1)]};
  if (page>=22) return {words:[1,...Array(28).fill(0xc0ffee)]};
  if (page>=10) {
    const order=page===12 ? 2 : 1;
    return {words:page%2 ? Array(13).fill(0xdeadbeef) : [order,page===12 ? 1 : 3,...Array(30).fill(0x10203040)]};
  }
  return {words:Array([0,0,32,15,23,34,15,23,9][page]).fill(0)};
}));
const contexts=formatBluetoothReport(journal,device);
assert.match(contexts,/Build ID m9-unified-01/);
for (const part of ["Capture 1 · CPU0 · concurrent","Capture 1 · CPU1 · concurrent","Capture 2 · CPU0",
  "completed stage 1/3","RETS 0xDEADBEEF","r15 0x10203040","AXI_RD_INV_ID [0x01EEE370] 0xDEADBEEF",
  "CPU1 journal full","Peer CPU1 debug mirror","0x00C0FFEE","BSP fatal record","PC 0x00000496"]) assert.ok(contexts.includes(part),part);
assert.match(fullText,/Raw exception registers are unavailable over USB/);

for (const stage of [0,1,2]) {
  const snapshot=await bluetoothDiagnostic(linkFor(page=>{
    if (page===1) return {words:[...baseline,79,...extra.slice(1)]};
    if (page===26) return {words:[1,3,0xdead0040,stage,0x1c7bdac,0x2020f56,0x2020f56,0x3c28f56]};
    return {words:Array([0,0,32,15,23,34,15,23,9][page]).fill(0)};
  }));
  for (const scope of ["full","bluetooth"]) {
    const report=formatBluetoothReport(snapshot,device,scope);
    assert.match(report,/CPU0 scale return · First CPU0 exception · boot 3/);
    if (!stage) assert.match(report,/No complete entry sample/);
    if (stage===1) assert.match(report,/Before pop not captured/);
    if (stage===2) assert.match(report,/Before pop 0x03C28F56 · MISMATCH/);
    else assert.doesNotMatch(report,/0x03C28F56/);
  }
}

const bounded=await bluetoothDiagnostic(linkFor(page=>{
  if (page===1) return {words:[...baseline,143,...extra.slice(1)]};
  if (page===27) return {words:[3,3,0x1c081c8,0x1c73f88,16,0,0,0xffbc0043,2,0,21000,7400,2400,100]};
  return {words:Array([0,0,32,15,23,34,15,23,9][page]).fill(0)};
}));
const boundedText=formatBluetoothReport(bounded,device);
for (const part of ["Audio DMA · boot 3","pending pair","TX 0x01C73F88","count 16 words","CPU1 2400 / 100"])
  assert.ok(boundedText.includes(part),part);

const discovery=async bytes=>bluetoothDiagnostic(linkFor(page=>{
  if (page===1) return {words:[...baseline,4096,...extra.slice(1)]};
  assert.equal(page,31);
  return {bytes};
}));
const packet=new Uint8Array(102);
packet.set([3,1,247,1,12,12,27,27,24,0,4,0,0,0,0,0,1,1,18,17,5,0x13]);
packet.set([20,0,255,255,16,7,1,5,10,7],92);
packet.set([3,0,0,0,10,3,11,8,0,9],22);
const early=formatBluetoothReport(await discovery(packet),device);
assert.match(early,/link #3 · peer LL_TERMINATE_IND 0x13/);
assert.match(early,/MTU 247 · rejected 1 · lost before driver 1/);
assert.match(early,/Group Type 20–65535 .*error 0x0a · queued 1 driver 1 TX busy[\s\S]*Read handle 3 .*driver 0 lost/);
packet.fill(0,22);
packet[20]=1;
assert.match(formatBluetoothReport(await discovery(packet),device),/LL control RX \/ TX 0x0c \/ 0x0c[\s\S]*no requests/);
await assert.rejects(discovery(packet.slice(0,101)),/Incomplete Bluetooth discovery/);
const procedures=bytes=>bluetoothDiagnostic(linkFor(page=>{
  if (page===1) return {words:[...baseline,8192|4096,...extra.slice(1)]};
  if (page===31) return {bytes:packet};
  assert.equal(page,32);
  return {bytes};
}));
const ll=formatBluetoothReport(await procedures([
  45,1,3,1,19,12,12,0,0,255,4,4,3,1,
  210,15,2,3,34,21,20,1,0,14,2,2,0,0
]),device);
assert.match(ll,/LL link #3 · 3010 ms · peer LL_TERMINATE_IND 0x13 · ATT seen/);
assert.match(ll,/via IRQ45 3/);
assert.match(ll,/LL link #2 · 40500 ms · link loss \/ stack error 0x22 · ATT none/);
assert.match(ll,/Control RX \/ TX 0x15 \/ 0x14 · pending local \/ remote feature \/ none · queue head 0x0e/);
await assert.rejects(procedures(new Uint8Array(27)),/Incomplete Bluetooth procedure/);
const timing=bytes=>bluetoothDiagnostic(linkFor(page=>{
  if (page===1) return {words:[...baseline,32768|4096,...extra.slice(1)]};
  if (page===31) return {bytes:packet};
  assert.equal(page,34);
  return {bytes};
}));
const windowBytes=[48,0,44,1,162,0,1,3];
assert.match(formatBluetoothReport(await timing(windowBytes),device),
  /Initial interval 60 ms · SCA 1 \(≤250 ppm\) · supervision timeout 3000 ms · first post-sync RX window 162 µs/);
windowBytes[4]=0;
assert.match(formatBluetoothReport(await timing(windowBytes),device),/RX window not set/);
windowBytes[7]=2;
assert.doesNotMatch(formatBluetoothReport(await timing(windowBytes),device),/RX window/);
await assert.rejects(timing(new Uint8Array(7)),/Incomplete Bluetooth receive timing/);
const controller=bytes=>bluetoothDiagnostic(linkFor(page=>{
  if (page===1) return {words:[...baseline,16384|4096,...extra.slice(1)]};
  if (page===31) return {bytes:packet};
  assert.equal(page,33);
  return {bytes};
}));
const heldBytes=[
  161,2,1,0,160,2,160,2,161,2,160,2,155,2,0,0,0,0,0,0,
  4,16,0,7,2,1,0,3
];
const held=formatBluetoothReport(await controller(heldBytes),device);
assert.doesNotMatch(held,/Early LL_VERSION_IND/);
for (const [flags,result] of [[32,"skipped, TX busy or changing"],[128,"queued only"],[160,"loaded in TX0"],[192,"loaded in TX1"]]) {
  const data=heldBytes.slice();
  data[20]=flags|7;
  const report=formatBluetoothReport(await controller(data),device);
  assert.ok(report.includes("Early LL_VERSION_IND · "+result));
  assert.match(report,/first TXTOG 1 · free 1\/1 · recorded 0\/0/);
}
assert.match(held,/Controller · link #3 · no release observed/);
assert.match(held,/TX service calls 673 · via IRQ45 672 · both busy 672 · both busy with data pending 667/);
assert.match(held,/first TXTOG 0 · free 0\/1 · recorded 0\/0/);
assert.match(held,/Last TXTOG 0 · free 0\/0 · recorded 0\/1 · header lengths 0\/7/);
await assert.rejects(controller(new Uint8Array(27)),/Incomplete Bluetooth controller/);
console.log("PASS Bluetooth SysEx, discovery ring, raw comparator probes, unsupported pages and incomplete snapshots");

// Page 35 is opt-in. Recovering a different graph must not rewrite a saved rise.
const evidence=new Uint8Array(136);
const view=new DataView(evidence.buffer);
view.setUint32(0,7,true);
view.setUint32(4,0x76543210,true);
view.setUint16(12,360,true);
evidence.set([4,8,16,128,128,8,9,9,0,1,1,184,6,5],14);
for (const [i,reason] of [12,8,9,6,7].entries()) {
  const offset=28+i*12;
  view.setUint32(offset,3500,true);
  view.setUint16(offset+4,i>1 ? 33000 : 0,true);
  view.setUint16(offset+6,i>1 ? 4000<<i : 0,true);
  evidence.set([reason,i>1 ? 12 : i ? 4 : 0,90,0],offset+8);
}
view.setUint32(88,0x1234,true);
view.setUint16(96,2,true);
evidence.set([4,128],98);
view.setUint32(100,0xabcdef10,true);
evidence.set([8,8,0,0,0,8,80,0,64,0,0,0,14,8],122);
const adaptive=length=>linkFor(page=>{
  if (page===1) return {words:[...baseline,65536|1024,...extra.slice(1)]};
  assert.equal(page,35);
  return {bytes:evidence.slice(0,length)};
});
await assert.rejects(bluetoothDiagnostic(adaptive(135)),/Incomplete Adaptive DMA/);
const report082=await bluetoothDiagnostic(adaptive(136));
const text082=formatBluetoothReport(report082,device);
for (const term of ["Current · DMA8","0xabcdef10","Saved DMA rise #7","0x76543210","pressure + DMA fault",
  "no measured peak","temporary floor","no valid window","NAM miss","measured over budget","passed","trial rejected (see rows)"])
  assert(text082.includes(term),term);
assert(!text082.includes("Last RF operation") && !text082.includes("trial measured over budget"));
assert.match(formatBluetoothReport({},device,"dma"),/unavailable/);
view.setUint32(92,400,true);
assert.match(formatBluetoothReport(await bluetoothDiagnostic(adaptive(136)),device,"dma"),/rounded to 0%/);
evidence[98]=5;
view.setUint32(92,58000,true);
assert.match(formatBluetoothReport(await bluetoothDiagnostic(adaptive(136)),device,"dma"),/high load.*90%/);
console.log("PASS DMA event separation, capability, length, trial reasons and recovery decisions");

function logged(length=124,duplicate=false) {
  return linkFor(page=>{
    if (page===1) return {words:[...baseline,131072|65536|1024,...extra.slice(1)]};
    if (page===35) return {bytes:new Uint8Array(136)};
    assert(page>=36 && page<=43);
    const bytes=new Uint8Array(124),v=new DataView(bytes.buffer);
    if (page>=42) {
      bytes.set(evidence.slice(0,88));
      bytes[10]=4;
      bytes[28+9]|=32|64|128;
      v.setUint32(0,duplicate ? 42 : page,true);
      v.setUint32(88,5945,true);
      v.setUint32(92,0x76549810,true);
      bytes.set([64,16,16,8,3,5,2,1,6,(6<<2)|3,1,0],112);
    }
    return {bytes:bytes.slice(0,length)};
  });
}
for (const scope of ["dma","full"]) {
  const d=await bluetoothDiagnostic(logged(),scope);
  assert.equal(d.history.length,2);
  const text=formatBluetoothReport(d,device,scope);
  for (const part of ["#42 · 5945 ms","preset 2 → 1","0x76549810","admission/cursor","original resumed",
      "CPU1 online · busy","DMA128","No saved rise","LLFX cost cache","live slot peak","worker allowance",
      "probe blocked by USB / REAMP","measured sizes 4"]) assert(text.includes(part),part);
  assert(text.indexOf("#42")<text.indexOf("#43"));
}
await assert.rejects(bluetoothDiagnostic(logged(123)),/Incomplete DMA history/);
await assert.rejects(bluetoothDiagnostic(logged(124,true)),/Inconsistent DMA history/);
console.log("PASS frozen DMA history in both views, slot, refusal, rollback, chronology and truncated page");

for (const expireTwice of [false,true]) {
  let snapshots=0;
  const changing=linkFor(page=>{
    if (page===1) {
      ++snapshots;
      return {words:[...baseline,131072|65536|1024,...extra.slice(1)]};
    }
    if (page===35) return {bytes:new Uint8Array(136)};
    if (page===38 && (expireTwice || snapshots===1)) return {status:5};
    const bytes=new Uint8Array(124);
    new DataView(bytes.buffer).setUint32(0,100*snapshots+page,true);
    return {bytes};
  });
  const result=bluetoothDiagnostic(changing,"dma");
  if (expireTwice) await assert.rejects(result,/DMA history changed/);
  else assert.deepEqual((await result).history.map(row=>row[0]),[236,237,238,239,240,241,242,243]);
  assert.equal(snapshots,2);
}
console.log("PASS bounded history restart without mixing snapshots");
