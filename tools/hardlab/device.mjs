// SPDX-License-Identifier: GPL-3.0-only
import {createServer} from "node:net";
import {nodeMidiAccess} from "../midi-node.mjs";
import {readUsage} from "../../web/memory.js";
import {Updater, IS_OTA} from "../../web/pxota.js";
import {readFirmwareInfo} from "../../web/firmware-info.js";
import * as fx from "../../web/llfx.js";

export async function locked(action) {
  // Kernel-owned lock across worktrees. A dead process cannot leave it behind.
  const server=createServer(s=>s.destroy());
  await new Promise((ok,fail)=>server.once("error",fail).listen(
    process.platform==="win32" ? "\\\\.\\pipe\\COMPUTE-HARDLAB" : {host:"127.0.0.1",port:48657,exclusive:true},ok));
  try { return await action(); } finally { server.close(); }
}

export async function connect({identify,bare=false}={}) {
  const midi=(await import("@julusian/midi")).default;
  const raw=nodeMidiAccess(midi);
  const ports=side=>[...raw[side].values()].filter(p=>(/compute|black.?box|openpocket|ota-|m-vave/i.test(p.name) ||
    (bare || identify) && /hortator/i.test(p.name)) && !/bluetooth/i.test(p.name));
  const access=Object.fromEntries(["inputs","outputs"].map(side=>[side,{values(){
    const list=ports(side);
    if(list.length>1) throw Error("Multiple candidate USB ports. Connect one Black Box.");
    return list.values();
  }}]));
  const updater=new Updater(access,null,{perRequest:0});
  try {
    const dev=await updater.find(id=>id.model==="BlackBox" || IS_OTA(id));
    if(!dev) throw Error("No handshake. Check USB and close MIDI clients. Inputs: "+updater.seen());
    const {id,link}=dev;
    const identity={protocol:id.text,input:link.input.name,output:link.output.name,loader:IS_OTA(id)};
    if(!identity.loader && identify) identity.firmware=(await identify(link)).firmware;
    else if(!identity.loader) {
      const caps=await fx.effectCapabilities(link,true);
      identity.firmware=await readFirmwareInfo(link,caps.firmwareInfoAvailable,true);
      identity.capabilities={...caps,...await fx.executionCapabilities(link,true)};
    }
    return {dev,link,updater,identity,close:()=>raw.close()};
  } catch(e) { raw.close(); throw e; }
}

export const live=({link,identity})=>fx.liveState(link,null,true,identity.firmware.version);
export async function status(d) {
  const {link,identity}=d;
  const state=await live(d);
  const lib=await fx.installedEffects(link);
  const chain=state.ids.flatMap((id,i)=>id?[{slot:i+1,id,installed:lib.find(e=>e.id===id)}]:[]);
  const minimum=await fx.dmaMinimumStats(link);
  const diag=await fx.bluetoothDiagnostic(link,"dma");
  const {adaptive,history,timing,buildId,mode}=diag;
  const {dmaLines}=await import("../../web/dma-report.js");
  let storage;
  if(identity.firmware.layout==="LIB6") {
    const {free,revision,total,slack}=await readUsage(link);
    storage={free,revision,total,slack};
  }
  return {identity,state,chain,minimum,storage,buildId,mode,timing,dma:dmaLines(adaptive,null,[],history)};
}
