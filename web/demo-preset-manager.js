// SPDX-License-Identifier: GPL-3.0-only
import {edit,editorEdit,le32,presetNumber,readPreset,storageRequest,writePreset} from "./llfx.js?v=lib6-1";
import {makeLLB,parseLLB,readBanks,exportPositions} from "./preset-banks.js?v=lib6-1";
import {demoDialogs} from "./demo-ui.js";
import {presetColor} from "./preset-colors.js";
import {presetFile} from "./lib6.js";
import {crc16} from "./pxpkg.js";

const encode=new TextEncoder(), decode=new TextDecoder();
const validName=name=>/^[ -~]{0,16}$/.test(name);
const nameOffset=i=>53+24*i;
export const presetName=record=>decode.decode(Uint8Array.from({length:16},(_,i)=>record[nameOffset(i)])).split("\0")[0];
export const nameBytes=name=>encode.encode(name);
export function renameRecord(record,name) {
  const result=record.slice(), bytes=nameBytes(name);
  for (let i=0;i<16;++i) result[nameOffset(i)]=bytes[i]??0;
  return result;
}

export async function renameSavedPreset(link,readState,expected,slot,name,{fromTitle}={}) {
  const check=async()=>{
    const now=await readState(link);
    if (now.bank!==expected.bank || (fromTitle && now.active!==slot))
      throw Error("Preset changed. Open its name again.");
    return now;
  };
  await check();
  // On LIB6 read the last played scene along with the portable sound.
  const file=await readPreset(link,slot+1,expected.bank,45,link.demo);
  const oldName=presetName(file.subarray(8,-4));
  if (name!==oldName) {
    file.set(renameRecord(file.subarray(8,-4),name),8);
    new DataView(file.buffer).setUint32(file.length-4,crc16(file.subarray(4,-4)),true);
    await check();
    await writePreset(link,slot+1,expected.bank,file);
  }
  const live=await readState(link);
  if (live.active===slot && live.name!==name && (fromTitle || live.name===oldName))
    await editorEdit(link,live.rev,edit.name,nameBytes(name));
}

function sameRecord(a,b) {
  return a===b || !!(a && b && a.length===b.length && a.every((byte,i)=>byte===b[i]));
}
function sameSound(a,b) {
  return sameRecord(a,b) || !!(a && b && sameRecord(renameRecord(a,""),renameRecord(b,"")));
}
function withScene(record,scene) {
  const copy=record.slice();
  copy[424]=(copy[424]&252)|scene;
  return copy;
}
function sameBank(row,other) {
  return row.active===other.index && row.index===other.index && row.uid===other.uid && row.name===other.name;
}

export async function readPresetBank(link,readState) {
  const banks=await readBanks(link), row=banks[banks[0].active];
  const state=await readState(link);
  if (!row.uid || !row.wide || state.rev!==row.rev)
    throw Error("Current bank changed. Reopen Manage presets.");
  const positions=await exportPositions(link,row);
  const live=await readState(link);
  if (live.bank!==state.bank || live.rev!==state.rev) throw Error("Current bank changed. Reopen Manage presets.");
  return {row,state,positions};
}

// Overwrites use the bank's spare page. Delete before filling empty addresses
// so a move can also work with zero free pages, even in a full bank.
export function planPresetWrites(row,original,positions) {
  if (Math.ceil(positions.filter(Boolean).length/3)>row.pages+row.free)
    throw Error("Not enough free memory in the pedal to apply these changes.");
  const overwrite=[],remove=[],insert=[];
  positions.forEach((record,slot)=>{
    if (sameRecord(record,original[slot])) return;
    if (!record) remove.push(slot);
    else (original[slot] ? overwrite : insert).push(slot);
  });
  return [...overwrite,...remove,...insert];
}

