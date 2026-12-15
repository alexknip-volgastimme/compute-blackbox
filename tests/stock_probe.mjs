// SPDX-License-Identifier: GPL-3.0-only
// Web MIDI verifier against a running factory guest, through COMPUMULATOR.
import {spawn} from "node:child_process";
import {createInterface} from "node:readline";
import {once} from "node:events";
import assert from "node:assert/strict";
import {stockIdentity} from "../web/stock-midi.js";
import {verifyFactorySounds} from "../web/stock-sounds.js";

const proc=spawn(process.argv[2],[process.argv[3]],{stdio:["pipe","pipe","inherit"]});
const done=once(proc,"exit");
const replies=createInterface({input:proc.stdout})[Symbol.asyncIterator]();
const link={
  send(frame) { proc.stdin.write(JSON.stringify(frame)+"\n"); return true; },
  async read() {
    const {value,done}=await replies.next();
    assert(!done,"guest exited before the next reply");
    return JSON.parse(value);
  },
  drain(){},close(){}
};
try {
  const boot=await link.read();
  console.log(boot);
  assert(boot.product && boot.amp && boot.blocks && boot.irq && boot.rate===44100 && boot.dma===64);
  link.send([240,0,50,69,0,0,0,64,127,247]);
  const id=stockIdentity(await link.read());
  console.log(id);
  assert.equal(id.text,"BlackBox_020");
  let count=0;
  await verifyFactorySounds({find:async filter=>filter(id) && {id,link}},()=>{count++;});
  assert.equal(count,561);
  console.log("PASS V20 guest: handshake and all 560 MIDI sound reads");
} finally {
  proc.stdin.end();
  assert.equal((await done)[0],0);
}
