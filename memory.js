// SPDX-License-Identifier: GPL-3.0-only
import {storageRequest} from "./llfx.js?v=editor-081";
import {sectorBytes,tailBytes,reserveSectors} from "./lib5-space.js";
import {categoryColor,categoryName} from "./module-library.js?v=ui-081";

const headerBytes=7, entryBytes=37;
const kindNames={llfx:"LLFX",ir:"IR",nam:"NAM",micro:"Micro Presets",bank:"Preset bank",free:"Free space"};
const decoder=new TextDecoder();
const kb=bytes=>bytes===undefined ? "—" : (bytes/1024).toFixed(2).replace(/(\.\d)0$/,"$1")+" KiB";
const key=e=>[e.kind,e.id,e.generation].join("/");

function isNam(id,name) {
  // The factory engines have fixed IDs. Current and legacy user banks use
  // generated IDs and a NAM prefix, as in the installer's library restore.
  return id===0x4e414d44 || id===0x4e414d32 ||
    (name.startsWith("NAM ") && ((id>>>28)===3 || (id>>>31)===1));
}

export async function readUsage(link,current=()=>true) {
  let cursor=0, snapshot;
  const entries=[], seen=new Set();
  do {
    let page;
    try { page=await storageRequest(link,5,cursor,[2]); }
    catch (error) {
      if (!cursor && [1,5].includes(error.pedalStatus)) throw Error("USERSPACE directory unavailable.");
      throw error;
    }
    if (!current()) return;
    if (page.length<headerBytes || (page.length-headerBytes)%entryBytes || page.length>headerBytes+3*entryBytes)
      throw Error("Invalid USERSPACE directory page.");
    const view=new DataView(page.buffer,page.byteOffset,page.byteLength);
    const revision=view.getUint32(0,true), total=page[4]*sectorBytes, free=page[5]*sectorBytes, next=page[6];
    if (free>total || !total || (next && (next<=cursor || page.length!==headerBytes+3*entryBytes)))
      throw Error("Invalid USERSPACE capacity or directory cursor.");
    if (snapshot && (snapshot.revision!==revision || snapshot.total!==total || snapshot.free!==free))
      throw Error("USERSPACE changed during refresh.");
    snapshot={revision,total,free,entries};
    for (let i=headerBytes;i<page.length;i+=entryBytes) {
      const id=view.getUint32(i,true), version=view.getUint32(i+4,true), generation=view.getUint32(i+8,true);
      const type=page[i+12], status=page[i+13], size=view.getUint16(i+15,true);
      const tail=page[i+14];
      const allocated=size-size%sectorBytes+tailBytes(size);
      const label=decoder.decode(page.subarray(i+17,i+entryBytes)).split("\0",1)[0].trim();
      const kind=type===0 ? (isNam(id,label) ? "nam" : "llfx") : type===1 ? "ir" : "micro";
      const identity=type+"/"+id;
      if (type>2 || status>2 || !allocated || !size || size>allocated || seen.has(identity) ||
          (tail ? tail<2 || tail>=2+total/sectorBytes || !tailBytes(size) : !!tailBytes(size)))
        throw Error("Invalid USERSPACE entry.");
      seen.add(identity);
      const name=label || (kind==="ir" ? "IR "+id : kind==="micro" ? kindNames.micro : kindNames[kind]+" "+id.toString(16));
      entries.push({id,version,generation,kind,status,allocated,size,name,tail});
    }
    cursor=next;
  } while (cursor);
  const slots=new Map();
  for (const e of entries) if (e.tail) slots.set(e.tail,(slots.get(e.tail) ?? 0)+tailBytes(e.size));
  if ([...slots.values()].some(n=>n>sectorBytes)) throw Error("Invalid shared USERSPACE allocation.");
  snapshot.slack=[...slots.values()].reduce((sum,n)=>sum+sectorBytes-n,0);
  const lib6=snapshot.total===148*sectorBytes;
  snapshot.reserve=lib6 ? 0 : Math.min(reserveSectors*sectorBytes,snapshot.free);
  if(lib6) {
    const pages=snapshot.total-entries.reduce((n,e)=>n+e.allocated,snapshot.free+snapshot.slack);
    if(pages<sectorBytes || pages>65*sectorBytes || pages%sectorBytes) throw Error("Invalid bank allocation.");
    snapshot.banks=pages-sectorBytes;
    snapshot.transaction=sectorBytes;
    entries.push({name:"Preset banks",kind:"banks",allocated:pages,size:pages-sectorBytes});
  }
  if (entries.reduce((sum,e)=>sum+e.allocated,snapshot.free+snapshot.slack)!==snapshot.total)
    throw Error("USERSPACE allocations do not match capacity.");
  return snapshot;
}

