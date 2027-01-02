// SPDX-License-Identifier: GPL-3.0-only
// Adapted from EttoreBox edcore / edsound / edpresets: one connected pedal,
// live controls generated from its descriptors, and a separate saved bank.
import {auto,mixBytes,sections as routeSections,insert,before,destination,insertion,room,splitAt,mergePosition,section as routeSection} from "./split-merge.js?v=editor-081";
import {isHexAccent} from "./module-ui.js?v=ui-081";
import {editorGrid,editorControl,gridLearn,matrixFields} from "./editor-layout.js";
import {controlCache} from "./control-cache.js?v=editor-081";
import {presetColorNames,legacyColorNames} from "./preset-colors.js";
import {midiDefaults} from "./midi-defaults.js";
import {delayReadouts} from "./delay-readouts.js?v=m9-voice-02";
import {gateThresholds,gateAttacks,gateReleases,olderGatePreset} from "./lib6.js";
import {editorDefinition,midiState,syncChoice,quickEdit,editorValues,instanceLimits,microList,microRequest,edit,liveState as readLive,editorColors,editorNames,editorSlot,editorEdit,editorNamModels,executionCapabilities,installedEffects,removeEffect,activateEffect,upload,uploadImpulse,removeImpulse,splitStats,le32,readPreset,writePreset,writeWorkingPreset,storageRequest,presetNumber,subscribeEditorEvents,editorEventStats} from "./llfx.js?v=dma-082";
import {moduleDeveloper,communityCatalogURL,isCommunityId,moduleCatalog,orderedModules,checkModule,downloadModule,categoryName,categoryColor,moduleOrigin,memoryDetails} from "./module-library.js?v=ui-081";
import {usePedal} from "./pedal-session.js?v=editor-081";
import {selectTone} from "./tone3000.js?v=demo-tone-1";
import {startMemory,readUsage} from "./memory.js?v=lib6-1";
import {bankControls} from "./preset-banks.js?v=lib6-1";
import {planPacking} from "./packing.js";
import {stamp,matches,historyShortcut,historyStep,removedStep,replay} from "./sound-history.js?v=4";
const sameRoute=(a,b)=>["parallel","pre","mid","end","balance","mode","manual"].every(key=>a[key]===b[key]) && String(a.mix)===String(b.mix);
const confirmedMix=(s,bytes)=>bytes.length===9 ? {...s,mix:bytes.slice(4,8),manual:bytes[8]} : {...s,balance:bytes[4]};
const fetchDevPreset=async (...args)=>(await import("./dev-preset.js?v=editor-081")).fetchDevPreset(...args);
const prepareCab=async (...args)=>(await import("./cab-wav.js")).prepareCab(...args);
const localModule=async (...args)=>(await import("./nam.js?v=nam-import-1")).localModule(...args);
const $=id=>document.getElementById(id);
function h(tag,props,...children) {
  const node=document.createElement(tag);
  Object.assign(node,props);
  node.append(...children);
  return node;
}
const moduleDetails=row=>[row.origin,"V"+row.version,row.variant,memoryDetails(row)].filter(Boolean).join(" · ");
const toneSource=(kind,entry)=>"compute-tone-source/"+kind+"/"+entry.id+"/"+entry.generation;
const demoToneSources=new Map();
function rememberTone(kind,entry,tone,demo=false) {
  const key=toneSource(kind,entry), source={
    title:tone.title,creator:tone.user.username,license:tone.license,url:tone.url,image:tone.images?.[0]};
  if(demo) {
    if(demoToneSources.size>=144)demoToneSources.delete(demoToneSources.keys().next().value);
    demoToneSources.set(key,source);return;
  }
  try {localStorage.setItem(key,JSON.stringify(source));}
  catch { /* Storage restrictions should not interrupt activation. */ }
}
function toneAttribution(kind,entry,demo=false) {
  if(demo) return entry && demoToneSources.get(toneSource(kind,entry));
  try {return entry && JSON.parse(localStorage.getItem(toneSource(kind,entry)));}
  catch {return null;}
}
const loadedTone=({file,tone})=>"Loaded "+file.name+" · @"+tone.user.username+" · Powered by TONE3000";
function options(select,rows,keep) {
  const items=[], groups=new Map();
  for (const [label,value,category] of rows) {
    const option=new Option(label,String(value));
    if (category) {
      option.style.color=categoryColor(category);
      option.style.backgroundColor="#10131a";
      if (!groups.has(category)) {
        const group=h("optgroup",{label:category});
        groups.set(category,group);
        items.push(group);
      }
      groups.get(category).append(option);
    } else items.push(option);
  }
  select.replaceChildren(...items);
  if (rows.some(([,v])=>String(v)===String(keep))) select.value=String(keep);
}

function saveFile(bytes,filename) {
  const url=URL.createObjectURL(new Blob([bytes]));
  h("a",{href:url,download:filename}).click();
  setTimeout(()=>URL.revokeObjectURL(url),1000);
}

function needsUpdate(row,item) {
  return item && (item.version<row.version || ((item.damaged || item.incompatible) && item.version===row.version));
}
function availableUpdates(catalog, installed) {
  const saved=new Map(installed.map(item=>[item.id,item]));
  return catalog.filter(row=>needsUpdate(row,saved.get(row.id)));
}
async function installOnline(link,row,send=upload,installed=[],reinstall=false) {
  // downloadModule verifies the package once against the current LLFX profile.
  const bytes=await downloadModule(row,{reinstall});
  return send(link,bytes,1,false,true,{installed,acceptPending:true});
}
const updatePending="Updated · Reload preset to apply";
export function pitchText(value) {
  const cents=(value-50)*48;
  const interval=(cents/100).toFixed(cents%100 ? 2 : 0);
  return (cents>0 ? "+" : "")+interval+" ST";
}

export async function updateInstalled(link,catalog,status,send,lib6=false) {
  // Read under the MIDI lock: another editor may have updated the library since polling.
  const installed=await installedEffects(link);
  if (!installed.length) return "No modules installed on the pedal.";
  const updates=availableUpdates(catalog,installed);
  if (!updates.length) return "All installed modules are up to date.";
  const completed=[];
  const summary=message=>[message,...completed].join("\n");
  const order=lib6 ? planPacking(updates.map(x=>x.packageBytes)).map(i=>updates[i]) : updates;
  for (const row of order) {
    status(`Updating ${completed.length+1}/${updates.length} · ${row.name} v${row.version}`);
    try {
      const result=await installOnline(link,row,send,installed);
      completed.push(`• ${row.name} v${row.version}${result?.pending ? " · Reload preset to apply" : ""}`);
    } catch (error) {
      if ([24,25].includes(error.pedalStatus)) completed.push(`• ${row.name} v${row.version} · Stored`);
      throw new Error(summary(`Updated ${completed.length}/${updates.length}. Stopped at ${row.name}: ${error.message}`));
    }
  }
  return summary(`Updated ${completed.length} of ${updates.length} modules.`);
}

// Serialize editor, Copilot and maintenance commands on the selected pedal.
const baseLatency={8:"0.8 ms",16:"1.1 ms",32:"1.8 ms",64:"3.1 ms",128:"5.8 ms"};

