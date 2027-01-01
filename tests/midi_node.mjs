// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {nodeMidiAccess} from "../tools/midi-node.mjs";
import {selectedLink,handoff} from "../web/stock-midi.js";
import {Updater,pack7,HS_QUERY} from "../web/pxota.js";

function mock(platform) {
  const state={names:["USB-Midi"],generation:0,opened:new Set(),id:"BlackBox_020"};
  class Port {
    getPortCount() {return state.names.length;}
    getPortName(i) {return state.names[i];}
    openPort(i) {
      this.index=i;
      this.gen=state.generation;
      state.opened.add(this);
      if (state.fail) throw Error("open failed");
    }
    closePort() {state.opened.delete(this);}
  }
  class Input extends Port {
    ignoreTypes(...types) {assert.deepEqual(types,[false,true,true]);}
    on(event,fn) {assert.equal(event,"message");this.reply=fn;}
  }
  class Output extends Port {
    sendMessage(frame) {
      assert.deepEqual(frame,HS_QUERY);
      if (state.silent || this.gen!==state.generation) return;
      const data=[...new TextEncoder().encode(state.id.padEnd(27,"\0"))];
      for (const handle of state.opened) if (handle.index===this.index && handle.gen===this.gen)
        handle.reply?.(0,[240,...pack7([0,89,17,27,0,0,...data,~data.reduce((a,b)=>a+b,0)&255]),247]);
    }
  }
  const access=nodeMidiAccess({Input,Output},platform);
  const updater=new Updater(access,null,{poll:1});
  const first=kind=>[...access[kind].values()][0];
  const selected={input:first("inputs"),output:first("outputs"),id:{text:state.id}};
  return {state,access,updater,first,selected};
}

for (const platform of ["linux","darwin","win32"]) {
  const {state,access,updater,first,selected}=mock(platform);
  let link=await selectedLink(selected);
  const handles=[...state.opened];
  assert.equal(first("inputs"),selected.input);
  assert.equal(first("outputs"),selected.output);
  assert.deepEqual([...state.opened],handles);
  assert(link.send(HS_QUERY) && await link.read(30));
  link.close();
  const next=handoff(updater,selected);
  if (platform==="win32") {
    assert.equal(state.opened.size,0);
    for (const id of ["ota-COMPUTE-Factory_015","BlackBox_976","ota-OpenPocket_906","BlackBox_976"]) {
      state.id=id;
      state.generation++;
      const back=await next(id,100);
      assert.equal(back.input,selected.input);
      assert.equal(back.output,selected.output);
      link=await selectedLink(back);
      handles[0].reply(0,[240,247]); // stale native callback
      assert.equal(link.q.length,0);
      link.close();
    }
  } else assert.deepEqual([...state.opened],handles);
  state.names.unshift("Keys");
  state.generation++;
  first("inputs");first("outputs");
  link=await selectedLink({...selected,id:{text:state.id}});
  assert([...state.opened].every(h=>h.index===1));
  link.close();
  const follow=handoff(updater,selected);
  state.names=["Keys"];
  assert.equal(selected.input.state,"disconnected");
  await assert.rejects(follow(state.id,5),/Reconnect USB/);
  assert.equal(state.opened.size,0);
  state.names.push("COMPUTE");
  const renamed=await follow(state.id,100);
  assert.equal(renamed.input.name,"COMPUTE");
  state.names.push("COMPUTE");
  await assert.rejects(follow(state.id,50),/Reconnect USB/);
  await assert.rejects(renamed.input.open(),/Ambiguous/);
  access.close();
  assert.equal(state.opened.size,0);
}
{
  const {state,access,updater,selected}=mock("win32");
  state.fail=true;
  for (const port of [selected.input,selected.output]) {
    await assert.rejects(port.open(),/open failed/);
    assert.equal(port.connection,"closed");
    assert.equal(state.opened.size,0);
  }
  state.fail=false;
  state.silent=true;
  const follow=handoff(updater,selected);
  await assert.rejects(follow(state.id,10),/Reconnect USB/);
  state.silent=false;
  assert.equal((await follow(state.id,100)).id.text,state.id);
  access.close();
  assert.equal(state.opened.size,0);
}
console.log("PASS mock WinMM, CoreMIDI and ALSA: active link, stale callbacks, reboot, index, duplicates, open failures and timeout");
