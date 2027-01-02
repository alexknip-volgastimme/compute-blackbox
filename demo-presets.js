// SPDX-License-Identifier: GPL-3.0-only
// Only the virtual-pedal entry point mounts these controls.
import {edit,editorColors,editorEdit,liveState} from "./llfx.js?v=editor-081";
import {bindPresetName,inlinePresetName,managePresets,nameBytes,renameSavedPreset} from "./demo-preset-manager.js?v=preset-colors-099h";

const $=id=>document.getElementById(id);
const readState=link=>liveState(link);

function mount() {
  const style=document.createElement("link");
  style.rel="stylesheet";
  style.href="./demo-presets.css?v=2";
  document.head.append(style);
  $("library-status").insertAdjacentHTML("beforebegin",`  <dialog id="manage-presets" aria-labelledby="manage-preset-title">
    <header><h2 id="manage-preset-title">Manage presets</h2><span id="manage-preset-bank"></span></header>
    <p id="manage-preset-status" role="status"></p>
    <div id="manage-preset-recovery" class="row" hidden>
      <button type="button" id="manage-preset-backup">Download original .llb</button>
      <button type="button" id="manage-preset-restore">Restore original bank</button>
      <button type="button" id="manage-preset-keep">Keep current bank</button>
    </div>
    <fieldset id="manage-preset-controls" aria-label="Preset slots">
      <div class="row">
        <button type="button" id="manage-preset-rename">Rename</button>
        <button type="button" id="manage-preset-copy">Duplicate</button>
        <button type="button" id="manage-preset-delete">Delete selected</button>
        <button type="button" id="manage-preset-compact">Compact</button>
        <select id="manage-preset-move" aria-label="Move to slot"></select>
      </div>
      <ol id="manage-preset-slots" aria-label="All 40 slots"></ol>
    </fieldset>
    <footer class="row">
      <button type="button" id="manage-preset-cancel">Cancel</button>
      <button type="button" id="manage-preset-apply" class="go">Apply</button>
    </footer>
  </dialog>

`);
  const select=$("live-presets"), label=select.closest("label");
  label.classList.add("demo-preset-select");
  label.insertAdjacentHTML("afterend",'<ul id="live-preset-list" aria-label="Presets in current bank"></ul>');
  $("banks").insertAdjacentHTML("beforeend",
    '<button type="button" id="open-manage-presets" aria-haspopup="dialog" aria-controls="manage-presets">Manage presets</button>');
  const nameLabel=document.querySelector('label[for="live-name"]');
  $("live-rename").remove();
  label.before(nameLabel,$("live-name").closest(".preset-name"),$("preset-color"));
  $("preset-actions").querySelector("summary").textContent="Preset actions";
  $("preset-actions").after($("preset-search").closest("label"));
  for (const control of [$("preset-color").querySelector("legend"),$("gate-export")])
    control.classList.add("demo-legacy-preset-control");
  $("preset-color").setAttribute("aria-label","Preset color");
}