export async function applyPresetBank(link,readState,snapshot,positions,selection,{
  beforeWrite,progress,checkpoint,relocated=false,followScene=false,restoreScene
}={}) {
  const getCurrent=async()=>{
    checkpoint?.();
    const live=await readState(link), row=(await readBanks(link))[snapshot.row.index];
    if (!sameBank(row,snapshot.row) || row.rev!==live.rev)
      throw Error("Current bank changed. Reopen Manage presets.");
    return {live,row};
  };
  let {live,row}=await getCurrent();
  if (live.bank!==snapshot.state.bank || live.active!==snapshot.state.active)
    throw Error("Current bank or active preset changed. Reopen Manage presets.");
  const oldSlot=live.active, oldScene=live.scene;
  if (oldSlot<40 && !snapshot.positions[oldSlot]) throw Error("The active preset is missing from the bank.");
  const replaceActive=oldSlot<40 && !sameSound(snapshot.positions[oldSlot],positions[oldSlot]);
  const switchSound=relocated || replaceActive || (oldSlot!==selection && (oldSlot<40 || selection<40));
  if (switchSound && (live.dirty || row.dirty))
    throw Error("Save or discard the current sound edits before moving, removing or replacing the active preset.");
  const activeChanges=selection!==oldSlot || !sameRecord(positions[oldSlot],snapshot.positions[oldSlot]);
  if (followScene && activeChanges && oldScene!==(snapshot.positions[oldSlot][424]&3)) {
    // Recall or TEMP can flush a pending Last Used scene, and a write clears
    // that pending flag. Keep the pedal's effective scene when rewriting
    // the active preset, including when the draft only changes its name.
    const file=await readPreset(link,oldSlot+1,live.bank,45);
    positions=positions.slice();
    positions[selection]=withScene(positions[selection],file[432]&3);
  }
  const steps=planPresetWrites(row,snapshot.positions,positions);
  if (!steps.length && !switchSound) return false;
  await beforeWrite?.(live,positions);
  async function check(expected) {
    const next=await getCurrent();
    if (next.live.bank!==expected.bank || next.live.rev!==expected.rev)
      throw Error("The pedal changed during the operation.");
    return next;
  }
  async function editCurrent(op,data) {
    await check(live);
    await editorEdit(link,live.rev,op,data);
    ({live,row}=await getCurrent());
  }
  async function writeSlot(slot,record) {
    const expected=live;
    const {row:bank}=await check(expected);
    if (record) await writePreset(link,slot+1,expected.bank,presetFile(record));
    else await storageRequest(link,67,0,[5,bank.index,...le32(bank.rev),...le32(bank.uid),slot],1);
    ({live,row}=await getCurrent());
    if (live.bank===expected.bank+1 && live.active===expected.active) return true;
    if (record && live.bank===expected.bank && live.rev===expected.rev) return false;
    throw Error("The pedal changed during the operation.");
  }
  // The pedal refuses to delete its active slot. Park a clean working sound
  // on TEMP until its destination exists, including moves at full capacity.
  if (switchSound && oldSlot<40) await editCurrent(edit.temp,[]);
  for (const [index,slot] of steps.entries()) {
    progress?.(`Writing slot ${presetNumber(slot)} · ${index+1}/${steps.length}`);
    const previous=snapshot.positions[slot], next=positions[slot];
    if (await writeSlot(slot,next)) continue;
    // Firmware can acknowledge an identical underlying record while its
    // Last Used journal still supplies a different scene for this slot.
    // Flatten that journal entry without changing the visible record,
    // then write the requested scene.
    if (!previous || !sameRecord(withScene(previous,next[424]&3),next) ||
        !await writeSlot(slot,previous) || !await writeSlot(slot,next))
      throw Error("Could not verify the updated preset.");
  }
  if (switchSound && selection<40) {
    await editCurrent(edit.load,[selection]);
    const scene=followScene ? oldScene : restoreScene;
    if (scene!==undefined && scene!==live.scene) await editCurrent(edit.scene,[scene]);
  }
  if (!switchSound && oldSlot<40 && steps.includes(oldSlot)) {
    const oldName=presetName(snapshot.positions[oldSlot]), name=presetName(positions[oldSlot]);
    if (live.name===oldName && name!==oldName) await editCurrent(edit.name,nameBytes(name));
  }
  if (row.count!==positions.filter(Boolean).length || (selection<40 && live.active!==selection))
    throw Error("Could not verify the updated bank.");
  return true;
}

