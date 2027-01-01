// SPDX-License-Identifier: GPL-3.0-only
import {inspect,readObject,makePack,localItems,plan,key,portable,unique} from "./sound-pack.js";
import {makeLLB,readBanks,exportPositions,importPositions,selectBank,renameBank,deleteBank,dependencies,irSlots,validName} from "./preset-banks.js";
import {removeEffect,removeImpulse,restoreImpulse,transferMicroBank,validateResource,liveState,withMaintenanceMute} from "./llfx.js?v=editor-081";
import {downloadModule} from "./module-library.js?v=ui-081";
import {readUsage} from "./memory.js?v=lib6-1";

const enc=new TextEncoder();
const kb=n=>(n/1024).toFixed(2)+" KiB";
const same=(a,b)=>a.length===b.length && a.every((v,i)=>v===b[i]);
const title=p=>String.fromCharCode(...Array.from({length:16},(_,i)=>p[53+i*24])).split("\0")[0]||"Untitled";
const banksOnly=entries=>entries.filter(e=>e.kind==="bank");
const refs=bank=>[...bank.ids.map(id=>"llfx/"+id),...bank.irSlots.map(id=>"ir/"+id)];
const ensure=(ok,message="Memory changed. Review the current contents and retry.")=>{if(!ok)throw Error(message);};
const safe=s=>s.replace(/[^\w -]/g,"_").slice(0,60)||"COMPUTE";
const available=entries=>new Map(entries.map(e=>[key(e),e]));
const missing=(items,inventory)=>[...new Set(banksOnly(items).flatMap(refs))].filter(k=>!inventory.has(k) || inventory.get(k).status);
const warning=list=>list.length?"Missing dependencies · "+list.join(", ")+". Sound may differ.":"";
const nextName=(name,used)=>{
  for(let n=2;;++n) {
    const suffix=" "+n, label=name.slice(0,31-suffix.length)+suffix;
    if(!used.has(label.toUpperCase()))return label;
  }
};

