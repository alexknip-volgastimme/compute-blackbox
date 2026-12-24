// SPDX-License-Identifier: GPL-3.0-only
// Validate model USB replies at the editor boundary, independently of the ELF watches.
import {readFileSync} from "node:fs";
import assert from "node:assert/strict";
import {dirname,join} from "node:path";
import {unpack7} from "../../../web/pxota.js";
import {bluetoothDiagnostic} from "../../../web/llfx.js";
import {formatBluetoothReport} from "../../../web/bluetooth-report.js";

for (const path of process.argv.slice(2)) {
  const {usb,after,before}=JSON.parse(readFileSync(path));
  const pages=new Map();
  let token,freeze;
  for (const [i,message] of usb.midi_received.entries()) {
    const raw=unpack7(message.slice(1,-1));
    if (raw[6]!==58) continue;
    assert.equal(raw.length,7+raw[3]);
    assert.equal(raw.slice(6).reduce((a,b)=>a+b,0)&255,255);
    assert.equal(raw[13],0);
    const id=raw[11];
    if (id===1) { token=raw.slice(7,11); freeze=usb.midi_frames[i]; }
    assert.deepEqual(raw.slice(7,11),token);
    assert(!pages.has(id));
    pages.set(id,Uint8Array.from(raw.slice(13,-1)));
  }
  assert(pages.has(35));
  if (pages.has(10)) {
    // All six NOINIT entries were seeded. The writer finished entries 1 and 2
    // and added a peer on core 1 after the freeze but before the other pages.
    for (let slot=0;slot<6;++slot) {
      const raw=Uint8Array.from([...pages.get(10+2*slot).slice(1),...pages.get(11+2*slot).slice(1)]);
      assert.equal(raw.length,180);
      const view=new DataView(raw.buffer), stage=[3,1,2][slot%3];
      const prefix=[0,7,37,45][stage];
      for (let i=0;i<45;++i) {
        const expected=i===0 ? slot+1 : i===1 ? stage : i<prefix ? 1000+100*slot+i : 0;
        assert.equal(view.getUint32(i*4,true),expected);
      }
    }
    const peer=pages.get(22).slice(1);
    for (let i=0;i<29;++i) assert.equal(new DataView(peer.buffer).getUint32(i*4,true),i+1);
    assert(pages.get(23).every(x=>x===0));
    console.log("PASS six frozen exception frames and peer visibility",path);
    continue;
  }
  const link={async exchange(header) {
    assert.equal(header[0],58);
    assert(pages.has(header[5]),"missing page "+header[5]);
    return pages.get(header[5]);
  }};
  const d=await bluetoothDiagnostic(link);
  assert.equal(d.buildId,"bac5bd1b6d30");
  const p=d.adaptive,v=new DataView(p.buffer,p.byteOffset,p.byteLength);
  const u16=i=>v.getUint16(i,true);
  const mode=[6,5,4,3,7], sizes=[8,16,32,64,128];
  assert.equal(p[122],sizes[mode.indexOf(after.active_mode)]);
  assert.equal(p[122],d.recall.frames);
  assert.equal(u16(116),after["fx_live.enabled"]);
  assert.equal(u16(118),after.adaptive_services);
  assert.equal(u16(120),after.clock_domain);
  // A later check can change backoff after page 1. Replay independent
  // counter watches through the arrival of the first reply.
  const snapshot={...before};
  for (const line of readFileSync(join(dirname(path),"blocks.jsonl"),"utf8").trim().split("\n")) {
    const {end,counter_changes}=JSON.parse(line);
    if (end>freeze) break;
    Object.assign(snapshot,counter_changes);
  }
  assert.equal(p[124]&1,snapshot["dma_recovery.pending.count"]);
  assert.equal(p[125],snapshot["dma_recovery.backoff.count"]);
  assert.equal(v.getUint32(108,true),snapshot["runtime_deadline_misses.count"]);
  assert(d.recall.rx && d.recall.tx && d.recall.pairs);
  if (p[26]) {
    const index=sizes.indexOf(after["dma_admission.frames"]);
    const offset=28+12*index;
    assert(index>=0 && p[offset+9]&4);
    assert.equal(u16(offset+4),after["dma_admission.peak"]);
    assert.equal(u16(offset+6),after["dma_admission.interval"]);
    assert.equal(p[offset+11],Math.min(255,after["dma_admission.faults"]));
    assert.equal(p[17],after["dma_admission.selected"]);
    assert.equal(p[25],after["dma_admission.compatible"]);
  }
  if (p[27]&4) assert(after["dma6.faults"]>before["dma6.faults"]);
  console.log("PASS frozen DMA snapshot",path);
  console.log(formatBluetoothReport(d,{name:"model",id:{text:"COMPUMULATOR"}},"dma"));
}
