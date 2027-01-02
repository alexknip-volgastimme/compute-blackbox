// SPDX-License-Identifier: GPL-3.0-only
import {edit,editorEdit,editorValues,le32,midiState,quickEdit} from "./llfx.js?v=dma-082";
import {destination,mixBytes} from "./split-merge.js?v=editor-081";

// Keep exactly one reversible edit. Never adopt a revision from a poll as a
// new base for an older edit. DMA size and meter readings are not identities.
export const stamp=({rev,bank,active,scene,library})=>({rev,bank,active,scene,library});
export const matches=(a,b)=>a && b && Object.keys(a).every(k=>a[k]===b[k]);
const changed=()=>Error("Pedal changed. Undo and redo cleared.");
const route=s=>!s.parallel ? [0] : s.mix ? mixBytes(s) : [1,s.pre,s.mid,s.end,s.balance];
const mapData=(row,m)=>m ? [row,m.slot,m.field,m.cc,m.custom,m.lo&255,m.lo>>8,m.hi&255,m.hi>>8] : [row];
const enabled=(s,i)=>+(!!(s.masks[s.scene] & (1<<i)));

export function historyShortcut(e) {
  if (e.defaultPrevented || e.isComposing || e.altKey || !(e.ctrlKey || e.metaKey) ||
      e.target?.isContentEditable || e.target?.closest?.('textarea,input:not([type=range]):not([type=checkbox]):not([type=radio]),[role=textbox]')) return;
  // Physical Z/Y also work with the Russian keyboard layout.
  const key=e.code || "Key"+e.key.toUpperCase();
  if (key==="KeyZ") return e.shiftKey ? "redo" : "toggle";
  if (key==="KeyY" && !e.shiftKey) return "redo";
}

export function historyStep(s,op,data,{params,midi}={}) {
  const [i,k]=data;
  let back;
  switch(op) {
    case edit.param: {
      const p=params?.[k];
      if (!p || p.readOnly) return;
      back=[i,k,p.value&255,p.value>>8];break;
    }
    case edit.enable: back=[i,enabled(s,i)];break;
    case edit.route: back=data.length===2 ? [2,s.mid] : route(s);break;
    case edit.move: {
      // Only invert a permutation if both the order and lane boundaries
      // are reversible by a single move. A gap is not a movable module.
      const next=destination(s,i,k);
      if (next.spare!==undefined) return;
      const inverse=destination({...s,...next},next.slot,i);
      if (inverse.slot!==i || inverse.spare!==undefined ||
          (s.parallel && ["pre","mid","end"].some(key=>inverse[key]!==s[key]))) return;
      back=[next.slot,i];break;
    }
    case edit.map: if(!midi || midi.maps[i]?.field===256)return;back=mapData(i,midi.maps[i]);break;
    case edit.gate: back=s.gate;break;
    case edit.bpm: back=[s.bpm];break;
    case edit.midiBpm: back=[s.midiBpm];break;
    case edit.latency: back=[s.latency,s.limit];break;
    case edit.name: back=[...new TextEncoder().encode(s.name)];break;
    case edit.usbRoutes: back=[s.usbSend,s.usbReturn];break;
    case edit.overclock: back=[s.overclock];break;
    case edit.longTapMute: back=[s.longTapMute];break;
    case edit.presetColor: back=[s.color];break;
    default: return;
  }
  return {before:stamp(s),undo:[op,[...back]],redo:[op,[...data]]};
}

// A clean saved sound already contains the full slot, opaque bytes, button
// bindings and all scenes. Never reload a preset over unsaved work.
export async function removedStep(link,s,op,data,entry,midi,page) {
  const i=op===edit.remove ? data[0] : data[8];
  if (!midi || midi.learn) return;
  const base={before:stamp(s),redo:[op,[...data]],slot:i};
  if (!s.dirty && s.active<40 && !s.missing && !s.scene && !midi?.recallScene)
    return {...base,undo:[edit.load,[s.active]]};
  if (!entry || entry.damaged || entry.incompatible || s.missing&(1<<i) ||
      midi.maps.some(m=>m?.slot===i && m.field===256)) return;
  const saved=await editorValues(link,i,s.rev);
  const maps=midi.maps.flatMap((m,row)=>m?.slot===i ? [mapData(row,m)] : []);
  const command=op===edit.remove ? edit.add : edit.replace;
  const scenes=s.masks.flatMap((mask,n)=>command===edit.add && n!==s.scene && (mask&(1<<i)) ? [n] : []);
  return {...base,undo:[command,[...le32(entry.id),...le32(entry.generation),i]],
    restore:{saved,maps,scenes,page,on:enabled(s,i)}};
}

