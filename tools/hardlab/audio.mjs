// SPDX-License-Identifier: GPL-3.0-only
import {spawn} from "node:child_process";
import {join} from "node:path";
import {once} from "node:events";
import {createInterface} from "node:readline";
import assert from "node:assert/strict";
import {info} from "./diagnostic.mjs";

export function services({mode,rate}) {
  assert([48000,44100].includes(rate));
  assert(["capture","playback","duplex"].includes(mode));
  return (mode==="playback"?0:4|256) | (mode==="capture"?0:8|64);
}
export async function checkStream(d,a) {
  const s=await info(d.link);
  if(a.mode!=="capture") assert.equal(s.playbackRate,a.rate,"Playback rate");
  if(a.mode!=="playback") assert.equal(s.captureRate,a.rate,"Capture rate");
  return s;
}
export async function stream(a,dir) {
  services(a);
  const config={...a,save:a.save?join(dir,"capture.wav"):null};
  const child=spawn(process.env.HARDLAB_PYTHON||"python",[join(import.meta.dirname,"audio.py"),JSON.stringify(config)],
    {timeout:80000,windowsHide:true});
  const done=once(child,"close").catch(e=>[e.message]);
  let error="";
  child.stderr.on("data",b=>{error+=b;});
  child.stdin.on("error",()=>{});
  const lines=createInterface({input:child.stdout})[Symbol.asyncIterator]();
  if((await lines.next()).value!=="ready") {
    child.stdin.end();
    throw Error("WASAPI open failed "+(await done)[0]+" "+error);
  }
  return async()=>{
    child.stdin.end();
    const res=await lines.next();
    const [exit]=await done;
    assert.equal(exit,0,error);
    return JSON.parse(res.value);
  };
}