function element(tag,props,...children) {
  const node=Object.assign(document.createElement(tag),props);
  node.append(...children);
  return node;
}

// Use the same keyboard and touch behavior for the sidebar and inline names.
export function bindPresetName(input,start) {
  input.enterKeyHint="done";
  input.spellcheck=false;
  let edit;
  input.onfocus=()=>{edit=start();};
  input.oninput=()=>input.setCustomValidity("");
  function finish(save,focus) {
    if (!edit) return;
    const {name,commit,close}=edit;
    const value=input.value;
    if (save && !validName(value)) {
      if (focus) {
        input.setCustomValidity("Use up to 16 printable ASCII characters.");
        input.reportValidity();
        return;
      }
      save=false;
    }
    // Replacing a focused input can itself dispatch blur.
    edit=null;
    input.setCustomValidity("");
    if (!save) input.value=name;
    close(focus);
    if (save && value!==name) commit(value);
  }
  input.onblur=()=>finish(true,false);
  input.onkeydown=e=>{
    if (e.isComposing || !["Enter","Escape"].includes(e.key)) return;
    e.preventDefault();
    e.stopPropagation();
    finish(e.key==="Enter",true);
  };
  return ()=>finish(false,false);
}

export function inlinePresetName(trigger,name,commit) {
  const input=element("input",{className:"preset-inline",value:name,maxLength:16,autocomplete:"off",
    ariaLabel:"Preset name"});
  const cancel=bindPresetName(input,()=>({name,commit,close(focus) {
    input.replaceWith(trigger);
    if (focus) trigger.focus({preventScroll:true});
  }}));
  trigger.replaceWith(input);
  input.focus({preventScroll:true});
  input.select();
  return cancel;
}