export async function execute(link,action,selection,ctx) {
  const {device,report,ask,save,update,send,cache,valid}=ctx;
  const {checkpoint=()=>{}}=ctx;
  const muted=(needed,action)=>withMaintenanceMute(link,needed && device.maintenanceMute,
    lease=>action(()=>{checkpoint();lease();}));
  const wireless=device.transport==="Bluetooth";
  const usb=()=>ensure(!wireless,"Connect via USB to read installed files or write Micro Presets.");
  const state=()=>liveState(link,null,device.demo || ["1.5","1.6"].includes(device.firmwareInfo?.abi));
  const verify=async()=>{
    checkpoint();ensure(valid());
    const current=await state();
    ensure(current.library===usage.revision && current.free===usage.free && current.bank===initial.bank);
  };
  const initial=await state();
  const usage=ctx.usage??await readUsage(link);
  ensure(usage.revision===initial.library && usage.free===initial.free);
  const rows=usage.transaction?(usage.rows?.[0].rev===initial.rev?usage.rows:await readBanks(link)):[];
  ensure(!rows.length || rows[0].rev===initial.rev);
  const directory=available(usage.entries.filter(portable));
  if(action!=="import")for(const e of selection)if(e.kind!=="bank") {
    ensure(directory.get(key(e))?.generation===e.generation);
  }
  const banks=rows.filter(b=>b.uid);
  const find=e=>banks.find(b=>b.uid===e.id);
  const cached=cache.bank===initial.bank && cache.revision===usage.revision;
  if(!cached)Object.assign(cache,{bank:initial.bank,revision:usage.revision,index:null});
  const readBank=async (row,check=checkpoint)=>{
    ensure(row);
    report("Reading "+row.name+"…");
    return exportPositions(link,row,check);
  };
  async function index() {
    ensure(banks.length,"All-bank analysis requires LIB6.");
    if(cache.index)return cache.index;
    checkpoint();
    const result=await muted(banks.some(row=>row.count),async check=>{
      const map=new Map();
      for(const row of banks) {
        const positions=await readBank(row,check);
        positions.forEach((p,i)=>{
          if(!p)return;
          const label=row.name+" · "+String(i).padStart(2,"0")+" — "+title(p);
          for(const k of refs({ids:dependencies([p]),irSlots:irSlots([p])})) {
            if(!map.has(k))map.set(k,[]);
            map.get(k).push(label);
          }
        });
      }
      return map;
    });
    await verify();
    return cache.index=result;
  }
  async function affected(items) {
    const library=items.filter(e=>["llfx","nam","ir"].includes(e.kind));
    if(!library.length)return [];
    const map=await index();
    return [...new Set(library.flatMap(e=>map.get(key(e))??[]))];
  }
  if(action==="unused") {
    const map=await index();
    ctx.filter(map);
    return "Showing effects absent from saved presets.";
  }
  if(action==="used") {
    const list=await affected(selection);
    await ask(selection[0].name,list.length?list.join("\n"):"No saved presets use this effect.","Close");
    return;
  }
  if(action==="delete") {
    // A cached tile may predate a pedal-side bank switch. Never authorize
    // discarding a different working preset based on its old active flag.
    for(const entry of banksOnly(selection)) {
      const row=find(entry);
      ensure(row?.index && row.count===entry.count && row.name===entry.name &&
        (row.index===row.active)===entry.active);
    }
    const list=banks.length?await affected(selection):[];
    const switching=selection.some(e=>e.active);
    const message=["Delete "+selection.map(e=>e.name).join(", ")+"?",banks.length?"":"Usage unknown. Check your presets before deleting.",
      switching?"Switch to DEFAULT first. Unsaved changes will be discarded.":"",
      list.length?"Saved presets will keep their references.":""].filter(Boolean).join("\n");
    if(!await ask("Delete from Memory",message,"Delete",list))return;
    await verify();
    await muted(true,async check=>{
      check();
      if(switching)await selectBank(link,rows[0]);
      for(const e of selection) {
        check();
        ensure(valid());
        report("Deleting "+e.name+"…");
        if(e.kind==="bank") {
          const next=await readBanks(link);
          const row=next.find(b=>b.uid===e.id);
          ensure(row?.index && row.index!==row.active && row.count===e.count && row.name===e.name);
          check();
          await deleteBank(link,row);
        } else if(e.kind==="ir")await removeImpulse(link,e);
        else if(["llfx","nam"].includes(e.kind))await removeEffect(link,e);
      }
    });
    return "Deleted "+selection.length+" items.";
  }
  if(["download","pack","with"].includes(action)) {
    const items=[],needed=new Set();
    const selectedBanks=banksOnly(selection);
    checkpoint();
    const absent=[];
    await muted(selectedBanks.some(entry=>find(entry)?.count),async check=>{
      for(const entry of selectedBanks) {
        const positions=await readBank(find(entry),check);
        const bank=await inspect("bank",enc.encode(JSON.stringify(await makeLLB(entry.name,positions))));
        items.push(bank);
        if(action==="with")for(const k of refs(bank))needed.add(k);
      }
      for(const e of selection)if(portable(e) && e.kind!=="bank")needed.add(key(e));
      for(const k of needed) {
        const e=directory.get(k);
        if(!e || e.status===1) {absent.push(k);continue;}
        if(e.status===2)absent.push(k+" (incompatible)");
        usb();
        check();
        report("Reading "+e.name+"…");
        items.push(await readObject(link,e,(at,total)=>{check();report("Reading "+e.name+" · "+Math.floor(100*at/total)+"%");}));
      }
    });
    await verify();
    ensure(items.length,"No readable objects.");
    const incomplete=warning(absent);
    if(incomplete && !await ask("Incomplete export",incomplete,"Export anyway"))return;
    const name=selection.length===1?safe(selection[0].name):"COMPUTE Memory";
    if(action==="download" && selection.length===1) {
      const e=items[0];
      save(e.bytes,name+"."+({bank:"llb",llfx:"llfx",ir:"llir",micro:"mpu"})[e.kind]);
    } else save(await makePack(items,missing(items,available(items))),name+".compute-pack");
    return incomplete||"Exported "+items.length+" items.";
  }

  ensure(usage.transaction && rows[0].wide,"Pack installation requires LIB6 with LLP6.");
  report("Checking files…");
  const items=[];
  if(action==="update") {
    for(const row of selection.map(update).filter(Boolean))items.push(await inspect("llfx",await downloadModule(row)));
  } else if(selection.some(f=>/\.namb?$/i.test(f.name))) {
    const {localModule}=await import("./nam.js?v=nam-import-1");
    items.push(await inspect("llfx",await localModule(selection)));
  } else items.push(...await localItems(selection));
  unique(items);
  const todo=[],conflicts=[],names=new Set(banks.map(b=>b.name.toUpperCase()));
  let skipped=0;
  for(const item of items) {
    if(item.kind==="bank") {
      const current=banks.find(b=>b.name.toUpperCase()===item.name.toUpperCase());
      if(current) {
        const existing=await readBank(current);
        if(existing.every((p,i)=>!p?!item.positions[i]:item.positions[i] && same(p,item.positions[i]))) {
          skipped++;continue;
        }
      }
      if(names.has(item.name.toUpperCase())) {
        const proposed=nextName(item.name,names);
        const choice=await ctx.bankName(item.name,proposed,!!current?.index && current.index!==current.active);
        if(!choice)return;
        if(choice.replace)item.replace=current;
        item.name=choice.replace?proposed:choice.name.trim();
        ensure(validName(item.name) && !names.has(item.name.toUpperCase()),"Choose a unique bank name (1–31 ASCII characters).");
      }
      names.add(item.name.toUpperCase());
    } else {
      if(item.kind==="micro")usb();
      const old=directory.get(key(item));
      if(old) {
        if(!wireless && old.status!==1) {
          report("Comparing "+item.name+"…");
          if(same((await readObject(link,old)).bytes,item.bytes)) {skipped++;continue;}
        }
        conflicts.push({...old,incoming:item});
      }
    }
    todo.push(item);
  }
  if(!todo.length)return skipped+" already installed.";
  const replacements=new Set(conflicts.map(e=>e.incoming));
  const usageIndex=conflicts.some(e=>e.kind!=="micro") ? await index() : null;
  // Preview and commit use the same selection and copy-on-write space check.
  function review(keep) {
    const kept=new Set(keep.map(e=>e.incoming));
    const selected=todo.filter(e=>!kept.has(e));
    const {required,available:free,order}=plan(usage,rows,selected);
    const space=kb(required)+" required · "+kb(free)+" available";
    ensure(required<=free,space+". Free another "+kb(required-free)+".");
    const dependenciesMissing=missing(items,available([...directory.values(),...selected]));
    const records=banksOnly(selected);
    const presets=records.reduce((n,b)=>n+b.positions.filter(Boolean).length,0);
    const description=[presets+" presets · "+records.length+" banks · "+selected.filter(e=>e.kind==="llfx").length+" effects",
      (skipped+kept.size)+" already installed or kept · "+order.length+" to write",space,warning(dependenciesMissing),
      selected.filter(e=>!replacements.has(e)).map(e=>e.replace?e.replace.name+" (replace)":e.name).join(", ")].filter(Boolean).join("\n");
    const list=[...new Set(selected.filter(e=>replacements.has(e)).flatMap(e=>usageIndex?.get(key(e))??[]))];
    return {order,description,list};
  }
  let keep=[];
  if(conflicts.length) {
    keep=await ctx.conflicts(conflicts,wireless,review);
    if(!keep)return;
  }
  const {order,description}=review(keep);
  if(!order.length)return "Kept installed versions.";
  if(!conflicts.length && !await ask("Install in Memory",description,"Install"))return;
  await verify();
  if(!device.demo && !wireless)for(const e of order) {
    report("Validating "+e.name+"…");
    if(e.kind==="micro")await transferMicroBank(link,e.bytes,true);
    else if(e.kind!=="bank") {
      const snapshots=[];
      if(e.kind==="llfx")for(const bank of banksOnly(items))for(const p of bank.positions)if(p) {
        const view=new DataView(p.buffer,p.byteOffset,p.byteLength);
        for(let off=32;off<416;off+=24)if(view.getUint32(off,true)===e.id)snapshots.push(p.subarray(off,off+24));
      }
      await validateResource(link,e.bytes,e.kind==="ir",snapshots);
    }
  }
  await verify();
  let completed=0,pending=false;
  try {
    for(const e of order) {
      ensure(valid());
      const prefix=(completed+1)+" / "+order.length+" · "+e.name;
      report(prefix);
      if(e.kind==="bank") {
        let fresh=await readBanks(link);
        const slot=fresh.find(b=>!b.uid);
        ensure(slot);
        await importPositions(link,slot,e.name,e.positions);
        if(e.replace) {
          fresh=await readBanks(link);
          const old=fresh[e.replace.index],added=fresh[slot.index];
          ensure(added.name===e.name && added.uid && old.uid===e.replace.uid && old.name===e.replace.name && old.index!==old.active);
          const check=await readBank(added);
          ensure(check.every((p,i)=>!p?!e.positions[i]:e.positions[i] && same(p,e.positions[i])));
          await deleteBank(link,old);
          const next=(await readBanks(link))[slot.index];
          ensure(next.uid===added.uid);
          await renameBank(link,next,old.name);
        }
      } else if(e.kind==="ir")await restoreImpulse(link,e.bytes);
      else if(e.kind==="micro")await transferMicroBank(link,e.bytes);
      else {
        const result=await send(link,e.bytes,1,false,true,{acceptPending:true,batch:true},m=>report(prefix+" · "+m));
        pending||=!!result?.pending;
      }
      completed++;
    }
  } catch(error) {
    if ([24,25].includes(error.pedalStatus)) completed++;
    throw Error(completed+" / "+order.length+" confirmed. "+error.message+" Reconnect and reimport to compare committed items.");
  }
  return "Installed "+completed+" items."+(pending?" Reload the preset to apply.":"");
}
