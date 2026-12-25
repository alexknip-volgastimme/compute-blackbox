// SPDX-License-Identifier: GPL-3.0-only
// Read the actual PI32 USB capture using the same functions as Sound Editor.
import {readFileSync} from "node:fs";
import assert from "node:assert/strict";
import {unpack7} from "../../../web/pxota.js";
import {bluetoothDiagnostic} from "../../../web/llfx.js";
import {formatBluetoothReport} from "../../../web/bluetooth-report.js";

assert(process.argv.length>2);
for (const path of process.argv.slice(2)) {
  const {usb,after}=JSON.parse(readFileSync(path));
  const pages=new Map();
  let token;
  for (const packet of usb.midi_received) {
    const raw=unpack7(packet.slice(1,-1));
    if (raw[6]!==58) continue;
    assert.equal(raw.length,7+raw[3]);
    assert.equal(raw.slice(6).reduce((a,b)=>a+b,0)&255,255);
    assert.equal(raw[13],0);
    const id=raw[11];
    if (id===1) token=raw.slice(7,11);
    assert.deepEqual(raw.slice(7,11),token);
    assert(!pages.has(id));
    pages.set(id,Uint8Array.from(raw.slice(13,-1)));
  }
  const link={async exchange(header) {
    assert.equal(header[0],58);
    assert(pages.has(header[5]),"missing page "+header[5]);
    return pages.get(header[5]);
  }};
  const d=await bluetoothDiagnostic(link);
  const file=d.buildId==="3e319356a2ed"?"manifest-3e319356a2ed.json":"manifest.json";
  assert.equal(d.buildId,JSON.parse(readFileSync("web/firmware/0.8.4-dma/"+file)).build);
  assert.equal(d.adaptive[122],d.recall.frames);
  assert.equal(d.adaptive[122],{6:8,5:16,4:32,3:64,7:128}[after.active_mode]);
  const load=d.history.findLast(p=>p[119]===2);
  assert(load && load[118]===1 && load[120]===0);
  assert.equal(load[18],d.adaptive[122]);
  const v=new DataView(load.buffer,load.byteOffset,load.byteLength);
  assert(v.getUint32(4,true) && v.getUint32(92,true)!==v.getUint32(4,true));
  assert.equal(v.getUint16(8,true),after["fx_live.enabled"]);
  assert.equal(v.getUint16(12,true),after.clock_domain);
  for (const scope of ["dma","full"]) {
    const text=formatBluetoothReport(d,{name:"model",id:{text:"COMPUMULATOR"}},scope);
    assert(text.includes("preset 1 → 2") && text.includes("Recent DMA decisions"));
    if (scope==="dma") console.log(text);
  }
  console.log("PASS USB journal, frozen pages, selected graph and both reports",path);
}