export function managePresets($,transact,readState,saveFile) {
  const dialog=$("manage-presets"), list=$("manage-preset-slots");
  const fieldset=$("manage-preset-controls"), message=$("manage-preset-status");
  const recoveryView=$("manage-preset-recovery"), backup=$("manage-preset-backup");
  const restore=$("manage-preset-restore"), keep=$("manage-preset-keep"), cancel=$("manage-preset-cancel");
  const apply=$("manage-preset-apply"), target=$("manage-preset-move");
  const rename=$("manage-preset-rename"), duplicate=$("manage-preset-copy");
  const remove=$("manage-preset-delete"), compact=$("manage-preset-compact");
  const opener=$("open-manage-presets");
  const selection=new Set();
  let snapshot,draft,palette,key,journal,busy=false,drag=null,drop=null,closeName=null,session=0;
  const position=()=>selection.size===1 ? selection.values().next().value : null;
  const label=i=>presetNumber(i)+" · "+(draft?.[i] ? (presetName(draft[i].record)||"Untitled") : "Empty");
  const report=text=>{message.textContent=text;};
  const read=link=>readPresetBank(link,readState);
  function buttons() {
    const hasOne=position()!==null;
    const free=draft?.findIndex(row=>!row)??-1;
    const active=snapshot?.state.active;
    const changed=draft && (draft.some((entry,i)=>!sameRecord(entry?.record??null,snapshot.positions[i])) ||
      (active<40 && draft[active]?.origin!==active));
    fieldset.disabled=busy || !draft || !!journal;
    remove.disabled=!selection.size;
    rename.disabled=target.disabled=!hasOne;
    duplicate.disabled=!hasOne || free<0;
    duplicate.title=free<0 ? "All 40 slots are occupied" : "Duplicate into the first empty slot";
    compact.disabled=!draft?.some((row,i)=>row && draft.slice(0,i).includes(null));
    apply.disabled=busy || !changed || !!journal;
    cancel.disabled=busy;
    backup.disabled=keep.disabled=busy;
    restore.disabled=busy || journal?.uid!==snapshot?.row.uid || journal?.name!==snapshot?.row.name;
    recoveryView.hidden=!journal;
  }
  function render(focusSlot) {
    closeName?.();
    const scroll=list.scrollTop;
    list.replaceChildren(...(draft??Array(40).fill(null)).map((row,slot)=>{
      const pick=element("input",{type:"checkbox",checked:selection.has(slot),disabled:!row,
        ariaLabel:"Select "+label(slot),onchange:()=>{
          if (pick.checked) selection.add(slot);
          else selection.delete(slot);
          buttons();
          updateTargets();
        }});
      const name=element("button",{type:"button",className:"manage-preset-name",textContent:label(slot),
        disabled:!row,draggable:!!row,onclick:()=>{
          if (selection.has(slot)) selection.delete(slot);
          else selection.add(slot);
          pick.checked=selection.has(slot);
          buttons();
          updateTargets();
        },ondblclick:()=>editName(slot)});
      if (row) name.style.color=palette[presetColor(row.record)]??"";
      const item=element("li",{className:"manage-preset-slot"},pick,name);
      item.dataset.slot=slot;
      if (row && row.origin===snapshot.state.active) item.setAttribute("aria-current","true");
      name.ondragstart=e=>{
        drag=slot;
        e.dataTransfer.effectAllowed="move";
        e.dataTransfer.setData("text/plain",String(slot));
        name.classList.add("dragging");
      };
      name.ondragend=clearDrag;
      item.ondragover=e=>{
        if (drag===null || drag===slot) return;
        e.preventDefault();
        e.dataTransfer.dropEffect="move";
        drop?.classList.remove("drop-target");
        drop=item;
        drop.classList.add("drop-target");
      };
      item.ondragleave=e=>{
        if (drop===item && !item.contains(e.relatedTarget)) {
          item.classList.remove("drop-target");
          drop=null;
        }
      };
      item.ondrop=e=>{
        if (drag===null || drag===slot) return;
        e.preventDefault();
        move(drag,slot);
      };
      return item;
    }));
    list.scrollTop=scroll;
    if (focusSlot!==undefined) list.children[focusSlot]?.querySelector("button")?.focus({preventScroll:true});
    updateTargets();
    buttons();
  }
  function updateTargets() {
    target.replaceChildren(new Option("Move to slot…",""),
      ...draft.flatMap((_,i)=>i===position() ? [] : [new Option(label(i),i)]));
  }
  function clearDrag() {
    list.querySelector(".dragging")?.classList.remove("dragging");
    drop?.classList.remove("drop-target");
    drop=drag=null;
  }
  function move(from,to) {
    clearDrag();
    [draft[from],draft[to]]=[draft[to],draft[from]];
    const selectedFrom=selection.delete(from), selectedTo=selection.delete(to);
    if (selectedFrom) selection.add(to);
    if (selectedTo) selection.add(from);
    render(to);
  }
  function editName(slot) {
    closeName?.();
    const entry=draft[slot];
    const item=list.children[slot], button=item.querySelector("button");
    closeName=inlinePresetName(button,presetName(entry.record),name=>{
      entry.record=renameRecord(entry.record,name);
      button.textContent=label(slot);
      item.querySelector("input").ariaLabel="Select "+label(slot);
      updateTargets();
      buttons();
    });
  }
  rename.onclick=()=>editName(position());
  duplicate.onclick=()=>{
    const slot=draft.findIndex(row=>!row);
    draft[slot]={origin:null,record:draft[position()].record};
    selection.clear();
    selection.add(slot);
    render(slot);
    list.children[slot].scrollIntoView({block:"nearest"});
  };
  remove.onclick=()=>{
    for (const slot of selection) draft[slot]=null;
    selection.clear();
    render();
  };
  compact.onclick=()=>{
    const picked=new Set([...selection].map(slot=>draft[slot]));
    draft=draft.filter(Boolean);
    selection.clear();
    draft.forEach((row,i)=>{if (picked.has(row)) selection.add(i);});
    draft.push(...Array(40-draft.length).fill(null));
    render();
  };
  target.onchange=()=>{if (target.value!=="") move(position(),Number(target.value));};
  cancel.onclick=()=>dialog.close();
  dialog.oncancel=e=>{if (busy) e.preventDefault();};
  dialog.onclose=clearDrag;

  function start(colors) {
    if (dialog.open) return;
    const token=++session;
    palette=colors;
    snapshot=draft=journal=null;
    selection.clear();
    $("manage-preset-bank").textContent="";
    list.replaceChildren();
    report("Reading preset bank…");
    busy=true;
    buttons();
    dialog.showModal();
    transact(async link=>{
      const data=await read(link);
      if (token!==session) return;
      snapshot=data;
      draft=data.positions.map((record,i)=>record && {origin:i,record});
      key="compute-preset-recovery-v1/demo/"+data.row.index+"/"+data.row.uid;
      $("manage-preset-bank").textContent=snapshot.row.name;
      render();
      const saved=localStorage.getItem(key);
      journal=saved ? JSON.parse(saved) : null;
      report(journal ? "A previous demo write may be incomplete. Restore the original bank from the saved backup." : "");
    },(text,error)=>{if (error && token===session) report(text);})?.finally(()=>{
      if (token!==session) return;
      busy=false;
      buttons();
      cancel.focus();
    });
  }
  function run(action) {
    const token=session;
    busy=true;
    buttons();
    transact(action,(text,error)=>{if (error && token===session) report(text);})?.finally(()=>{
      if (token!==session) return;
      busy=false;
      buttons();
    });
  }
  function connected(token) {
    if (token!==session) throw Error("Pedal disconnected.");
  }
  apply.onclick=()=>{
    const token=session, positions=draft.map(row=>row?.record??null);
    run(async link=>{
      const live=await readState(link);
      if (live.bank!==snapshot.state.bank || live.active!==snapshot.state.active)
        throw Error("Current bank or active preset changed. Reopen Manage presets.");
      const destination=live.active<40 ? draft.findIndex(row=>row?.origin===live.active) : -1;
      const selection=live.active>=40 ? live.active : destination>=0 ? destination : positions.findIndex(Boolean);
      await applyPresetBank(link,readState,snapshot,positions,selection<0?254:selection,{
        relocated:live.active<40 && destination!==live.active,
        followScene:destination>=0,
        checkpoint:()=>connected(token),
        progress:report,
        beforeWrite:async (original,planned)=>{
          const document=await makeLLB(snapshot.row.name,snapshot.positions);
          const intended=await makeLLB(snapshot.row.name,planned);
          connected(token);
          const pending={uid:snapshot.row.uid,name:snapshot.row.name,active:original.active,scene:original.scene,document,intended};
          if (localStorage.getItem(key)) throw Error("Reopen Manage presets to restore the previous backup.");
          localStorage.setItem(key,JSON.stringify(pending));
          journal=pending;
        }
      });
      if (token===session) {
        localStorage.removeItem(key);
        journal=null;
        dialog.close();
      }
      return "Preset bank updated.";
    });
  };
  backup.onclick=()=>saveFile(JSON.stringify(journal.document),journal.name.replace(/[^\w -]/g,"_")+"-before-apply.llb");
  keep.onclick=async()=>{
    if (!await demoDialogs.confirm("Keep the current bank and clear its recovery backup?","Preset recovery","Keep current bank")) return;
    localStorage.removeItem(key);
    dialog.close();
  };
  restore.onclick=()=>{
    const token=session, saved=journal;
    run(async link=>{
      const original=await parseLLB(saved.document), intended=await parseLLB(saved.intended);
      const current=await read(link);
      connected(token);
      const startingRecord=original.positions[saved.active];
      const flushed=startingRecord && withScene(startingRecord,saved.scene);
      if (!sameBank(current.row,snapshot.row) || current.positions.some((record,i)=>
        !sameRecord(record,original.positions[i]) && !sameRecord(record,intended.positions[i]) &&
        !(i===saved.active && sameRecord(record,flushed))))
        throw Error("Bank differs from the interrupted write. The original .llb is available to download.");
      await applyPresetBank(link,readState,current,original.positions,saved.active,{
        checkpoint:()=>connected(token),progress:report,restoreScene:saved.scene
      });
      if (token===session) {
        localStorage.removeItem(key);
        journal=null;
        dialog.close();
      }
      return "Original preset bank restored.";
    });
  };
  return {start,opener};
}
