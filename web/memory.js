// SPDX-License-Identifier: GPL-3.0-only
import {storageRequest} from "./llfx.js?v=editor-081";
import {sectorBytes,tailBytes,reserveSectors,freePages} from "./lib5-space.js";
import {categoryColor,categoryName} from "./module-library.js?v=ui-081";
import {categories} from "./llfx-categories.js?v=llfx-colors-01";

const headerBytes=7, entryBytes=37;
const portable=e=>["llfx","nam","ir","bank","micro"].includes(e.kind);
const kindNames={system:"System",cache:"System cache",llfx:"LLFX",ir:"IR",nam:"NAM",micro:"Micro Presets",bank:"Preset bank",free:"Free space"};
const decoder=new TextDecoder();
const kb=bytes=>bytes===undefined ? "—" : (bytes/1024).toFixed(2).replace(/(\.\d)0$/,"$1")+" KiB";
const key=e=>[e.kind,e.id,e.generation].join("/");

// Count pages still occupied after deletion. A shared tail page stays allocated
// until its last file is gone. Bank pages and the transaction spare are separate.
export function availableAfterRemoval(snapshot,group) {
  const removed=new Set(group);
  const kept=snapshot.entries.filter(e=>!removed.has(e));
  const banks=kept.reduce((sum,e)=>sum+(e.kind==="bank" ? e.allocated : 0),0);
  const capacity=(snapshot.total-banks)/sectorBytes-(snapshot.transaction ? 1 : reserveSectors);
  return Math.max(0,freePages(kept.filter(e=>e.kind!=="bank"),capacity))*sectorBytes;
}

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
      if (!cursor && [1,5].includes(error.pedalStatus)) throw Error("Memory directory unavailable.");
      throw error;
    }
    if (!current()) return;
    if (page.length<headerBytes || (page.length-headerBytes)%entryBytes || page.length>headerBytes+3*entryBytes)
      throw Error("Invalid memory directory page.");
    const view=new DataView(page.buffer,page.byteOffset,page.byteLength);
    const revision=view.getUint32(0,true), total=page[4]*sectorBytes, free=page[5]*sectorBytes, next=page[6];
    if (free>total || !total || (next && (next<=cursor || page.length!==headerBytes+3*entryBytes)))
      throw Error("Invalid memory capacity or directory cursor.");
    if (snapshot && (snapshot.revision!==revision || snapshot.total!==total || snapshot.free!==free))
      throw Error("Memory changed during refresh.");
    snapshot={revision,total,free,entries};
    for (let i=headerBytes;i<page.length;i+=entryBytes) {
      const id=view.getUint32(i,true), version=view.getUint32(i+4,true), generation=view.getUint32(i+8,true);
      const type=page[i+12], status=page[i+13], size=view.getUint16(i+15,true);
      const tail=page[i+14];
      const allocated=size-size%sectorBytes+tailBytes(size);
      const label=decoder.decode(page.subarray(i+17,i+entryBytes)).split("\0",1)[0].trim();
      const kind=type===0 ? (isNam(id,label) ? "nam" : "llfx") : type===1 ? "ir" : type===2 ? "micro" : "system";
      const identity=type+"/"+id;
      if (status>2 || !allocated || !size || size>allocated || seen.has(identity) ||
          (tail ? tail<2 || tail>=2+total/sectorBytes || !tailBytes(size) : !!tailBytes(size)))
        throw Error("Invalid memory entry.");
      seen.add(identity);
      const name=label || (kind==="ir" ? "IR "+id : kind==="micro" ? kindNames.micro : kindNames[kind]+" "+id.toString(16));
      entries.push({id,version,generation,kind,status,allocated,size,name,tail});
    }
    cursor=next;
  } while (cursor);
  const slots=new Map();
  for (const e of entries) if (e.tail) slots.set(e.tail,(slots.get(e.tail) ?? 0)+tailBytes(e.size));
  if ([...slots.values()].some(n=>n>sectorBytes)) throw Error("Invalid shared memory allocation.");
  snapshot.slack=[...slots.values()].reduce((sum,n)=>sum+sectorBytes-n,0);
  const lib6=snapshot.total===148*sectorBytes;
  snapshot.reserve=lib6 ? 0 : Math.min(reserveSectors*sectorBytes,snapshot.free);
  if(lib6) {
    const pages=snapshot.total-entries.reduce((n,e)=>n+e.allocated,snapshot.free+snapshot.slack);
    if(pages<sectorBytes || pages>113*sectorBytes || pages%sectorBytes) throw Error("Invalid bank allocation.");
    snapshot.banks=pages-sectorBytes;
    snapshot.transaction=sectorBytes;
    entries.push({name:"Preset banks",kind:"banks",allocated:pages,size:pages-sectorBytes});
  }
  if (entries.reduce((sum,e)=>sum+e.allocated,snapshot.free+snapshot.slack)!==snapshot.total)
    throw Error("Memory allocations do not match capacity.");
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
  snapshot.entries=snapshot.entries.filter(e=>e.kind!=="banks" && e.kind!=="bank").concat(rows);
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

