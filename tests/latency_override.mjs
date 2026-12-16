// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {editorState,editorEdit,edit} from "../web/llfx.js";
import {pack7,unpack7} from "../web/pxota.js";
import {validPrefs} from "../web/storage.js";

for (let override=0;override<8;++override)
  assert.equal(validPrefs(0x43540065^(override<<17)),override<5);

// The same editor operation and capability bit travel over USB SysEx or BLE.
for (const wireless of [false,true]) {
  let supported=false, current=0, response;
  const dispatch=(header,data)=>{
    if (header[0]===35) {
      assert.equal(header[5],5);
      const state=new Uint8Array(132);
      state[19]=1; // preset FIXED 8
      state[25]=current ? 16 : 8;
      state[118]=11 | (supported ? 128 | (current<<4) : 0);
      return [0,...state];
    }
    assert.deepEqual(header.slice(5),[29,0]);
    assert.deepEqual([...data],[0,0,0,0,1]);
    current=data[4];
    return [0];
  };
  const pedal=wireless ? {async exchange(header,data) { return Uint8Array.from(dispatch(header,data)); }} : {
    send(frame) {
      const bytes=unpack7(frame.slice(1,-1));
      const header=bytes.slice(6,13), body=[...header,...dispatch(header,bytes.slice(13,-1))];
      response=[240,...pack7([0,89,73,body.length,0,0,...body,~body.reduce((sum,n)=>sum+n,0)&255]),247];
      return true;
    },
    async read() { return response; }
  };
  const readState=()=>editorState(pedal,false,false,false,false,null,true);
  assert.equal((await readState()).latencyOverride,undefined);
  supported=true;
  const before=await readState();
  assert.equal(before.latencyOverride,0);
  await editorEdit(pedal,before.rev,edit.latencyOverride,[1]);
  const after=await readState();
  assert.deepEqual([after.latencyOverride,after.latency,after.dma],[1,1,16]);
  assert.deepEqual([after.midiBpm,after.midiClock,after.midiThru],[1,1,1]);
}
console.log("PASS Latency Override on USB and BLE, legacy capability and raw settings word");