// The directory counts banks and a spare together. Reuse the Presets
// panel's list to show individual banks without additional USB/BLE reads.
function splitBanks(snapshot,banks) {
  if (!snapshot.transaction) return;
  const rows=(banks ?? []).filter(b=>b.uid).map(b=>({
    kind:"bank",id:b.uid,name:b.name,count:b.count,active:b.index===b.active,allocated:b.pages*sectorBytes
  }));
  if (!rows.length || rows.reduce((n,b)=>n+b.allocated,0)!==snapshot.banks)
    throw Error("Preset banks changed during refresh.");
  snapshot.entries=snapshot.entries.filter(e=>e.kind!=="banks").concat(rows);
}

// Split the longest side near half the weight while reserving enough room
// for both groups to fit readable tiles, even in a densely filled mobile map.
function place(entries,x,y,width,height,minWidth,minHeight) {
  if (entries.length===1) {
    Object.assign(entries[0].tile.style,{left:x+"px",top:y+"px",width:(width-4)+"px",height:(height-4)+"px"});
    return;
  }
  const weight=entries.reduce((sum,e)=>sum+e.allocated,0);
  const wide=width/minWidth>=height/minHeight;
  for (const across of [wide,!wide]) {
    const span=across ? width : height;
    const min=across ? minWidth : minHeight;
    const lanes=across ? Math.floor(height/minHeight) : Math.floor(width/minWidth);
    let prefix=0, split=0, share=0, closest=Infinity;
    for (let i=1;i<entries.length;i++) {
      prefix+=entries[i-1].allocated;
      const low=Math.ceil(i/lanes)*min, high=span-Math.ceil((entries.length-i)/lanes)*min;
      const distance=Math.abs(weight/2-prefix);
      if (low>high || distance>=closest) continue;
      closest=distance;
      share=Math.max(low,Math.min(high,Math.round(span*prefix/weight)));
      split=i;
    }
    if (!split) continue;
    const first=entries.slice(0,split), second=entries.slice(split);
    if (across) {
      place(first,x,y,share,height,minWidth,minHeight);
      place(second,x+share,y,width-share,height,minWidth,minHeight);
    } else {
      place(first,x,y,width,share,minWidth,minHeight);
      place(second,x,y+share,width,height-share,minWidth,minHeight);
    }
    return;
  }
}