export function startEditor(session,onStage=()=>{},watchEvents=()=>{},catalogUrl,{dialogs,paintColors}={}) {
  const ask=dialogs?.confirm ?? (message=>window.confirm(message));
  let state=null, names=[], installed=[], online=[], impulses=[], selectedDevice=null, locked=false;
  let community=false, catalogRevision=0, communityFailed=false;
  let officialRows=[], communityRows=[];
  const publishedModule=id=>(isCommunityId(id) ? communityRows : officialRows).find(row=>row.id===id);
  const supports16=()=>selectedDevice?.demo || selectedDevice?.firmwareInfo?.abi==="1.6";
  const supports15=()=>selectedDevice?.demo || ["1.5","1.6"].includes(selectedDevice?.firmwareInfo?.abi);
  const extendedColors=()=>!!(selectedDevice?.demo || selectedDevice?.extendedColors);
  const readState=(link,prev)=>readLive(link,prev,supports15(),selectedDevice?.firmwareInfo?.version,extendedColors());
  let pending=Promise.resolve(), working=false, pollBusy=false;
  let rows=[], cacheOwner=null, bankRevision=null, irRevision=null, detailDue=false;
  let midi=null, midiKey="", midiRevision=null, globalMidiKey="";
  const ccs=Array.from({length:128},(_,n)=>["CC "+n,n]);
  function learnButton(kind,slot,field) {
    const button=h("button",{type:"button",className:"midi-learn",disabled:!!selectedDevice.demo,
      title:selectedDevice.demo ? "Connect a pedal to learn" : "Move a controller connected to the pedal"});
    button.refresh=()=>{
      const armed=midi?.learn===kind && midi.field===field && ((kind!==1 && kind!==3) || midi.slot===slot);
      const mapping=kind===1 && midi?.maps.find(m=>m?.slot===slot && m.field===field);
      button.textContent=armed ? "Cancel" : mapping ? "CC "+mapping.cc+" · Learn" : "Learn";
      button.setAttribute("aria-pressed",armed);
      button.onclick=e=>{e.preventDefault();send(edit.learn,armed ? [0,0,0] : [kind,slot,field]);};
    };
    button.refresh();
    return button;
  }
  ["default-page","live-fsw","recall-scene"].forEach((id,i)=>{
    $(id).onchange=()=>{
      const value=Number($(id).value);
      $(id).value=[midi.defaultLive,midi.liveFsw,midi.recallScene][i];
      send(edit.panel,[i,value]);
    };
  });
  $("midi-defaults").onclick=()=>send(edit.globalCc,supports16()?[...midiDefaults,128,128]:midiDefaults);
  function pick(name,items,value,change) {
    const select=h("select",{ariaLabel:name});
    options(select,items,value);
    select.onchange=()=>{const v=Number(select.value);select.value=value;change(v);};
    return select;
  }
  function paintGlobalMidi() {
    // Defer the 900+ CC options until Settings is visible. Learn and panel
    // changes can update existing widgets without rebuilding the menus.
    if (!midi || $("settings").hidden) return;
    $("default-page").value=midi.defaultLive;
    $("live-fsw").value=midi.liveFsw;
    $("recall-scene").value=midi.recallScene;
    const key=midi.global.join(",");
    if (key===globalMidiKey) {
      for (const button of $("midi-commands").querySelectorAll(".midi-learn")) button.refresh();
      return;
    }
    globalMidiKey=key;
    const globals=["RX Channel","Scene Select","Scene Prev","Scene Next","Preset Prev","Preset Next","Tap Tempo","Tuner"];
    $("midi-bank-help").hidden=midi.global.length!==10;
    if(midi.global.length===10) globals.push("Bank Prev","Bank Next");
    const channels=Array.from({length:16},(_,n)=>[String(n+1),n]).concat([["OMNI",16]]);
    const globalRows=globals.map((name,i)=>{
      const input=pick(name,i ? [["Off",128],...ccs] : channels,midi.global[i],n=>send(edit.globalCc,[i,n]));
      if (i) for (const option of input.options)
        option.disabled=+option.value!==128 && midi.global.some((cc,j)=>j && i!==j && cc===+option.value);
      return h("div",{className:"midi-line"},h("label",{},name,input),...(i ? [learnButton(2,0,i)] : []));
    });
    $("midi-commands").replaceChildren(...globalRows);
  }
  function paintMidiTargets(s,slotsByIndex) {
    const key=JSON.stringify([midi,s.ids,s.missing,s.library,s.active,
      ...Array.from(slotsByIndex.values(),slot=>[slot.crc,slot.params.map(p=>[p.max,p.hidden,p.readOnly])])]);
    if (key===midiKey) return;
    midiKey=key;
    const slots=s.ids.flatMap((id,n)=>!id || (s.missing & (1<<n)) ? [] :
      [[(n+1)+" · "+(installed.find(e=>e.id===id)?.name || "LLFX"),n]]);
    const rows=[];
    const write=(row,{slot,field=255,cc=0,custom=0,lo=0,hi=0})=>
      send(edit.map,[row,slot,field,cc,custom,lo&255,lo>>8,hi&255,hi>>8]);
    midi.maps.forEach((map,row)=>{
      if (!map) return;
      const change=patch=>write(row,{...map,...patch});
      const params=slotsByIndex.get(map.slot)?.params || [];
      const targets=[["Bypass",255],...params.flatMap((p,k)=>p.readOnly || p.hidden || p.name==="FOOT CC" || p.name==="FOOT SOURCE" ? [] : [[p.name,k]])];
      const slotList=slots.some(([,n])=>n===map.slot) ? slots : [["Missing FX",map.slot],...slots];
      if (!targets.some(([,k])=>k===map.field)) targets.push([params[map.field]?.name || "Unavailable",map.field]);
      const card=h("div",{className:"midi-map"},
        h("div",{className:"midi-line"},h("strong",{},"#"+(row+1)),
          pick("Assignment CC",ccs,map.cc,cc=>change({cc})),learnButton(4,0,row),
          h("button",{type:"button",onclick:()=>send(edit.map,[row])},"Delete")),
        h("div",{className:"midi-line"},
          pick("FX slot",slotList,map.slot,slot=>write(row,{slot,cc:map.cc})),
          pick("Target",targets,map.field,field=>write(row,{slot:map.slot,field,cc:map.cc}))));
      if (map.field===256) {
        card.querySelector('[aria-label="Assignment CC"]').disabled=true;
        card.append(h("small",{},"Original parameter unavailable"));
      } else if (map.field===255) {
        card.append(pick("Bypass mode",[["Direct",0],["Toggle",1]],map.custom,custom=>change({custom})));
      } else if (params[map.field]) {
        const p=params[map.field], lo=map.custom ? map.lo : p.min, hi=map.custom ? map.hi : p.max;
        const endpoint=(label,value,update)=>{
          let input;
          if (p.choices) input=pick(label,p.choices.map((name,k)=>[name,p.min+k*p.step]),value,update);
          else {
            input=h("input",{type:"number",min:p.min,max:p.max,step:p.step,value,required:true});
            input.onchange=()=>{if (input.reportValidity()) update(Number(input.value));else input.value=value;};
          }
          return h("label",{},label,input);
        };
        card.append(h("div",{className:"midi-line"},endpoint("MIN",lo,n=>change({custom:1,lo:n,hi})),
          endpoint("MAX",hi,n=>change({custom:1,lo,hi:n})),h("button",{type:"button",onclick:()=>change({custom:0})},"Full")));
      }
      if (midi.global.slice(1).includes(map.cc)) card.append(h("small",{},"Global command has priority"));
      rows.push(card);
    });
    const row=midi.maps.indexOf(null);
    if (row!==-1) rows.push(h("button",{type:"button",disabled:!slots.length,onclick:()=>{
      const slot=slots.find(([,n])=>n===focusSlot)?.[1] ?? slots[0][1];
      write(row,{slot,cc:ccs.find(([,cc])=>!midi.global.slice(1).includes(cc) && !midi.maps.some(m=>m?.cc===cc))[1]});
    }},"+ Assignment"));
    $("midi-rows").replaceChildren(...rows);
  }
  let namModels=null, namModelsRevision=null, namModelsDevice=null;
  const definitions=controlCache(), samples=new Map(), intents=new Map();
  const manualTalk=new Map();
  let draining=false, activeIntent=null;
  let gesture=null, pointerGesture=null, lastParameterSend=0, editRtt=0, sentEdits=0, coalescedEdits=0;
  let step=null, dragId=0;
  const historyButton=$("sound-undo");
  let showingRedo=false; // Initial markup shows Undo.
  function showHistory() {
    const redo=step?.direction==="redo";
    historyButton.disabled=!step || !matches(step.expected,state) || locked || working || draining;
    if (showingRedo===redo) return;
    showingRedo=redo;
    const label=redo ? "Redo" : "Undo";
    historyButton.setAttribute("aria-label",label);
    historyButton.setAttribute("aria-keyshortcuts",redo ?
      "Control+z Meta+z Control+Shift+z Meta+Shift+z Control+y" : "Control+z Meta+z");
    historyButton.title=label+" (Ctrl+Z)";
    historyButton.querySelector("svg").style.transform=redo ? "scaleX(-1)" : "";
  }
  function remember(item,s) {
    if (!item) step=null;
    else {
      if (item.drag && step?.drag===item.drag && step.direction==="undo" && item.key===step.key &&
          matches(step.expected,item.before)) {
        item.before=step.before;
        item.undo=step.undo;
        if (item.demo) item.demo.undo=step.demo.undo;
      }
      const after=stamp(s);
      step=matches(item.before,after) || (item.drag && String(item.undo)===String(item.redo)) ?
        null : {...item,after,expected:after,direction:"undo"};
    }
    showHistory();
  }
  async function runHistory(action) {
    if (locked || dragSlot || gesture || !selectedDevice) return;
    if (working || draining) {
      // Ctrl+Z may arrive before the Remove acknowledgement, especially over BLE.
      const device=selectedDevice;
      const wait=pending;
      wait.then(()=>{if (device===selectedDevice && pending===wait && !working && !draining) runHistory(action);});
      return;
    }
    const item=step,device=selectedDevice;
    // Resolve the direction after pending edits have been acknowledged.
    const direction=action==="toggle" ? item?.direction : action;
    if (!item || item.direction!==direction || !matches(item.expected,state)) return;
    if (direction==="undo" && item.restore?.scenes.length &&
        !await ask("Restoring this block will briefly switch scenes on the pedal. Continue?","Undo removal","Restore")) return;
    transact(async link=>{
      const valid=()=>selectedDevice===device && step===item && !locked;
      const expected=await replay(link,item,direction,readState,valid);
      if (!valid()) return;
      step={...item,expected,direction:direction==="undo" ? "redo" : "undo",drag:0};
      samples.clear();
      detailDue=true;
      if (item.slot!==undefined && direction==="undo") {focusSlot=item.slot;junction=null;}
    });
  }
  historyButton.onclick=()=>runHistory("toggle");
  document.addEventListener("keydown",event=>{
    if (!soundSelected() || $("editor-view").hidden || document.querySelector("dialog[open]")) return;
    const action=historyShortcut(event);
    if (!action) return;
    event.preventDefault();
    if (!event.repeat) runHistory(action);
  });
  async function trackedEdit(link,rev,op,bytes) {
    const s=state,device=selectedDevice;
    if (!s || s.rev!==rev) throw Error("Pedal changed. Try again.");
    let item=historyStep(s,op,bytes,{midi});
    const snapshot=link.snapshot?.();
    if (snapshot) item={before:stamp(s),slot:op===edit.remove ? bytes[0] : undefined};
    else if (op===edit.remove || op===edit.replace) {
      const i=op===edit.remove ? bytes[0] : bytes[8];
      item=await removedStep(link,s,op,bytes,installed.find(x=>x.id===s.ids[i]),midi,supports16()?13:11);
    }
    if (selectedDevice!==device || locked) return;
    await editorEdit(link,rev,op,bytes);
    const after=await readState(link);
    if (selectedDevice!==device) return;
    if (s.active!==after.active || s.bank!==after.bank || s.library!==after.library || s.scene!==after.scene)
      throw Error("Pedal changed. Undo and redo cleared.");
    if (op===edit.remove && (after.ids[bytes[0]] || !sameRoute(s,after) ||
        s.ids.some((id,k)=>k!==bytes[0] && id!==after.ids[k]) ||
        s.masks.some((mask,n)=>(mask & ~(1<<bytes[0]))!==after.masks[n])))
      throw Error("Chain changed. Undo and redo cleared.");
    if (snapshot) item.demo={undo:snapshot,redo:link.snapshot()};
    if (!item && op===edit.add && sameRoute(s,after)) {
      const diff=s.ids.flatMap((id,k)=>id!==after.ids[k] ? [k] : []);
      if (diff.length===1 && !s.ids[diff[0]]) {
        item={before:stamp(s),undo:[edit.remove,diff],redo:[op,[...bytes.slice(0,8),...diff]]};
      }
    }
    remember(item,after);
  }
  const interrupted=Symbol("foreground command");
  let eventStream=null, eventTimer=0;
  const eventInterval=device=>device.transport==="Bluetooth" ? 64 : 32;
  const newEventToken=()=>crypto.getRandomValues(new Uint32Array(1))[0] || 1;
  function scheduleEvents(delay) {
    if (eventTimer || !eventStream?.latest || document.hidden) return;
    delay=Math.max(delay,(eventStream.nextRead || 0)-performance.now());
    eventTimer=window.setTimeout(()=>{
      eventTimer=0;
      poll(true);
    },delay);
  }
  function startEvents(device) {
    eventStream?.stop?.();
    clearTimeout(eventTimer);
    eventTimer=0;
    eventStream=null;
    $("sync-timing").textContent=device ? "Sync · polling" : "";
    if (!device || device.demo) return;
    const stream={token:newEventToken(),sequence:null,renewed:-Infinity,retry:0,
      received:0,missed:0,latest:null,elapsed:0,stats:null,nextStats:0};
    stream.stop=watchEvents(device,event=>{
      if (eventStream!==stream || event.token!==stream.token) return;
      const advance=stream.sequence===null ? event.sequence :
        (event.sequence-stream.sequence)&65535;
      if (!advance || advance>=32768) return;
      stream.sequence=event.sequence;
      stream.received++;
      stream.missed+=advance-1;
      stream.latest={revision:event.revision,at:performance.now()};
      scheduleEvents(0);
    });
    if (stream.stop) eventStream=stream;
  }
  function showSync(stream) {
    const active=performance.now()-stream.renewed<6000;
    $("sync-timing").textContent="Sync · "+(active ? "events + polling" : "polling")+
      " · Received "+stream.received+" · Missed "+stream.missed+
      (stream.received ? " · Event to UI "+Math.round(stream.elapsed)+" ms" : "")+
      (stream.stats ? " · Pedal sent "+stream.stats[0]+" / coalesced "+stream.stats[1]+" / throttled "+stream.stats[2] : "");
  }
  async function maintainEvents(link,stream) {
    const now=performance.now();
    if (now-stream.renewed>=2000 && now>=stream.retry) {
      if (stream.retry && now-stream.renewed>=6000) {
        stream.token=newEventToken();
        stream.sequence=null;
      }
      stream.retry=now+2000;
      try {
        await subscribeEditorEvents(link,stream.token);
        stream.renewed=now;
      } catch(error) {
        if (error===interrupted) throw error;
      }
    }
    if (!$("settings").hidden && now-stream.renewed<6000 && now>=stream.nextStats) {
      stream.nextStats=now+5000;
      try {stream.stats=await editorEventStats(link);}
      catch(error) {if (error===interrupted) throw error;}
    }
    if (eventStream===stream && !$("settings").hidden) showSync(stream);
  }
  let bankColors=null, saveTarget=null;
  const colorNames=()=>bankColors.palette.length===16 ? presetColorNames : legacyColorNames;
  function colorOptions(select,selected) {
    options(select,colorNames().map((label,i)=>[label,i]),selected);
    select.style.color=bankColors.palette[selected];
    for (const option of select.options) {
      option.style.color=bankColors.palette[Number(option.value)];
      option.style.backgroundColor="#10131a";
    }
  }
  const soundSelected=()=>$("tab-sound").getAttribute("aria-pressed")==="true";
  function soundFeedback(message,error=false) {
    const feedback=$("sound-feedback");
    $("sound-feedback-text").textContent=message;
    feedback.classList.toggle("error",error);
    feedback.hidden=!message;
  }
  $("sound-feedback-dismiss").onclick=()=>soundFeedback("");
  function status(message,error=false,inSound=soundSelected()) {
    $("library-status").textContent=message;
    if (inSound) soundFeedback(message,error);
  }
  let packageControls=[], refreshing=false, libraryRevision=null, libraryView;
  const canWriteLibrary=device=>device && (device.transport!=="Bluetooth" || device.wirelessLibrary);
  let refreshUsage=false,usageChecked=0;
  const memory=startMemory({
    refresh:()=>{refreshUsage=true;poll(false,true);},
    category:entry=>installed.find(item=>item.id===entry.id && item.generation===entry.generation)?.category ||
      (publishedModule(entry.id)?.version===entry.version ? publishedModule(entry.id)?.category : undefined),
    canAdd:entry=>!!state && !locked && !working && room(state) &&
      installed.some(item=>item.id===entry.id && item.generation===entry.generation),
    transact,save:saveFile,send:(...args)=>sendModule(...args),
    update:entry=>{
      const row=publishedModule(entry.id);
      if (row && ["llfx","nam"].includes(entry.kind) && needsUpdate(row,entry)) return row;
    },
    bank:(...args)=>syncBanks.action(...args),
    add:entry=>{
      $("tab-sound").click();
      return openAdd(state,undefined,false,entry.id);
    },
    library:entry=>{
      if (entry.kind==="bank") {
        $("tab-sound").click();
        $("bank-list").focus();
        $("banks").scrollIntoView({block:"nearest"});
        return;
      }
      $("tab-library").click();
      if (entry.kind!=="ir") return;
      $("ir-controls").open=true;
      $("ir-installed").value=String(entry.id);
      if (entry.id<$("ir-wav-slot").options.length) $("ir-wav-slot").value=String(entry.id);
      else {
        $("ir-source").value="local";
        showIrSource();
      }
    },
  });
  async function sendLibraryFile(link,send,report=status) {
    const controller=new AbortController();
    const cancel=$("library-cancel");
    const parent=cancel.parentNode, next=cancel.nextSibling;
    const picker=$("add-dialog");
    if (picker.open && link.wirelessLibrary) picker.insertBefore(cancel,picker.lastElementChild);
    cancel.hidden=!link.wirelessLibrary;
    cancel.onclick=()=>{controller.abort(new Error("Transfer cancelled.")); cancel.hidden=true;};
    let message="Starting transfer…", lastUpdate=0;
    report(message);
    const slow=setInterval(()=>{
      if (Date.now()-lastUpdate>=3000) report(message+" Waiting for the pedal…");
    },1000);
    lastUpdate=Date.now();
    try {
      return await send({signal:controller.signal,progress(done,total) {
        if (done===total) {
          cancel.hidden=true;
          message="Verifying and saving on the pedal…";
        } else message=`Transferring ${done} / ${total} bytes (${Math.floor(100*done/total)}%)`;
        const now=Date.now();
        if (!done || done===total || now-lastUpdate>=100) {report(message); lastUpdate=now;}
      }});
    } finally {
      clearInterval(slow);
      cancel.hidden=true;
      cancel.onclick=null;
      if (cancel.parentNode!==parent) parent.insertBefore(cancel,next);
    }
  }
  // Bind credits to the confirmed directory generation. Never read Flash
  // automatically to populate a label, since that can pause pedal audio.
  const credits=new Map();
  function installedCredit(saved) {
    const record=saved && credits.get(saved.id);
    return record && saved.version===record.version && saved.generation===record.generation ? record.name : undefined;
  }
  const sendModule=async(link,bytes,slot,parallel,persistent,options={},report=status)=>{
    const device=selectedDevice;
    const result=await transferModule(link,bytes,slot,parallel,persistent,options,report);
    if (persistent && device===selectedDevice) {
      const {id,version}=checkModule(bytes);
      credits.set(id,{version,name:moduleDeveloper(bytes)});
    }
    return result;
  };
  function transferModule(link,bytes,slot,parallel,persistent,options,report) {
    if(link.demo) {
      report("Installing in virtual library…");
      return Promise.resolve(link.installModule(bytes));
    }
    if (persistent && !options.batch && bytes[6]>=5 && bytes[32] && bytes[68+24*(bytes[32]-1)+19]===12) {
      const {id,version}=checkModule(bytes);
      const old=(options.installed ?? installed).find(e=>e.id===id);
      if (old && old.version!==version && !confirm("This update changes SYNC. Back up first. Older Micro Presets for this effect may be incompatible. Continue?"))
        throw Error("Installation cancelled.");
    }
    if (persistent && !options.batch && [5,7].includes(bytes[33])) {
      const {id,version}=checkModule(bytes);
      const old=(options.installed ?? installed).find(e=>e.id===id);
      if (old && old.version!==version && !confirm(
        "Replacing this NAM engine may make its Micro Presets incompatible. Continue?"
      )) throw Error("NAM replacement cancelled.");
    }
    return sendLibraryFile(link,opts=>upload(link,bytes,slot,parallel,persistent,{installed,...options,...opts}),report);
  };
  const sendImpulse=(link,bytes,destinationSlot)=>sendLibraryFile(link,opts=>uploadImpulse(link,bytes,{...opts,destinationSlot}));
  function controls() {
    const wireless=selectedDevice?.transport==="Bluetooth";
    const libraryWritable=canWriteLibrary(selectedDevice);
    const ready=!!selectedDevice && !!state && !locked && !working;
    $("live-controls").disabled=!ready;
    showHistory();
    $("system-controls").disabled=!ready;
    $("preset-settings").disabled=!ready;
    $("panel-global").disabled=!ready;
    $("midi-global").disabled=!ready;
    $("midi-preset").disabled=!ready || midiRevision!==state?.rev;
    const used=names[Number($("live-presets").value)]!=null;
    $("live-new").disabled=!ready;

    $("gate-export").disabled=$("live-export").disabled=!used || wireless;
    $("live-import").disabled=$("live-file").disabled=wireless;
    $("dev-preset").disabled=!ready || wireless;
    $("dev-preset").title=wireless ? "USB required for alpha" : "Replace the unsaved working preset";
    $("preset-save").disabled=$("live-save").disabled=!state || state.active===255;
    $("live-copy").disabled=!state;
    $("preset-color").disabled=!ready;
    memory.controls(libraryWritable && !locked && !working);
    if ($("add-dialog").open) addControls();
    if ($("module-library").hidden) return;
    const filter=$("library-filter").value, query=$("library-search").value.trim().toLowerCase();
    renderCatalog(filter==="new");
    const libraryReady=!!selectedDevice && libraryRevision!==null;
    const canAdd=ready && room(state);
    const view=[packageControls,filter,query,libraryReady,libraryWritable,locked,working,canAdd,refreshing,impulses,ready,community,communityFailed];
    if(libraryView && view.every((v,i)=>libraryView[i]===v))return;
    libraryView=view;
    for (const button of sources) {
      button.disabled=working || locked;
      button.setAttribute("aria-pressed",String((button.value==="community")===community));
    }
    $("community-info").hidden=!community;
    if (community) {
      const empty=!refreshing && !communityFailed && !online.length;
      $("community-empty").hidden=$("community-guide").hidden=!empty;
      $("community-status").textContent=refreshing ? "Loading Community Library…" :
        communityFailed ? "Community catalog unavailable. Choose Refresh catalog to try again." : "";
    }
    let count=0, visible=0;
    for (const {row,action,uninstall,indicator,element,add,details,saved,search} of packageControls) {
      const upgrade=needsUpdate(row,saved);
      if (upgrade && row.file) ++count;
      indicator.textContent=!libraryReady ? "" : saved ? (upgrade ? "Update available" : "Installed") : "Available";
      if (saved && libraryReady && isCommunityId(row.id))
        indicator.textContent="Installed V"+saved.version+(upgrade && row.file ? " · Update available" : "");
      action.textContent=saved ? (saved.damaged ? "Repair" : upgrade ? "Update" : "Reinstall") : "Install";
      action.disabled=uninstall.disabled=!libraryWritable || !libraryReady || locked || working;
      add.hidden=!saved;
      add.disabled=!canAdd || saved?.damaged || saved?.incompatible;
      action.hidden=!row.file;
      const reinstall=!!saved && !upgrade && !saved.damaged;
      if (reinstall && action.parentNode!==details) details.append(action);
      if (!reinstall && action.parentNode!==element) element.insertBefore(action,add);
      uninstall.hidden=!saved;
      element.hidden=!search.includes(query) ||
        (filter==="installed" && !saved) || (filter==="available" && !!saved) ||
        (filter==="updates" && (!row.file || !upgrade)) ||
        (filter==="compute" && row.origin!=="COMPUTE");
      if (!element.hidden) ++visible;
    }
    $("library-count").textContent=visible+(visible===1 ? " effect" : " effects");
    for (const section of $("library-online").children)
      section.hidden=![...section.querySelectorAll(".package-row")].some(element=>!element.hidden);
    $("library-refresh").disabled=refreshing || working;
    $("library-update-all").disabled=!libraryWritable || !libraryReady || locked || working || refreshing || !count;
    $("library-update-all").textContent=count ? `Update all (${count})` : "Update all";
    $("library-local").disabled=!libraryWritable || !ready;
    $("ir-file").disabled=$("ir-source").disabled=$("ir-wav-slot").disabled=$("ir-length").disabled=!libraryWritable || !ready;
    $("ir-remove").disabled=!libraryWritable || !ready || !impulses.length;
    $("ir-installed").disabled=!ready || !impulses.length;
    $("ir-empty").hidden=!!impulses.length;
    if (renderedImpulses!==impulses) {
      renderedImpulses=impulses;
      paintIrSlots();
    }
    $("ir-install").disabled=!libraryWritable || !ready;
  }
  let focusSlot=0, selectionEpoch=0, dragSlot=null, junction=null;
  function withLink(device,action,skipBusy=false) {
    const run=device.demo ? action=>action() : usePedal;
    return run(async()=>{
      if (device!==selectedDevice) return;
      const link=await session(device);
      try {
        if (device===selectedDevice) return await action(link);
      } finally { link.close(); }
    },skipBusy);
  }
  function reset() {
    step=null;
    soundFeedback("");
    busyNodes.clear();
    probeAfter.clear();
    lastReadout.clear();
    if ($("cabinet-dialog").open) $("cabinet-dialog").close();
    if ($("add-dialog").open) $("add-dialog").close();
    if ($("import-dialog").open) $("import-dialog").close();
    $("preset-swatches").replaceChildren();
    dragSlot=null; $("live-chain").classList.remove("moving");
    midi=null; midiKey=""; midiRevision=null; globalMidiKey="";
    $("midi-rows").replaceChildren(); $("midi-commands").replaceChildren();
    rows=[]; samples.clear(); intents.clear(); detailDue=false; gesture=pointerGesture=null;
    document.body.classList.remove("inspecting");
    lastParameterSend=editRtt=sentEdits=coalescedEdits=0;
    state=null; $("ir-timing").textContent=$("edit-timing").textContent="";
    $("block").replaceChildren(); focusSlot=0; junction=null;
    $("live-chain").replaceChildren(); $("live-scenes").replaceChildren();
    $("live-presets").replaceChildren(); $("live-name").value="";
    $("ir-installed").replaceChildren(); $("library-space").textContent="";
    $("live-status").textContent="Connect a COMPUTE pedal.";
  }
  let eventsDevice=null,pollTimer;
  function update(device,blocked,initializing=false) {
    locked=blocked;
    const current=device ?? null;
    if (current!==selectedDevice) {
      libraryView=null;
      // Browser BLE ids are per device. A MIDI port can be reused by a different pedal.
      const owner=current?.transport==="Bluetooth" && current.inputId ?
        current.inputId+"/"+current.firmwareInfo.build : current;
      if (current && cacheOwner!==owner) {
        libraryRevision=bankRevision=irRevision=null;
        names=[]; installed=[]; impulses=[]; bankColors=null;
      }
      if (current) cacheOwner=owner;
      const previousAbi=supports15();
      credits.clear();
      selectedDevice=current;
      configureGate(!!(current?.smartGate || current?.demo));
      if (!!previousAbi!==!!supports15() && !catalogUrl) {
        online=[]; officialRows=[]; communityRows=[];
        refreshCatalog(false);
      }
      manualTalk.clear();
      reset();
      memory.update(current);
    }
    if (!initializing && current!==eventsDevice) {
      eventsDevice=current;
      clearInterval(pollTimer);
      if(current && !current.demo && !document.hidden)pollTimer=window.setInterval(poll,1000);
      startEvents(current);
      if (current) window.setTimeout(poll,0);
    }
    controls();
  }
  function send(op,bytes,rev=state.rev,momentary=false) {
    if (op===edit.map && midiRevision!==state?.rev) return;
    if (op===edit.param && (rev!==state?.rev || bytes[0]!==focusSlot || junction ||
        !rows.some(row=>row.i===focusSlot && !row.loading && !row.missing))) return;
    // Route faders share the bounded intent queue. Topology changes still
    // use a transaction. Read state page 8 to confirm the new revision.
    if ([edit.route,edit.param,edit.enable,edit.scene].includes(op)) {
      if (!state || locked || working) return;
      if ((op===edit.param || op===edit.route) && (intents.has("scene") || activeIntent?.key==="scene")) return;
      if (op===edit.scene) gesture=pointerGesture=null;
      const key=momentary ? Symbol() : op===edit.scene ? "scene" : [op,bytes[0],op===edit.param ? bytes[1] : ""].join("/");
      if (!intents.has(key) && intents.size>=32) {status("Wait for pending edits");return;}
      const queued=intents.has(key);
      if (queued && (op===edit.param || op===edit.route)) ++coalescedEdits;
      intents.set(key,{key,op,bytes,momentary,drag:gesture ? dragId : 0,snapshot:state,scene:state.scene,device:selectedDevice,start:performance.now()});
      // Replacing a value in the same gesture doesn't change its busy indicator.
      if (!queued && activeIntent?.key!==key) markPending();
      if (!draining) {
        draining=true;
        showHistory();
        pending=pending.then(drainEdits).finally(()=>{
          draining=false;
          showHistory();
          if (selectedDevice && (!state || detailDue)) window.setTimeout(poll,0);
        });
      }
      return;
    }
    if (op===edit.remove || historyStep(state,op,bytes,{midi}))
      return transact(link=>trackedEdit(link,rev,op,bytes));
    step=null;
    return transact(link=>editorEdit(link,rev,op,bytes));
  }
  let busyNodes=new Set();
  function markPending() {
    const chain=$("live-chain"), block=$("block");
    for (const balance of $("block").querySelectorAll(".balance input")) balance.disabled=intents.has("scene") || activeIntent?.key==="scene" || !state;
    const pendingNodes=new Set();
    for (const intent of [activeIntent,...intents.values()]) {
      if (!intent || intent.device!==selectedDevice) continue;
      const [slot,field]=intent.bytes;
      const el=intent.op===edit.route ? $("route-balance") : intent.op===edit.scene ? $("live-scenes") : intent.op===edit.enable ?
        chain.querySelector('[data-slot="'+slot+'"] .pw') :
        slot===focusSlot && block.querySelector('[data-control-index="'+field+'"]');
      if(el)pendingNodes.add(el);
    }
    for(const node of busyNodes)if(!pendingNodes.has(node))node.removeAttribute("aria-busy");
    for(const node of pendingNodes)if(!busyNodes.has(node))node.setAttribute("aria-busy","true");
    busyNodes=pendingNodes;
  }
  function showScene(button,s,i) {
    if (!button) return;
    const on=!!(s.masks[s.scene] & (1<<i));
    button.textContent="SCENE "+String.fromCharCode(65+s.scene)+" · "+(on?"ON":"BYPASS");
    button.setAttribute("aria-pressed",String(on));
  }
  function updateMasks(s) {
    showScene($("block").querySelector(".instance-scene"),s,focusSlot);
    for (const tile of $("live-chain").querySelectorAll("[data-slot]")) {
      const i=Number(tile.dataset.slot), button=tile.querySelector(".pw");
      if (!button) continue;
      if (s.missing & (1<<i)) continue;
      const on=!!(s.masks[s.scene] & (1<<i));
      if (tile.classList.contains("on")===on) continue;
      tile.classList.toggle("on",on);
      button.lastChild.textContent=on ? "ON" : "BYPASS";
      button.setAttribute("aria-label",rows.find(row=>row.i===i).name+(on?" bypass":" enable"));
    }
    for (const [i,button] of Array.from($("live-scenes").children).entries())
      button.setAttribute("aria-pressed",String(s.scene===i));
    paintStatus(s);
  }
  async function pulseParameter(link,{device,snapshot:s,scene,bytes:[slot,field]}) {
    let rev=s.rev;
    const sameContext=current=>device===selectedDevice && state===s &&
      current.active===s.active && current.scene===scene && current.bank===s.bank &&
      current.library===s.library && current.missing===s.missing && sameRoute(current,s) &&
      current.ids.every((id,i)=>id===s.ids[i]);
    const check=current=>{if (!sameContext(current)) throw Error("Pedal changed. Select the control again.");};
    async function edge(level) {
      check(s);
      const data=[slot,field,level,0];
      if (device.transport==="Bluetooth") {
        const ack=await quickEdit(link,rev,edit.param,data);
        if (ack.scene!==scene || ack.value!==level) throw Error("Action changed");
        rev=ack.rev;
        return ack;
      }
      await editorEdit(link,rev,edit.param,data);
      const current=await readState(link);
      check(current);
      rev=current.rev;
      return {rev,scene,mask:current.masks[scene],dirty:current.dirty,value:level};
    }
    const param=rows.find(row=>row.i===slot)?.params[field];
    if (!param || param.readOnly) throw Error("Action unavailable");
    let needsRelease=!!param.value;
    try {
      if (needsRelease) {
        // A saved or interrupted PRESS needs a falling edge before rearming.
        await edge(0);
      }
      needsRelease=true;
      await edge(1);
      return await edge(0);
    } catch (error) {
      // An acknowledgement can be lost after the pedal applies PRESS. Recover
      // with RELEASE only, using the current revision of the same target.
      if (needsRelease && sameContext(s)) {
        try {
          const current=await readState(link);
          check(current);
          rev=current.rev;
          await edge(0);
        } catch { /* Reconcile on the next sync if the target is unreachable. */ }
      }
      throw error;
    }
  }
  async function drainEdits() {
    while (intents.size) {
      // One command is in flight at a time. Pace additional parameter traffic
      // using measured round-trip time; replace queued values while waiting.
      if ([edit.route,edit.param].includes(intents.values().next().value.op)) {
        const interval=selectedDevice?.demo ? 0 : selectedDevice?.transport==="Bluetooth" ? Math.max(70,editRtt*2) : Math.max(33,editRtt);
        const delay=lastParameterSend+interval-performance.now();
        if (delay>0) await new Promise(resolve=>setTimeout(resolve,delay));
        if (!intents.size) break;
      }
      const intent=intents.values().next().value;
      intents.delete(intent.key);
      activeIntent=intent;
      try {
        await withLink(intent.device,async link=>{
          const fader=intent.op===edit.route;
          if (selectedDevice!==intent.device || state!==intent.snapshot || ((fader || intent.op===edit.param) && intent.scene!==state.scene))
            throw Error("Pedal changed. Select the control again.");
          const started=performance.now();
          if (fader || intent.op===edit.param) {lastParameterSend=started; ++sentEdits;}
          const item=intent.momentary ? null : historyStep(state,intent.op,intent.bytes,
            {params:rows.find(row=>row.i===intent.bytes[0])?.params});
          const snapshot=item && link.snapshot?.();
          let ack;
          if (intent.momentary) {
            ack=await pulseParameter(link,intent);
          } else if (!fader && intent.device.transport==="Bluetooth") {
            ack=await quickEdit(link,state.rev,intent.op,intent.bytes);
          } else {
            await editorEdit(link,state.rev,intent.op,intent.bytes);
            const current=await readState(link);
            if (selectedDevice!==intent.device || state!==intent.snapshot) return;
            if (current.active!==state.active || current.bank!==state.bank || !sameRoute(current,fader ? confirmedMix(state,intent.bytes) : state) ||
                current.ids.some((id,i)=>id!==state.ids[i]) ||
                (intent.op!==edit.scene && current.scene!==intent.scene))
              throw Error("Pedal changed. Select the control again.");
            ack={rev:current.rev,scene:current.scene,mask:current.masks[current.scene],dirty:current.dirty,
              value:intent.bytes[2]+256*intent.bytes[3]};
          }
          const confirmed=performance.now();
          if (fader || intent.op===edit.param) editRtt=editRtt ? editRtt*.8+(confirmed-started)*.2 : confirmed-started;
          if (selectedDevice!==intent.device || state!==intent.snapshot) return;
          if (fader) Object.assign(state,confirmedMix(state,intent.bytes));
          const maskChanged=ack.scene!==state.scene || ack.mask!==state.masks[ack.scene];
          const dirtyChanged=state.dirty!==ack.dirty;
          state.rev=ack.rev; state.scene=ack.scene; state.masks[ack.scene]=ack.mask; state.dirty=ack.dirty;
          if (intent.op===edit.param) {
            const [slot,field]=intent.bytes;
            const param=rows.find(row=>row.i===slot)?.params[field];
            if (param) param.value=ack.value;
            if (slot===focusSlot && !intents.has(intent.key) && gesture!==intent.key)
              $("block").querySelector('[data-control-index="'+field+'"]')?.confirmValue?.(ack.value);
            detailDue=true;
          }
          if (item) {
            item.drag=intent.drag;
            item.key=intent.key;
            if (snapshot) item.demo={undo:snapshot,redo:link.snapshot()};
          }
          remember(item,state);
          if(!$("sound-feedback").hidden)soundFeedback("");
          if(maskChanged)updateMasks(state);
          else if(dirtyChanged)paintStatus(state);
          // Record discrete edits without updating hidden timing text on every drag step.
          if (!$("settings").hidden || (!gesture && !intents.size)) requestAnimationFrame(()=>{
            if (selectedDevice===intent.device)
              $("edit-timing").textContent="Command "+Math.round(confirmed-started)+" ms · UI "+
                Math.round(performance.now()-confirmed)+" ms · Total "+Math.round(performance.now()-intent.start)+" ms"+
                " · Sent "+sentEdits+" · Coalesced "+coalescedEdits;
          });
        });
      } catch(error) {
        if (intent.device===selectedDevice) {
          step=null; gesture=pointerGesture=null; intents.clear(); state=null; samples.clear(); detailDue=true; controls();
          status(error.message,true,true); onStage(selectedDevice,"Synchronizing");
        }
      } finally {
        activeIntent=null;
        // Keep a dragged control stable between acknowledgements.
        if (pointerGesture!==intent.key && !intents.has(intent.key)) markPending();
      }
    }
  }
  // EttoreBox sound view: the signal strip selects one block inspector.
  // Slot indices remain the device's actual indices, including missing LLFX.
  // Measure the loaded typeface. Keep short labels at their CSS size and
  // reserve space for the longest word at the readable minimum.
  function fitNames() {
    for (const label of document.querySelectorAll("#live-chain .tsel .tl, #block h2, #block legend, #block .prm>span, #block .choice>span")) {
      if (!label.clientWidth) continue;
      label.style.fontSize="";
      const normal=parseFloat(getComputedStyle(label).fontSize);
      for (let size=Math.floor(normal); size>=14 && label.scrollWidth>label.clientWidth; --size)
        label.style.fontSize=size+"px";
      const tile=label.closest("article.tile");
      if (tile && label.scrollWidth>label.clientWidth)
        tile.style.setProperty("--name-min",(label.scrollWidth+tile.offsetWidth-label.clientWidth)+"px");
    }
  }
  const nameObserver=typeof ResizeObserver==="function" ? new ResizeObserver(fitNames) : null;
  document.fonts?.ready.then(fitNames);

  function paintChain(s,slots) {
    const selected=slots.find(slot=>slot.i===focusSlot) || slots[0];
    focusSlot=selected?.i ?? 0;
    const chain=$("live-chain");
    const routed=s.parallel;
    if (!routed) junction=null;
    chain.classList.toggle("parallel",!!s.parallel);
    chain.classList.toggle("routed",!!routed);
    const restoreFocus=chain.contains(document.activeElement);
    function select(i) {
      const current=!junction && focusSlot===i;
      junction=null;
      if (focusSlot!==i) ++selectionEpoch;
      focusSlot=i;
      if (matchMedia("(max-width:700px)").matches) document.body.classList.add("inspecting");
      const row=slots.find(item=>item.i===i);
      // Opening the current inspector on touch only changes visibility.
      if (current && row && !row.loading && row.revision===s.rev) return;
      if (row && !row.missing && (row.loading || row.revision!==s.rev)) {
        row.loading=true;
        detailDue=true; requestDetails();
      }
      paintChain(s,slots);
      chain.querySelector(".sel .tsel")?.focus({preventScroll:true});
    }
    function moveSlot(from,to) {
      return transact(async link=>{
        const {slot,spare,pre}=destination(s,from,to);
        await trackedEdit(link,s.rev,edit.move,[from,to]);
        focusSlot=spare===undefined ? slot : slot-Number(spare<slot && slot<=pre)+Number(pre<=slot && slot<spare);
        junction=null;
        samples.clear();
      });
    }
    function toggleSlot(i) {
      const key=[edit.enable,i,""].join("/");
      const last=intents.get(key) || (activeIntent?.key===key ? activeIntent : null);
      const enabled=last?.device===selectedDevice ? last.bytes[1] : s.masks[s.scene]&(1<<i);
      send(edit.enable,[i,+!enabled],s.rev);
    }
    function moveNode(node,value) {
      const split=node==="SPLIT";
      const width=s.end-s.mid;
      const at=Math.max(split ? 0 : s.pre+Number(!width),
        Math.min(split ? s.mid-Number(!width) : 16-width,value));
      if (at===(split ? s.pre : s.mid)) return;
      return transact(async link=>{
        await trackedEdit(link,s.rev,edit.route,split ? (s.mix ? mixBytes(s,s.mode,s.mix,s.manual,at) : [1,at,s.mid,s.end,s.balance]) : [2,at]);
        if (!split) focusSlot=mergePosition(s,at,focusSlot);
        samples.clear();
      });
    }
    function clearDrop() {
      chain.querySelector(".drop")?.classList.remove("drop","after");
    }
    function endDrag() {
      dragSlot=null;
      clearDrop();
      chain.classList.remove("moving");
    }
    function dropAt(tile,e,commit) {
      if (!tile || dragSlot?.rev!==s.rev) return;
      const from=dragSlot.i,to=Number(tile.dataset.slot);
      const rect=tile.getBoundingClientRect();
      const after=!tile.classList.contains("insert-fx") && (matchMedia("(max-width:700px)").matches ?
        e.clientY>rect.top+rect.height/2 : e.clientX>rect.left+rect.width/2);
      if (!commit) {
        clearDrop();
        tile.classList.add("drop");
        tile.classList.toggle("after",after && to<16);
        return;
      }
      if (typeof from==="string") {
        const edge=to>=insert ? [s.pre,s.mid,s.end,16][to-insert] : to+Number(after);
        moveNode(from,from==="MERGE" && edge>s.mid ? Math.max(s.mid,edge-(s.end-s.mid)) : edge);
      } else if (from!==to) {
        let target=to;
        if (routed && to<16) {
          const part=routeSection(s,to),next=slots.find(item=>item.i>to && routeSection(s,item.i)===part);
          target=after ? (next ? before+next.i : insert+part) : before+to;
        }
        moveSlot(from,target);
      }
    }
    function dropTarget(tile,to) {
      tile.dataset.slot=to;
      tile.ondragover=e=>{
        if (dragSlot?.rev!==s.rev) return;
        e.preventDefault();
        dropAt(tile,e,false);
      };
      tile.ondrop=e=>{e.preventDefault();dropAt(tile,e,true);endDrag();};
    }
    const tiles=slots.map(({i,name,missing,category},index)=>{
      const on=!!(s.masks[s.scene]&(1<<i)) && !missing;
      const choose=h("button",{className:"tsel",tabIndex:i===focusSlot?0:-1,onclick:()=>select(i)},
        h("span",{className:"tt",textContent:"Slot "+(i+1)}),h("strong",{className:"tl",textContent:name}));
      choose.setAttribute("aria-pressed",String(!junction && i===focusSlot));
      choose.setAttribute("aria-keyshortcuts","Space ArrowLeft ArrowRight Alt+ArrowLeft Alt+ArrowRight");
      choose.onkeydown=event=>{
        const step=event.key==="ArrowLeft" ? -1 : event.key==="ArrowRight" ? 1 : 0;
        if (step) {
          event.preventDefault();
          if (event.altKey) {
            if (i+step>=0 && i+step<16) moveSlot(i,i+step);
          } else if (slots[index+step]) select(slots[index+step].i);
        } else if (event.key===" " && !missing) {
          event.preventDefault(); toggleSlot(i);
        }
      };
      const power=h("button",{className:"pw",disabled:missing,onclick:()=>toggleSlot(i)},
        missing?name.split(" LLFX")[0]:on?"ON":"BYPASS");
      power.setAttribute("aria-label",name+(on?" bypass":" enable"));
      const remove=h("button",{type:"button",className:"chain-remove",textContent:"×",
        title:"Remove from chain",ariaLabel:`Remove ${name} from slot ${i+1}`,
        onclick:()=>send(edit.remove,[i],s.rev)});
      const tile=h("article",{className:"tile"+(on?" on":"")+(!junction && i===focusSlot?" sel":""),draggable:true},choose,power,remove);
      tile.dataset.slot=i;
      const handle=h("button",{type:"button",className:"touch-move",textContent:"↕",title:"Drag to move"});
      handle.setAttribute("aria-label","Drag "+name+" to move");
      handle.onpointerdown=e=>{
        if (e.pointerType!=="touch" && e.pointerType!=="pen") return;
        e.preventDefault(); dragSlot={i,rev:s.rev}; handle.setPointerCapture(e.pointerId);
        if (routed) chain.classList.add("moving");
      };
      const touchTarget=e=>document.elementFromPoint(e.clientX,e.clientY)?.closest("#live-chain [data-slot]");
      handle.onpointermove=e=>{if (dragSlot) dropAt(touchTarget(e),e,false);};
      handle.onpointerup=e=>{
        if (dragSlot) dropAt(touchTarget(e),e,true);
        endDrag();
      };
      handle.onpointercancel=endDrag;
      tile.append(handle);
      const source=installed.find(item=>item.id===s.ids[i]);
      tile.style.setProperty("--c",categoryColor(category || source?.category || publishedModule(s.ids[i])?.category));
      let removePressed=false;
      tile.onpointerdown=e=>{removePressed=remove.contains(e.target);};
      tile.ondragstart=e=>{
        if (removePressed) {e.preventDefault();return;}
        dragSlot={i,rev:s.rev};
        e.dataTransfer.setData("text/plain",name);
        e.dataTransfer.effectAllowed="move";
        chain.classList.add("moving");
      };
      dropTarget(tile,i);
      tile.ondragend=endDrag;
      return tile;
    });
    let occupied=0;
    function segment(start,end) {
      const strip=[];
      for (let i=start;i<end;) {
        if (s.ids[i]) {strip.push(tiles[occupied++]); ++i; continue;}
        const first=i++;
        while (i<end && !s.ids[i]) ++i;
        const range=i===first+1 ? "Slot "+i : "Slots "+(first+1)+"–"+i;
        const empty=h("button",{className:"tile empty-range",onclick:()=>openAdd(s,s.mix && i===16 ? undefined : first)},
          h("span",{className:"tt",textContent:range}),h("strong",{className:"tl",textContent:"+ ADD FX"}));
        empty.dataset.slot=first;
        strip.push(empty);
        for (let slot=first;slot<i;++slot) {
          const target=h("div",{className:"tile move-target",textContent:"Slot "+(slot+1)});
          target.dataset.slot=slot;
          dropTarget(target,slot);
          strip.push(target);
        }
      }
      return strip;
    }
    function lane(start,end,part) {
      const name=routeSections[part], path=h("div",{className:"route-lane"});
      path.dataset.section=name;
      for (let i=start;i<end;i++) if (s.ids[i]) {
        if (room(s) && path.childElementCount) {
          const add=h("button",{type:"button",className:"insert-fx",textContent:"+",
            ariaLabel:"Insert before slot "+(i+1),onclick:()=>openAdd(s,before+i)});
          dropTarget(add,i);
          path.append(add);
        }
        path.append(tiles[occupied++]);
      }
      const empty=!path.childElementCount;
      if ((part===1 || part===2) && empty)
        path.append(h("span",{className:"dry",textContent:"DRY"}));
      const add=room(s) ? h("button",{className:"append",textContent:"+",ariaLabel:"Add to "+name,
        onclick:()=>openAdd(s,insert+part)}) : h("span",{className:"append move-end",textContent:"↳"});
      dropTarget(empty ? path : add,insert+part);
      path.append(add);
      return path;
    }
    function node(name) {
      const split=name==="SPLIT";
      const button=h("button",{type:"button",className:"junction",draggable:true,
        title:name,ariaLabel:name,ariaPressed:String(junction===name),onclick:()=>{
          junction=name;
          if (matchMedia("(max-width:700px)").matches) document.body.classList.add("inspecting");
          paintChain(s,slots);
          chain.querySelector('.junction[aria-pressed=true]')?.focus({preventScroll:true});
        }});
      button.dataset.node=name;
      button.ondragstart=e=>{
        dragSlot={i:name,rev:s.rev};
        e.dataTransfer.setData("text/plain",name);
        chain.classList.add("moving");
      };
      button.onkeydown=e=>{
        if (["ArrowLeft","ArrowRight"].includes(e.key)) {
          e.preventDefault();
          moveNode(name,(split?s.pre:s.mid)+(e.key==="ArrowRight"?1:-1));
        }
      };
      button.ondragend=endDrag;
      return button;
    }
    if (routed) {
      chain.replaceChildren(h("span",{className:"io",textContent:"IN"}),lane(0,s.pre,0),node("SPLIT"),
        h("div",{className:"lanes"},lane(s.pre,s.mid,1),lane(s.mid,s.end,2)),node("MERGE"),
        lane(s.end,16,3),h("span",{className:"io",textContent:"OUT"}));
    } else chain.replaceChildren(...segment(0,16));
    if (nameObserver) {
      nameObserver.disconnect();
      for (const button of chain.querySelectorAll(".tsel")) nameObserver.observe(button);
      nameObserver.observe($("block"));
    }
    if (restoreFocus) chain.querySelector(".sel .tsel")?.focus({preventScroll:true});
    const block=$("block");
    if (junction) {
      const split=junction==="SPLIT", width=s.end-s.mid;
      const lo=split ? 0 : s.pre+Number(!width), hi=split ? s.mid-Number(!width) : 16-width;
      const position=h("select",{ariaLabel:"Move "+junction});
      options(position,Array.from({length:hi-lo+1},(_,i)=>{
        const edge=i+lo+(split ? 0 : width);
        return [edge ? "After slot "+edge : "At input",lo+i];
      }),split ? s.pre : s.mid);
      position.onchange=()=>moveNode(junction,+position.value);
      const back=h("button",{className:"close-effect",textContent:"← Chain",onclick:()=>{
        document.body.classList.remove("inspecting");
      }});
      const remove=h("button",{textContent:"Remove parallel",onclick:async()=>{
        if (await ask("Return to Serial? All effects will be kept in A then B order.","Remove parallel","Return to Serial"))
          transact(link=>trackedEdit(link,s.rev,edit.route,[0]));
      }});
      block.style.setProperty("--c","var(--acc)");
      block.replaceChildren(h("div",{className:"block-head"},back,h("h2",{textContent:junction})),
        h("div",{className:"node-actions"},position,remove));
      if (s.mix && split) {
        const mode=h("select",{ariaLabel:"Split mode"});
        options(mode,[["SUM",1],["L/R",2],["STEREO",3]],s.mode);
        mode.onchange=()=>transact(link=>trackedEdit(link,s.rev,edit.route,mixBytes(s,+mode.value)));
        block.append(h("label",{},"Mode ",mode));
      } else if (s.mix) {
        const mix=[...s.mix];
        ["VOL A","PAN A","VOL B","PAN B"].forEach((name,i)=>{
          const output=h("output");
          const slider=h("input",{id:i ? "route-mix-"+i : "route-balance",type:"range",min:0,max:200,value:mix[i],ariaLabel:name});
          const display=n=>{output.textContent=i%2 ? (n===100 ? "C" : (n<100 ? "L" : "R")+Math.abs(n-100)) : String(n);};
          display(mix[i]);
          slider.onpointerdown=e=>{++dragId;gesture="mix";slider.setPointerCapture(e.pointerId);};
          slider.onlostpointercapture=()=>{if (gesture==="mix") gesture=null;};
          slider.oninput=slider.onchange=()=>{
            const n=+slider.value;
            if (state!==s || n===mix[i] || working || locked) return;
            mix[i]=n;
            display(n);
            send(edit.route,mixBytes(s,s.mode,mix,1),s.rev);
          };
          block.append(h("label",{className:"balance"},name,slider,output));
        });
      } else if (!split) {
        const output=h("output",{id:"route-level"});
        const slider=h("input",{id:"route-balance",type:"range",min:0,max:100,value:s.balance,ariaLabel:"Balance"});
        const display=()=>{output.textContent="A "+(100-slider.value)+"% / B "+slider.value+"%";};
        display();
        let last=s.balance;
        slider.onpointerdown=e=>{++dragId;gesture="balance";slider.setPointerCapture(e.pointerId);};
        slider.onlostpointercapture=()=>{if (gesture==="balance") gesture=null;};
        slider.oninput=slider.onchange=()=>{
          display();
          const b=+slider.value;
          if (state!==s || b===last || working || locked) return;
          send(edit.route,[1,s.pre,s.mid,s.end,b],s.rev);
          last=b;
        };
        block.append(h("label",{className:"balance"},"Balance",slider,output));
      }
      return;
    }
    if (!selected) {
      document.body.classList.remove("inspecting");
      block.replaceChildren();
      return;
    }
    if (selected.loading) {
      block.replaceChildren(h("output",{textContent:"Loading "+selected.name+" controls…"}));
      return;
    }
    const {i,name,params}=selected;
    const catalogModule=publishedModule(s.ids[i]);
    const category=selected.category || catalogModule?.category;
    const saved=installed.find(row=>row.id===s.ids[i]);
    const origin=moduleOrigin(saved,catalogModule ? [catalogModule] : []);
    const developer=installedCredit(saved) ?? (saved && saved.version===catalogModule?.version ? catalogModule.developer : undefined);
    const groupInfo=[category && categoryName(category),origin,
      developer && "Developer · "+developer].filter(Boolean).map(label=>" · "+label).join("");
    const layout=selected.layout, sequence=layout?.sequence;
    const accent=layout?.editor?.blocks[0].accent;
    block.style.setProperty("--c",isHexAccent(accent) ? accent : categoryColor(category));
    const cab=!!(selected.features&2), nam=!!(selected.features&4);
    function bindSlider(slider,k,read,display) {
      const key=[edit.param,i,k].join("/");
      let controlScene=null, lastSubmitted=null;
      const valid=()=>state===s && (controlScene===null || s.scene===controlScene) && selectedDevice && !locked && !working;
      const begin=()=>{++dragId;controlScene=s.scene; gesture=key;};
      const submit=()=>{
        const n=read();
        if (n===lastSubmitted) return;
        lastSubmitted=n;
        send(edit.param,[i,k,n&255,n>>8],s.rev);
      };
      const finish=()=>{
        controlScene=lastSubmitted=null;
        if (gesture===key) gesture=null;
        if (pointerGesture===key) {pointerGesture=null;markPending();}
        if (!draining && detailDue) window.setTimeout(poll,0);
      };
      slider.onpointerdown=()=>{if (valid()) {begin(); pointerGesture=key;}};
      slider.oninput=()=>{
        display();
        if (valid()) {if (controlScene===null) begin(); submit();}
      };
      slider.onchange=()=>{if (valid()) submit(); finish();};
      slider.onpointercancel=()=>{if (valid()) submit(); finish();};
      // A click without a value change still ends the gesture.
      slider.onpointerup=()=>window.setTimeout(finish,0);
      slider.onblur=finish;
      display();
    }
    const sync=params.find(p=>p.nativeSync);
    let synced=!!sync?.value;
    const relabel=[];
    function refreshSync(n) {
      synced=!!n;
      for (const update of relabel) update();
    }
    const tree=layout?.version>=2;
    const matrix=matrixFields(layout,params);
    const placed=new Set(layout?.editor?.blocks.flatMap(b=>(b.rows||b.table).flat()));
    const widgets=params.map((p,k)=>{
      if (!tree && p.hidden) return null;
      if (nam && !k && namModelsDevice===selectedDevice && namModels?.length) {
        const pick=h("select",{ariaLabel:"Model"});
        const key=(id,index)=>id+"/"+index;
        const entries=namModels.map(({id,index,name})=>[name,key(id,index)]);
        const current=n=>key(s.ids[i],n);
        if (!entries.some(([,v])=>v===current(p.value)))
          entries.unshift([p.choices?.[p.value] || "Current model",current(p.value)]);
        options(pick,entries,current(p.value));
        pick.onchange=()=>{
          const model=namModels.find(({id,index})=>key(id,index)===pick.value);
          pick.value=current(p.value);
          if (!model || state!==s || working || locked) return;
          transact(link=>editorEdit(link,s.rev,edit.namModel,[i,...le32(model.id),model.index]));
        };
        return h("label",{className:"choice",confirmValue:n=>{pick.value=current(n);}},
          h("span",{textContent:"Model"}),pick);
      }
      const style=layout?.fields[k].widget;
      const column=sequence?.title && sequence.steps.includes(k);
      const paired=sync && p.choices?.some(label=>syncChoice(label,false)!==label);
      const choiceText=label=>paired ? syncChoice(label,synced) : label;
      const scaleText=n=>p.semitones ? (n>24 ? "+" : "")+(n-24)+" ST" : p.pitch ? pitchText(n) : p.level ? (n ? (n>61 ? "+" : "")+(n-61)+" dB" : "Mute")
        : p.choices ? choiceText(p.choices[(n-p.min)/p.step]) : String(n)+(p.ms?" ms":p.percent?" %":"");
      if (column) {
        const input=h("input",{type:"range",min:p.min,max:p.max,step:p.step,value:p.value,ariaLabel:p.name});
        const output=h("output",{});
        const display=()=>{
          output.value=scaleText(+input.value);
          input.setAttribute("aria-valuetext",output.value);
        };
        if (paired) relabel.push(display);
        bindSlider(input,k,()=>+input.value,display);
        const title=p.name+" · "+scaleText(p.min)+" … "+scaleText(p.max);
        const widget=h("label",{title,confirmValue:n=>{input.value=n;display();}},h("span",{},p.name),input,output);
        const top=selected.schema.params[k].max;
        const zero=layout.fields[k].zero ?? (style===5 ? (p.min+top)/2 :
          p.semitones ? 24 : p.pitch ? 50 : p.level ? 61 : p.min);
        const ratio=p.max>p.min ? (Math.min(p.max,zero)-p.min)/(p.max-p.min) : 0;
        widget.style.setProperty("--zero",(95-68*ratio)+"px");
        return widget;
      }
      if(layout?.editor && style>=4) {
        const widget=editorControl(h,p,style,k,bindSlider,scaleText,matrix.has(k));
        if(paired) relabel.push(widget.refreshScale);
        return widget;
      }
      // Explicit two-state action descriptors queue one complete pulse per click.
      if (p.min===0 && p.max===1 && p.choices?.[0]==="RELEASE" && p.choices[1]==="PRESS") {
        const push=h("button",{type:"button",textContent:p.name,disabled:!!p.readOnly});
        push.onclick=()=>{
          if (state===s && !p.readOnly) send(edit.param,[i,k,1,0],s.rev,true);
        };
        const row=h("div",{className:"choice"},push);
        if (midi && !placed.has(k) && layout?.fields[k].group===62 && !p.readOnly) row.append(learnButton(1,i,k));
        return row;
      }
      // TALK descriptors encode AUTO as one choice alongside OFF and durations.
      // Keep that wire value and expose the manual choices as a separate range.
      const autoIndex=p.choices?.indexOf("AUTO") ?? -1;
      if (autoIndex>=0 && p.choices.some(label=>/^\d+ ms$/.test(label))) {
        const key=[s.active,i,s.ids[i],k].join("/");
        const autoValue=p.min+autoIndex*p.step;
        const manualChoices=p.choices.filter((_,index)=>index!==autoIndex);
        const defaultIndex=manualChoices.findIndex(label=>/^\d/.test(label));
        let autoOn=false;
        const slider=h("input",{type:"range",min:0,max:manualChoices.length-1,step:1,ariaLabel:p.name});
        const toggle=h("input",{type:"checkbox",ariaLabel:"AUTO "+p.name,disabled:!!p.readOnly});
        const output=h("output",{});
        const manualValue=()=>{
          const index=Number(slider.value);
          return p.min+(index+Number(index>=autoIndex))*p.step;
        };
        const displayValue=()=>{
          const label=manualChoices[Number(slider.value)];
          output.value=label;
          slider.setAttribute("aria-valuetext",label);
        };
        const confirmValue=n=>{
          autoOn=n===autoValue;
          if (!autoOn) {
            const index=(n-p.min)/p.step;
            manualTalk.set(key,index-Number(index>autoIndex));
          }
          slider.value=manualTalk.get(key)??defaultIndex;
          slider.disabled=autoOn || !!p.readOnly;
          toggle.checked=autoOn;
          displayValue();
        };
        toggle.onchange=()=>{
          const n=toggle.checked ? autoValue : manualValue();
          toggle.checked=autoOn;
          if (state===s && selectedDevice && !locked && !working)
            send(edit.param,[i,k,n&255,n>>8],s.rev);
        };
        confirmValue(p.value);
        bindSlider(slider,k,manualValue,displayValue);
        return h("div",{className:"prm",confirmValue},
          h("div",{className:"talk-label"},p.name,h("label",{},toggle,"AUTO")),slider,output);
      }
      if (p.semitones) {
        const label=p.name;
        const input=h("input",{type:"range",min:-24,max:24,step:1,value:p.value-24,disabled:!!p.readOnly});
        input.setAttribute("aria-label",label);
        const value=h("output",{});
        const display=()=>{value.value=(+input.value>0 ? "+" : "")+input.value;};
        bindSlider(input,k,()=>Number(input.value)+24,display);
        const confirmValue=n=>{input.value=n-24;display();};
        return h("label",{className:"prm",confirmValue},h("span",{},label),input,value);
      }
      if (p.alternateLabels) {
        const labels=[],positions=[],indices=[];
        for (const [j,text] of p.choices.entries()) {
          if (labels.at(-1)!==text) { labels.push(text); positions.push(p.min+j*p.step); }
          indices.push(labels.length-1);
        }
        const slider=h("input",{type:"range",min:0,max:labels.length-1,step:1,ariaLabel:p.name});
        const display=h("output",{});
        const render=()=>{
          display.value=labels[slider.value];
          slider.setAttribute("aria-valuetext",display.value);
        };
        const confirmValue=n=>{slider.value=indices[(n-p.min)/p.step];render();};
        confirmValue(p.value);
        bindSlider(slider,k,()=>positions[slider.value],render);
        return h("div",{className:"prm",confirmValue},h("span",{},p.name),slider,display);
      }
      // A one-to-one percentage scale can use the regular editable number field.
      // Keep the LLFX labels intact for pedal display and stored preset compatibility.
      if (style===4 && !p.promoted && p.choices?.length &&
          p.choices.every((label,j)=>label===(p.min+j*p.step)+"%"))
        p={...p,choices:undefined,percent:true};
      const numericChoices=!(nam && !k) && p.choices?.some(label=>/\d/.test(label)) &&
        p.choices.every(label=>/^(OFF|Mute|Unison|C|[LR]\d+|[+-]?\d+(?:\.\d+)?(?: ?(?:ms|s|Hz|kHz|ct|ST|dBFS|dB|%))?)$/i.test(label));
      if (p.pitch || p.level || p.physical || (p.choices && (style===1 || (style!==2 && numericChoices)))) {
        // The metadata promotion changes presentation order only. USB edits
        // keep the original wire value.
        const promoted=p.promoted ? p.min+(p.promoted-1)*p.step : null;
        const first=p.min+p.step;
        const position=n=>promoted===null ? n :
          n===promoted ? first : n>=first && n<promoted ? n+p.step : n;
        const slider=h("input",{type:"range",min:p.min,max:p.max,step:p.step,value:position(p.value)});
        const readValue=()=>{
          const n=Number(slider.value);
          if (promoted===null) return n;
          return n===first ? promoted : n>first && n<=promoted ? n-p.step : n;
        };
        slider.setAttribute("aria-label",p.name);
        const display=h("output",{});
        const displayValue=()=>{
          const n=readValue();
          const label=scaleText(n);
          display.value=label;
          slider.setAttribute("aria-valuetext",label);
        };
        if (paired) relabel.push(displayValue);
        bindSlider(slider,k,readValue,displayValue);
        return h("div",{className:"prm",confirmValue:n=>{slider.value=position(n);displayValue();}},
          h("span",{},p.name),slider,display);
      }
      if (p.choices) {
        const pick=h("select",{ariaLabel:p.name});
        const entries=p.choices.map((label,j)=>[label,p.min+j*p.step]);
        if (p.promoted) entries.splice(1,0,entries.splice(p.promoted-1,1)[0]);
        options(pick,entries,p.value);
        if (paired) {
          const update=()=>entries.forEach(([label],j)=>{pick.options[j].text=choiceText(label);});
          relabel.push(update);
          update();
        }
        pick.onchange=()=>{
          const n=Number(pick.value);
          if (p.nativeSync) refreshSync(n);
          send(edit.param,[i,k,n&255,n>>8],s.rev);
        };
        return h("label",{className:"choice",confirmValue:n=>{pick.value=n;}},h("span",{textContent:p.name}),pick);
      }
      if (cab && (k===selected.ir || k===selected.longIR)) {
        const pick=h("select",{ariaLabel:p.name});
        const rows=k===selected.longIR ? [["Off",0],["On",1]]
          : impulses.filter(e=>e.id>=p.min && e.id<=p.max).map(e=>[e.name+" · "+e.id,e.id]);
        if (!rows.some(([,v])=>v===p.value)) rows.push(["Missing IR · "+p.value,p.value]);
        options(pick,rows,p.value);
        pick.onchange=()=>send(edit.param,[i,k,Number(pick.value),0],s.rev);
        return h("label",{className:"choice",confirmValue:n=>{pick.value=n;}},h("span",{textContent:p.name}),pick);
      }
      const value=h("input",{type:"number",min:p.min,max:p.max,step:p.step,value:p.value});
      const slider=h("input",{type:"range",min:p.min,max:p.max,step:p.step,value:p.value});
      slider.setAttribute("aria-label",p.name);
      value.setAttribute("aria-label",p.name+" value");
      const showUnit=()=>{if (p.percent) slider.setAttribute("aria-valuetext",slider.value+"%");};
      showUnit();
      bindSlider(slider,k,()=>Number(slider.value),()=>{value.value=slider.value;showUnit();});
      let draftScene=null;
      value.oninput=()=>{if (draftScene===null) draftScene=s.scene;};
      value.onchange=()=>{
        const scene=draftScene;
        draftScene=null;
        if ((scene!==null && scene!==s.scene) || !value.reportValidity() || value.value==="") {
          value.value=slider.value;
          return;
        }
        const n=Number(value.value);
        slider.value=n;
        showUnit();
        send(edit.param,[i,k,n&255,n>>8],s.rev);
      };
      value.onblur=()=>{draftScene=null;value.value=slider.value;};
      const confirmValue=n=>{slider.value=n;showUnit();if (draftScene===null) value.value=n;};
      return h("div",{className:"prm",confirmValue},h("span",{},p.name+(p.ms ? " (ms)" : p.percent ? " (%)" : "")),slider,value);
    });
    // Both quick edit acknowledgments and external updates (MIDI, recall)
    // can confirm values in place without rebuilding the controls.
    const syncWidget=widgets[params.indexOf(sync)];
    if (syncWidget && relabel.length) {
      const confirm=syncWidget.confirmValue;
      syncWidget.confirmValue=n=>{confirm(n);refreshSync(n);};
    }
    if (cab) {
      widgets.push(h("button",{type:"button",textContent:"Manage cabinet IRs",onclick:()=>{
        $("tab-library").click();
        $("ir-controls").open=true;
        const slot=selected.params[selected.ir]?.value;
        if (slot!==undefined) $("ir-wav-slot").value=String(slot);
        $("ir-controls").scrollIntoView({behavior:"smooth",block:"start"});
      }}));
    }
    if(((cab && selected.ir>=0) || nam) && canWriteLibrary(selectedDevice)) {
      const device=selectedDevice;
      const toneKind=cab ? "ir" : "nam";
      const previous=cab ? impulses.find(e=>e.id===params[selected.ir]?.value) : installed.find(e=>e.id===s.ids[i]);
      const t=toneAttribution(toneKind,previous,device.demo);
      if(t) {
        widgets.push(h("a",{href:t.url,target:"_blank",rel:"noopener noreferrer"},
          ...(t.image?[h("img",{src:t.image,width:32,alt:""})]:[]),t.title+" · @"+t.creator+" · "+t.license+" · TONE3000"));
      }
      const browse=async()=>{
        try {
          const rev=s.rev;
          const slot=cab ? selected.params[selected.ir]?.value : i;
          const long=cab && !!selected.params[selected.longIR]?.value;
          const picked=await selectTone(cab?"ir":"nam",cab ?
            "Replace IR slot "+slot+" · "+(long?"Long (8192 taps)":"Short (512 taps)")+" · shared across presets" :
            "Install the capture and load it in NAM slot "+(i+1),undefined,{cacheFiles:!device.demo,dialogs});
          if(!picked) return;
          const bytes=cab ? await prepareCab(picked.file,slot,long) : await localModule([picked.file]);
          if(selectedDevice!==device || working || locked) throw Error("Pedal connection changed. Select the tone again.");
          await transact(async link=>{
            if((await readState(link)).rev!==rev) throw Error("Preset changed. Select the tone again.");
            let entry;
            if(cab) {
              await sendImpulse(link,bytes);
              entry=(await installedEffects(link,true,12)).find(e=>e.id===slot);
            } else {
              const {id}=checkModule(bytes);
              await sendModule(link,bytes,1,false,true);
              entry=(await installedEffects(link)).find(e=>e.id===id);
              const current=await readState(link);
              if(current.active!==s.active || current.scene!==s.scene || !sameRoute(current,s) ||
                 (current.ids[i]!==id && current.ids[i]!==s.ids[i]))
                throw Error("Installed in library. The selected slot changed.");
              if(current.ids[i]!==id) {
                if (bytes[33]===7)
                  await editorEdit(link,current.rev,edit.namModel,[i,...le32(id),0]);
                else await activateEffect(link,entry,i+1,s.parallel);
              }
            }
            if(entry) rememberTone(toneKind,entry,picked.tone,device.demo);
            state=null;
            return loadedTone(picked);
          });
        } catch(error) {status(error.message,true);}
      };
      widgets.push(h("button",{type:"button",onclick:browse,"ariaLabel":"Browse TONE3000"},"Browse ",
        h("img",{src:"tone3000.svg",width:92,alt:"TONE3000"})));
    }
    const section=title=>h("fieldset",{className:"effect-group"},h("legend",{},title));
    // Flatten descendants into siblings. Menu ancestry never creates a
    // stack of borders or another click in the editor.
    const sections=(layout?.sections||[]).map(({title})=>section(title));
    const primary=tree && sections.length ? section("PRIMARY") : null;
    const setup=tree ? section("SETUP") : null;
    if (setup) {
      const scene=h("button",{type:"button",className:"instance-scene",onclick:()=>toggleSlot(i)});
      showScene(scene,s,i);
      setup.append(scene);
      setup.classList.add("instance-setup");
    }
    const extras=widgets.splice(params.length), ordered=[], steps=[];
    const grid=layout?.editor && editorGrid(h,layout.editor,widgets,bankColors.accents,matrix);
    const learnTargets=[];
    if(grid) ordered.push(grid);
    for (const [k,p] of params.map((p,k)=>[k,p]).sort((a,b)=>(a[1].order??a[0])-(b[1].order??b[0]))) {
      const widget=widgets[k];
      if (!widget) continue;
      widget.dataset.controlIndex=k;
      const foot=p.name==="FOOT CC" && params[k-1]?.name==="FOOT SOURCE";
      if (midi && foot && !placed.has(k))
        widget.append(learnButton(3,i,k));
      if (p.readOnly) for (const input of widget.querySelectorAll("input,select")) input.disabled=true;
      const step=sequence?.steps.indexOf(k)??-1, group=layout?.fields[k].group;
      if(placed.has(k)) {
        const name=matrix.has(k) ? p.name+" "+matrix.get(k).row : p.name;
        if(matrix.has(k)) widget.querySelector("select,input,button")?.setAttribute("aria-label",name);
        if(!p.readOnly) {
          const reset=()=>{
            if(state!==s || working || locked || p.initial===undefined) return;
            const n=Math.max(p.min,Math.min(p.max,p.initial));
            widget.confirmValue?.(n);
            send(edit.param,[i,k,n&255,n>>8],s.rev);
          };
          widget.ondblclick=e=>{if(!e.target.closest("button")) reset();};
          widget.onkeydown=e=>{if(e.key==="Delete" && !e.target.classList.contains("learn-target")) {e.preventDefault();reset();}};
          const label=widget.querySelector(".ui4-fader > output") || widget.querySelector("span");
          if(label) {
            label.title="Reset to default";
            label.onclick=e=>{e.preventDefault();reset();};
          }
          if(midi && p.name!=="FOOT SOURCE") learnTargets.push({widget,field:k,kind:foot?3:1,name});
        }
        continue;
      }
      if (step>=0) {
        if (!sequence.title) widget.firstChild.textContent=String(step+1).padStart(2,"0");
        widget.className="pitch-step"; steps[step]=widget;
      } else if (group>=62) setup.append(widget);
      else if (group) sections[group-1].append(widget);
      else if (primary) primary.append(widget);
      else ordered.push(widget);
    }
    const fields=widgets.slice();
    if (primary) ordered.push(primary);
    const stepGroup=sequence && (tree || sequence.title) ? section(sequence.title || "SEQUENCER") : null;
    let copy;
    if (steps.some(Boolean)) {
      const row=h("div",{className:"pitch-steps"},...steps.filter(Boolean));
      if (sequence.title) {
        row.classList.add("graph");
        row.style.setProperty("--columns",sequence.steps.length<=10 ? sequence.steps.length : 8);
      } else if (sequence.steps.every(k=>params[k].semitones)) row.classList.add("bipolar");
      if (sequence.pattern>=0) {
        copy=h("button",{textContent:"Copy to Custom",onclick:()=>send(edit.copyCustom,[i],s.rev)});
        row.append(copy);
      }
      if (stepGroup) stepGroup.append(row);
      else ordered.push(row);
    }
    let columns;
    for (const [j,group] of sections.entries()) {
      if (group.children.length===1) continue;
      if (layout.sections[j].kind!==1) { columns=null; ordered.push(group); }
      else {
        if (!columns) {columns=h("div",{className:"voice-columns"});ordered.push(columns);}
        // The first control can also name its column. Keep the legend for
        // accessibility and show it normally if that control is hidden.
        const first=group.children[1];
        if (first.querySelector(":scope > span:first-child")?.textContent===layout.sections[j].title)
          group.classList.add("named-column");
        columns.append(group);
      }
    }
    if (stepGroup) {
      const first=sequence.steps[0], rank=params[first].order??first;
      const after=ordered.findIndex(group=>[...group.querySelectorAll("[data-control-index]")]
        .some(node=>params[node.dataset.controlIndex].order>rank));
      ordered.splice(after<0 ? ordered.length : after,0,stepGroup);
    }
    if (setup) ordered.push(setup);
    function refreshLayout(values) {
      for (const [k,widget] of fields.entries()) {
        if (!widget) continue;
        const step=sequence?.steps.indexOf(k)??-1;
        widget.hidden=!!values[k].hidden;
        if (step>=0) {
          widget.inert=sequence.length>=0 && step>=values[sequence.length].value;
          widget.classList.toggle("inactive",widget.inert);
        }
      }
      if (copy) copy.hidden=values[sequence.pattern].value>=4;
      for (const group of [primary,...sections,stepGroup]) {
        if (group) group.hidden=!group.querySelector("[data-control-index]:not([hidden])");
      }
      if(grid) for(const box of grid.children)
        box.hidden=!box.querySelector("[data-control-index]:not([hidden])");
      for (const el of ordered) if (el.classList.contains("voice-columns"))
        el.hidden=![...el.children].some(child=>!child.hidden);
    }
    refreshLayout(params);
    selected.refreshLayout=refreshLayout;
    widgets.splice(0,widgets.length,...extras,...ordered);
    if (!selected.missing) {
      const group=h("details",{}), pick=h("select",{"ariaLabel":"Micro Preset"});
      const actions=h("div",{className:"row"});
      const buttons={};
      const selectedId=()=>pick.value==="" ? -1 : Number(pick.value);
      function enableActions() {
        for (const key of ["Load","Export"]) buttons[key].disabled=selectedId()<0;
        for (const key of ["Rename","Delete","Replace"]) buttons[key].disabled=selectedId()<128;
      }
      const request=(link,op,data=[],id=selectedId())=>microRequest(link,i,s.rev,op,Math.max(0,id),data);
      async function inputName(initial,rename) {
        const name=dialogs ? await dialogs.name(rename?"Rename Micro Preset":"Save Micro Preset",rename?"Rename":"Save",initial,15,
          value=>/^[ -~]{1,15}$/.test(value) ? "" : "Use 1–15 printable ASCII characters.") : window.prompt("Micro Preset name (1–15 characters)",initial);
        if (name===null) return null;
        if (!/^[ -~]{1,15}$/.test(name)) throw Error("Use 1–15 printable ASCII characters.");
        const data=new Uint8Array(16);
        data.set(new TextEncoder().encode(name)); return data;
      }
      const importFile=h("input",{type:"file",accept:".json",hidden:true});
      importFile.onchange=async()=>{
        try {
          const file=importFile.files[0]; if (!file) return;
          if (file.size>4096) throw Error("Invalid Micro Preset file");
          const obj=JSON.parse(await file.text());
          if (obj.format!=="LLFX-Micro-1" || !Array.isArray(obj.record) || ![56,64,96].includes(obj.record.length) ||
              obj.record.some(x=>!Number.isInteger(x)||x<0||x>255)) throw Error("Invalid Micro Preset file");
          transact(link=>request(link,7,obj.record));
        } catch(e) {status(e.message,true);}
        importFile.value="";
      };
      for (const label of ["Load","Save as","Replace","Rename","Delete","Import","Export"]) {
        const button=h("button",{type:"button",textContent:label}); buttons[label]=button; actions.append(button);

        button.onclick=async()=>{
          if(label==="Import") {importFile.click();return;}
          if(label==="Delete" && !await ask("Delete this user Micro Preset?","Micro Preset","Delete")) return;
          let data=[];
          if(label==="Rename" || label==="Save as") {
            try {data=await inputName(label==="Rename"?pick.selectedOptions[0].textContent:"",label==="Rename");}
            catch(e) {status(e.message,true);return;}
            if(!data) return;
          }
          transact(async link=>{
            if(label==="Export") {
              const record=await request(link,1);
              saveFile(JSON.stringify({format:"LLFX-Micro-1",record:Array.from(record)}),"micro-preset.json");
              return "Micro Preset exported";
            }
            await request(link,{"Load":2,"Save as":3,"Replace":4,"Rename":5,"Delete":6}[label],data);
          });
        };
      }
      let loaded=false;
      group.ontoggle=()=>{
        if (!group.open || loaded) return;
        transact(async link=>{
          const rows=await microList(link,i,s.rev);
          pick.replaceChildren();
          for(const [title,user] of [["Factory",false],["User",true]]) {
            const section=h("optgroup",{label:title});
            for(const [name,id] of rows) if ((id>=128)===user) section.append(new Option(name,String(id)));
            if(section.children.length) pick.append(section);
          }
          loaded=true; enableActions(); return "Micro Presets loaded";
        });
      };
      pick.onchange=enableActions;
      enableActions();
      group.append(h("summary",{textContent:"Micro Preset"}),pick,actions,importFile);
      widgets.unshift(group);
    }
    const move=h("select",{className:"move-effect",ariaLabel:"Move "+name});
    const targets=[["Move…",""]];
    if (i>0) targets.push(["Move earlier",i-1]);
    if (i<15) targets.push(["Move later",i+1]);
    if (routed) routeSections.forEach((part,index)=>targets.push(["Move to "+part,insert+index]));
    options(move,targets,"");
    move.options[0].disabled=true;
    move.onchange=()=>{
      const to=move.value;
      move.value="";
      if (to!=="") moveSlot(i,Number(to));
    };
    block.replaceChildren(h("div",{className:"block-head"},h("h2",{textContent:name}),
      h("button",{className:"close-effect",type:"button",textContent:"← Chain",ariaLabel:"Back to signal chain",onclick:()=>{
        document.body.classList.remove("inspecting");
        chain.querySelector(".sel .tsel")?.focus({preventScroll:true});
      }}),
      h("button",{className:"effect-actions-toggle",type:"button",textContent:"Actions",ariaExpanded:"false",onclick:event=>{
        const toggle=event.currentTarget;
        const open=toggle.parentElement.classList.toggle("actions-open");
        toggle.setAttribute("aria-expanded",String(open));
      }}),
      h("span",{className:"pos",textContent:"Slot "+(i+1)+groupInfo}),
      ...(learnTargets.length ? [gridLearn(h,grid,learnTargets,i,selectedDevice.demo,()=>midi,bytes=>send(edit.learn,bytes))] : []),
      h("div",{className:"block-actions"},
        move,
        ...(routed && room(s) ? [h("button",{textContent:"Insert before",onclick:()=>openAdd(s,before+i)})] : []),
        h("button",{textContent:"Replace",onclick:()=>openAdd(s,i,true)}),
        h("button",{textContent:"Remove",onclick:()=>send(edit.remove,[i],s.rev)}))),
      h("div",{className:tree?"params menu-ui":"params"},...widgets.filter(Boolean)));
  }
  let thresholdCodes;
  function configureGate(extended) {
    function ordered(table,count) {
      return [0,...table.slice(1,extended ? table.length : count).map((_,i)=>i+1).sort((a,b)=>table[a]-table[b])];
    }
    thresholdCodes=ordered(gateThresholds,26);
    $("live-threshold").max=thresholdCodes.length-1;
    for (const [key,table] of [["attack",gateAttacks],["release",gateReleases]])
      options($("live-"+key),ordered(table,5).map(code=>[code ? table[code]+" ms" : "AUTO",code]),0);
    $("gate-export").hidden=!extended;
    $("gate-learn").hidden=!selectedDevice?.smartGate;
    $("gate-learn").textContent="LEARN";
  }
  function showGateThreshold() {
    const slider=$("live-threshold");
    const index=slider.valueAsNumber;
    const label=index===0 ? "AUTO" : gateThresholds[thresholdCodes[index]]+" dBFS";
    $("live-threshold-value").textContent=label;
    slider.setAttribute("aria-valuetext",label);
  }
  function resolveChoices(schema,params) {
    // Resolve both label banks from the cached definition and this revision of the values.
    for (const [k,p] of params.entries()) {
      const graph=schema.layout?.sequence;
      if (graph?.alternate!==undefined && graph.steps.includes(k)) {
        p.labelBank=+!!params[graph.alternate].value;
        const name=schema.params[k].name, split=name.indexOf("|");
        p.name=split<0 ? name : p.labelBank ? name.slice(split+1) : name.slice(0,split);
      }
      const source=schema.layout?.fields[k].alternate;
      if (source===undefined || !p.choices) continue;
      p.alternateLabels=true;
      p.labelBank=+!!params[source].value;
      p.choices=p.choices.map(label=>label.split("|")[p.labelBank] || label);
    }
  }
  const bankOptions=()=>names.map((name,i)=>[presetNumber(i)+" · "+(name===null ? "Empty" : name||"Untitled"),i]);
  function paint(s,slots) {
    const activeChanged=!state || state.active!==s.active;
    if (activeChanged) junction=null;
    const prior=$("live-presets").value || "0";
    if(!state || s.bank!==state.bank || activeChanged) {
      options($("live-presets"),bankOptions(),activeChanged && s.active<40 ? s.active : prior);
      $("preset-search").oninput();
    }
    if (bankColors) {
      const swatches=$("preset-swatches");
      if (swatches.childElementCount!==bankColors.palette.length) swatches.replaceChildren(...colorNames().map((name,i)=>{
        const input=h("input",{type:"radio",name:"preset-color",value:String(i),title:name});
        input.setAttribute("aria-label",name);
        return input;
      }));
      for (const input of swatches.children) {
        const i=Number(input.value);
        input.style.setProperty("--swatch",bankColors.palette[i]);
        input.checked=i===s.color;
      }
      for (const opt of $("live-presets").options) {
        const i=Number(opt.value);
        if (names[i]===null) continue;
        opt.style.color=bankColors.palette[bankColors.slots[i]];
        opt.style.backgroundColor="#10131a";
      }
    }
    $("long-tap-mute").checked=s.longTapMute!==0;
    $("live-clock").value=s.midiClock;
    $("live-thru").checked=!!s.midiThru;
    $("live-midi-bpm").checked=!!s.midiBpm;
    $("usb-send-row").hidden=$("usb-return-row").hidden=s.usbSend===undefined;
    if (s.usbSend!==undefined) {
      $("usb-send").value=s.usbSend;
      $("usb-return").value=s.usbReturn;
    }
    $("live-overclock").value=s.overclock;
    $("live-bpm").value=s.bpm;
    $("live-name").value=s.name;
    $("preset-save").disabled=$("live-save").disabled=s.active===255;
    if(!$("live-scenes").childElementCount)$("live-scenes").replaceChildren(...Array.from("ABCD",(letter,i)=>{
      const button=h("button",{textContent:letter,disabled:s.active===255,onclick:()=>send(edit.scene,[i],state.rev)});
      button.setAttribute("aria-pressed",String(i===s.scene));
      return button;
    }));
    for(const [i,button] of [...$("live-scenes").children].entries()) {
      button.disabled=s.active===255;button.setAttribute("aria-pressed",String(i===s.scene));
    }
    paintColors?.(s,(i,word)=>word===undefined ? send(edit.scene,[i]) :
      send(edit.sceneColor,[i,word&255,word>>8]));
    $("live-gate").checked=!!s.gate[0];
    const listening=selectedDevice.smartGate && s.gateListening;
    $("gate-learn").disabled=$("live-threshold").disabled=!!listening;
    $("gate-learn").textContent=listening ? "LISTENING…" : "LEARN";
    $("live-threshold").value=thresholdCodes.indexOf(s.gate[1]);
    $("live-attack").value=s.gate[2];
    $("live-release").value=s.gate[3];
    showGateThreshold();
    $("live-latency").value=String(s.latency);
    const override=$("latency-override"), overrideNote=$("live-latency-override");
    override.disabled=s.latencyOverride===undefined;
    override.value=s.latencyOverride ?? 0;
    overrideNote.hidden=!(s.latencyOverride>0);
    overrideNote.textContent=overrideNote.hidden ? "" : "Override · "+override.selectedOptions[0]?.textContent;
    $("live-limit").value=s.limit;
    updateDspLimit(s);
    paintChain(s,slots);
    options($("ir-installed"),impulses.map(e=>[(e.damaged?"Damaged · ":e.incompatible?"Incompatible · ":"")+e.name+" · slot "+e.id,e.id]),$("ir-installed").value);
    $("library-space").textContent=(s.free/1024).toFixed(1)+" KiB available";
    paintStatus(s);
  }
  function paintStatus(s) {
    $("live-status").textContent=(s.active===254 ? "Preset -- · Unsaved · "+"ABCD"[s.scene] : s.active===255 ? "Unsaved chain" : "Preset "+presetNumber(s.active)+(s.dirty ? "*" : "")+" · "+(s.name||"Untitled")+" · "+"ABCD"[s.scene])+(selectedDevice?.demo ? " · DEMO" : selectedDevice && baseLatency[s.dma] ? " · "+baseLatency[s.dma] : "")+(s.midiBpm ? " · "+s.effectiveBpm+" BPM" : "");
  }
  const probeAfter=new Map();
  const lastReadout=new Map();
  async function updateReadouts(link,device,s) {
    if (device.demo || device.transport==="Bluetooth" || document.hidden || $("block").closest("[hidden]")) return;
    const slot=focusSlot, id=s.ids[slot], enabled=s.masks[s.scene]&~s.missing;
    const unique=id && s.ids.filter((other,i)=>other===id && (enabled&(1<<i))).length===1;
    const key=id+"/"+slot;
    let values=lastReadout.get(key);
    if (id && (enabled&(1<<slot)) && !(probeAfter.get(key)>performance.now())) {
      values=await delayReadouts(link,id,slot,!unique);
      // A module without readouts needs only an occasional discovery request.
      probeAfter.set(key,performance.now()+(values ? 250 : 5000));
      lastReadout.set(key,values);
    }
    if (!(enabled&(1<<slot))) values=null;
    if (selectedDevice!==device || focusSlot!==slot || dragSlot || document.hidden || $("block").closest("[hidden]")) return;
    const block=$("block");
    const oldNodes=block.querySelectorAll(".delay-readout");
    if(oldNodes.length && oldNodes.length===values?.size &&
        [...values].every(([k,text])=>block.querySelector(k==="status"?".tracker-readout":'[data-control-index="'+k+'"] .delay-readout')?.textContent===text))return;
    for (const old of oldNodes) old.remove();
    for (const [k,text] of values || []) {
      if (k==="status") {
        block.prepend(h("output",{className:"delay-readout tracker-readout",textContent:text}));
        continue;
      }
      const widget=block.querySelector('[data-control-index="'+k+'"]');
      if (widget) widget.append(h("small",{className:"delay-readout",textContent:text}));
    }
  }
  // Static controls are package-wide. Samples belong to one physical slot
  // and one live revision, including when several MIDI rows target that slot.
  async function readControls(link,device,s,i,current) {
    const id=s.ids[i], old=samples.get(i);
    const previous=old?.id===id && old.library===s.library && old.active===s.active && old.scene===s.scene ? old : null;
    let sample=previous;
    if (sample?.revision!==s.rev) {
      const context=device.demo ? [] : [...le32(id),s.active,s.scene];
      const live=await editorValues(link,i,s.rev,previous,context);
      if (!current()) return;
      const schema=await definitions.resolve(device,id,live,()=>supports16() ? editorDefinition(link,i,s.rev) : editorSlot(link,i,s.rev,true,true,true));
      if (!current()) return;
      sample={id,library:s.library,active:s.active,scene:s.scene,revision:s.rev,
        crc:live.crc,signature:live.signature,values:live.values,schema};
      samples.set(i,sample);
    }
    // Quick ACKs may mutate the displayed controls. Keep the confirmed values separate.
    const params=sample.schema.params.map((p,k)=>{
      const next={...p,...sample.values[k]};
      if (p.choices) {
        const count=1+(next.max-p.min)/p.step;
        if (count<p.choices.length) next.choices=p.choices.slice(0,count);
      }
      return next;
    });
    resolveChoices(sample.schema,params);
    return {...sample,params};
  }

  async function loadMidiTargets(link,device,s) {
    if (!midi || midiRevision===s.rev || $("settings").hidden) return;
    const current=()=>device===selectedDevice && state===s && !$("settings").hidden;
    const targets=new Map();
    for (const map of midi.maps) {
      if (!map || !s.ids[map.slot] || (s.missing & (1<<map.slot)) || targets.has(map.slot)) continue;
      const slot=await readControls(link,device,s,map.slot,current);
      if (!current()) return;
      targets.set(map.slot,slot);
    }
    paintMidiTargets(s,targets);
    midiRevision=s.rev;
    $("midi-preset").disabled=locked || working;
  }
  async function loadDetail(link,device,s) {
    const i=focusSlot, row=rows.find(r=>r.i===i);
    if (junction || !row || row.missing) {detailDue=false;return;}
    const current=()=>!junction && selectedDevice===device && i===focusSlot && s===state;
    const sample=await readControls(link,device,s,i,current);
    if (!current()) return;
    const {schema,params}=sample;
    let modelsChanged=false;
    if (schema.features&4 && (device!==namModelsDevice || namModelsRevision!==s.library)) {
      const capabilities=await executionCapabilities(link,true);
      const models=capabilities.namModels ? await editorNamModels(link,s.library) : null;
      if (junction || selectedDevice!==device || i!==focusSlot || s!==state) return;
      namModels=models; namModelsDevice=device; namModelsRevision=s.library;
      modelsChanged=true;
    }
    const tree=schema.layout?.version>=2;
    // A definition is immutable. Only these live flags affect widget shape.
    const previous=row.params;
    const updateInPlace=!modelsChanged && row.schema===schema && !row.loading && (tree || !schema.layout?.sequence) &&
      (row.ir===undefined || previous[row.ir]?.value===params[row.ir]?.value) &&
      previous.every((p,k)=>p.max===params[k].max && p.labelBank===params[k].labelBank &&
        p.readOnly===params[k].readOnly && (tree || p.hidden===params[k].hidden));
    const sameModule=row.crc===sample.crc;
    Object.assign(row,schema,{schema,loading:false,params,crc:sample.crc,revision:s.rev});
    detailDue=false;
    if (updateInPlace) {
      if(schema.layout?.sequence || previous.some((p,k)=>p.hidden!==params[k].hidden))row.refreshLayout?.(params);
      for (const [k,p] of params.entries()) {
        if (p.value===previous[k].value) continue;
        const widget=$("block").querySelector('[data-control-index="'+k+'"]');
        widget?.confirmValue?.(p.value);
      }
      return;
    }
    const active=$("block").contains(document.activeElement) ? document.activeElement : null;
    const index=active?.closest("[data-control-index]")?.dataset.controlIndex;
    const y=active?.getBoundingClientRect().top;
    paintChain(s,rows); markPending();
    if (index!==undefined && sameModule) {
      const selector=active.tagName==="INPUT" ? "input[type="+active.type+"]" : active.tagName;
      const control=$("block").querySelector('[data-control-index="'+index+'"]:not([hidden]) '+selector);
      if (control) {
        control.focus({preventScroll:true});
        window.scrollBy(0,control.getBoundingClientRect().top-y);
      }
    }
  }
  const syncBanks=bankControls($,transact,()=>installed,()=>[...officialRows,...communityRows],
                               ()=>selectedDevice?.maintenanceMute,dialogs);
  async function sync(link,device,fast=false) {
    // Idle cache writes do not advance the editor revision. Piggyback on
    // the slow poll while Memory is visible, keeping event reads compact.
    const checkUsage=supports15() && (refreshUsage || (!fast && !$("memory-view").hidden && performance.now()-usageChecked>=5000));
    refreshUsage=false;
    let snapshot=await readState(link,checkUsage ? null : state);
    if(checkUsage)usageChecked=performance.now();
    for (let retry=0;;++retry) {
      try {
        await applySnapshot(link,device,snapshot,fast);
        if (device===selectedDevice && state?.rev===snapshot.rev)
          await loadMidiTargets(link,device,state);
        return;
      }
      catch (error) {
        if (error.pedalStatus!==5 || retry>=2 || selectedDevice!==device) throw error;
        const current=await readState(link);
        if (current.rev===snapshot.rev && current.dma===snapshot.dma) throw error;
        snapshot=current;
        detailDue=true;
      }
    }
  }
  async function applySnapshot(link,device,s,fast) {
    if (selectedDevice!==device) return;
    if (step && !matches(step.expected,s)) {step=null;showHistory();}
    if (libraryRevision!==s.library) {
      probeAfter.clear();lastReadout.clear();
      const entries=await installedEffects(link);
      if (device!==selectedDevice) return;
      for (const [id,credit] of credits) {
        const match=entries.find(e=>e.id===id && e.version===credit.version);
        if (!match || (credit.generation!==undefined && match.generation!==credit.generation)) credits.delete(id);
        else credit.generation=match.generation;
      }
      installed=entries;
      libraryRevision=s.library;
      if ($("add-dialog").open) sourceOptions($("add-module").value);
      controls();
    }
    // Bluetooth initialization holds the controls locked. The first
    // interruptible poll can read the eight bank slots after Sound is ready.
    const deferBanks=locked && !state && device.transport==="Bluetooth" && soundSelected();
    const banks=await syncBanks(link,device,s,deferBanks);
    if (!deferBanks) await memory.sync(link,device,s,interrupted,banks);
    if (selectedDevice!==device) return;
    if (!fast && soundSelected() && !device.demo && device.transport!=="Bluetooth" && rows.some(row=>s.ids[row.i]===state?.ids[row.i] && (row.features&2))) {
      const [peak,over,miss,drop,long,bound,due,irq,faults]=await splitStats(link);
      if (selectedDevice!==device) return;
      $("ir-timing").textContent=(bound ? (long?"Long":"Short") : "IR missing")+" · IRQ peak "+irq+" µs · DMA faults "+faults+
        " · CPU1 CAB IR peak "+peak+" µs / phase budget "+due+" µs · overruns "+over+" · missed returns "+miss+" · dropped inputs "+drop;
    } else if (!fast) $("ir-timing").textContent="";
    if (state && s.rev===state.rev && s.dma===state.dma) {
      state.dmaCache=s.dmaCache;
      if (detailDue) return loadDetail(link,device,state);
      if (!fast) return updateReadouts(link,device,s);
      return;
    }
    {
      const next=await midiState(link,s.rev,supports16()?13:11);
      if (device!==selectedDevice) return;
      const changed=JSON.stringify(next)!==JSON.stringify(midi);
      midi=next;
      if (changed) {
        paintGlobalMidi();
        for (const button of $("block").querySelectorAll(".midi-learn")) button.refresh();
      }
      if (changed || s.library!==state?.library || s.active!==state?.active ||
          s.ids.some((id,i)=>id!==state?.ids[i]) || s.missing!==state?.missing) {
        $("midi-rows").replaceChildren();
        midiKey="";
        midiRevision=null;
        $("midi-preset").disabled=true;
      }
    }
    // Physical switches and parameter changes normally leave the bank and chain intact.
    if (state && Object.keys(s).every(key=>{
      if (["rev","masks","scene","dirty","name"].includes(key)) return true;
      const a=state[key], b=s[key];
      return a===b || (Array.isArray(b) && a?.length===b.length && b.every((v,i)=>v===a[i]));
    })) {
      const masksChanged=state.scene!==s.scene || state.masks.some((mask,i)=>mask!==s.masks[i]);
      const statusChanged=state.name!==s.name || state.dirty!==s.dirty;
      if(state.name!==s.name)$("live-name").value=s.name;
      Object.assign(state,s);
      if (masksChanged) updateMasks(state);
      else if (statusChanged) paintStatus(state);
      detailDue=true;
      return loadDetail(link,device,state);
    }
    const bank=bankRevision!==s.bank ? await editorNames(link,s.rev) : names;
    const colors=bankRevision!==s.bank ? await editorColors(link,s.rev,extendedColors()) : bankColors;
    if (irRevision!==s.library) {
      const entries=await installedEffects(link,true,12);
      if (device!==selectedDevice) return;
      impulses=entries; irRevision=s.library;
    }
    const slots=[];
    for (const [i,id] of s.ids.entries()) {
      if (!id) continue;
      if (s.missing & (1<<i)) {
        const file=installed.find(m=>m.id===id);
        const detail=file?.incompatible ? "Incompatible" : file?.damaged ? "Damaged" : file ? "Unloaded" : "Missing";
        slots.push({i,name:detail+" LLFX "+(file?.name || id.toString(16)),params:[],missing:true});
      }
      else {
        const prior=state?.active===s.active && state.ids[i]===id && state.library===s.library &&
          rows.find(row=>row.i===i && !row.missing);
        slots.push(prior || {i,name:installed.find(e=>e.id===id)?.name || "LLFX "+id.toString(16),params:[],loading:true});
      }
    }
    if (device!==selectedDevice || dragSlot) return;
    names=bank; bankColors=colors; bankRevision=s.bank; rows=slots;
    paint(s,slots);
    state=s;
    controls();
    detailDue=true;
    await loadDetail(link,device,s);
    onStage(device,"Ready");
  }
  function transact(action,report) {
    if (working || locked || !selectedDevice) return;
    const inSound=soundSelected();
    report ??= (message,error=false)=>{
      if(!$("memory-view").hidden) {
        $("memory-progress").textContent=message;
        $("memory-progress").hidden=!message;
      } else status(message,error,inSound || soundSelected());
    };
    working=true;
    controls();
    const device=selectedDevice;
    pending=pending.then(()=>withLink(device,async link=>{
      try {
        const message=await action(link);
        try { await sync(link,device); }
        catch (error) {
          if (typeof message!=="string") throw error;
          state=null;
          report(message+" Editor sync: "+error.message,true);
          return;
        }
        report(typeof message==="string" ? message : "");
        return true;
      } catch(error) {
        // Restore authoritative controls for rejected or stale edits.
        step=null;
        report(error.message,true);
        state=null;
        try { await sync(link,device); } catch { /* Poll again after reconnect. */ }
        throw error;
      }
    })).catch(e=>{report(e.message,true);}).finally(()=>{working=false;controls();});
    return pending;
  }
  function requestDetails() {
    // A tap during a slow transfer must survive the busy guard in poll().
    const requested=selectionEpoch;
    pending.then(()=>{
      if (requested===selectionEpoch && (detailDue || (!$("settings").hidden && midiRevision!==state?.rev)))
        window.setTimeout(poll,0);
    });
  }
  function poll(fromEvent=false,openingMemory=false) {
    if (dragSlot || gesture || draining || working || locked || pollBusy || !selectedDevice || document.hidden) {
      if (fromEvent && selectedDevice) scheduleEvents(eventInterval(selectedDevice));
      return;
    }
    pollBusy=true;
    const device=selectedDevice, stream=eventStream, startSelection=selectionEpoch;
    let retryDelay=eventInterval(device);
    pending=withLink(device,async link=>{
      const foregroundWaiting=()=>gesture || draining || working || device!==selectedDevice || startSelection!==selectionEpoch;
      const background=link.exchange ? {demo:link.demo,exchange:async (...args)=>{
        if (foregroundWaiting()) throw interrupted;
        const result=await link.exchange(...args);
        if (foregroundWaiting()) throw interrupted;
        return result;
      }} : {
        send(frame) {if (foregroundWaiting()) throw interrupted; return link.send(frame);},
        drain() {if (foregroundWaiting()) throw interrupted; return link.drain();},
        async read(timeout) {const result=await link.read(timeout); if (foregroundWaiting()) throw interrupted; return result;}
      };
      const event=stream?.latest;
      const started=performance.now();
      // The directory carries its own revision and capacity. On an explicit
      // open, try those against the last synced inventory before spending a
      // BLE round trip on ED_STATE. Events and periodic polls stay authoritative.
      if (openingMemory && device.transport==="Bluetooth" && !event && state && !detailDue && state.library===libraryRevision) {
        const banks=syncBanks.cached(device,state);
        if (banks || device.firmwareInfo?.layout!=="LIB6")
          await memory.sync(background,device,state,interrupted,banks,true);
      }
      // Always recheck banks and idle DMA cache writes. Revision values
      // can wrap or collide, so never apply notification values as state.
      await sync(background,device,fromEvent);
      if (event && stream===eventStream) {
        const now=performance.now();
        stream.elapsed=now-event.at;
        stream.nextRead=started+Math.max(eventInterval(device),(now-started)*2);
        if (event===stream.latest) stream.latest=null;
        if (!$("settings").hidden) showSync(stream);
      }
      if (!fromEvent && stream===eventStream && stream) await maintainEvents(background,stream);
    },true).catch(e=>{
      if (e===interrupted || device!==selectedDevice) return;
      retryDelay=1000;
      controls();
      if (!state) onStage(device,"Synchronizing");
      $("live-status").textContent=e.message;
    }).finally(()=>{pollBusy=false;scheduleEvents(retryDelay);});
  }
  const dest=()=>Number($("live-presets").value);
  if (typeof matchMedia==="function") {
    const mobile=matchMedia("(max-width:700px)");
    const sizeBank=()=>{
      $("live-presets").size=mobile.matches ? 1 : 10;
      $("preset-actions").open=!mobile.matches;
    };
    sizeBank(); mobile.addEventListener("change",sizeBank);
  }
  $("live-presets").onchange=async()=>{
    controls();
    if (state && names[dest()]!=null && dest()!==state.active) {
      const message="Discard unsaved changes and load this preset?";
      if (state.dirty && dialogs) {
        const slot=dest(), rev=state.rev;
        $("live-presets").value=String(state.active);
        controls();
        if (await dialogs.confirm(message,"Load preset","Discard and load")) send(edit.load,[slot],rev);
      } else if (!state.dirty || confirm(message)) send(edit.load,[dest()]);
      else {$("live-presets").value=String(state.active); controls();}
    }
  };
  $("preset-search").oninput=()=>{
    const query=$("preset-search").value.trim().toLowerCase();
    for (const option of $("live-presets").options) option.hidden=!option.textContent.toLowerCase().includes(query);
  };

  $("preset-save").onclick=$("live-save").onclick=()=>state.active===254 ? $("live-copy").onclick() : send(edit.save,[state.active]);
  $("live-new").onclick=()=>send(edit.temp,[]);
  $("live-copy").onclick=()=>{
    if (!bankColors) return;
    const free=names.findIndex((name,i)=>name===null && i!==state.active);
    const slot=dest()!==state.active ? dest() : free>=0 ? free : (dest()+1)%names.length;
    options($("save-as-target"),names.flatMap((name,i)=>i===state.active ? [] : [[presetNumber(i)+" · "+(name??"Empty"),i]]),slot);
    saveTarget={slot,rev:state.rev,device:selectedDevice};
    $("save-as-target").onchange=()=>{
      saveTarget.slot=Number($("save-as-target").value);
      $("save-as-write").textContent=names[saveTarget.slot]==null ? "Save" : "Overwrite slot "+presetNumber(saveTarget.slot);
    };
    $("save-as-write").textContent=names[slot]===null ? "Save" : "Overwrite slot "+presetNumber(slot);
    $("save-as-name").value=state.name;
    $("save-as-name").setCustomValidity("");
    colorOptions($("save-as-color"),state.color);
    $("save-as-dialog").showModal();
    $("save-as-cancel").focus();
  };
  $("save-as-color").onchange=()=>{$("save-as-color").style.color=bankColors.palette[Number($("save-as-color").value)];};
  $("save-as-name").oninput=()=>$("save-as-name").setCustomValidity("");
  $("usb-send").onchange=()=>send(edit.usbRoutes,[+$("usb-send").value,state.usbReturn]);
  $("usb-return").onchange=()=>send(edit.usbRoutes,[state.usbSend,+$("usb-return").value]);
  $("live-overclock").onchange=()=>send(edit.overclock,[Number($("live-overclock").value)]);
  $("preset-color").onchange=e=>send(edit.presetColor,[Number(e.target.value)]);
  $("save-as-cancel").onclick=()=>$("save-as-dialog").close();
  $("save-as-write").onclick=()=>{
    const draft=saveTarget, name=$("save-as-name").value;
    if (!/^[ -~]{0,16}$/.test(name)) { $("save-as-name").setCustomValidity("Use up to 16 printable ASCII characters."); $("save-as-name").reportValidity(); return; }
    $("save-as-dialog").close();
    if (!draft || selectedDevice!==draft.device || state?.rev!==draft.rev) {status("Preset changed. Select the destination again."); return;}
    send(edit.saveAs,[draft.slot,Number($("save-as-color").value),...new TextEncoder().encode(name)],draft.rev);

  };
  $("live-export").onclick=()=>exportSaved(false);
  $("gate-export").onclick=()=>exportSaved(true);
  function exportSaved(olderGate) {
    const slot=dest(), gen=state.bank, savedName=names[slot];
    if (savedName===null) {status("Select a saved preset.");return;}
    let filename=savedName.replace(/[<>:"/\\|?*]/g,"_").trim().replace(/[. ]+$/,"");
    // Windows reserves device names even when they have a file extension.
    if (/^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9]) *(\.|$)/i.test(filename)) filename="_"+filename;
    if (!filename) filename="COMPUTE-"+presetNumber(slot);
    transact(async link=>{
      const file=await readPreset(link,slot+1,gen,33,extendedColors());
      if (olderGate) saveFile(olderGatePreset(file),filename+"-older-gate.llp");
      else saveFile(file,filename+".llp");
    });
  }
  $("live-import").onclick=()=>$("live-file").click();
  $("import-cancel").onclick=()=>$("import-dialog").close();
  $("import-dialog").onclose=()=>{$("import-write").onclick=null;};
  $("live-file").onchange=e=>{
    const file=e.target.files[0];
    e.target.value="";
    if (!file || !state || locked || working) return;
    if (![448,456,584,712,748,1260].includes(file.size)) {status("Select an LLP preset file.");return;}
    const device=selectedDevice, gen=state.bank;
    const dialog=$("import-dialog"), target=$("import-target"), write=$("import-write");
    $("import-filename").textContent=file.name;
    options(target,bankOptions(),dest());
    target.onchange=()=>{
      const slot=Number(target.value);
      write.textContent=(names[slot]===null ? "Import to slot " : "Overwrite slot ")+presetNumber(slot);
    };
    target.onchange();
    write.onclick=()=>{
      const slot=Number(target.value);
      dialog.close();
      if (device!==selectedDevice || gen!==state?.bank || locked || working) {
        status("Preset bank changed. Select the file again.");return;
      }
      transact(async link=>writePreset(link,slot+1,gen,new Uint8Array(await file.arrayBuffer())));
    };
    dialog.showModal();
  };
  $("dev-preset").onclick=()=>{
    const report=message=>{$("dev-preset-status").textContent=message;};
    report("Loading…");
    transact(async link=>{
      const {name,file}=await fetchDevPreset(await installedEffects(link));
      await writeWorkingPreset(link,file,40,1);
      await storageRequest(link,57);
      return "Loaded · "+name;
    },report);
  };
  $("live-name").onkeydown=e=>{
    if (e.key==="Enter" && !e.isComposing) {e.preventDefault();$("live-rename").click();}
  };
  $("live-rename").onclick=()=>{
    const name=$("live-name").value;
    if (/^[ -~]{0,16}$/.test(name)) send(edit.name,[...new TextEncoder().encode(name)]);
    else status("Use up to 16 printable ASCII characters.");
  };
  options($("live-latency"),["MINIMAL",...Object.values(baseLatency)].map((x,i)=>[x,i]),0);
  function updateDspLimit(s) {
    // PRESET follows the selection being edited. AUTO SAFE and global FIXED
    // override it, independently of the size currently running on the pedal.
    const limit=$("live-limit");
    limit.disabled=s.latencyOverride ? s.latencyOverride===1 : $("live-latency").value==="0";
    if (limit.disabled) limit.value=s.limit;
  }
  $("live-latency").onchange=()=>updateDspLimit(state);
  $("latency-override").onchange=()=>{
    const select=$("latency-override"), value=Number(select.value);
    select.value=state?.latencyOverride ?? 0;
    if (state?.latencyOverride!==undefined) send(edit.latencyOverride,[value]);
  };
  $("live-set-latency").onclick=()=>{
    const limit=$("live-limit");
    if (!limit.disabled && (!limit.reportValidity() || limit.value==="")) return;
    send(edit.latency,[Number($("live-latency").value),limit.disabled ? state.limit : Number(limit.value)]);
  };
  $("live-threshold").oninput=showGateThreshold;
  configureGate(false);
  $("gate-learn").onclick=()=>send(edit.gateLearn,[]);
  $("long-tap-mute").onchange=()=>send(edit.longTapMute,[+$("long-tap-mute").checked]);
  $("live-clock").onchange=$("live-thru").onchange=()=>send(edit.midiConfig,[Number($("live-clock").value),+$("live-thru").checked]);
  $("live-midi-bpm").onchange=()=>send(edit.midiBpm,[+$("live-midi-bpm").checked]);
  $("live-bpm").onchange=()=>{
    const input=$("live-bpm");
    if (input.value && input.reportValidity()) send(edit.bpm,[Number(input.value)]);
    else input.value=state?.bpm ?? "";
  };
  for (const key of ["gate","threshold","attack","release"]) $("live-"+key).onchange=()=>send(edit.gate,
    [+($("live-gate").checked),thresholdCodes[$("live-threshold").value],Number($("live-attack").value),Number($("live-release").value)]);

  let addState,replacing=false,addingNam=false,cabOnly=false;
  const isCab=row=>categoryName(row?.category)==="Cab";
  const addCatalog=()=>cabOnly ? [...officialRows,...communityRows] : online;
  const addSource=()=>$("add-source").value;
  let limits=[];
  function availableForAdd(row) {
    const ids=addState.ids, pos=Number($("add-position").value);
    const copies=ids.filter((id,i)=>id===row.id && !(replacing && i===pos)).length;
    return !ids.some((id,i)=>id===row.id && limits[i] && copies>=limits[i]);
  }
  function installedRows(includeDamaged) {
    return orderedModules(installed,[...officialRows,...communityRows]).filter(e=>includeDamaged || (availableForAdd(e) && !e.damaged && !e.incompatible)).map(e=>[
      (e.damaged?"Damaged · ":e.incompatible?"Incompatible · ":"")+e.name+" · "+moduleDetails(e),e.id,e.category]);
  }
  function sourceOptions(keep) {
    const source=addSource();
    const local=source==="local";
    $("add-file").hidden=!local;
    $("add-search").parentElement.hidden=local;
    $("add-results").hidden=local;
    for (const button of $("add-tabs").children) {
      button.disabled=$('add-source').querySelector('[value="'+button.dataset.source+'"]').disabled;
      button.setAttribute('aria-pressed',String(button.dataset.source===source));
    }
    const rows=source==="installed" ? installedRows(false) :
      addCatalog().filter(e=>availableForAdd(e) && !installed.some(item=>item.id===e.id)).map(e=>[e.name,e.file,e.category]);
    if (source==="installed" && !replacing && addState &&
        !addState.parallel && addState.ids.filter(Boolean).length<=14)
      rows.push(["SPLIT","split","Parallel"]);
    const query=$("add-search").value.trim().toLowerCase();
    const visible=rows.filter(([name,,category])=>(!cabOnly || category==="Cab") && (name+" "+category).toLowerCase().includes(query));
    const module=$("add-module");
    options(module,visible);
    // An unmatched value clears the selection instead of accepting the
    // first option the browser selects when rebuilding the list.
    module.value=keep ?? "";
    $("add-results").replaceChildren(...visible.map(([name,value,category])=>{
      const button=h("button",{type:"button",className:"add-result",onclick:()=>{
        sourceOptions(value);
      }},h("strong",{textContent:name.split(" · ")[0]}),h("small",{textContent:category || "Other"}));
      button.style.setProperty("--category-color",categoryColor(category));
      button.setAttribute("aria-pressed",String(String(value)===module.value));
      const entry=source==="installed" && installed.find(item=>item.id===value);
      if (!entry) return button;
      const label="Uninstall "+entry.name+" from the pedal";
      const remove=h("button",{type:"button",className:"add-uninstall",textContent:"×",title:label,
        onclick:()=>uninstallInPicker(entry)});
      remove.setAttribute("aria-label",label);
      return h("div",{className:"add-result-row"},button,remove);
    }));
    addControls();
    $("add-apply").textContent=module.value==="split" ? "Add SPLIT + MERGE" : source==="installed" ? (replacing ? "Replace in slot" : "Add to slot") : "Install and add";
  }
  function addControls() {
    const ready=!!state && !!selectedDevice && !locked && !working && !addingNam;
    $("add-apply").disabled=!ready || (addSource()==="local" ? !$("add-file").files[0] : !$("add-module").value);
    $("add-nam").hidden=replacing || cabOnly;
    $("add-nam").disabled=!ready;
    $("add-position").disabled=addingNam || cabOnly;
    $("add-cancel").disabled=addingNam && working;
    for (const button of $("add-results").querySelectorAll(".add-uninstall"))
      button.disabled=!ready || !canWriteLibrary(selectedDevice) || libraryRevision===null;
  }
  async function uninstallInPicker(entry) {
    if (!state || !canWriteLibrary(selectedDevice) || locked || working || libraryRevision===null) return;
    if (!supports16() && !confirm("Uninstall "+entry.name+" from the pedal? Presets using it may no longer work.")) return;
    const device=selectedDevice, snapshot=addState;
    const report=(message,error=false)=>{
      status(message,error);
      if ($("add-dialog").open && addState===snapshot) $("add-status").textContent=message;
    };
    report("Uninstalling "+entry.name+"…");
    let removed=false;
    if(supports16()) {
      await memory.run("delete",[{...entry,kind:"llfx"}],report);
      removed=!installed.some(item=>item.id===entry.id);
    } else await transact(async link=>{
      const current=(await installedEffects(link)).find(item=>item.id===entry.id);
      if (current && current.generation!==entry.generation)
        throw Error("The installed module changed. Select it again.");
      if (current) await removeEffect(link,current);
      const entries=await installedEffects(link);
      if (entries.some(item=>item.id===entry.id)) throw Error("The pedal did not confirm the library change.");
      if (device===selectedDevice) {
        installed=entries;
      }
      removed=true;
      return entry.name+" uninstalled.";
    },report);
    if (device!==selectedDevice || !$("add-dialog").open || addState!==snapshot) return;
    // The uninstall can advance the chain revision. Retain the dialog only
    // for the same preset/chain; don't carry a stale slot to another preset.
    if (removed && state) {
      const pos=Number($("add-position").value);
      if (state.active!==snapshot.active || state.bank!==snapshot.bank || !sameRoute(state,snapshot) ||
          state.ids.some((id,i)=>id!==snapshot.ids[i] && !(snapshot.ids[i]===entry.id && !id)) ||
          (replacing ? !state.ids[pos] : !!state.ids[pos])) {
        $("add-dialog").close();
        status(entry.name+" uninstalled. Chain changed. Select the slot again.");
        return;
      }
      addState=state;
    }
    sourceOptions($("add-module").value);
  }
  async function openAdd(s,first,replace=false,preferred,cabSource) {
    if (addingNam) return;
    try {
      limits=[];
      const device=selectedDevice;
      await withLink(device,async link=>{limits=await instanceLimits(link,s.rev);});
      if (device!==selectedDevice) return;
    } catch (e) {status(e.message,true);return;}

    replacing=replace;
    cabOnly=!!cabSource;
    $("add-heading").textContent=replace ? "Replace FX" : "Add FX";
    for (const opt of $("add-source").options)
      opt.disabled=opt.value!=="installed" && (replace || !canWriteLibrary(selectedDevice) || (cabOnly && opt.value==="local"));
    const free=replace ? [["Slot "+(first+1),first]] : s.ids.flatMap((id,i)=>!id ? [["Slot "+(i+1),i]] : []);
    if (!free.length || (!replace && !room(s))) {status("Chain full.");return;}
    if (!replace)
      s.ids.forEach((id,i)=>{if (id) free.push(["Before slot "+(i+1),before+i]);});
    if (!replace && s.parallel) {
      free.splice(0,free.length,...free.filter(([,to])=>to>=before));
      if (first===undefined || first<16) first=insert+3;
      routeSections.forEach((name,part)=>free.push(["Append to "+name,insert+part]));
    }
    if (!replace && s.mix) {
      const parts=s.parallel ? routeSections : ["chain"];
      parts.forEach((name,i)=>free.push(["Auto · "+name,auto+i]));
      if (!cabOnly && (first===undefined || first===insert+3)) first=auto+(s.parallel ? 3 : 0);
    }
    addState=s;
    options($("add-position"),cabOnly ? [["After AMP",first]] : free,first ?? free[0][1]);
    $("add-source").value=cabSource || "installed";
    $("add-search").value="";
    $("add-file").value="";
    $("add-status").textContent="";
    sourceOptions(preferred);
    if (preferred!==undefined && $("add-module").value!==String(preferred)) {
      status("This module is unavailable for the current chain.");
      return;
    }
    $("add-dialog").showModal();
  }
  $("add-source").onchange=$("add-file").onchange=()=>sourceOptions($("add-module").value);
  $("add-search").oninput=()=>sourceOptions($("add-module").value);
  for (const button of $("add-tabs").children) button.onclick=()=>{
    $("add-source").value=button.dataset.source;
    sourceOptions($("add-module").value);
  };
  $("add-cancel").onclick=()=>$("add-dialog").close();
  $("add-dialog").oncancel=event=>{
    if (addingNam && working) event.preventDefault();
  };
  $("add-nam").onclick=async()=>{
    const dialog=$("add-dialog"), s=addState, device=selectedDevice;
    if (!dialog.open || !state || !device || locked || working || replacing || addingNam) return;
    const slot=Number($("add-position").value);
    const report=(message,error=false)=>{
      if (dialog.open && addState===s) $("add-status").textContent=message;
      status(message,error);
    };
    if (!canWriteLibrary(device)) return report("Connect over USB to import NAM on this firmware.",true);
    const chooser=new AbortController();
    const cancel=()=>{if (!dialog.open) chooser.abort();};
    dialog.addEventListener("close",cancel);
    addingNam=true;
    $("add-status").textContent="";
    addControls();
    try {
      const picked=await selectTone("nam",slot>=auto ? "Install the capture and add NAM" : "Install the capture and add NAM to slot "+(addedSlot(s,slot)+1),chooser.signal,{cacheFiles:!device.demo,dialogs});
      if (!picked || !dialog.open || addState!==s) return;
      const bytes=await localModule([picked.file]);
      if (!dialog.open || addState!==s) return;
      if (device!==selectedDevice || locked || working) throw Error("Pedal connection changed. Select the tone again.");
      const checkSlot=current=>{
        if (current.active!==s.active || current.bank!==s.bank || current.scene!==s.scene ||
            !sameRoute(current,s) || (slot<16 && current.ids[slot]!==0))
          throw Error("Preset or slot changed. Select the slot again.");
      };
      await transact(async link=>{
        checkSlot(await readState(link));
        const {id}=checkModule(bytes);
        const entries=await installedEffects(link);
        let entry=entries.find(item=>item.id===id && !item.damaged && !item.incompatible);
        if (!entry) {
          await sendModule(link,bytes,1,false,true,{installed:entries},report);
          entry=(await installedEffects(link)).find(item=>item.id===id && !item.damaged && !item.incompatible);
          if (!entry) throw Error("The pedal did not confirm a compatible NAM installation.");
        }
        rememberTone("nam",entry,picked.tone,device.demo);
        const current=await readState(link);
        checkSlot(current);
        await editorEdit(link,current.rev,edit.add,[...le32(entry.id),...le32(entry.generation),slot]);
        focusSlot=slot>=auto ? await inserted(link,s,slot-auto) : addedSlot(s,slot); junction=null; samples.clear();
        dialog.close();
        $("tab-sound").click();
        if (matchMedia("(max-width:700px)").matches) document.body.classList.add("inspecting");
        return loadedTone(picked);
      },report);
    } catch (error) {report(error.message,true);}
    finally {
      dialog.removeEventListener("close",cancel);
      addingNam=false;
      addControls();
    }
  };
  async function inserted(link,s,part) {
    const after=await readState(link), {ids}=after;
    const inPart=(state,i)=>!state.parallel || routeSection(state,i)===part;
    const old=s.ids.filter((id,i)=>id && inPart(s,i));
    let at=0, last=0;
    for (let i=0;i<ids.length;i++) if (ids[i] && inPart(after,i)) {
      if (ids[i]!==old[at++]) return i;
      last=i;
    }
    return last;
  }
  const addedSlot=(s,slot)=>slot<16 ? slot : insertion(s,slot).slot;
  // Only the acknowledged Add FX gesture can reach this prompt. The selected
  // block's descriptor carries the NAM flag, including user captures.
  function offerCabinet(s,amp,device) {
    const row=rows.find(r=>r.i===amp)?.schema;
    if (!row || (row.features&4) || !room(s)) return;
    if (categoryName(row.category || installed.find(e=>e.id===s.ids[amp])?.category)!=="Amp" ||
        s.ids.some(id=>id && isCab(installed.find(e=>e.id===id) || publishedModule(id)))) return;
    const dialog=$("cabinet-dialog");
    dialog.returnValue="";
    dialog.onclose=()=>{
      if (dialog.returnValue!=="yes" || selectedDevice!==device || !matches(stamp(s),state)) return;
      const choices=installed.filter(e=>isCab(e) && !e.damaged && !e.incompatible);
      const next=amp+1, part=routeSection(s,amp);
      const to=s.parallel && routeSection(s,next)!==part ? insert+part :
        next===16 || s.ids[next] ? before+next : next;
      if (choices.length===1) return transact(link=>addCabinet(link,s,choices[0],to));
      if (!choices.length && !canWriteLibrary(device)) return status("Connect over USB to install a cabinet.",true);
      openAdd(s,to,false,undefined,choices.length ? "installed" : "github");
    };
    dialog.showModal();
  }
  async function addCabinet(link,s,effect,to) {
    const device=selectedDevice, snapshot=link.snapshot?.();
    // Serial slot 16 has no 'before next' destination. Use the existing
    // move command after adding to a gap, keeping both edits in one step.
    const tail=to===before+16;
    const {slot,from=slot}=tail ? {slot:15,from:s.ids.lastIndexOf(0)} : insertion(s,to);
    const data=[...le32(effect.id),...le32(effect.generation),tail ? from : to];
    await editorEdit(link,s.rev,edit.add,data);
    let after=await readState(link);
    if (device!==selectedDevice || after.ids[tail ? from : slot]!==effect.id ||
        s.active!==after.active || s.bank!==after.bank || s.library!==after.library || s.scene!==after.scene)
      throw Error("Pedal changed. Check the chain.");
    if (tail) {
      await editorEdit(link,after.rev,edit.move,[from,slot]);
      after=await readState(link);
    }
    const item={before:stamp(s),undo:[edit.remove,[from]],redo:[edit.add,data]};
    if (snapshot) item.demo={undo:snapshot,redo:link.snapshot()};
    else {
      if (from!==slot) item.moveBack=[slot,from];
      if (tail) item.moveAfter=[from,slot];
      if (!sameRoute(s,after)) item.route=s.mix ? mixBytes(s) : [1,s.pre,s.mid,s.end,s.balance];
    }
    remember(item,after);
    focusSlot=slot; junction=null; samples.clear();
  }
  $("add-apply").onclick=async()=>{
    if (working || locked || !selectedDevice || !state || addingNam) return;
    const slot=Number($("add-position").value), source=addSource(), s=addState;
    const op=replacing ? edit.replace : edit.add;
    const selection=$("add-module").value, files=Array.from($("add-file").files);
    const remote=addCatalog().find(row=>row.file===selection);
    const cabinet=cabOnly,device=selectedDevice;
    let added;
    $("add-dialog").close();
    const success=await transact(async link=>{
      if (selection==="split" && source==="installed" && !replacing) {
        const at=slot>=auto ? s.ids.indexOf(0) : slot>=before ? slot-before : slot;
        await trackedEdit(link,s.rev,edit.route,splitAt(s,at));
        return;
      }
      let current=s;
      let effect=installed.find(e=>e.id===Number(selection));
      if (source!=="installed") {
        const bytes=source==="local" ? await localModule(files) : await downloadModule(remote);
        const {id}=source==="local" ? checkModule(bytes) : remote;
        if ((await readState(link)).rev!==s.rev) throw new Error("Chain or library changed. Select the slot again.");
        if (!availableForAdd({id})) throw Error("Module instance limit reached.");
        const existing=installed.find(e=>e.id===id);
        if (existing && !await ask("Replace the installed copy of "+existing.name+"?","Installed effect","Replace")) throw new Error("Installation cancelled");
        await sendModule(link,bytes,1,false,true);
        current=await readState(link);
        if (current.active!==s.active || current.bank!==s.bank || !sameRoute(current,s) ||
            current.scene!==s.scene || current.ids.some((id,i)=>id!==s.ids[i])) throw new Error("Installed only. Chain changed.");
        effect=(await installedEffects(link)).find(e=>e.id===id);
      }
      if (!effect) throw new Error("Module missing from the pedal library");
      if (effect.damaged || effect.incompatible) throw new Error(effect.damaged ? "Damaged installed module" : "Incompatible installed module");
      if (cabinet) {
        if (!isCab(effect)) throw Error("Select a cabinet.");
        return addCabinet(link,current,effect,slot);
      }
      const command=source==="installed" ? trackedEdit : editorEdit;
      await command(link,current.rev,op,[...le32(effect.id),...le32(effect.generation),slot]);
      focusSlot=slot>=auto ? await inserted(link,s,slot-auto) : addedSlot(s,slot); junction=null; samples.clear();
      if (op===edit.add) added={slot:focusSlot,id:effect.id};
      $("tab-sound").click();
    });
    if (success && added && selectedDevice===device && state?.ids[added.slot]===added.id &&
        state.active===s.active && state.bank===s.bank && state.scene===s.scene)
      offerCabinet(state,added.slot,device);
  };
  function packageRow(row,saved) {
    const indicator=h("small",{});
    const label=h("span",{className:"package-name"},h("strong",{textContent:row.name}),h("small",{textContent:row.origin || "Local"}),indicator);
    const add=h("button",{textContent:"Add",onclick:()=>openAdd(state,undefined,false,row.id)});
    const details=h("details",{},h("summary",{textContent:"Details"}),h("small",{textContent:moduleDetails(row)}));
    const credit=h("small",{hidden:true,dir:"auto"});
    function showDeveloper(name) {
      credit.hidden=!name;
      credit.textContent=name ? "Developer · "+name : "";
    }
    showDeveloper(row.developer ?? installedCredit(saved));
    details.append(credit);
    if (row.origin==="Community") {
      details.append(h("span",{textContent:row.description}),
        h("a",{textContent:"Author’s project",href:row.project,target:"_blank",rel:"noopener noreferrer"}));
    }
    if (!row.file && saved && !saved.damaged && !credits.has(saved.id) && supports16() && selectedDevice?.transport!=="Bluetooth") {
      const read=h("button",{type:"button",textContent:"Read file info",onclick:()=>{
        if (working || locked || !selectedDevice ||
            (!selectedDevice.demo && !confirm("Reading the installed file can briefly mute audio. Continue?"))) return;
        transact(async link=>{
          const {entries}=await readUsage(link);
          const entry=entries.find(e=>e.kind==="llfx" && e.id===saved.id && e.generation===saved.generation);
          if (!entry) throw Error("Library changed. Refresh and retry.");
          const {readObject}=await import("./sound-pack.js");
          const {bytes}=await readObject(link,entry);
          const name=moduleDeveloper(bytes);
          credits.set(saved.id,{version:saved.version,generation:saved.generation,name});
          showDeveloper(name);
          read.remove();
        },report);
      }});
      details.append(read);
    }
    const action=h("button",{type:"button"});
    const uninstall=h("button",{type:"button",textContent:"Uninstall",hidden:true});
    const feedback=h("output",{className:"package-status"});
    const report=(message,error=false)=>{
      // A library revision can rebuild the row while a transaction is running.
      // Always report to its current instance, not a detached output element.
      const output=packageControls.find(item=>item.row.id===row.id)?.feedback || feedback;
      output.textContent=message;
      status(message,error);
    };
    function changePackage(add,force=false) {
      const device=selectedDevice;
      if (!device || working || locked) return;
      const reinstall=add && action.textContent==="Reinstall";
      action.setAttribute("aria-busy","true");
      report(reinstall ? "Reinstalling…" : add ? "Installing…" : "Uninstalling…");
      return transact(async link=>{
        const current=(await installedEffects(link)).find(item=>item.id===row.id);
        let result;
        if (add && (force || !current || needsUpdate(row,current))) {
          const allowReinstall=reinstall && !!current && !current.damaged && !needsUpdate(row,current);
          result=await installOnline(link,row,(...args)=>sendModule(...args,report),current ? [current] : [],allowReinstall);
        }
        if (!add && current) await removeEffect(link,current);
        const entries=await installedEffects(link);
        const saved=entries.find(item=>item.id===row.id);
        if (add ? !saved || needsUpdate(row,saved) : saved)
          throw new Error("The pedal did not confirm the library change.");
        if (device===selectedDevice) {
          installed=entries;
        }
        return result?.pending ? updatePending : row.name+(add ? " installed." : " uninstalled.");
      },report)?.finally(()=>{
        action.removeAttribute("aria-busy");
        controls();
      });
    }
    action.onclick=()=>changePackage(true,true);
    uninstall.onclick=()=>{
      if(supports16() && saved)return memory.run("delete",[{...saved,kind:"llfx"}],report);
      if(confirm("Uninstall "+row.name+" from the pedal?"))changePackage(false);
    };
    const download=h("button",{type:"button",textContent:".llfx",title:"Download "+row.name});
    download.setAttribute("aria-label","Download "+row.name);
    download.onclick=async()=>{
      if(saved && supports16())return memory.run("download",[{...saved,kind:"llfx"}],report);
      try {saveFile(await downloadModule(row),row.file.split("/").pop());}
      catch(error) {status(error.message,true);}
    };
    details.append(download,uninstall);
    if (!row.file) download.hidden=true;
    const element=h("div",{className:"package-row"},label,details,feedback,action,add);
    packageControls.push({row,action,uninstall,indicator,element,add,feedback,details,saved,
      search:[row.name,row.category,row.developer,row.description].filter(Boolean).join(" ").toLowerCase()});
    element.style.setProperty("--c",categoryColor(row.category));
    return element;
  }
  let renderedOnline, renderedInstalled, renderedImpulses, renderedByDate;
  function renderCatalog(byDate) {
    if (online===renderedOnline && installed===renderedInstalled && byDate===renderedByDate) return;
    renderedOnline=online; renderedInstalled=installed; renderedByDate=byDate;
    packageControls=[];
    const sections=new Map();
    const published=new Set(online.map(row=>row.id));
    const saved=new Map(installed.map(row=>[row.id,row]));
    const rows=byDate
      ? online.slice().sort((a,b)=>(Date.parse(b.addedAt)||0)-(Date.parse(a.addedAt)||0))
      : orderedModules([...online,...installed.filter(e=>!published.has(e.id) && isCommunityId(e.id)===community)],online);
    for (const row of rows) {
      const heading=byDate ? row.addedAt?.slice(0,10) || "Undated" : row.category;
      if (!sections.has(heading))
        sections.set(heading,h("section",{className:"module-category"},h("h3",{textContent:heading})));
      sections.get(heading).append(packageRow(row,saved.get(row.id)));
    }
    $("library-online").replaceChildren(...sections.values());
  }
  async function refresh(reloadDefinitions=true) {
    const revision=++catalogRevision, fromCommunity=community;
    if(!catalogUrl && reloadDefinitions && !fromCommunity)definitions.refresh();
    refreshing=true;
    controls();
    try {
      const legacy=!catalogUrl && !supports15();
      const official=await moduleCatalog(catalogUrl,legacy);
      // The demo seeds the virtual pedal from this first Official request,
      // even if the user switches sources while the request is in flight.
      if (revision!==catalogRevision) return fromCommunity ? [] : official;
      officialRows=official.filter(row=>row.origin!=="LEGACY");
      const list=fromCommunity ? await moduleCatalog(communityCatalogURL,false,official) : official;
      if (revision!==catalogRevision) return [];
      if (legacy!==(!catalogUrl && !supports15())) throw Error("Pedal changed. Reload the library.");
      if (fromCommunity) {
        communityRows=list;
        communityFailed=false;
      }
      online=orderedModules(fromCommunity ? communityRows : officialRows,list);
      if ($("add-dialog").open) sourceOptions($("add-module").value);
      return online;
    } catch (error) {
      if (revision!==catalogRevision) return [];
      if (fromCommunity) {
        communityFailed=true;
        online=communityRows=[];
        if ($("add-dialog").open) sourceOptions($("add-module").value);
      }
      throw error;
    } finally {
      if (revision===catalogRevision) refreshing=false;
      controls();
    }
  }
  const refreshCatalog=(reload=true)=>refresh(reload).catch(error=>{
    if (!community) status(error.message,true,false);
  });
  const sources=[$("source-official"),$("source-community")];
  const libraryFilter=$("library-filter"), librarySearch=$("library-search");
  const computeFilter=libraryFilter.querySelector('[value="compute"]');
  const preferences={official:{filter:"compute",query:""},community:{filter:"all",query:""}};
  function selectSource(source) {
    const current=community ? "community" : "official";
    if (source===current || working || locked) return;
    preferences[current]={filter:libraryFilter.value,query:librarySearch.value};
    community=source==="community";
    computeFilter.hidden=computeFilter.disabled=community;
    libraryFilter.value=preferences[source].filter;
    librarySearch.value=preferences[source].query;
    // Keep the last validated Official list available through a network outage.
    online=community ? [] : orderedModules(officialRows);
    return refreshCatalog(false);
  }
  for (const button of sources) button.onclick=()=>selectSource(button.value);
  $("library-search").oninput=$("library-filter").onchange=controls;
  $("library-refresh").onclick=()=>refreshCatalog();
  window.addEventListener("compute-library-updated",async()=>{
    await pending.catch(()=>{});
    await refreshCatalog();
  });
  $("library-update-all").onclick=()=>{
    return transact(async link=>{
      status("Checking GitHub and installed modules…");
      return updateInstalled(link,await refresh(),status,sendModule,selectedDevice?.firmwareInfo?.layout==="LIB6");
    });
  };
  $("library-local").onclick=()=>{
    const files=Array.from($("library-file").files);
    if((supports16() || files.length>1) && files.some(f=>/\.llfx$/i.test(f.name)))
      return memory.run("import",files,status);
    transact(async link=>{
      const bytes=await localModule(files);
      checkModule(bytes);
      const result=await sendModule(link,bytes,1,false,true,{acceptPending:true});
      if (result?.pending) return updatePending;
    });
  };
  function deleteIr(entry) {
    if (confirm("Delete "+entry.name+" from IR slot "+entry.id+"? Cabinets using this slot will pass audio through."))
      return transact(link=>removeImpulse(link,entry));
  }
  $("ir-remove").onclick=()=>{
    const entry=impulses.find(item=>item.id===Number($("ir-installed").value));
    if(entry && supports16())return memory.run("delete",[{...entry,kind:"ir"}],status);
    if (entry) return deleteIr(entry);
  };
  function paintIrSlots() {
    const pick=$("ir-wav-slot");
    options(pick,Array.from({length:8},(_,slot)=>{
      const ir=impulses.find(item=>item.id===slot);
      return ["Slot "+slot+" · "+(ir ? ir.name : "Empty"),slot];
    }),pick.value || "0");
  }
  function showIrSource() {
    const source=$("ir-source").value, wav=source==="wav", local=source==="local";
    $("ir-file-label").hidden=!(wav || local);
    $("ir-wav-slot-label").hidden=local;
    $("ir-length-label").hidden=!wav;
    $("ir-file").accept=wav ? ".wav,audio/wav" : ".llir";
    $("ir-file").value="";
    $("ir-destination").textContent=local
      ? "The destination slot is stored in the .llir file."
      : "The selected slot will be replaced if occupied.";
  }
  $("ir-source").onchange=showIrSource;
  showIrSource();
  $("ir-install").onclick=()=>transact(async link=>{
    const source=$("ir-source").value;
    const selectedSlot=Number($("ir-wav-slot").value);
    const bundled=source!=="wav" && source!=="local";
    let bytes;
    if (source==="wav") {
      const file=$("ir-file").files[0];
      if (!file) throw new Error("Choose a WAV file to install.");
      bytes=await prepareCab(file,selectedSlot,$("ir-length").value==="1");
    } else if (source==="local") {
      const file=$("ir-file").files[0];
      if (!file || file.size>33112) throw new Error("Choose a .llir file up to 33112 bytes.");
      bytes=new Uint8Array(await file.arrayBuffer());
    } else {
      const response=await fetch("modules/pedal-effects-v1/ir/"+encodeURIComponent(source)+".llir");
      if (!response.ok) throw new Error("Could not download cabinet IR.");
      bytes=new Uint8Array(await response.arrayBuffer());
    }
    if (bytes.length<8 || String.fromCharCode(...bytes.slice(0,4))!=="LIR1")
      throw new Error("Invalid .llir file.");
    const slot=bundled ? selectedSlot : new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength).getUint16(6,true);
    const previous=impulses.find(item=>item.id===slot);
    if (previous && !await ask("Replace "+previous.name+" in IR slot "+slot+"? All presets using this slot will use the new IR.","Replace impulse","Replace"))
      return "IR installation cancelled.";
    await sendImpulse(link,bytes,bundled ? slot : undefined);
    return "IR installed in slot "+slot+". Select it in CAB IR.";
  });
  const initialCatalog=!catalogUrl && location.hash==="#library" && new URLSearchParams(location.search).get("source")==="community"
    ? selectSource("community") : refreshCatalog();
  function refreshSettings() {
    if(eventStream)showSync(eventStream);
    paintGlobalMidi();
    if (midi && midiRevision!==state?.rev) {
      $("midi-preset").disabled=true;
      requestDetails();
    }
  }
  document.addEventListener("visibilitychange",()=>{
    clearInterval(pollTimer);
    if (!document.hidden && selectedDevice) {
      if(!selectedDevice.demo)pollTimer=window.setInterval(poll,1000);
      poll();
    }
  });

  controls();
  async function initialize(device,link) {
    update(device,true,true);
    await sync(link,device);
  }
  function diagnosticContext(device) {
    if (!state || device!==selectedDevice) return;
    return {...state,firmwareVersion:device.firmwareInfo?.version,
      modules:state.ids.map(id=>installed.find(entry=>entry.id===id))};
  }
  return {update,initialize,initialCatalog,diagnosticContext,refreshLibrary:controls,refreshSettings,idle:()=>pending,refreshMemory:memory.open,closeMemory:memory.close};
}