// Recreate an unsaved slot using only revision-checked editor operations.
// Quick acknowledgements give the exact revision for the next command.
async function restoreSlot(link,s,item,read,valid) {
  const {slot:i,restore:{saved,maps,scenes,page,on}}=item;
  const original=s.scene;
  let rev=s.rev,scene=original;
  async function send(op,args) {
    if (!valid()) throw changed();
    const ack=await quickEdit(link,rev,op,args);
    rev=ack.rev;
    if (ack.scene!==(op===edit.scene ? args[0] : scene)) throw changed();
    scene=ack.scene;
  }
  if (enabled(s,i)!==on) await send(edit.enable,[i,on]);
  // Selectors may change the range or writability of another control.
  // Read back once per pass and never fire a read-only control.
  for (let pass=0;pass<3;++pass) {
    const live=await editorValues(link,i,rev);
    if (live.crc!==saved.crc || live.values.length!==saved.values.length) throw changed();
    if (live.signature===saved.signature) break;
    let written=false;
    for (const [k,p] of saved.values.entries()) {
      const q=live.values[k];
      if (p.readOnly || q.readOnly || p.value===q.value || p.value>q.max) continue;
      await send(edit.param,[i,k,p.value&255,p.value>>8]);
      written=true;
    }
    if (!written) break;
  }
  for (const bytes of maps) {
    const m=(await midiState(link,rev,page)).maps[bytes[0]];
    if (m && String(mapData(bytes[0],m))===String(bytes)) continue;
    if (m || !valid()) throw changed();
    await editorEdit(link,rev,edit.map,bytes);
    rev=(await read(link)).rev;
  }
  try {
    for (const n of scenes) {
      await send(edit.scene,[n]);
      await send(edit.enable,[i,1]);
    }
  } finally {
    if (scene!==original && valid()) await send(edit.scene,[original]);
  }
}

export async function replay(link,item,direction,read,valid) {
  const current=await read(link);
  if (!valid() || !matches(item.expected,current)) throw changed();
  if (link.demo && item.demo) {
    link.restore(current.rev,item.demo[direction]);
    return stamp(await read(link));
  }
  const [op,data]=item[direction];
  let result=current;
  async function send(command,bytes) {
    if (!valid()) throw changed();
    await editorEdit(link,result.rev,command,bytes);
    result=await read(link);
  }
  // An insertion can borrow an empty position from another lane. Put
  // the new block back in that gap before removing it, then restore edges.
  if (direction==="undo" && item.moveBack) await send(edit.move,item.moveBack);
  await send(op,data);
  if (direction==="undo" && item.route) await send(edit.route,item.route);
  if (direction==="redo" && item.moveAfter) await send(edit.move,item.moveAfter);
  if (direction==="undo" && item.restore) {
    const i=item.slot;
    if (!valid() || result.ids[i]!==new DataView(Uint8Array.from(data).buffer).getUint32(0,true) ||
        result.scene!==current.scene || result.active!==current.active || result.bank!==current.bank ||
        result.library!==current.library || result.ids.some((id,k)=>k!==i && id!==current.ids[k])) throw changed();
    await restoreSlot(link,result,item,read,valid);
    result=await read(link);
  }
  const target=direction==="undo" ? item.before : item.after;
  // Real ED_STATE revisions hash the whole working preset. Demo revisions
  // are sequential and therefore never equal an earlier revision.
  if (!valid() || (!link.demo && !matches(target,result)))
    throw Error("Could not verify the full edit. Check the pedal before saving.");
  return stamp(result);
}
