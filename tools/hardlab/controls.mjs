// SPDX-License-Identifier: GPL-3.0-only
import {readFileSync} from "node:fs";
import {createHash} from "node:crypto";
import {setTimeout as wait} from "node:timers/promises";
import assert from "node:assert/strict";
import * as fx from "../../web/llfx.js";
import {checkModule} from "../../web/module-library.js";
import {mixBytes,checkMix,validateRoute} from "../../web/split-merge.js";
import {live} from "./device.mjs";

export const modes=["minimal",8,16,32,64,128];
export const num=(x,max=255,min=0)=>{
  assert(Number.isInteger(x) && x>=min && x<=max,"Invalid integer "+x);
  return x;
};
export function binary(path) {
  const bytes=new Uint8Array(readFileSync(path));
  checkModule(bytes);
  const v=new DataView(bytes.buffer);
  return {id:v.getUint32(12,true),version:v.getUint32(16,true),
    sha256:createHash("sha256").update(bytes).digest("hex"),bytes};
}
export async function action(d,s,[cmd,x,y,z]) {
  const slot=()=>num(x,16,1)-1;
  let op,data,check;
  switch(cmd) {
  case "temp": op="temp"; data=[]; check=t=>t.active===254 && !t.ids.some(Boolean); break;
  case "preset": op="load"; data=[num(x,39)]; check=t=>t.active===x && !t.dirty; break;
  case "scene": op="scene"; data=[num(x,3)]; check=t=>t.scene===x; break;
  case "dma": {
    const i=num(modes.indexOf(x),5);
    op="latency"; data=[i,num(y??s.limit,90,50)];
    check=t=>t.latency===i && t.limit===data[1] && (!i || t.dma===x);
    break;
  }
  case "clock": op="overclock"; data=[num([360,"auto",396].indexOf(x),2)]; check=t=>t.overclock===data[0]; break;
  case "gate": op="gate"; data=[num(x,1),...s.gate.slice(1)]; check=t=>t.gate[0]===x; break;
  case "usb": op="usbRoutes"; data=[num(x,2),num(y,2)]; check=t=>t.usbSend===x && t.usbReturn===y; break;
  case "remove": op="remove"; data=[slot()]; check=t=>!t.ids[slot()]; break;
  case "parameter": {
    const p=(await fx.editorSlot(d.link,slot(),s.rev,true,true)).params[num(y,255)];
    assert(p && !p.readOnly,"Unavailable parameter");
    num(z,p.max,p.min);
    op="param"; data=[slot(),y,z&255,z>>8];
    check=async t=>(await fx.editorSlot(d.link,slot(),t.rev,true,true)).params[y].value===z;
    break;
  }
  case "bypass":
    op="enable"; data=[slot(),1-num(y,1)];
    check=t=>!!t.ids[slot()] && ((t.masks[t.scene]>>slot())&1)===data[1]; break;
  case "add": case "replace": {
    const e=(await fx.installedEffects(d.link)).find(m=>m.id===num(y,0xffffffff,1));
    assert(e && !e.damaged && !e.incompatible && e.version===z,"Package missing or wrong version: "+y);
    op=cmd; data=[...fx.le32(y),...fx.le32(e.generation),slot()];
    check=t=>t.ids[slot()]===y;
    break;
  }
  case "route": {
    op="route";
    if(!x) { data=[0]; check=t=>!t.parallel; break; }
    const {pre,mid,end,mode=3,mix,manual=0}=x;
    validateRoute(pre,mid,end,50);
    data=mixBytes({pre,mid,end,mode,mix,manual});
    checkMix(mode,data.slice(4,8),manual);
    check=t=>!!t.parallel && data.join()===mixBytes(t).join();
    break;
  }
  case "ram": case "install": {
    const m=binary(y), persistent=cmd==="install";
    assert.equal((await live(d)).rev,s.rev,"Concurrent edit");
    await fx.upload(d.link,m.bytes,slot()+1,false,persistent);
    const t=await live(d);
    if(persistent) {
      const entry=(await fx.installedEffects(d.link)).find(e=>e.id===m.id);
      assert(entry && entry.version===m.version && !entry.damaged && !entry.incompatible);
      const read=fx.resourceReader(d.link,entry);
      for(let i=0;i<m.bytes.length;i+=128) {
        const block=await read(i);
        assert.equal(block[0]+256*block[1],m.bytes.length);
        assert.deepEqual(block.subarray(2),m.bytes.subarray(i,i+128),"Library readback mismatch");
      }
    } else assert.equal(t.ids[slot()],m.id);
    assert(t.dma && !t.missing);
    return t;
  }
  default: throw Error("Unknown action "+cmd);
  }
  await fx.editorEdit(d.link,s.rev,fx.edit[op],data);
  let t=await live(d);
  if(!t.dma) { await wait(60); t=await live(d); }
  assert(t.dma && !t.missing && await check(t),"Readback failed for "+cmd+" (DMA "+t.dma+", preset "+t.active+")");
  return t;
}

export async function recall(d,b) {
  const s=b.baseline.state;
  let t=await live(d);
  if(t.rev!==s.rev || !t.dma) {
    assert(!s.dirty && s.active<40,"Original state cannot be recalled safely");
    if(!t.dma || t.active===254 && t.ids.some(Boolean)) t=await action(d,t,["temp"]);
    t=await action(d,t,["preset",s.active]);
    if(t.scene!==s.scene) t=await action(d,t,["scene",s.scene]);
  }
  for(const key of ["rev","active","scene","dirty","ids","masks","missing","parallel","pre","mid","end","mix","mode","latency","limit","gate","overclock","usbSend","usbReturn"])
    assert.deepEqual(t[key],s[key],"Original state mismatch: "+key);
  return t;
}
