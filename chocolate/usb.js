// SPDX-License-Identifier: GPL-3.0-only
import {decode} from "./protocol.js?v=073";

export async function ports() {
  if (!navigator.requestMIDIAccess) throw Error("USB MIDI requires HTTPS and Chrome or Edge. Offline editing is available.");
  const access=await navigator.requestMIDIAccess({sysex:true});
  // Names only suggest a port pair. Never broadcast probes.
  const list=map=>[...map.values()].filter(p=>p.state==="connected" && !/bluetooth|\bble\b/i.test(p.name));
  const inputs=list(access.inputs),outputs=list(access.outputs);
  if (!inputs.length || !outputs.length) throw Error("No USB MIDI pair. Connect the controller in U mode.");
  const candidates=list=>list.filter(p=>/sinco|chocolate|footctrl|usb-midi/i.test(p.name));
  const ins=candidates(inputs),outs=candidates(outputs);
  const pair=ins.length===1 && outs.length===1 && ins[0].name===outs[0].name ? [ins[0],outs[0]] : null;
  return {inputs,outputs,pair};
}

export async function openUSB(input,output,lost,timeout=4000) {
  let pending=null,closed=false;
  function close() {
    if (closed) return;
    closed=true;
    input.onmidimessage=input.onstatechange=output.onstatechange=null;
    pending?.finish(Error("USB MIDI disconnected."));
    return Promise.allSettled([input.close(),output.close()]);
  }
  function check() {
    if (!closed && (input.state!=="connected" || output.state!=="connected")) {
      close();
      lost();
    }
  }
  try {
    await input.open();
    await output.open();
    input.onstatechange=output.onstatechange=check;
    check();
  } catch (error) {
    await close();
    throw error;
  }
  input.onmidimessage=event=>{
    if (!pending) return;
    const packet=decode(event.data);
    if (packet && packet.cmd===pending.cmd) pending.finish(null,packet.body);
  };
  function exchange(frame,cmd) {
    return new Promise((resolve,reject)=>{
      if (closed || pending) return reject(Error("USB MIDI disconnected or busy."));
      const timer=setTimeout(()=>pending.finish(Error("No valid reply. Check USB mode U and the MIDI ports.")),timeout);
      pending={cmd,finish(error,body) {
        clearTimeout(timer);
        pending=null;
        if (error) {
          // ACKs have no transaction ID. Discard the session after any timeout.
          close();
          reject(error);
        } else resolve(body);
      }};
      try { output.send(frame); }
      catch (error) { pending.finish(error); }
    });
  }
  return {exchange,close};
}
