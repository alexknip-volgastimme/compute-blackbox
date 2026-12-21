// SPDX-License-Identifier: GPL-3.0-only
import {storageRequest} from "./llfx.js?v=unified-3";
import {sectorBytes,tailBytes,reserveSectors} from "./lib5-space.js";
import {categoryColor,categoryName} from "./module-library.js?v=midi-list-072";

const headerBytes=7, entryBytes=37;
const kindNames={llfx:"LLFX",ir:"IR",nam:"NAM",micro:"Micro Presets",free:"Free space"};
const decoder=new TextDecoder();
const kb=bytes=>bytes===undefined ? "—" : (bytes/1024).toFixed(2).replace(/(\.\d)0$/,"$1")+" KiB";
const key=e=>[e.kind,e.id,e.generation].join("/");

function isNam(id,name) {
  // The factory engines have fixed IDs. Current and legacy user banks use
  // generated IDs and a NAM prefix, as in the installer's library restore.
  return id===0x4e414d44 || id===0x4e414d32 ||
    (name.startsWith("NAM ") && ((id>>>28)===3 || (id>>>31)===1));
}

export async function readUsage(link,current=()=>true,packed=false) {
  let cursor=0, snapshot;
  const entries=[], seen=new Set();
  do {
    let page;
    try { page=await storageRequest(link,5,cursor,[packed ? 2 : 1]); }
    catch (error) {
      // Legacy BLE rejects the format and legacy USB rejects the transaction.
      if (!cursor && [1,5].includes(error.pedalStatus)) return {unsupported:true};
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
    snapshot={revision,total,free,entries,packed};
    for (let i=headerBytes;i<page.length;i+=entryBytes) {
      const id=view.getUint32(i,true), version=view.getUint32(i+4,true), generation=view.getUint32(i+8,true);
      const type=page[i+12], status=page[i+13], size=view.getUint16(i+15,true);
      const tail=packed ? page[i+14] : 0;
      const allocated=packed ? size-size%sectorBytes+tailBytes(size) : page[i+14]*sectorBytes;
      const label=decoder.decode(page.subarray(i+17,i+entryBytes)).split("\0",1)[0].trim();
      const kind=type===0 ? (isNam(id,label) ? "nam" : "llfx") : type===1 ? "ir" : "micro";
      const identity=type+"/"+id;
      if (type>2 || status>2 || !allocated || !size || size>allocated || seen.has(identity) ||
          packed && (tail ? tail<2 || tail>=2+total/sectorBytes || !tailBytes(size) : !!tailBytes(size)))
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
  snapshot.reserve=packed ? Math.min(reserveSectors*sectorBytes,snapshot.free) : 0;
  if (entries.reduce((sum,e)=>sum+e.allocated,snapshot.free+snapshot.slack)!==snapshot.total)
    throw Error("USERSPACE allocations do not match capacity.");
  return snapshot;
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
  let device, attempt, unsupported, entries=[], selected, observer, canWrite=false, width=0, usage;
  const visible=()=>!panel.closest("[hidden]") && !document.hidden;
  function report(message="",retryable=false) {
    status.textContent=message;
    status.hidden=!message;
    retry.hidden=!retryable;
  }
  function totals(snapshot={}) {
    $("used").textContent=kb(snapshot.entries?.reduce((sum,entry)=>sum+entry.allocated,0));
    $("free").textContent=kb(snapshot.free===undefined ? undefined : snapshot.free-(snapshot.reserve ?? 0));
  }
  function controls(writable=canWrite) {
    canWrite=writable;
    $("remove").disabled=!canWrite || map.ariaBusy==="true" ||
      (selected?.kind==="ir" && !device?.irRemove);
    $("add").disabled=!selected || !canAdd(selected) || map.ariaBusy==="true";
  }
  function select(entry) {
    selected=entry;
    if (!entry) {details.close();return;}
    $("name").textContent=entry.name;
    $("description").textContent=[
      kindNames[entry.kind],
      entry.kind==="ir" ? "Slot "+entry.id : entry.version ? "Version "+entry.version : "",
      entry.kind==="free" ? kb(entry.allocated) : kb(entry.allocated)+" allocated · "+kb(entry.size)+" file",
      usage?.packed && entry.id && ["llfx","nam","ir"].includes(entry.kind) ?
        `A replacement of this size needs ${Math.ceil(entry.size/sectorBytes)} free sectors · ${usage.free/sectorBytes} physically free` : "",
      ["","Damaged","Incompatible"][entry.status],
    ].filter(Boolean).join(" · ");
    const module=entry.kind==="llfx" || entry.kind==="nam";
    $("add").hidden=!module || !!entry.status;
    $("remove").hidden=!module && entry.kind!=="ir";
    $("remove").textContent=entry.kind==="ir" ? "Delete IR" : "Uninstall";
    $("library").textContent=entry.kind==="ir" ? "Replace in Library" : "Open Library";
    controls();
  }
  function layout() {
    width=Math.floor(map.getBoundingClientRect().width);
    if (width<=4 || !entries.length) return;
    const minWidth=Math.min(112,width), minHeight=72;
    const height=Math.max(320,Math.ceil(entries.length/Math.floor(width/minWidth))*minHeight);
    map.style.height=height+"px";
    place(entries,0,0,width,height,minWidth,minHeight);
    const labels=entries.filter(e=>e.kind!=="llfx").map(({tile})=>tile.firstElementChild);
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
    entries=snapshot?.entries.filter(e=>["llfx","ir","nam"].includes(e.kind)) ?? [];
    if (snapshot?.free>snapshot?.reserve) entries.push({kind:"free",name:"Free space",allocated:snapshot.free-snapshot.reserve});
    entries.sort((a,b)=>b.allocated-a.allocated || a.name.localeCompare(b.name));
    for (const e of entries) {
      const button=document.createElement("button");
      const name=document.createElement("span");
      const size=document.createElement("small");
      button.type="button";
      button.className="memory-tile";
      button.dataset.kind=e.kind;
      if (e.kind==="llfx") {
        const label=categoryName(category(e));
        button.style.setProperty("--memory-color",categoryColor(label));
      }
      button.title=e.name+" · "+kb(e.allocated);
      button.setAttribute("aria-label",kindNames[e.kind]+" · "+button.title);
      button.setAttribute("aria-haspopup","dialog");
      button.onclick=()=>{select(e);details.showModal();};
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
      size.textContent=kb(e.allocated);
      button.append(name,size);
      e.tile=button;
    }
    map.replaceChildren(...entries.map(e=>e.tile));
    map.hidden=!entries.length;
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
    unsupported=false;
    map.ariaBusy=null;
    totals();
    paint();
    report(device ? "Reading USERSPACE…" : "Connect a pedal to view USERSPACE.");
  }
  async function sync(link,current,s,interrupted) {
    if (device!==current || !visible()) return;
    if (unsupported) {totals({free:s.free});return;}
    if (attempt?.revision===s.library && attempt.free===s.free) return;
    const request=attempt={revision:s.library,free:s.free};
    const valid=()=>device===current && attempt===request && visible();
    map.ariaBusy="true";
    controls();
    report("Reading USERSPACE…");
    try {
      const snapshot=await readUsage(link,valid,current.demo || current.firmwareInfo?.layout==="LIB5");
      if (!valid()) return;
      if (snapshot.unsupported) {
        unsupported=true;
        totals({free:s.free});
        paint();
        report("Update the pedal firmware to view USERSPACE object sizes.");
        return;
      }
      request.revision=snapshot.revision;
      request.free=snapshot.free;
      totals(snapshot);
      paint(snapshot);
      report();
    } catch (error) {
      if (!valid()) return;
      if (error===interrupted) {attempt=null;return;}
      paint();
      totals({free:s.free});
      report(error.message,true);
    } finally {
      map.ariaBusy=null;
      controls();
    }
  }
  return {update,invalidate,sync,controls,close:()=>details.close()};
}