export function startMemory({refresh,remove,canAdd,add,library,category}) {
  const $=id=>document.getElementById("memory-"+id);
  const panel=$("view"), map=$("map"), status=$("status"), details=$("details"), retry=$("retry");
  let device, attempt, entries=[], selected, observer, canWrite=false, width=0, usage;
  const visible=()=>!panel.closest("[hidden]") && !document.hidden;
  function report(message="",retryable=false) {
    status.textContent=message;
    status.hidden=!message;
    retry.hidden=!retryable;
  }
  function totals(snapshot={}) {
    $("reserved").parentElement.hidden=!snapshot.transaction;
    $("reserved").textContent=kb(snapshot.transaction);
    $("used").textContent=kb(snapshot.entries?.reduce((sum,entry)=>sum+entry.allocated,0));
    $("free").textContent=kb(snapshot.free===undefined ? undefined : snapshot.free-(snapshot.reserve ?? 0));
  }
  function controls(writable=canWrite) {
    canWrite=writable;
    $("remove").disabled=!canWrite || map.ariaBusy==="true";
    $("add").disabled=!selected || !canAdd(selected) || map.ariaBusy==="true";
  }
  function select(entry) {
    selected=entry;
    if (!entry) {details.close();return;}
    $("name").textContent=entry.name;
    $("description").textContent=[
      kindNames[entry.kind],
      entry.kind==="ir" ? "Slot "+entry.id : entry.version ? "Version "+entry.version : "",
      entry.kind==="bank" ? entry.count+"/40 presets · "+kb(entry.allocated)+(entry.active ? " · Active" : "") :
        entry.kind==="free" ? kb(entry.allocated) : kb(entry.allocated)+" allocated · "+kb(entry.size)+" file",
      usage && entry.id && ["llfx","nam","ir"].includes(entry.kind) ?
        `A replacement of this size needs ${Math.ceil(entry.size/sectorBytes)} free sectors · ${usage.free/sectorBytes} physically free` : "",
      ["","Damaged","Incompatible"][entry.status],
    ].filter(Boolean).join(" · ");
    const module=entry.kind==="llfx" || entry.kind==="nam";
    $("add").hidden=!module || !!entry.status;
    $("remove").hidden=!module && entry.kind!=="ir";
    $("remove").textContent=entry.kind==="ir" ? "Delete IR" : "Uninstall";
    $("library").textContent=entry.kind==="bank" ? "Open Presets" : entry.kind==="ir" ? "Replace in Library" : "Open Library";
    controls();
  }
  function layout() {
    width=Math.floor(map.getBoundingClientRect().width);
    const tiles=entries.filter(e=>e.allocated);
    if (width<=4 || !tiles.length) return;
    const minWidth=Math.min(112,width), minHeight=72;
    const height=Math.max(320,Math.ceil(tiles.length/Math.floor(width/minWidth))*minHeight);
    map.style.height=height+"px";
    place(tiles,0,0,width,height,minWidth,minHeight);
    const labels=tiles.filter(e=>e.kind!=="llfx").map(({tile})=>tile.firstElementChild);
    for (const label of labels) label.classList.remove("compact");
    const clipped=labels.filter(label=>label.scrollHeight>label.clientHeight);
    for (const label of clipped) label.classList.add("compact");
    let names=entries.filter(e=>e.kind==="llfx").map(({tile})=>tile.firstElementChild);
    for (const name of names) name.style.fontSize="";
    for (const size of [1.05,.9,.75,.625,.5]) {
      names=names.filter(name=>name.scrollWidth>name.clientWidth || name.scrollHeight>name.clientHeight);
      if (!names.length) break;
      for (const name of names) name.style.fontSize=size+"rem";
    }
  }
  function paint(snapshot) {
    usage=snapshot;
    const focused=entries.find(e=>e.tile===document.activeElement);
    const previous=selected && key(selected);
    entries=snapshot?.entries.slice() ?? [];
    if (snapshot?.free>snapshot?.reserve) entries.push({kind:"free",name:"Free space",allocated:snapshot.free-snapshot.reserve});
    entries.sort((a,b)=>b.allocated-a.allocated || a.name.localeCompare(b.name));
    for (const e of entries) {
      const button=document.createElement("button");
      const name=document.createElement("span");
      const size=document.createElement("small");
      button.type="button";
      if (e.allocated) button.className="memory-tile";
      button.dataset.kind=e.kind;
      if (e.kind==="llfx") {
        const label=categoryName(category(e));
        button.style.setProperty("--memory-color",categoryColor(label));
      }
      const info=e.kind==="bank" ? e.count+"/40 · "+kb(e.allocated) : kb(e.allocated);
      button.title=e.name+" · "+info;
      button.setAttribute("aria-label",kindNames[e.kind]+" · "+button.title);
      button.setAttribute("aria-haspopup","dialog");
      button.onclick=()=>{select(e);details.showModal();};
      e.tile=button;
      if (!e.allocated) {
        button.textContent=button.title;
        continue;
      }
      if (e.kind==="llfx") {
        for (const part of e.name.split(/(\s+)/)) {
          if (!part.trim()) {
            name.append(part);
            continue;
          }
          const word=document.createElement("span");
          word.textContent=part;
          name.append(word);
        }
      } else name.textContent=e.name;
      size.textContent=info;
      button.append(name,size);
    }
    // List empty banks without giving them any area on the map.
    const empty=entries.filter(e=>!e.allocated);
    $("empty").hidden=!empty.length;
    $("empty").replaceChildren("Empty banks",...empty.map(e=>e.tile));
    const tiles=entries.filter(e=>e.allocated);
    map.replaceChildren(...tiles.map(e=>e.tile));
    map.hidden=!tiles.length;
    select(entries.find(e=>key(e)===previous));
    if (focused) (entries.find(e=>key(e)===key(focused)) || entries[0])?.tile.focus();
    layout();
    if (entries.length && !observer) {
      observer=new ResizeObserver(()=>{
        if (width!==Math.floor(map.getBoundingClientRect().width)) layout();
      });
      observer.observe(map);
    }
  }
  function invalidate() {
    attempt=null;
    refresh();
  }
  retry.onclick=invalidate;
  details.onclose=()=>{
    if (document.activeElement===document.body && visible())
      (selected?.tile || entries[0]?.tile || document.getElementById("tab-memory")).focus();
    selected=null;
  };
  $("remove").onclick=()=>{if (selected && remove(selected)) details.close();};
  $("add").onclick=()=>{const entry=selected;details.close();if (entry) add(entry);};
  $("library").onclick=()=>{const entry=selected;details.close();if (entry) library(entry);};
  function update(current) {
    if (device===current) return;
    device=current;
    attempt=null;
    map.ariaBusy=null;
    totals();
    paint();
    report(device ? "Reading USERSPACE…" : "Connect a pedal to view USERSPACE.");
  }
  async function sync(link,current,s,interrupted,banks) {
    if (device!==current || !visible()) return;
    if (attempt?.revision===s.library && attempt.free===s.free && attempt.banks===banks) return;
    const request=attempt={revision:s.library,free:s.free,banks};
    const valid=()=>device===current && attempt===request && visible();
    map.ariaBusy="true";
    controls();
    report("Reading USERSPACE…");
    try {
      const snapshot=await readUsage(link,valid);
      if (!valid()) return;
      if (banks && (snapshot.revision!==s.library || snapshot.free!==s.free))
        throw Error("USERSPACE changed during refresh.");
      splitBanks(snapshot,banks);
      request.revision=snapshot.revision;
      request.free=snapshot.free;
      totals(snapshot);
      paint(snapshot);
      report();
    } catch (error) {
      if (!valid()) return;
      if (error===interrupted) {attempt=null;return;}
      paint();
      totals({free:s.free,reserve:current.firmwareInfo?.layout==="LIB6" ? 0 : Math.min(reserveSectors*sectorBytes,s.free)});
      report(error.message,true);
    } finally {
      map.ariaBusy=null;
      controls();
    }
  }
  return {update,invalidate,sync,controls,close:()=>details.close()};
}