export function startMemory({refresh,canAdd,add,library,category,transact,save,send,update:upgrade,bank}) {
  const $=id=>document.getElementById("memory-"+id);
  const panel=$("view"), map=$("map"), status=$("status"), details=$("details"), retry=$("retry");
  let device, attempt, entries=[], selected, observer, canWrite=false, width=0, usage;
  const visible=()=>!panel.closest("[hidden]") && !document.hidden;
  const cache={},picked=new Set();
  let selecting=false,anchor,group=[];
  const selectedItems=()=>entries.filter(e=>picked.has(key(e)));
  const module=e=>e.kind==="llfx" || e.kind==="nam";
  const deletable=e=>module(e) || e.kind==="ir" || e.kind==="bank" && e.id!==1;
  const menu=$("menu"),body=$("body"),actions=$("actions");
  const trigger=$("categories"),groups=$("groups");
  function showGroups(open) {
    groups.hidden=!open;
    trigger.setAttribute("aria-expanded",String(open));
  }
  trigger.onclick=()=>showGroups(groups.hidden);
  trigger.parentElement.onkeydown=event=>{
    if(event.key==="Escape" && !groups.hidden) {
      event.preventDefault();
      showGroups(false);
      trigger.focus();
    }
  };
  const dismiss=event=>{
    if(!groups.hidden && !trigger.parentElement.contains(event.target))showGroups(false);
  };
  document.addEventListener("pointerdown",dismiss);
  document.addEventListener("focusin",dismiss);
  const choices=categories.map(({name})=>{
    const label=document.createElement("label"), box=document.createElement("input");
    const count=document.createElement("span"), size=document.createElement("span");
    const choice={name,box,count,size,items:[]};
    label.style.setProperty("--category-color",categoryColor(name));
    box.type="checkbox";
    box.setAttribute("aria-label",name);
    label.append(box,name,count,size);
    groups.append(label);
    box.onchange=()=>{
      for(const entry of choice.items) {
        if(box.checked)picked.add(key(entry));
        else picked.delete(key(entry));
      }
      anchor=null;
      selection(true);
    };
    return choice;
  });
  function groupItems() {
    for(const choice of choices) {
      const items=entries.filter(e=>module(e) && e.category===choice.name);
      choice.items=items;
      choice.box.disabled=!items.length;
      choice.count.textContent=items.length;
      choice.size.textContent=kb(items.reduce((sum,e)=>sum+e.allocated,0));
    }
    checkGroups();
  }
  function checkGroups() {
    for(const {items,box} of choices) {
      const count=items.filter(e=>picked.has(key(e))).length;
      box.checked=count>0 && count===items.length;
      box.indeterminate=count>0 && count<items.length;
    }
  }
  function button(parent,label,fn) {
    const b=document.createElement("button");
    b.type="button";b.textContent=label;b.onclick=fn;parent.append(b);
    return b;
  }
  function message(text) {
    $("progress").textContent=text||"";
    $("progress").hidden=!text;
  }
  function choose(title,render) {
    return new Promise(resolve=>{
      $("title").textContent=title;
      body.replaceChildren();actions.replaceChildren();
      let result;
      menu.onclose=()=>{
        menu.onclose=null;actions.replaceChildren();body.replaceChildren();
        resolve(result);
      };
      render((label,value)=>button(actions,label,()=>{result=value();menu.close();}));
      button(actions,"Cancel",()=>menu.close());
      menu.showModal();
    });
  }
  function checkbox(text,checked) {
    const label=document.createElement("label"),box=document.createElement("input");
    box.type="checkbox";box.checked=checked;label.append(box,text);body.append(label);
    return box;
  }
  function impact(list,parent=body) {
    if(!list?.length)return;
    const d=document.createElement("details"),s=document.createElement("summary");
    s.textContent=list.length+" affected presets";d.append(s,list.join("\n"));parent.append(d);
  }
  const ask=(title,text,ok,list)=>choose(title,action=>{
    body.append(text);impact(list);action(ok,()=>true);
  });
  const conflicts=(items,wireless,review)=>choose("Version conflicts",action=>{
    body.append((wireless?"USB is required for byte comparison. ":"")+
      "Uncheck to keep an installed version. Replacing effects may change the sound or Micro Preset compatibility.");
    const boxes=items.map(e=>checkbox(e.name+" · v"+e.version+" → v"+e.incoming.version+
      (e.kind==="micro"?" · Replace all user Micro Presets":""),true));
    const summary=document.createElement("div");
    summary.setAttribute("aria-live","polite");
    body.append(summary);
    const keep=()=>items.filter((_,i)=>!boxes[i].checked);
    const install=action("Install",keep);
    function refreshSummary() {
      try {
        const {description,order,list}=review(keep());
        summary.textContent=description;
        impact(list,summary);
        install.disabled=!order.length;
      } catch(error) {
        summary.textContent=error.message;
        install.disabled=true;
      }
    }
    for(const box of boxes)box.onchange=refreshSummary;
    refreshSummary();
  });
  const bankName=(name,proposed,replace)=>choose(name+" already exists",action=>{
    const field=document.createElement("input");
    field.value=proposed;field.maxLength=31;field.setAttribute("aria-label","New bank name");body.append(field);
    action("Add as new",()=>({name:field.value}));
    if(replace)action("Replace "+name,()=>({replace:true}));
  });
  function selectUnused(index) {
    const subset=group.length>0;
    const candidates=subset ? group : entries;
    picked.clear();
    for(const e of candidates)if(module(e) && !index.has("llfx/"+e.id))picked.add(key(e));
    anchor=null;
    selection(selecting || picked.size>0);
    if(!picked.size)return subset ? "No unused effects in this selection." : "No unused effects.";
    $("unused").setAttribute("aria-pressed","true");
  }
  function selection(on=false) {
    $("unused").setAttribute("aria-pressed","false");
    selecting=on;
    if(!on) {picked.clear();anchor=null;}
    $("select").setAttribute("aria-pressed",String(on));
    $("select").textContent=on?"Done":"Select";
    for(const e of entries) {
      if(on && portable(e))e.tile.setAttribute("aria-pressed",String(picked.has(key(e))));
      else e.tile.removeAttribute("aria-pressed");
    }
    $("batch").hidden=!on;
    group=selectedItems();
    $("count").textContent=picked.size+" selected";
    checkGroups();
    if(usage)showAvailable(usage);
    controls();
  }
  function run(action,items,report=message) {
    if(!items.length)return;
    const owner=device;
    details.close();
    return transact(async link=>{
      const {execute}=await import("./memory-transfer.js");
      const valid=()=>owner===device;
      if(!valid())throw Error("Device disconnected.");
      const cancel=$("cancel");
      let stopped=false;
      cancel.onclick=()=>{stopped=true;};
      cancel.hidden=!["used","unused","with","download","pack"].includes(action);
      let result;
      try {
        result=await execute(link,action,items,{device,report,ask,save,update:upgrade,send,cache,valid,
          checkpoint:()=>{if(stopped || !valid())throw Error("Read cancelled.");},
          conflicts,bankName,selectUnused,usage:visible()?usage:null});
      } finally {cancel.hidden=true;cancel.onclick=null;}
      if(action==="delete")selection();
      return result;
    },report);
  }
  async function addMenu() {
    const choice=await choose("Add to Memory",action=>{
      action("From Library",()=>"library");
      action("From Computer",()=>"files");
      if(usage.transaction)action("New Preset Bank",()=>"bank").disabled=document.getElementById("bank-new").disabled;
    });
    if(choice==="library")library({});
    if(choice==="files")$("files").click();
    if(choice==="bank")document.getElementById("bank-new").click();
  }
  $("new").onclick=addMenu;
  $("import").onclick=()=>$("files").click();
  $("files").onchange=()=>{
    const files=[...$("files").files];$("files").value="";
    run("import",files);
  };
  panel.ondragover=event=>{event.preventDefault();panel.classList.add("dragging");};
  panel.ondragleave=()=>panel.classList.remove("dragging");
  panel.ondrop=event=>{
    event.preventDefault();panel.classList.remove("dragging");
    if(canWrite && usage)run("import",[...event.dataTransfer.files]);
  };
  $("select").onclick=()=>selection(!selecting);
  $("unused").onclick=()=>{
    if($("unused").getAttribute("aria-pressed")==="true"){selection();message("");}
    else run("unused",entries.filter(portable));
  };
  $("download").onclick=()=>run("pack",selectedItems());
  $("delete").onclick=()=>run("delete",selectedItems());
  $("update").onclick=()=>run("update",selectedItems().filter(upgrade));
  $("export").onclick=async()=>{
    const rows=entries.filter(portable),selected=selectedItems();
    const mode=await choose("Export",action=>{
      action("Entire Memory",()=>"all");
      if(rows.some(e=>e.kind==="bank"))action("Preset Banks",()=>"banks");
      if(selected.length)action("Selected Items",()=>"selected");
    });
    if(!mode)return;
    if(mode==="all")return run("with",rows);
    const group=mode==="banks"?rows.filter(e=>e.kind==="bank"):selected;
    if(!group.some(e=>e.kind==="bank"))return run("pack",group);
    const result=await choose("Export items",action=>{
      const effects=checkbox("Include required effects",true);
      const boxes=group.map(e=>checkbox(e.name,true));
      action("Export",()=>({items:group.filter((_,i)=>boxes[i].checked),with:effects.checked}));
    });
    if(result)run(result.with?"with":"pack",result.items);
  };
  function report(message="",retryable=false) {
    status.textContent=message;
    status.hidden=!message;
    retry.hidden=!retryable;
  }
  function showAvailable(snapshot) {
    const free=$("free");
    const before=kb(snapshot.free===undefined ? undefined : snapshot.free-(snapshot.reserve ?? 0));
    if(snapshot===usage && group.length && group.every(deletable)) {
      const after=kb(availableAfterRemoval(snapshot,group));
      free.textContent=before.replace(" KiB","")+" → "+after;
      free.title="Available after deletion: "+after;
    } else {
      free.textContent=before;
      free.removeAttribute("title");
    }
  }
  function totals(snapshot={}) {
    $("reserved").parentElement.hidden=!snapshot.transaction;
    $("reserved").textContent=kb(snapshot.transaction);
    $("used").textContent=kb(snapshot.entries?.reduce((sum,entry)=>sum+entry.allocated,0));
    showAvailable(snapshot);
  }
  function controls(writable=canWrite) {
    canWrite=writable;
    const blocked=!writable || !usage || map.ariaBusy==="true";
    for(const parent of [map,$("empty")])
      if(parent.ariaDisabled!==String(blocked))parent.ariaDisabled=String(blocked);
    for(const id of ["new","import","select","export","unused","categories"])$(id).disabled=blocked;
    if(blocked && !groups.hidden)showGroups(false);
    $("unused").hidden=!usage?.transaction;
    $("download").disabled=blocked || !picked.size;
    $("delete").disabled=blocked || !picked.size || !group.every(deletable);
    $("update").disabled=blocked || !group.some(upgrade);
    $("remove").disabled=!canWrite || map.ariaBusy==="true";
    $("add").disabled=!selected || !canAdd(selected) || map.ariaBusy==="true";
  }
  function select(entry) {
    selected=entry;
    if (!entry) {details.close();return;}
    $("name").textContent=entry.name;
    $("description").textContent=[
      kindNames[entry.kind],module(entry)?categoryName(category(entry)):"",
      upgrade(entry)?"Update available":"",
      entry.kind==="ir" ? "Slot "+entry.id : entry.version ? "Version "+entry.version : "",
      entry.kind==="bank" ? entry.count+"/40 presets · "+kb(entry.allocated)+(entry.active ? " · Active" : "") :
        entry.kind==="cache" ? "4 KiB NOR · The 3.75 KiB payload is available for presets and effects. The pedal reclaims it automatically." :
        entry.kind==="free" ? kb(entry.allocated) : kb(entry.allocated)+" allocated · "+kb(entry.size)+" file",

      ["","Damaged","Incompatible"][entry.status],
    ].filter(Boolean).join(" · ");
    const isModule=module(entry);
    $("add").hidden=!isModule || !!entry.status;
    $("remove").hidden=!deletable(entry) || entry.kind==="bank";
    const opts=$("options");
    opts.replaceChildren();
    if(portable(entry))button(opts,"Download",()=>run("download",[entry]));
    if(module(entry) && cache.index && cache.revision===usage.revision)
      $("description").textContent+=" · "+(cache.index.get("llfx/"+entry.id)?.length||0)+" presets";
    if(entry.kind==="bank") {
      const manage=action=>{details.close();bank(action,entry.id,message);};
      if(!entry.active)button(opts,"Activate",()=>manage("activate"));
      if(entry.id!==1)button(opts,"Rename",()=>manage("rename"));
      button(opts,"Export with effects",()=>run("with",[entry]));
      if(entry.id!==1)button(opts,"Delete",()=>run("delete",[entry]));
    }
    if(isModule && usage.transaction)button(opts,"Used by",()=>run("used",[entry]));
    if(upgrade(entry))button(opts,"Update",()=>run("update",[entry]));
    $("library").hidden=!portable(entry);
    $("remove").textContent=entry.kind==="ir" ? "Delete IR" : "Uninstall";
    $("library").textContent=entry.kind==="bank" ? "Open Presets" : entry.kind==="ir" ? "Replace in Library" : "Open Library";
    controls();
  }
  function layout() {
    width=Math.floor(map.getBoundingClientRect().width);
    const tiles=entries.filter(e=>e.allocated && !e.tile.hidden);
    if(!tiles.length)map.style.height="0";
    if (width<=4 || !tiles.length) return;
    const minWidth=Math.min(112,width), minHeight=72;
    const height=Math.max(320,Math.ceil(tiles.length/Math.floor(width/minWidth))*minHeight);
    map.style.height=height+"px";
    place(tiles,0,0,width,height,minWidth,minHeight);
    const labels=tiles.filter(e=>e.kind!=="llfx").map(({tile})=>tile.firstElementChild);
    let names=tiles.filter(e=>e.kind==="llfx").map(({tile})=>tile.firstElementChild);
    for (const label of labels) label.classList.remove("compact");
    for (const name of names) name.style.fontSize="";
    const clipped=labels.filter(label=>label.scrollHeight>label.clientHeight);
    for (const size of [1.05,.9,.75,.625,.5]) {
      names=names.filter(name=>name.scrollWidth>name.clientWidth || name.scrollHeight>name.clientHeight);
      if (!names.length) break;
      for (const name of names) name.style.fontSize=size+"rem";
    }
    for (const label of clipped) label.classList.add("compact");
  }
  function paint(snapshot) {
    usage=snapshot;
    selection();
    const focused=entries.find(e=>e.tile===document.activeElement);
    const previous=selected && key(selected);
    entries=snapshot?.entries.slice() ?? [];
    // The map uses payload bytes. The headline includes the reclaimable
    // page, just like the library allocator. The tile shows physical NOR.
    let available=snapshot?.free-snapshot?.reserve;
    if (snapshot?.dmaCache && available>=sectorBytes) {
      entries.push({kind:"cache",name:"DMA CACHE",allocated:sectorBytes});
      available-=sectorBytes;
    }
    if (available>0) entries.push({kind:"free",name:"Free space",allocated:available});
    entries.sort((a,b)=>b.allocated-a.allocated || a.name.localeCompare(b.name));
    for (const e of entries) {
      const button=document.createElement("button");
      const name=document.createElement("span");
      const size=document.createElement("small");
      button.type="button";
      if (e.allocated) button.className="memory-tile";
      button.dataset.kind=e.kind;
      if (module(e)) e.category=categoryName(category(e));
      if (e.kind==="llfx") button.style.setProperty("--memory-color",categoryColor(e.category));
      const info=e.kind==="cache" ? "4 KiB NOR · Reclaimable" : e.kind==="bank" ? e.count+"/40 · "+kb(e.allocated) : kb(e.allocated);
      button.title=e.name+" · "+info;
      button.setAttribute("aria-label",kindNames[e.kind]+" · "+button.title);
      button.setAttribute("aria-haspopup","dialog");
      button.onclick=event=>{
        if(!canWrite || map.ariaBusy==="true")return;
        if(e.kind==="free")return addMenu();
        if(portable(e) && (selecting || event.ctrlKey || event.metaKey || event.shiftKey)) {
          if(event.shiftKey && anchor) {
            const a=entries.indexOf(anchor),b=entries.indexOf(e);
            for(const x of entries.slice(Math.min(a,b),Math.max(a,b)+1))if(portable(x) && !x.tile.hidden)picked.add(key(x));
          } else if(picked.has(key(e)))picked.delete(key(e));else picked.add(key(e));
          anchor=e;selection(true);return;
        }
        select(e);details.showModal();
      };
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
    groupItems();
    select(entries.find(e=>key(e)===previous));
    if (focused) (entries.find(e=>key(e)===key(focused)) || entries[0])?.tile.focus();
    layout();
    if (entries.length && !observer) {
      observer=new ResizeObserver(([entry])=>{
        // Hiding the tab reports zero. Keep the last visible geometry for reuse.
        if (entry.contentRect.width && width!==Math.floor(entry.contentRect.width)) layout();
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
  $("remove").onclick=()=>{if(selected)run("delete",[selected]);};
  $("add").onclick=()=>{const entry=selected;details.close();if (entry) add(entry);};
  $("library").onclick=()=>{const entry=selected;details.close();if (entry) library(entry);};
  function update(current) {
    if (device===current) return;
    device=current;
    cache.index=null;cache.bank=null;
    menu.close();message("");
    attempt=null;
    map.ariaBusy=null;
    totals();
    paint();
    report(device ? "Reading memory…" : "Connect a pedal to view Memory.");
  }
  async function sync(link,current,s,interrupted,banks,opening=false) {
    if(device!==current)return;
    if(!visible()) {
      if(attempt && (attempt.revision!==s.library || attempt.banks!==banks || attempt.free!==s.free || attempt.dmaCache!==s.dmaCache))attempt=null;
      return;
    }
    const sameDirectory=attempt?.revision===s.library && attempt.free===s.free;
    if (sameDirectory && attempt.banks===banks && attempt.dmaCache===s.dmaCache) return;
    const request=attempt={revision:s.library,free:s.free,banks,dmaCache:s.dmaCache};
    const valid=()=>device===current && attempt===request && visible();
    map.ariaBusy="true";
    controls();
    report("Reading memory…");
    try {
      // Bank labels and the reclaimable DMA tile can change on their own.
      const snapshot=sameDirectory && usage ? {...usage} : await readUsage(link,valid);
      if (!valid()) {if(attempt===request)attempt=null;return;}
      if (snapshot.revision!==s.library || (banks && snapshot.free!==s.free)) {
        // An event may still be in transit. Discard a stale bank list and
        // ask the editor to refresh the authoritative state before painting.
        if (opening) {attempt=null;return;}
        if (banks) throw Error("Memory changed during refresh.");
      }
      splitBanks(snapshot,banks);
      snapshot.dmaCache=s.dmaCache;
      snapshot.rows=banks;
      if(cache.bank!==s.bank || cache.revision!==s.library)cache.index=null;
      request.revision=snapshot.revision;
      request.free=snapshot.free;
      totals(snapshot);
      paint(snapshot);
      report();
    } catch (error) {
      if (!valid()) {if(attempt===request)attempt=null;return;}
      if (error===interrupted) {attempt=null;return;}
      paint();
      totals({free:s.free,reserve:current.firmwareInfo?.layout==="LIB6" ? 0 : Math.min(reserveSectors*sectorBytes,s.free)});
      report(error.message,true);
    } finally {
      map.ariaBusy=null;
      controls();
    }
  }
  return {update,open:()=>{
    if(!attempt)return invalidate();
    // Keep an in-flight read or its Retry prompt across quick tab changes.
    if(!usage)return;
    // A background cache write changes ED_STATE without changing the library.
    refresh();
  },sync,controls,run,
    close:()=>{details.close();menu.close();showGroups(false);}};

}
