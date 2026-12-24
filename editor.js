import {sections as routeSections,insert,before,destination,insertion,room,splitAt,mergePosition,section as routeSection,supported,supportsInsertion} from "./split-merge.js?v=route-range-1";
const settingsPage=device=>device?.demo ? 11 : midiPage(device?.firmwareInfo?.version);
const slotCount=s=>s.parallel && s.pre===undefined ? 2 : 16;
const sameRoute=(a,b)=>["parallel","pre","mid","end","balance"].every(key=>a[key]===b[key]);
import {controlCache} from "./control-cache.js?v=ui-081";
import {midiDefaults} from "./midi-defaults.js";
import {delayReadouts} from "./delay-readouts.js?v=m9-voice-02";
import {fetchDevPreset} from "./dev-preset.js?v=ui-081";
// SPDX-License-Identifier: GPL-3.0-only
// Adapted from EttoreBox edcore / edsound / edpresets: one connected pedal,
// live controls generated from its descriptors, and a separate saved bank.
import {compatibleModule} from "./foot-compat.js?v=midi-list-072";
import {midiPage,midiState,syncChoice,quickEdit,editorValues,instanceLimits,microList,microRequest,edit,editorState,editorColors,editorNames,editorSlot,editorEdit,editorNamModels,executionCapabilities,installedEffects,removeEffect,activateEffect,upload,uploadImpulse,removeImpulse,splitStats,le32,readPreset,writePreset,writeWorkingPreset,storageRequest,presetNumber,subscribeEditorEvents,editorEventStats} from "./llfx.js?v=ui-081";
import {moduleCatalog,orderedModules,checkModule,downloadModule,categoryName,categoryColor,moduleOrigin,memoryDetails} from "./module-library.js?v=ui-081";
import {usePedal} from "./pedal-session.js?v=events-1";
import {prepareCab} from "./cab-wav.js";
import {selectTone} from "./tone3000.js?v=demo-tone-1";
import {localModule} from "./nam.js?v=nam-5";
import {startMemory} from "./memory.js?v=usage-6";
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
  if(demo) {demoToneSources.set(key,source);return;}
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
  return catalog.filter(row=>installed.some(item=>item.id===row.id && needsUpdate(row,item)));
}
async function installOnline(link,row,device,send=upload,installed=[],reinstall=false) {
  const bytes=await downloadModule(row,{reinstall});
  checkModule(bytes,device.wet,device.split,!!device.extended,!!device.hostControls,!!device.levels,!!device.tails,!!device.pitchUnits,!!device.nativeClock,!!device.attackRetrig,!!device.sequence,!!device.namDual,!!device.classicPitch,!!device.microPresets,!!device.metadata,!!device.rawInput,!!device.snapshot32,!!device.midiIO,!!device.managedVoice,!!device.auxAudio,!!device.rawSplit,!!device.moduleUI,!!device.audioHeadroom,!!device.sequenceUI,!!device.sharedTables,!!device.retainedBypassState);
  return send(link,bytes,1,false,true,{installed,acceptPending:true});
}
const updatePending="Updated · Reload preset to apply";
export function pitchText(value) {
  const cents=(value-50)*48;
  const interval=(cents/100).toFixed(cents%100 ? 2 : 0);
  return (cents>0 ? "+" : "")+interval+" ST";
}

export async function updateInstalled(link,catalog,device,status,send) {
  // Read under the MIDI lock: another editor may have updated the library since polling.
  const installed=await installedEffects(link);
  if (!installed.length) return "No modules installed on the pedal.";
  const updates=availableUpdates(catalog,installed);
  if (!updates.length) return "All installed modules are up to date.";
  const completed=[];
  const summary=message=>[message,...completed].join("\n");
  for (const row of updates) {
    status(`Updating ${completed.length+1}/${updates.length} · ${row.name} v${row.version}`);
    try {
      const result=await installOnline(link,row,device,send,installed);
      completed.push(`• ${row.name} v${row.version}${result?.pending ? " · Reload preset to apply" : ""}`);
    } catch (error) {
      throw new Error(summary(`Updated ${completed.length}/${updates.length}. Stopped at ${row.name}: ${error.message}`));
    }
  }
  return summary(`Updated ${completed.length} of ${updates.length} modules.`);
}