export function demoPresetControls(pedal,editor,device) {
  mount();
  const select=$("live-presets"), list=$("live-preset-list"), heading=$("live-status");
  let busy=false, recall;
  const report=(message,error=false)=>{
    $("sound-feedback-text").textContent=message;
    $("sound-feedback").classList.toggle("error",error);
    $("sound-feedback").hidden=!message;
  };
  async function transact(action,show=report) {
    if (busy) return;
    busy=true;
    await editor.idle();
    editor.update(device,true);
    const link=pedal.link();
    try {
      const result=await action(link);
      if (typeof result==="string") show(result);
    } catch (error) {
      show(error.message,true);
    } finally {
      try { await editor.initialize(device,link); }
      catch (error) { report(error.message,true); }
      finally {
        link.close();
        busy=false;
        editor.update(device,false);
      }
    }
  }
  function saveFile(bytes,filename) {
    const url=URL.createObjectURL(new Blob([bytes],{type:"application/json"}));
    const a=Object.assign(document.createElement("a"),{href:url,download:filename});
    a.click();
    setTimeout(()=>URL.revokeObjectURL(url),1000);
  }
  const manager=managePresets($,transact,readState,saveFile);
  manager.opener.onclick=async()=>{
    clearTimeout(recall);
    const link=pedal.link();
    try {
      const colors=await editorColors(link,pedal.rev);
      manager.start(colors.palette);
    } catch (error) {
      report(error.message,true);
    } finally { link.close(); }
  };
  function rename(slot,fromTitle) {
    clearTimeout(recall);
    const bank=pedal.bank;
    return newName=>transact(async link=>{
      const state=await readState(link);
      if (state.bank!==bank || (fromTitle && state.active!==slot))
        throw Error("Preset changed. Open its name again.");
      if (slot>=40) await editorEdit(link,state.rev,edit.name,nameBytes(newName));
      else await renameSavedPreset(link,readState,state,slot,newName,{fromTitle});
    });
  }
  const nameField=$("live-name");
  bindPresetName(nameField,()=>({
    name:nameField.value,commit:rename(pedal.active,true),close:()=>nameField.blur()
  }));
  function paintTitle() {
    if (heading.querySelector(".preset-inline,.preset-title-name")) return;
    const [prefix,...parts]=heading.textContent.split(" · ");
    if (prefix!=="Unsaved chain" && !prefix.startsWith("Preset ")) return;
    const slot=pedal.active, name=pedal.working.name;
    const label=slot<40 ? "Rename current preset" : "Rename working preset";
    const button=Object.assign(document.createElement("button"),{type:"button",className:"preset-title-name",
      textContent:name||"Untitled",title:label,ariaLabel:label,onclick:()=>inlinePresetName(button,name,rename(slot,true))});
    const suffix=slot===255 ? parts : parts.slice(1);
    heading.replaceChildren(prefix+" · ",button,suffix.length ? " · "+suffix.join(" · ") : "");
  }
  function tabStop(row=list.children[select.selectedIndex]) {
    const buttons=[...list.querySelectorAll("li:not([hidden]) > button")];
    const next=buttons.find(button=>button.parentElement===row)??buttons[0];
    for (const button of buttons) button.tabIndex=button===next ? 0 : -1;
    return next;
  }
  function markSelected() {
    for (const [i,row] of [...list.children].entries()) {
      if (i===select.selectedIndex) row.setAttribute("aria-current","true");
      else row.removeAttribute("aria-current");
    }
    tabStop();
  }
  function filter() {
    for (const [i,row] of [...list.children].entries()) row.hidden=select.options[i].hidden;
    tabStop();
  }
  function pick(slot) {
    if (busy || $("live-controls").disabled || document.querySelector("dialog[open]")) return;
    select.value=String(slot);
    select.dispatchEvent(new Event("change"));
  }
  function paintList() {
    clearTimeout(recall);
    const scroll=list.scrollTop;
    list.replaceChildren(...Array.from(select.options,opt=>{
      const slot=Number(opt.value), saved=pedal.presets[slot];
      const button=Object.assign(document.createElement("button"),{type:"button",textContent:opt.textContent});
      button.style.color=opt.style.color;
      if (saved) {
        button.title="Double-click or press F2 to rename";
        button.ondblclick=()=>inlinePresetName(button,saved.name,rename(slot,false));
        button.onkeydown=e=>{
          if (e.key==="F2") {e.preventDefault();button.ondblclick();}
        };
      }
      button.onclick=e=>{
        clearTimeout(recall);
        if (!saved || !e.detail) pick(slot);
        else if (e.detail===1) recall=setTimeout(()=>pick(slot),400);
      };
      const row=document.createElement("li");
      row.append(button);
      return row;
    }));
    list.scrollTop=scroll;
    filter();
    markSelected();
  }
  list.onkeydown=e=>{
    if (!e.target.matches("li > button") || !["ArrowUp","ArrowDown","Home","End"].includes(e.key)) return;
    const rows=[...list.children].filter(row=>!row.hidden);
    const index=rows.indexOf(e.target.parentElement);
    const next=e.key==="Home" ? 0 : e.key==="End" ? rows.length-1 :
      Math.max(0,Math.min(rows.length-1,index+(e.key==="ArrowUp" ? -1 : 1)));
    e.preventDefault();
    tabStop(rows[next])?.focus();
  };
  $("preset-search").addEventListener("input",filter);
  select.addEventListener("change",markSelected);
  new MutationObserver(paintList).observe(select,{childList:true});
  new MutationObserver(paintTitle).observe(heading,{childList:true});
  paintList();
  paintTitle();
}
