// SPDX-License-Identifier: GPL-3.0-only
import {Updater} from "./pxota.js?v=web-recovery-1";
import {decodeUSBEditorEvent} from "./editor-events.js?v=events-1";

// Each page owns its connection. Identity, port pairing and actual SysEx
// transport are shared with the updater and LLFX client.
export function pedalSession(log, disconnected) {
  let updater, access;
  async function open() {
    if (!updater) {
      access=await navigator.requestMIDIAccess({sysex:true});
      updater=new Updater(access,log);
      access.onstatechange=({port})=>{ if (port.state==="disconnected") disconnected(port); };
    }
    return updater;
  }
  async function selectedLink(selected) {
    const dev=await updater.find(id=>id.text===selected.id.text);
    if (dev && dev.link.input.id===selected.inputId && dev.link.output.id===selected.outputId) return dev.link;
    dev?.link.close();
    throw new Error("Reconnect the selected pedal.");
  }
  function watchEvents(selected,listener) {
    const input=access?.inputs.get(selected.inputId);
    if (!input?.addEventListener) return;
    const receive=({data})=>{
      const event=decodeUSBEditorEvent(data);
      if (event) listener(event);
    };
    input.addEventListener("midimessage",receive);
    return ()=>input.removeEventListener("midimessage",receive);
  }
  return {open,selectedLink,watchEvents,connectedLink:selected=>updater.connectedLink(selected)};
}

// Both pages share the pedal's single SysEx command channel. A background
// refresh can skip a tick while another tab is writing firmware or Flash.
export function usePedal(action, skipBusy=false) {
  if (!navigator.locks) return action();
  return navigator.locks.request("compute-pedal-midi",{ifAvailable:skipBusy},lock=>lock ? action() : undefined);
}