// The installer lends its selected MIDI pair exclusively for each transaction.
export function startEditor(session,onStage=()=>{},watchEvents=()=>{},catalogUrl) {
  let catalog=[];
  let state=null, names=[], installed=[], online=[], impulses=[], selectedDevice=null, locked=false;
  let pending=Promise.resolve(), working=false, pollBusy=false;
  let rows=[], cacheOwner=null, bankRevision=null, irRevision=null, detailDue=false;
  let midi=null, midiKey="", midiRevision=null;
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
  $("midi-defaults").onclick=()=>send(edit.globalCc,midiDefaults);
  function pick(name,items,value,change) {
    const select=h("select",{ariaLabel:name});
    options(select,items,value);
    select.onchange=()=>{const v=Number(select.value);select.value=value;change(v);};
    return select;
  }
  function paintGlobalMidi() {
    if (midi.liveFsw!==undefined) {
      $("default-page").value=midi.defaultLive;
      $("live-fsw").value=midi.liveFsw;
      if (midi.recallScene!==undefined) $("recall-scene").value=midi.recallScene;
    }
    const globals=["RX Channel","Scene Select","Scene Prev","Scene Next","Preset Prev","Preset Next","Tap Tempo","Tuner"];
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
  let gesture=null, lastParameterSend=0, editRtt=0, sentEdits=0, coalescedEdits=0;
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
    if (!device?.editorEvents || !device.incremental) return;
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
    if (eventStream===stream) showSync(stream);
  }
  let bankColors=null, saveTarget=null;
  const colorNames=["Yellow","Orange","Cyan","Blue","Lime","Purple","Pink","Amber"];
  function colorOptions(select,selected) {
    options(select,colorNames.map((label,i)=>[label,i]),selected);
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
  let packageControls=[], refreshing=false, libraryRevision=null;
  const canWriteLibrary=device=>device && (device.transport!=="Bluetooth" || device.wirelessLibrary);
  const memory=startMemory({
    refresh:()=>poll(),
    category:entry=>installed.find(item=>item.id===entry.id && item.generation===entry.generation)?.category ||
      online.find(item=>item.id===entry.id && item.version===entry.version)?.category,
    canAdd:entry=>!!state && !locked && !working && room(state) &&
      state.ids.slice(0,slotCount(state)).some(id=>!id) &&
      installed.some(item=>item.id===entry.id && item.generation===entry.generation),
    remove:entry=>{
      if (entry.kind==="ir") return deleteIr(entry);
      if (confirm("Uninstall "+entry.name+" from the pedal?"))
        return transact(async link=>{
          await removeEffect(link,entry);
          return entry.name+" uninstalled.";
        });
    },
    add:entry=>{
      $("tab-sound").click();
      return openAdd(state,undefined,false,entry.id);
    },
    library:entry=>{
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
  const sendModule=(link,bytes,slot,parallel,persistent,options={},report=status)=>{
    if(link.demo) {
      report("Installing in virtual library…");
      return Promise.resolve(link.installModule(bytes));
    }
    if (persistent && [5,7].includes(bytes[33])) {
      const {id,version}=checkModule(bytes);
      const old=(options.installed ?? installed).find(e=>e.id===id);
      if (old && old.version!==version && !confirm(
        "Replacing this NAM engine can break its Micro Presets. NAM v5 increases Input Gain above 50. To keep them, cancel and make a full backup first. Use Library → Upgrade NAM in backup… before replacing the module. Continue anyway?"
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
    $("system-controls").disabled=!ready;
    const page=settingsPage(selectedDevice);
    $("panel-global").hidden=page<10;
    $("recall-setting").hidden=$("ext-hint").hidden=page<11;
    for (const option of $("live-fsw").options)
      if (option.index>=2) option.disabled=option.hidden=page<11;
    $("panel-global").disabled=!ready;
    $("midi-global").disabled=!ready;
    $("midi-preset").disabled=!ready || midiRevision!==state?.rev;
    const showMidi=page!==0;
    $("midi-global").hidden=$("midi-preset").hidden=!showMidi;
    $("legacy-scene-cc").hidden=showMidi;
    const used=names[Number($("live-presets").value)]!=null;
    $("live-new").disabled=!selectedDevice?.workingPreset && (used || !selectedDevice?.presetColors);

    $("live-export").disabled=!used || wireless || !!selectedDevice?.demo;
    $("live-import").disabled=$("live-file").disabled=wireless || !!selectedDevice?.demo;
    $("dev-preset").disabled=!ready || wireless || !selectedDevice?.workingPreset || !selectedDevice?.snapshot32;
    $("dev-preset").title=wireless ? "USB required for alpha" : !selectedDevice?.workingPreset ? "Working preset firmware required" : "Replace the unsaved working preset";
    $("live-save").disabled=!state || state.active===255;
    $("live-copy").disabled=!selectedDevice?.presetColors || !state;
    $("preset-color").disabled=!selectedDevice?.presetColors;
    const libraryReady=!!selectedDevice && libraryRevision!==null;
    for (const {row,action,uninstall,indicator,element,add} of packageControls) {
      const saved=installed.find(item=>item.id===row.id);
      indicator.textContent=!libraryReady ? "" : saved ? (needsUpdate(row,saved) ? "Update available" : "Installed") : "Available";
      action.textContent=saved ? (saved.damaged ? "Repair" : needsUpdate(row,saved) ? "Update" : "Reinstall") : "Install";
      action.disabled=uninstall.disabled=!libraryWritable || !libraryReady || locked || working;
      add.hidden=!saved;
      add.disabled=!ready || saved?.damaged || saved?.incompatible || !room(state) || state.ids.slice(0,slotCount(state)).every(Boolean);
      action.hidden=!row.file;
      const reinstall=!!saved && !needsUpdate(row,saved) && !saved.damaged;
      const details=element.querySelector("details");
      if (reinstall && action.parentNode!==details) details.append(action);
      if (!reinstall && action.parentNode!==element) element.insertBefore(action,add);
      uninstall.hidden=!saved;
      const filter=$("library-filter").value, query=$("library-search").value.trim().toLowerCase();
      element.hidden=!(row.name+" "+row.category).toLowerCase().includes(query) ||
        (filter==="installed" && !saved) || (filter==="available" && !!saved) ||
        (filter==="updates" && !needsUpdate(row,saved)) ||
        (["compute","legacy"].includes(filter) && row.origin?.toLowerCase()!==filter);
    }
    for (const section of $("library-online").children)
      section.hidden=![...section.querySelectorAll(".package-row")].some(element=>!element.hidden);
    const count=availableUpdates(online,installed).length;
    $("library-refresh").disabled=refreshing || working;
    $("library-update-all").disabled=!libraryWritable || locked || working || refreshing;
    $("library-update-all").textContent=count ? `Update all (${count})` : "Update all";
    $("library-local").disabled=!libraryWritable || !ready;
    $("ir-controls").hidden=!selectedDevice?.split;
    $("ir-file").disabled=$("ir-source").disabled=$("ir-wav-slot").disabled=$("ir-length").disabled=!libraryWritable || !ready;
    $("ir-remove").hidden=!selectedDevice?.irRemove;
    $("ir-remove").disabled=!libraryWritable || !ready || !selectedDevice?.irRemove || !impulses.length;
    $("ir-installed").disabled=!ready || !impulses.length;
    $("ir-empty").hidden=!!impulses.length;
    paintIrSlots();
    $("ir-install").disabled=!libraryWritable || !ready || !selectedDevice?.split;
    memory.controls(libraryWritable && !locked && !working);
    if ($("add-dialog").open) addControls();
  }
  let focusSlot=0, selectionEpoch=0, dragSlot=null, junction=null;
  function withLink(device,action,skipBusy=false) {
    const run=device.demo ? action=>action() : usePedal;
    return run(async()=>{
      if (device!==selectedDevice) return;
      const link=await session(device);
      try {
        if (device===selectedDevice) await action(link);
      } finally { link.close(); }
    },skipBusy);
  }
  function reset() {
    soundFeedback("");
    probeAfter.clear();
    lastReadout.clear();
    if ($("add-dialog").open) $("add-dialog").close();
    dragSlot=null; $("live-chain").classList.remove("moving");
    midi=null; midiKey=""; midiRevision=null;
    $("midi-rows").replaceChildren(); $("midi-commands").replaceChildren();
    rows=[]; samples.clear(); intents.clear(); detailDue=false; gesture=null;
    document.body.classList.remove("inspecting");
    lastParameterSend=editRtt=sentEdits=coalescedEdits=0;
    state=null; $("ir-timing").textContent=$("edit-timing").textContent="";
    $("block").replaceChildren(); focusSlot=0; junction=null;
    $("live-chain").replaceChildren(); $("live-scenes").replaceChildren();
    $("live-presets").replaceChildren(); $("live-name").value="";
    $("ir-installed").replaceChildren(); $("library-space").textContent="";
    $("live-status").textContent="Connect a Black Box running M8.";
  }
  let eventsDevice=null;
  function update(device,blocked,initializing=false) {
    locked=blocked;
    const current=device?.editor ? device : null;
    if (current!==selectedDevice) {
      if (current && (!current.incremental || cacheOwner!==current.inputId)) {
        libraryRevision=bankRevision=irRevision=null;
        names=[]; installed=[]; impulses=[]; bankColors=null;
      }
      if (current) cacheOwner=current.inputId;
      selectedDevice=current;
      online=catalog.map(row=>compatibleModule(row,current?.firmwareInfo?.version));
      manualTalk.clear();
      reset();
      memory.update(current);
    }
    if (!initializing && current!==eventsDevice) {
      eventsDevice=current;
      startEvents(current);
      if (current) window.setTimeout(poll,0);
    }
    controls();
  }
  function send(op,bytes,rev=state.rev) {
    if (op===edit.map && midiRevision!==state?.rev) return;
    if (op===edit.param && (rev!==state?.rev || bytes[0]!==focusSlot || junction ||
        !rows.some(row=>row.i===focusSlot && !row.loading && !row.missing))) return;
    // Route faders share the bounded intent queue. Topology changes still
    // use a transaction. Read state page 8 to confirm the new revision.
    if (op===edit.route || (selectedDevice?.incremental && [edit.param,edit.enable,edit.scene].includes(op))) {
      if (!state || locked || working) return;
      if ((op===edit.param || op===edit.route) && (intents.has("scene") || activeIntent?.key==="scene")) return;
      if (op===edit.scene) gesture=null;
      const key=op===edit.scene ? "scene" : [op,bytes[0],op===edit.param ? bytes[1] : ""].join("/");
      if (!intents.has(key) && intents.size>=32) {status("Wait for pending edits");return;}
      if (intents.has(key) && (op===edit.param || op===edit.route)) ++coalescedEdits;
      intents.set(key,{key,op,bytes,snapshot:state,scene:state.scene,device:selectedDevice,start:performance.now()});
      markPending();
      if (!draining) {
        draining=true;
        pending=pending.then(drainEdits).finally(()=>{
          draining=false;
          if (selectedDevice && (!state || detailDue)) window.setTimeout(poll,0);
        });
      }
      return;
    }
    return transact(link=>editorEdit(link,rev,op,bytes));
  }
  function markPending() {
    const chain=$("live-chain"), block=$("block");
    const balance=$("route-balance");
    if (balance) balance.disabled=intents.has("scene") || activeIntent?.key==="scene" || !state;
    for (const el of [...chain.querySelectorAll("[aria-busy]"),...block.querySelectorAll("[aria-busy]"),$("live-scenes")])
      el.removeAttribute("aria-busy");
    for (const intent of [activeIntent,...intents.values()]) {
      if (!intent || intent.device!==selectedDevice) continue;
      const [slot,field]=intent.bytes;
      const el=intent.op===edit.route ? $("route-balance") : intent.op===edit.scene ? $("live-scenes") : intent.op===edit.enable ?
        chain.querySelector('[data-slot="'+slot+'"] .pw') :
        slot===focusSlot && block.querySelector('[data-control-index="'+field+'"]');
      if (el) el.setAttribute("aria-busy","true");
    }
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
  async function drainEdits() {
    while (intents.size) {
      // One command is in flight at a time. Pace additional parameter traffic
      // using measured round-trip time; replace queued values while waiting.
      if ([edit.route,edit.param].includes(intents.values().next().value.op)) {
        const interval=selectedDevice?.transport==="Bluetooth" ? Math.max(70,editRtt*2) : Math.max(33,editRtt);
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
          let ack;
          if (!fader && intent.device.transport==="Bluetooth") {
            ack=await quickEdit(link,state.rev,intent.op,intent.bytes);
          } else {
            await editorEdit(link,state.rev,intent.op,intent.bytes);
            const current=await editorState(link,intent.device.presetColors,intent.device.overclock,
              intent.device.longTapMute,intent.device.presetMidi,null,intent.device.globalMidi,false,supported(intent.device));
            if (selectedDevice!==intent.device || state!==intent.snapshot) return;
            if (current.active!==state.active || current.bank!==state.bank || !sameRoute(current,fader ? {...state,balance:intent.bytes[4]} : state) ||
                current.ids.some((id,i)=>id!==state.ids[i]) ||
                (intent.op!==edit.scene && current.scene!==intent.scene))
              throw Error("Pedal changed. Select the control again.");
            ack={rev:current.rev,scene:current.scene,mask:current.masks[current.scene],dirty:current.dirty,
              value:intent.bytes[2]+256*intent.bytes[3]};
          }
          const confirmed=performance.now();
          if (fader || intent.op===edit.param) editRtt=editRtt ? editRtt*.8+(confirmed-started)*.2 : confirmed-started;
          if (selectedDevice!==intent.device || state!==intent.snapshot) return;
          if (fader) state.balance=intent.bytes[4];
          state.rev=ack.rev; state.scene=ack.scene; state.masks[ack.scene]=ack.mask; state.dirty=ack.dirty;
          if (intent.op===edit.param) {
            const [slot,field]=intent.bytes;
            const param=rows.find(row=>row.i===slot)?.params[field];
            if (param) param.value=ack.value;
            if (slot===focusSlot && !intents.has(intent.key) && gesture!==intent.key)
              $("block").querySelector('[data-control-index="'+field+'"]')?.confirmValue?.(ack.value);
            detailDue=true;
          }
          soundFeedback("");
          updateMasks(state);
          requestAnimationFrame(()=>{
            if (selectedDevice===intent.device)
              $("edit-timing").textContent="Command "+Math.round(confirmed-started)+" ms · UI "+
                Math.round(performance.now()-confirmed)+" ms · Total "+Math.round(performance.now()-intent.start)+" ms"+
                " · Sent "+sentEdits+" · Coalesced "+coalescedEdits;
          });
        });
      } catch(error) {
        if (intent.device===selectedDevice) {
          gesture=null; intents.clear(); state=null; samples.clear(); detailDue=true; controls();
          status(error.message,true,true); onStage(selectedDevice,"Synchronizing");
        }
      } finally {activeIntent=null; markPending();}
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
    const routed=s.parallel && s.pre!==undefined;
    const modern=supportsInsertion(selectedDevice);
    if (!routed) junction=null;
    chain.classList.toggle("parallel",!!s.parallel);
    chain.classList.toggle("routed",!!routed);
    const restoreFocus=chain.contains(document.activeElement);
    function select(i) {
      junction=null;
      if (focusSlot!==i) ++selectionEpoch;
      focusSlot=i;
      if (matchMedia("(max-width:700px)").matches) document.body.classList.add("inspecting");
      if (selectedDevice?.incremental) {
        const row=slots.find(item=>item.i===i);
        if (row && !row.missing && row.revision!==s.rev) row.loading=true;
        detailDue=true; requestDetails();
      }
      paintChain(s,slots);
      chain.querySelector(".sel .tsel")?.focus({preventScroll:true});
    }
    function moveSlot(from,to) {
      return transact(async link=>{
        const {slot,spare,pre}=destination(s,from,to);
        await editorEdit(link,s.rev,edit.move,[from,to]);
        focusSlot=!modern && to===insert+3 ? 15 :
          spare===undefined ? slot : slot-Number(spare<slot && slot<=pre)+Number(pre<=slot && slot<spare);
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
        await editorEdit(link,s.rev,edit.route,split ? [1,at,s.mid,s.end,s.balance] : [2,at]);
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
        if (modern && routed && to<16) {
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
            if (i+step>=0 && i+step<(slotCount(s))) moveSlot(i,i+step);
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
      tile.style.setProperty("--c",categoryColor(category || source?.category || online.find(item=>item.id===s.ids[i])?.category));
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
        const empty=h("button",{className:"tile empty-range",onclick:()=>openAdd(s,first)},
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
        if (modern && room(s) && path.childElementCount) {
          const add=h("button",{type:"button",className:"insert-fx",textContent:"+",
            ariaLabel:"Insert before slot "+(i+1),onclick:()=>openAdd(s,before+i)});
          dropTarget(add,i);
          path.append(add);
        }
        path.append(tiles[occupied++]);
      }
      if ((part===1 || part===2) && !path.childElementCount)
        path.append(h("span",{className:"dry",textContent:"DRY"}));
      const add=room(s) ? h("button",{className:"append",textContent:"+",ariaLabel:"Add to "+name,
        onclick:()=>openAdd(s,insert+part)}) : h("span",{className:"append move-end",textContent:"↳"});
      dropTarget(add,insert+part);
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
    } else chain.replaceChildren(...segment(0,slotCount(s)));
    if (nameObserver) {
      nameObserver.disconnect();
      for (const button of chain.querySelectorAll(".tsel")) nameObserver.observe(button);
      nameObserver.observe($("block"));
      requestAnimationFrame(fitNames);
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
      const remove=h("button",{textContent:"Remove parallel",onclick:()=>{
        if (confirm("Return to Serial? All effects will be kept in A then B order."))
          transact(link=>editorEdit(link,s.rev,edit.route,[0]));
      }});
      block.style.setProperty("--c","var(--acc)");
      block.replaceChildren(h("div",{className:"block-head"},back,h("h2",{textContent:junction})),
        h("div",{className:"node-actions"},position,remove));
      if (!split) {
        const output=h("output",{id:"route-level"});
        const slider=h("input",{id:"route-balance",type:"range",min:0,max:100,value:s.balance,ariaLabel:"Balance"});
        const display=()=>{output.textContent="A "+(100-slider.value)+"% / B "+slider.value+"%";};
        display();
        let last=s.balance;
        slider.onpointerdown=e=>{gesture="balance";slider.setPointerCapture(e.pointerId);};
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
    const catalogModule=online.find(row=>row.id===s.ids[i]);
    const category=selected.category || catalogModule?.category;
    const origin=moduleOrigin(installed.find(row=>row.id===s.ids[i]),online);
    const groupInfo=[category && categoryName(category),origin].filter(Boolean).map(label=>" · "+label).join("");
    block.style.setProperty("--c",categoryColor(category));
    const layout=selected.layout, sequence=layout?.sequence;
    const cab=!!(selected.features&2), nam=!!(selected.features&4);
    function bindSlider(slider,k,read,display) {
      const key=[edit.param,i,k].join("/");
      let controlScene=null, lastSubmitted=null;
      const valid=()=>state===s && (controlScene===null || s.scene===controlScene) && selectedDevice && !locked && !working;
      const begin=()=>{controlScene=s.scene; gesture=key;};
      const submit=()=>{
        const n=read();
        if (n===lastSubmitted) return;
        lastSubmitted=n;
        send(edit.param,[i,k,n&255,n>>8],s.rev);
      };
      const finish=()=>{
        controlScene=lastSubmitted=null;
        if (gesture===key) gesture=null;
        if (!draining && detailDue) window.setTimeout(poll,0);
      };
      slider.onpointerdown=()=>{if (selectedDevice?.incremental && valid()) begin();};
      slider.oninput=()=>{
        display();
        if (selectedDevice?.incremental && valid()) {if (controlScene===null) begin(); submit();}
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
      // Explicit two-state action descriptors. Unlike slider edits, both
      // edges must be acknowledged in order and must never be coalesced.
      if (p.min===0 && p.max===1 && p.choices?.[0]==="RELEASE" && p.choices[1]==="PRESS") {
        const push=h("button",{type:"button",textContent:p.name,disabled:!!p.readOnly});
        push.onclick=()=>{
          if (state!==s || working || locked || draining || p.readOnly) return;
          const device=selectedDevice;
          transact(async link=>{
            let rev=s.rev;
            // A saved high level or an interrupted release needs rearming.
            for (const level of (p.value ? [0,1,0] : [1,0])) {
              if (device!==selectedDevice || state!==s) throw Error("Pedal changed");
              const data=[i,k,level,0];
              if (device.incremental && !device.demo) {
                const ack=await quickEdit(link,rev,edit.param,data);
                if (ack.scene!==s.scene || ack.value!==level) throw Error("Action changed");
                rev=ack.rev;
              } else {
                await editorEdit(link,rev,edit.param,data);
                if (level || rev===s.rev) {
                  const current=await readState(link,device,null);
                  if (current.active!==s.active || current.scene!==s.scene || current.ids[i]!==s.ids[i])
                    throw Error("Preset changed");
                  rev=current.rev;
                }
              }
            }
          });
        };
        const row=h("div",{className:"choice",confirmValue:n=>{p.value=n;}},push);
        if (midi && layout?.fields[k].group===62 && !p.readOnly) row.append(learnButton(1,i,k));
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
        return h("label",{className:"prm",confirmValue},label,input,value);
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
      const paired=sync && p.choices?.some(label=>syncChoice(label,false)!==label);
      const choiceText=label=>paired ? syncChoice(label,synced) : label;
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
          const label=p.pitch ? pitchText(n) : p.level ? (n ? (n>61 ? "+" : "")+(n-61)+" dB" : "Mute") : choiceText(p.choices[(n-p.min)/p.step]);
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
      bindSlider(slider,k,()=>Number(slider.value),()=>{value.value=slider.value;});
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
        send(edit.param,[i,k,n&255,n>>8],s.rev);
      };
      value.onblur=()=>{draftScene=null;value.value=slider.value;};
      const confirmValue=n=>{slider.value=n;if (draftScene===null) value.value=n;};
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
        const slot=params[selected.ir]?.value;
        if (slot!==undefined) $("ir-wav-slot").value=String(slot);
        $("ir-controls").scrollIntoView({behavior:"smooth",block:"start"});
      }}));
    }
    if(((cab && selected.ir>=0) || nam) && canWriteLibrary(selectedDevice)) {
      const slot=cab ? params[selected.ir]?.value : i;
      const long=cab && !!params[selected.longIR]?.value;
      const device=selectedDevice;
      const toneKind=cab ? "ir" : "nam";
      const previous=cab ? impulses.find(e=>e.id===slot) : installed.find(e=>e.id===s.ids[i]);
      const t=toneAttribution(toneKind,previous,device.demo);
      if(t) {
        widgets.push(h("a",{href:t.url,target:"_blank",rel:"noopener noreferrer"},
          ...(t.image?[h("img",{src:t.image,width:32,alt:""})]:[]),t.title+" · @"+t.creator+" · "+t.license+" · TONE3000"));
      }
      const browse=async()=>{
        try {
          const picked=await selectTone(cab?"ir":"nam",cab ?
            "Replace IR slot "+slot+" · "+(long?"Long (8192 taps)":"Short (512 taps)")+" · shared across presets" :
            "Install the capture and load it in NAM slot "+(i+1),undefined,{cacheFiles:!device.demo});
          if(!picked) return;
          const bytes=cab ? await prepareCab(picked.file,slot,long) : await localModule([picked.file]);
          if(selectedDevice!==device || working || locked) throw Error("Pedal connection changed. Select the tone again.");
          await transact(async link=>{
            if((await editorState(link)).rev!==s.rev) throw Error("Preset changed. Select the tone again.");
            let entry;
            if(cab) {
              await sendImpulse(link,bytes);
              entry=(await installedEffects(link,true,12)).find(e=>e.id===slot);
            } else {
              if (!device.namDual) throw Error("NAM Layer Split requires compatible firmware.");
              const {id}=checkModule(bytes);
              await sendModule(link,bytes,1,false,true);
              entry=(await installedEffects(link)).find(e=>e.id===id);
              const current=await readState(link,selectedDevice,null);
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
    for (const [k,p] of params.map((p,k)=>[k,p]).sort((a,b)=>(a[1].order??a[0])-(b[1].order??b[0]))) {
      const widget=widgets[k];
      if (!widget) continue;
      widget.dataset.controlIndex=k;
      if (midi && p.name==="FOOT CC" && params[k-1]?.name==="FOOT SOURCE")
        widget.append(learnButton(3,i,k));
      if (p.readOnly) for (const input of widget.querySelectorAll("input,select")) input.disabled=true;
      const step=sequence?.steps.indexOf(k)??-1, group=layout?.fields[k].group;
      if (step>=0) {
        widget.firstChild.textContent=String(step+1).padStart(2,"0");
        widget.className="pitch-step"; steps[step]=widget;
      } else if (group>=62) setup.append(widget);
      else if (group) sections[group-1].append(widget);
      else if (primary) primary.append(widget);
      else ordered.push(widget);
    }
    const fields=widgets.slice();
    if (primary) ordered.push(primary);
    const stepGroup=tree && sequence ? section("SEQUENCER") : null;
    let copy;
    if (steps.some(Boolean)) {
      const row=h("div",{className:"pitch-steps"},...steps.filter(Boolean));
      if (sequence.steps.every(k=>params[k].semitones)) row.classList.add("bipolar");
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
      for (const el of ordered) if (el.classList.contains("voice-columns"))
        el.hidden=![...el.children].some(child=>!child.hidden);
    }
    refreshLayout(params);
    selected.refreshLayout=refreshLayout;
    widgets.splice(0,widgets.length,...extras,...ordered);
    if (selectedDevice.microPresets && !selected.missing) {
      const group=h("details",{}), pick=h("select",{"ariaLabel":"Micro Preset"});
      const actions=h("div",{className:"row"});
      const buttons={};
      const selectedId=()=>pick.value==="" ? -1 : Number(pick.value);
      function enableActions() {
        for (const key of ["Load","Export"]) buttons[key].disabled=selectedId()<0;
        for (const key of ["Rename","Delete","Replace"]) buttons[key].disabled=selectedId()<128;
      }
      const request=(link,op,data=[],id=selectedId())=>microRequest(link,i,s.rev,op,Math.max(0,id),data);
      function inputName(initial) {
        const name=window.prompt("Micro Preset name (1–15 characters)",initial);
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
          if (obj.format!=="LLFX-Micro-1" || !Array.isArray(obj.record) || ![56,64].includes(obj.record.length) ||
              obj.record.some(x=>!Number.isInteger(x)||x<0||x>255)) throw Error("Invalid Micro Preset file");
          transact(link=>request(link,7,obj.record));
        } catch(e) {status(e.message,true);}
        importFile.value="";
      };
      for (const label of ["Load","Save as","Replace","Rename","Delete","Import","Export"]) {
        const button=h("button",{type:"button",textContent:label}); buttons[label]=button; actions.append(button);
        if(selectedDevice.demo && ["Import","Export"].includes(label))button.hidden=true;
        button.onclick=()=>{
          if(label==="Import") {importFile.click();return;}
          if(label==="Delete" && !window.confirm("Delete this user Micro Preset?")) return;
          let data=[];
          if(label==="Rename" || label==="Save as") {
            try {data=inputName(label==="Rename"?pick.selectedOptions[0].textContent:"");}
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
    const move=to=>moveSlot(i,to);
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
      h("div",{className:"block-actions"},
        h("button",{textContent:"←",title:"Move earlier",disabled:i===0,onclick:()=>move(i-1)}),
        h("button",{textContent:"→",title:"Move later",disabled:i>=(slotCount(s)-1),onclick:()=>move(i+1)}),
        ...(routed ? routeSections.map((part,index)=>h("button",{textContent:"→ "+part,
          title:"Move to "+part,onclick:()=>moveSlot(i,insert+index)})) : []),
        ...(routed && modern && room(s) ? [h("button",{textContent:"Insert before",onclick:()=>openAdd(s,before+i)})] : []),
        ...(selectedDevice.replaceInstalled ? [h("button",{textContent:"Replace",onclick:()=>openAdd(s,i,true)})] : []),
        h("button",{textContent:"Remove",onclick:()=>send(edit.remove,[i],s.rev)}))),
      h("div",{className:tree?"params menu-ui":"params"},...widgets.filter(Boolean)));
  }
  function showGateThreshold() {
    const slider=$("live-threshold");
    const index=slider.valueAsNumber;
    const label=index===0 ? "AUTO" : (-84+(index-1)*3)+" dBFS";
    $("live-threshold-value").textContent=label;
    slider.setAttribute("aria-valuetext",label);
  }
  function resolveChoices(schema,params) {
    // Resolve both label banks from the cached definition and this revision of the values.
    for (const [k,p] of params.entries()) {
      const source=schema.layout?.fields[k].alternate;
      if (source===undefined || !p.choices) continue;
      p.alternateLabels=true;
      p.choices=p.choices.map(label=>label.split("|")[+!!params[source].value] || label);
    }
  }
  function paint(s,slots) {
    const activeChanged=!state || state.active!==s.active;
    if (activeChanged) junction=null;
    const prior=$("live-presets").value || "0";
    options($("live-presets"),names.map((name,i)=>[presetNumber(i)+" · "+(name===null ? "Empty" : name||"Untitled"),i]),activeChanged && s.active<40 ? s.active : prior);
    $("preset-search").oninput();
    if (bankColors && s.color!==undefined) {
      colorOptions($("preset-color"),s.color);
      for (const opt of $("live-presets").options) {
        const i=Number(opt.value);
        if (names[i]===null) continue;
        opt.style.color=bankColors.palette[bankColors.slots[i]];
        opt.style.backgroundColor="#10131a";
      }
    }
    $("long-tap-mute").disabled=s.longTapMute===undefined;
    $("long-tap-mute").checked=s.longTapMute!==0;
    $("live-scene-cc").disabled=s.sceneCc===undefined;
    $("live-scene-cc").value=s.sceneCc ?? "";
    $("live-clock").disabled=$("live-thru").disabled=s.midiClock===undefined;
    $("live-clock").value=s.midiClock ?? 0;
    $("live-thru").checked=!!s.midiThru;
    $("live-midi-bpm").disabled=s.midiBpm===undefined;
    $("live-midi-bpm").checked=!!s.midiBpm;
    $("live-bpm").disabled=s.bpm===undefined;
    $("live-overclock").disabled=s.overclock===undefined;
    $("live-overclock").value=s.overclock ?? 0;
    $("live-bpm").value=s.bpm ?? "";
    $("live-name").value=s.name;
    $("live-save").disabled=s.active===255;
    $("live-scenes").replaceChildren(...Array.from("ABCD",(letter,i)=>{
      const button=h("button",{textContent:letter,disabled:s.active===255,onclick:()=>send(edit.scene,[i],s.rev)});
      button.setAttribute("aria-pressed",String(i===s.scene));
      return button;
    }));
    $("live-gate").checked=!!s.gate[0];
    ["threshold","attack","release"].forEach((key,i)=>{$("live-"+key).value=String(s.gate[i+1]);});
    showGateThreshold();
    $("live-latency").value=String(s.latency);
    const override=$("latency-override"), overrideNote=$("live-latency-override");
    override.disabled=s.latencyOverride===undefined;
    override.value=s.latencyOverride ?? 0;
    overrideNote.hidden=!(s.latencyOverride>0);
    overrideNote.textContent=overrideNote.hidden ? "" : "Override · "+override.selectedOptions[0]?.textContent;
    $("live-limit").value=s.limit;
    paintChain(s,slots);
    renderCatalog();
    options($("ir-installed"),impulses.map(e=>[(e.damaged?"Damaged · ":e.incompatible?"Incompatible · ":"")+e.name+" · slot "+e.id,e.id]),$("ir-installed").value);
    $("library-space").textContent=(s.free/1024).toFixed(1)+" KiB available";
    paintStatus(s);
  }
  function paintStatus(s) {
    $("live-status").textContent=(s.active===254 ? "Preset -- · Unsaved · "+"ABCD"[s.scene] : s.active===255 ? "Unsaved chain" : "Preset "+presetNumber(s.active)+(s.dirty ? "*" : "")+" · "+(s.name||"Untitled")+" · "+"ABCD"[s.scene])+(selectedDevice?.demo ? " · DEMO" : " · DMA"+s.dma)+(s.midiBpm ? " · "+s.effectiveBpm+" BPM" : "");
  }
  const probeAfter=new Map();
  const lastReadout=new Map();
  async function updateReadouts(link,device,s) {
    if (device.demo || device.transport==="Bluetooth" || document.hidden || $("block").closest("[hidden]")) return;
    const slot=focusSlot, id=s.ids[slot], enabled=s.masks[s.scene]&~s.missing;
    const unique=id && s.ids.filter((other,i)=>other===id && (enabled&(1<<i))).length===1;
    const key=id+"/"+slot;
    let values=lastReadout.get(key);
    if (id && device.midiIO && (unique || device.managedVoice) && (enabled&(1<<slot)) && !(probeAfter.get(key)>performance.now())) {
      values=await delayReadouts(link,id,slot,!unique);
      // A module without readouts needs only an occasional discovery request.
      probeAfter.set(key,performance.now()+(values ? 250 : 5000));
      lastReadout.set(key,values);
    }
    if (!(enabled&(1<<slot))) values=null;
    if (selectedDevice!==device || focusSlot!==slot || dragSlot || document.hidden || $("block").closest("[hidden]")) return;
    const block=$("block");
    for (const old of block.querySelectorAll(".delay-readout")) old.remove();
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
      const context=device.editorEvents ? [...le32(id),s.active,s.scene] : [];
      const live=await editorValues(link,i,s.rev,previous,context);
      if (!current()) return;
      const schema=await definitions.resolve(device,id,live,()=>editorSlot(link,i,s.rev,true,true,true));
      if (!current()) return;
      sample={id,library:s.library,active:s.active,scene:s.scene,revision:s.rev,
        crc:live.crc,signature:live.signature,values:live.values,schema};
      samples.set(i,sample);
    }
    // Quick ACKs may mutate the displayed controls. Keep the confirmed values separate.
    const params=sample.schema.params.map((p,k)=>({...p,...sample.values[k],
      ...(p.choices ? {choices:p.choices.slice(0,1+(sample.values[k].max-p.min)/p.step)} : {})}));
    resolveChoices(sample.schema,params);
    return {...sample,params};
  }

  async function loadMidiTargets(link,device,s) {
    if (!midi || midiRevision===s.rev || ($("settings").hidden && midi.maps.some(Boolean))) return;
    const current=()=>device===selectedDevice && state===s && !$("settings").hidden;
    const targets=new Map();
    for (const map of midi.maps) {
      if (!map || !s.ids[map.slot] || (s.missing & (1<<map.slot)) || targets.has(map.slot)) continue;
      const slot=device.incremental ? await readControls(link,device,s,map.slot,current) :
        rows.find(row=>row.i===map.slot);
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
    const shape=p=>JSON.stringify({...p,value:undefined,...(tree ? {hidden:undefined} : {})});
    const previous=row.params;
    const updateInPlace=!modelsChanged && row.crc===sample.crc && !row.loading && (tree || !schema.layout?.sequence) && previous.length===params.length &&
      previous.every((p,k)=>shape(p)===shape(params[k]));
    const sameModule=row.crc===sample.crc;
    Object.assign(row,schema,{loading:false,params,crc:sample.crc,revision:s.rev});
    detailDue=false;
    if (updateInPlace) {
      row.refreshLayout?.(params);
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
  const readState=(link,device,previous)=>editorState(link,device.presetColors,device.overclock,
    device.longTapMute,device.presetMidi,previous,device.globalMidi,device.editorEvents,supported(device));
  async function sync(link,device,fast=false) {
    let snapshot=await readState(link,device,state);
    for (let retry=0;;++retry) {
      try {
        await applySnapshot(link,device,snapshot,fast);
        if (device===selectedDevice && state?.rev===snapshot.rev)
          await loadMidiTargets(link,device,state);
        return;
      }
      catch (error) {
        if (error.pedalStatus!==5 || retry>=2 || selectedDevice!==device) throw error;
        const current=await readState(link,device,null);
        if (current.rev===snapshot.rev && current.dma===snapshot.dma) throw error;
        snapshot=current;
        detailDue=true;
      }
    }
  }
  async function applySnapshot(link,device,s,fast) {
    if (selectedDevice!==device) return;
    if (libraryRevision!==s.library || (!device.incremental && s.missing && s.rev!==state?.rev)) {
      const entries=await installedEffects(link);
      if (device!==selectedDevice) return;
      installed=entries;
      libraryRevision=s.library;
      renderCatalog();
      if ($("add-dialog").open) sourceOptions($("add-module").value);
      controls();
    }
    await memory.sync(link,device,s,interrupted);
    if (selectedDevice!==device) return;
    if (!fast && !device.demo && device.transport!=="Bluetooth" && device.split && rows.some(row=>s.ids[row.i]===state?.ids[row.i] && (row.features&2))) {
      const [peak,over,miss,drop,long,bound,due,irq,faults]=await splitStats(link);
      if (selectedDevice!==device) return;
      $("ir-timing").textContent=(bound ? (long?"Long":"Short") : "IR missing")+" · IRQ peak "+irq+" µs · DMA faults "+faults+
        " · CPU1 CAB IR peak "+peak+" µs / phase budget "+due+" µs · overruns "+over+" · missed returns "+miss+" · dropped inputs "+drop;
    } else if (!fast) $("ir-timing").textContent="";
    if (state && s.rev===state.rev && s.dma===state.dma) {
      if (device.incremental && detailDue) return loadDetail(link,device,state);
      if (!fast) return updateReadouts(link,device,s);
      return;
    }
    if (settingsPage(device)) {
      const next=await midiState(link,s.rev,settingsPage(device));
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
    if (device.incremental && state && Object.keys(s).every(key=>{
      if (["rev","masks","scene","dirty"].includes(key)) return true;
      const a=state[key], b=s[key];
      return a===b || (Array.isArray(b) && a?.length===b.length && b.every((v,i)=>v===a[i]));
    })) {
      Object.assign(state,s);
      updateMasks(state);
      detailDue=true;
      return loadDetail(link,device,state);
    }
    const bank=bankRevision!==s.bank ? await editorNames(link,s.rev,device.incremental) : names;
    const colors=device.presetColors && bankRevision!==s.bank ? await editorColors(link,s.rev) : device.presetColors ? bankColors : null;
    if (device.split && irRevision!==s.library) {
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
      else if (device.incremental) {
        const prior=state?.active===s.active && state.ids[i]===id && state.library===s.library &&
          rows.find(row=>row.i===i && !row.missing);
        slots.push(prior || {i,name:installed.find(e=>e.id===id)?.name || "LLFX "+id.toString(16),params:[],loading:true});
      } else {
        const slot=await editorSlot(link,i,s.rev,device.sequence,device.metadata);
        resolveChoices(slot,slot.params);
        slots.push({i,...slot});
      }
    }
    if (device!==selectedDevice || dragSlot) return;
    names=bank; bankColors=colors; bankRevision=s.bank; rows=slots;
    paint(s,slots);
    state=s;
    controls();
    if (device.incremental) {detailDue=true;await loadDetail(link,device,s);}
    else await updateReadouts(link,device,s);
    onStage(device,"Ready");
  }
  function transact(action,report) {
    if (working || locked || !selectedDevice) return;
    const inSound=soundSelected();
    report ??= (message,error=false)=>status(message,error,inSound || soundSelected());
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
      } catch(error) {
        // Restore authoritative controls for rejected or stale edits.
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
  function poll(fromEvent=false) {
    if (dragSlot || gesture || draining || working || locked || pollBusy || !selectedDevice || document.hidden) {
      if (fromEvent && selectedDevice) scheduleEvents(eventInterval(selectedDevice));
      return;
    }
    pollBusy=true;
    const device=selectedDevice, stream=eventStream, startSelection=selectionEpoch;
    let retryDelay=eventInterval(device);
    pending=withLink(device,async link=>{
      const foregroundWaiting=()=>gesture || draining || working || device!==selectedDevice || startSelection!==selectionEpoch;
      const background=device.incremental && link.exchange ? {exchange:async (...args)=>{
        if (foregroundWaiting()) throw interrupted;
        const result=await link.exchange(...args);
        if (foregroundWaiting()) throw interrupted;
        return result;
      }} : device.incremental ? {
        send(frame) {if (foregroundWaiting()) throw interrupted; return link.send(frame);},
        drain() {if (foregroundWaiting()) throw interrupted; return link.drain();},
        async read(timeout) {const result=await link.read(timeout); if (foregroundWaiting()) throw interrupted; return result;}
      } : link;
      const event=stream?.latest;
      const started=performance.now();
      // Revision values can wrap or collide. Only the authoritative read
      // orders state; never apply notification values to the editor.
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
      if (!device.incremental) state=null;
      controls();
      if (!state) onStage(device,"Synchronizing");
      $("live-status").textContent=e.message;
    }).finally(()=>{pollBusy=false;scheduleEvents(retryDelay);});
  }
  const dest=()=>Number($("live-presets").value);
  if (typeof matchMedia==="function") {
    const mobile=matchMedia("(max-width:700px)");
    const sizeBank=()=>{$("live-presets").size=mobile.matches ? 1 : 10;};
    sizeBank(); mobile.addEventListener("change",sizeBank);
  }
  $("live-presets").onchange=()=>{
    controls();
    if (state && names[dest()]!=null && dest()!==state.active) {
      if (!state.dirty || confirm("Discard unsaved changes and load this preset?")) send(edit.load,[dest()]);
      else {$("live-presets").value=String(state.active); controls();}
    }
  };
  $("preset-search").oninput=()=>{
    const query=$("preset-search").value.trim().toLowerCase();
    for (const option of $("live-presets").options) option.hidden=!option.textContent.toLowerCase().includes(query);
  };

  $("live-save").onclick=()=>state.active===254 ? $("live-copy").onclick() : send(edit.save,[state.active]);
  $("live-new").onclick=()=>selectedDevice.workingPreset ? send(edit.temp,[]) : send(edit.empty,[dest()]);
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
  $("live-overclock").onchange=()=>send(edit.overclock,[Number($("live-overclock").value)]);
  $("preset-color").onchange=()=>send(edit.presetColor,[Number($("preset-color").value)]);
  $("save-as-cancel").onclick=()=>$("save-as-dialog").close();
  $("save-as-write").onclick=()=>{
    const draft=saveTarget, name=$("save-as-name").value;
    if (!/^[ -~]{0,16}$/.test(name)) { $("save-as-name").setCustomValidity("Use up to 16 printable ASCII characters."); $("save-as-name").reportValidity(); return; }
    $("save-as-dialog").close();
    if (!draft || selectedDevice!==draft.device || state?.rev!==draft.rev) {status("Preset changed. Select the destination again."); return;}
    send(edit.saveAs,[draft.slot,Number($("save-as-color").value),...new TextEncoder().encode(name)],draft.rev);

  };
  $("live-export").onclick=()=>{
    const slot=dest(), gen=state.bank, savedName=names[slot];
    if (savedName===null) {status("Select a saved preset.");return;}
    let filename=savedName.replace(/[<>:"/\\|?*]/g,"_").trim().replace(/[. ]+$/,"");
    // Windows reserves device names even when they have a file extension.
    if (/^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9]) *(\.|$)/i.test(filename)) filename="_"+filename;
    if (!filename) filename="COMPUTE-"+presetNumber(slot);
    transact(async link=>saveFile(await readPreset(link,slot+1,gen),filename+".llp"));
  };
  $("live-import").onclick=()=>{
    const slot=dest(), gen=state.bank, file=$("live-file").files[0];
    if (![448,456,584,712,748].includes(file?.size)) {status("Select an LLP preset file.");return;}
    if (names[slot]!==null && !confirm("Replace saved preset "+presetNumber(slot)+"?")) return;
    transact(async link=>writePreset(link,slot+1,gen,new Uint8Array(await file.arrayBuffer())));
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
  $("live-rename").onclick=()=>{
    const name=$("live-name").value;
    if (/^[ -~]{0,16}$/.test(name)) send(edit.name,[...new TextEncoder().encode(name)]);
    else status("Use up to 16 printable ASCII characters.");
  };
  options($("live-latency"),["MINIMAL",8,16,32,64,128].map((x,i)=>[i?"FIXED "+x:x,i]),0);
  $("latency-override").onchange=()=>{
    const select=$("latency-override"), value=Number(select.value);
    select.value=state?.latencyOverride ?? 0;
    if (state?.latencyOverride!==undefined) send(edit.latencyOverride,[value]);
  };
  $("live-set-latency").onclick=()=>{
    const limit=$("live-limit");
    if (limit.reportValidity() && limit.value!=="") send(edit.latency,[Number($("live-latency").value),Number(limit.value)]);
  };
  $("live-threshold").oninput=showGateThreshold;
  for (const [key,labels] of [["attack",["AUTO","1 ms","4 ms","12 ms","30 ms"]],
      ["release",["AUTO","40 ms","100 ms","250 ms","600 ms"]]]) {
    options($("live-"+key),labels.map((x,i)=>[x,i]),0);
  }
  $("long-tap-mute").onchange=()=>send(edit.longTapMute,[+$("long-tap-mute").checked]);
  $("live-scene-cc").onchange=()=>{
    const input=$("live-scene-cc");
    if (input.value!=="" && input.reportValidity()) send(edit.sceneCc,[Number(input.value)]);
    else input.value=state?.sceneCc ?? "";
  };
  $("live-clock").onchange=$("live-thru").onchange=()=>send(edit.midiConfig,[Number($("live-clock").value),+$("live-thru").checked]);
  $("live-midi-bpm").onchange=()=>send(edit.midiBpm,[+$("live-midi-bpm").checked]);
  $("live-bpm").onchange=()=>{
    const input=$("live-bpm");
    if (input.value && input.reportValidity()) send(edit.bpm,[Number(input.value)]);
    else input.value=state?.bpm ?? "";
  };
  for (const key of ["gate","threshold","attack","release"]) $("live-"+key).onchange=()=>send(edit.gate,
    [+($("live-gate").checked),...["threshold","attack","release"].map(x=>Number($("live-"+x).value))]);

  let addState,replacing=false,addingNam=false;
  const addSource=()=>$("add-source").value;
  let limits=[];
  function availableForAdd(row) {
    const ids=addState.ids, pos=Number($("add-position").value);
    const copies=ids.filter((id,i)=>id===row.id && !(replacing && i===pos)).length;
    return !ids.some((id,i)=>id===row.id && limits[i] && copies>=limits[i]);
  }
  function installedRows(includeDamaged) {
    return orderedModules(installed,online).filter(e=>includeDamaged || (availableForAdd(e) && !e.damaged && !e.incompatible)).map(e=>[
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
      online.filter(e=>availableForAdd(e) && !installed.some(item=>item.id===e.id)).map(e=>[e.name,e.file,e.category]);
    if (source==="installed" && !replacing && addState?.pre!==undefined &&
        !addState.parallel && addState.ids.filter(Boolean).length<=14)
      rows.push(["SPLIT","split","Parallel"]);
    const query=$("add-search").value.trim().toLowerCase();
    const visible=rows.filter(([name,,category])=>(name+" "+category).toLowerCase().includes(query));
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
    $("add-nam").hidden=replacing;
    $("add-nam").disabled=!ready;
    $("add-position").disabled=addingNam;
    $("add-cancel").disabled=addingNam && working;
    for (const button of $("add-results").querySelectorAll(".add-uninstall"))
      button.disabled=!ready || !canWriteLibrary(selectedDevice) || libraryRevision===null;
  }
  async function uninstallInPicker(entry) {
    if (!state || !canWriteLibrary(selectedDevice) || locked || working || libraryRevision===null) return;
    if (!confirm("Uninstall "+entry.name+" from the pedal? Presets using it may no longer work.")) return;
    const device=selectedDevice, snapshot=addState;
    const report=(message,error=false)=>{
      status(message,error);
      if ($("add-dialog").open && addState===snapshot) $("add-status").textContent=message;
    };
    report("Uninstalling "+entry.name+"…");
    let removed=false;
    await transact(async link=>{
      const current=(await installedEffects(link)).find(item=>item.id===entry.id);
      if (current && current.generation!==entry.generation)
        throw Error("The installed module changed. Select it again.");
      if (current) await removeEffect(link,current);
      const entries=await installedEffects(link);
      if (entries.some(item=>item.id===entry.id)) throw Error("The pedal did not confirm the library change.");
      if (device===selectedDevice) {
        installed=entries;
        renderCatalog();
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
  async function openAdd(s,first,replace=false,preferred) {
    if (addingNam) return;
    try {
      limits=[];
      const device=selectedDevice;
      if (device.auxAudio) await withLink(device,async link=>{limits=await instanceLimits(link,s.rev);});
      if (device!==selectedDevice) return;
    } catch (e) {status(e.message,true);return;}

    replacing=replace;
    $("add-heading").textContent=replace ? "Replace FX" : "Add FX";
    for (const opt of $("add-source").options)
      opt.disabled=opt.value!=="installed" && (replace || !canWriteLibrary(selectedDevice));
    const free=replace ? [["Slot "+(first+1),first]] : s.ids.flatMap((id,i)=>!id && i<(slotCount(s)) ? [["Slot "+(i+1),i]] : []);
    if (!free.length || (!replace && !room(s))) {status("Chain full.");return;}
    if (!replace && supportsInsertion(selectedDevice))
      s.ids.forEach((id,i)=>{if (id) free.push(["Before slot "+(i+1),before+i]);});
    if (!replace && s.parallel && s.pre!==undefined) {
      free.splice(0,free.length,...free.filter(([,to])=>to>=before));
      if (first===undefined || first<16) first=insert+3;
      routeSections.forEach((name,part)=>free.push(["Append to "+name,insert+part]));
    }
    addState=s;
    options($("add-position"),free,first ?? free[0][1]);
    $("add-source").value="installed";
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
    if (!device.namDual) return report("Update COMPUTE for NAM support.",true);
    const chooser=new AbortController();
    const cancel=()=>{if (!dialog.open) chooser.abort();};
    dialog.addEventListener("close",cancel);
    addingNam=true;
    $("add-status").textContent="";
    addControls();
    try {
      const picked=await selectTone("nam","Install the capture and add NAM to slot "+(addedSlot(s,slot)+1),chooser.signal,{cacheFiles:!device.demo});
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
        checkSlot(await readState(link,device,null));
        const {id}=checkModule(bytes);
        const entries=await installedEffects(link);
        let entry=entries.find(item=>item.id===id && !item.damaged && !item.incompatible);
        if (!entry) {
          await sendModule(link,bytes,1,false,true,{installed:entries},report);
          entry=(await installedEffects(link)).find(item=>item.id===id && !item.damaged && !item.incompatible);
          if (!entry) throw Error("The pedal did not confirm a compatible NAM installation.");
        }
        rememberTone("nam",entry,picked.tone,device.demo);
        const current=await readState(link,device,null);
        checkSlot(current);
        await editorEdit(link,current.rev,edit.add,[...le32(entry.id),...le32(entry.generation),slot]);
        focusSlot=addedSlot(s,slot); junction=null; samples.clear();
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
  const addedSlot=(s,slot)=>slot<16 ? slot : insertion(s,slot,supportsInsertion(selectedDevice)).slot;
  $("add-apply").onclick=()=>{
    if (working || locked || !selectedDevice || !state || addingNam) return;
    const slot=Number($("add-position").value), source=addSource(), s=addState;
    const op=replacing ? edit.replace : edit.add;
    const selection=$("add-module").value, files=Array.from($("add-file").files);
    const remote=online.find(row=>row.file===selection), device=selectedDevice;
    $("add-dialog").close();
    transact(async link=>{
      if (selection==="split" && source==="installed" && !replacing) {
        const at=slot>=before ? slot-before : slot;
        await editorEdit(link,s.rev,edit.route,splitAt(s,at));
        return;
      }
      let rev=s.rev;
      let effect=installed.find(e=>e.id===Number(selection));
      if (source!=="installed") {
        const bytes=source==="local" ? await localModule(files) : await downloadModule(remote);
        const {id}=checkModule(bytes,device.wet,device.split,!!device.extended,!!device.hostControls,!!device.levels,!!device.tails,!!device.pitchUnits,!!device.nativeClock,!!device.attackRetrig,!!device.sequence,!!device.namDual,!!device.classicPitch,!!device.microPresets,!!device.metadata,!!device.rawInput,!!device.snapshot32,!!device.midiIO,!!device.managedVoice,!!device.auxAudio,!!device.rawSplit,!!device.moduleUI,!!device.audioHeadroom,!!device.sequenceUI,!!device.sharedTables,!!device.retainedBypassState);
        if ((await editorState(link)).rev!==rev) throw new Error("Chain or library changed. Select the slot again.");
        if (!availableForAdd({id})) throw Error("Module instance limit reached.");
        const existing=installed.find(e=>e.id===id);
        if (existing && !confirm("Replace the installed copy of "+existing.name+"?")) throw new Error("Installation cancelled");
        await sendModule(link,bytes,1,false,true);
        const current=await readState(link,selectedDevice,null);
        if (current.active!==s.active || current.bank!==s.bank || !sameRoute(current,s) ||
            current.scene!==s.scene || current.ids.some((id,i)=>id!==s.ids[i])) throw new Error("Installed only. Chain changed.");
        rev=current.rev;
        effect=(await installedEffects(link)).find(e=>e.id===id);
      }
      if (!effect) throw new Error("Module missing from the pedal library");
      if (effect.damaged || effect.incompatible) throw new Error(effect.damaged ? "Damaged installed module" : "Incompatible installed module");
      await editorEdit(link,rev,op,[...le32(effect.id),...le32(effect.generation),slot]);
      focusSlot=addedSlot(s,slot); junction=null; samples.clear();
      $("tab-sound").click();
    });
  };
  function packageRow(row) {
    const indicator=h("small",{});
    const label=h("span",{className:"package-name"},h("strong",{textContent:row.name}),h("small",{textContent:row.origin || "Local"}),indicator);
    const add=h("button",{textContent:"Add",onclick:()=>openAdd(state,undefined,false,row.id)});
    const details=h("details",{},h("summary",{textContent:"Details"}),h("small",{textContent:moduleDetails(row)}));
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
          result=await installOnline(link,row,device,(...args)=>sendModule(...args,report),current ? [current] : [],allowReinstall);
        }
        if (!add && current) await removeEffect(link,current);
        const entries=await installedEffects(link);
        const saved=entries.find(item=>item.id===row.id);
        if (add ? !saved || needsUpdate(row,saved) : saved)
          throw new Error("The pedal did not confirm the library change.");
        if (device===selectedDevice) {
          installed=entries;
          renderCatalog();
        }
        return result?.pending ? updatePending : row.name+(add ? " installed." : " uninstalled.");
      },report)?.finally(()=>{
        action.removeAttribute("aria-busy");
        controls();
      });
    }
    action.onclick=()=>changePackage(true,true);
    uninstall.onclick=()=>{if (confirm("Uninstall "+row.name+" from the pedal?")) changePackage(false);};
    const download=h("button",{type:"button",textContent:".llfx",title:"Download "+row.name});
    download.setAttribute("aria-label","Download "+row.name);
    download.onclick=async()=>{
      try {saveFile(await downloadModule(row),row.file.split("/").pop());}
      catch(error) {status(error.message,true);}
    };
    details.append(download,uninstall);
    if (!row.file) download.hidden=true;
    const element=h("div",{className:"package-row"},label,details,feedback,action,add);
    packageControls.push({row,action,uninstall,indicator,element,add,feedback});
    element.style.setProperty("--c",categoryColor(row.category));
    return element;
  }
  let renderedOnline, renderedInstalled;
  function renderCatalog() {
    if (online===renderedOnline && installed===renderedInstalled) return;
    renderedOnline=online; renderedInstalled=installed;
    packageControls=[];
    const sections=new Map();
    for (const row of orderedModules([...online,...installed.filter(e=>!online.some(pkg=>pkg.id===e.id))],online)) {
      if (!sections.has(row.category))
        sections.set(row.category,h("section",{className:"module-category"},h("h3",{textContent:row.category})));
      sections.get(row.category).append(packageRow(row));
    }
    $("library-online").replaceChildren(...sections.values());
    $("library-count").textContent=packageControls.length+" effects";
  }
  async function refresh() {
    definitions.refresh();
    refreshing=true;
    controls();
    try {
      const list=await moduleCatalog(catalogUrl);
      catalog=orderedModules(list,list);
      online=catalog.map(row=>compatibleModule(row,selectedDevice?.firmwareInfo?.version));
      renderCatalog();
      if ($("add-dialog").open) sourceOptions($("add-module").value);
      return online;
    } finally {
      refreshing=false;
      controls();
    }
  }
  const refreshCatalog=()=>refresh().catch(e=>status(e.message,true,false));
  $("library-search").oninput=$("library-filter").onchange=controls;
  $("library-refresh").onclick=refreshCatalog;
  $("library-update-all").onclick=()=>{
    const device=selectedDevice;
    return transact(async link=>{
      status("Checking GitHub and installed modules…");
      return updateInstalled(link,await refresh(),device,status,sendModule);
    });
  };
  $("nam-upgrade").onclick=()=>$("nam-backup").click();
  $("nam-backup").onchange=async event=>{
    const file=event.target.files[0];
    if (!file) return;
    event.target.value="";
    const result=$("nam-upgrade-result");
    result.hidden=false;
    result.textContent="Checking backup and NAM engines…";
    $("nam-upgrade").disabled=true;
    try {
      const {upgradeNamBackup}=await import("./nam-backup.js?v=memory-077");
      const {copy,count}=await upgradeNamBackup(file);
      saveFile(copy,file.name.replace(/\.compute-backup$/i,"")+"-NAM-v5.compute-backup");
      result.textContent=`Updated ${count} NAM bank(s) in the downloaded copy. Keep the original. Restore in the installer replaces all pedal data.`;
    } catch (error) {
      result.textContent=error.message;
    } finally { $("nam-upgrade").disabled=false; }
  };
  $("library-local").onclick=()=>{
    const files=Array.from($("library-file").files);
    transact(async link=>{
      const bytes=await localModule(files); checkModule(bytes,selectedDevice.wet,selectedDevice.split,!!selectedDevice.extended,!!selectedDevice.hostControls,!!selectedDevice.levels,!!selectedDevice.tails,!!selectedDevice.pitchUnits,!!selectedDevice.nativeClock,!!selectedDevice.attackRetrig,!!selectedDevice.sequence,!!selectedDevice.namDual,!!selectedDevice.classicPitch,!!selectedDevice.microPresets,!!selectedDevice.metadata,!!selectedDevice.rawInput,!!selectedDevice.snapshot32,!!selectedDevice.midiIO,!!selectedDevice.managedVoice,!!selectedDevice.auxAudio,!!selectedDevice.rawSplit,!!selectedDevice.moduleUI,!!selectedDevice.audioHeadroom,!!selectedDevice.sequenceUI,!!selectedDevice.sharedTables,!!selectedDevice.retainedBypassState);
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
    if (previous && !confirm("Replace "+previous.name+" in IR slot "+slot+"? All presets using this slot will use the new IR."))
      return "IR installation cancelled.";
    await sendImpulse(link,bytes,bundled ? slot : undefined);
    return "IR installed in slot "+slot+". Select it in CAB IR.";
  });
  const initialCatalog=refreshCatalog();
  function refreshSettings() {
    if (midi && midiRevision!==state?.rev) {
      $("midi-preset").disabled=true;
      requestDetails();
    }
  }
  document.addEventListener("visibilitychange",()=>{if (!document.hidden) poll();});
  window.setInterval(poll,1000);
  controls();
  async function initialize(device,link) {
    update(device,true,true);
    await sync(link,device);
  }
  return {update,initialize,initialCatalog,refreshSettings,idle:()=>pending,refreshMemory:memory.invalidate,closeMemory:memory.close};
}
