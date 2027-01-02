// SPDX-License-Identifier: GPL-3.0-only
import {storageRequest,le32,importBankRows,installedEffects,presetColorsSupported} from "./llfx.js?v=lib6-1";
import {presetColorFlag} from "./preset-colors.js";
import {crc32} from "./stock-assets.js?v=native-5";
import {sha256hex} from "./pxpkg.js";
import {checkPreset,expandPreset} from "./lib6.js";
import {sectorBytes} from "./lib5-space.js";
const enc=new TextEncoder(),dec=new TextDecoder();
export const validName=s=>typeof s==="string" && /^[ -~]{1,31}$/.test(s) && s===s.trim();
const get=(p,i)=>new DataView(p.buffer,p.byteOffset,p.byteLength).getUint32(i,true);
const hash=x=>sha256hex(enc.encode(JSON.stringify(x)));
export const dependencies=positions=>{
  const ids=new Set();
  for(const p of positions) if(p) for(let j=0;j<16;++j) {
    const id=get(p,32+24*j);
    if(id) ids.add(id);
  }
  return [...ids].sort((a,b)=>a-b);
};
// The CAB IR module's first control stores the slot in byte zero of its
// LLP packed snapshot. Keep unknown third-party layouts opaque.
export function irSlots(positions) {
  const slots=new Set();
  for(const p of positions) if(p) for(let j=0;j<16;++j) {
    const off=32+24*j;
    if(get(p,off)===0x43414231 && p[off+20] && [0,80].includes(p[off+22]))
      slots.add(p[off+4]);
  }
  return [...slots].sort((a,b)=>a-b);
}
export async function makeLLB(name,positions) {
  if(!validName(name) || positions.length!==40) throw Error("Invalid bank.");
  const wide=positions.some(p=>p?.length===1248);
  const colorHigh=[];
  const records=positions.map((p,i)=>{
    if(!p) return null;
    const bytes=wide ? expandPreset(p) : checkPreset(p);
    if(!(bytes[432]&presetColorFlag)) return btoa(String.fromCharCode(...bytes));
    colorHigh.push(i);
    const fallback=bytes.slice();
    fallback[432]&=~presetColorFlag;
    return btoa(String.fromCharCode(...fallback));
  });
  const bank={format:"LLB",version:wide?2:1,record:wide?"LLP6-1248":"LLP5-736",name,
    positions:records,
    dependencies:dependencies(positions),irSlots:irSlots(positions)};
  if(colorHigh.length) bank.colorHigh=colorHigh;
  return {bank,sha256:await hash(bank)};
}
export async function parseLLB({bank,sha256}) {
  if(bank?.format!=="LLB" || !((bank.version===1 && bank.record==="LLP5-736") || (bank.version===2 && bank.record==="LLP6-1248")) ||
    !validName(bank.name) || !Array.isArray(bank.positions) || bank.positions.length!==40 ||
    await hash(bank)!==sha256) throw Error("Unsupported or damaged .llb file.");
  const positions=bank.positions.map(s=>{
    if(s===null) return null;
    if(typeof s!=="string" || s.length!==(bank.version===2?1664:984)) throw Error("Invalid bank record length.");
    const row=Uint8Array.from(atob(s),x=>x.charCodeAt(0));
    if(row.length!==(bank.version===2?1248:736)) throw Error("Truncated bank record.");
    return checkPreset(row);
  });
  if(bank.colorHigh!==undefined) {
    if(!Array.isArray(bank.colorHigh) || new Set(bank.colorHigh).size!==bank.colorHigh.length ||
       bank.colorHigh.some(i=>!Number.isInteger(i) || i<0 || i>=40 || !positions[i]))
      throw Error("Invalid bank colors.");
    for(const i of bank.colorHigh) positions[i][432]|=presetColorFlag;
  }
  const ids=dependencies(positions);
  if(JSON.stringify(ids)!==JSON.stringify(bank.dependencies)) throw Error("Invalid dependency list.");
  const slots=irSlots(positions);
  if(bank.irSlots!==undefined && JSON.stringify(bank.irSlots)!==JSON.stringify(slots))
    throw Error("Invalid IR slot list.");
  return {name:bank.name,positions,ids,irSlots:slots};
}
export async function readBanks(link) {
  const list=[];
  for(let b=0;b<8;++b) {
    const p=await storageRequest(link,67,0,[0,b],1);
    const wide=!!(p[13]&128),start=wide?15:14;
    if(p.length<start || p.length>start+31 || p[8]>7 || p[9]>40 || p[10]>(wide?14:8) || p[11]>147)
      throw Error("Invalid PRESET BANK response.");
    const rev=get(p,0),uid=get(p,4);
    if(b && rev!==list[0].rev) throw Error("Bank list changed. Refresh and retry.");
    list.push({index:b,rev,uid,wide,selected:wide?p[14]:undefined,name:dec.decode(p.slice(start)),active:p[8],count:p[9],
      pages:p[10],free:p[11],dirty:p[12],policy:p[13]&127});
  }
  if(list[0].uid!==1 || !list[list[0].active].uid) throw Error("Missing DEFAULT or active bank.");
  return list;
}
const command=(action,row)=>[action,row.index,...le32(row.rev),...le32(row.uid)];
const change=(link,action,row,extra=[])=>storageRequest(link,67,0,[...command(action,row),...extra],1);
export const renameBank=(link,row,name)=>change(link,2,row,enc.encode(name));
export const deleteBank=(link,row)=>change(link,3,row);
export const restoreCursor=(link,row,slot)=>change(link,8,row,[slot]);
export const selectBank=(link,row)=>change(link,4,row,[1]);
export async function exportPositions(link,row,checkpoint=()=>{}) {
  const positions=Array(40).fill(null);
  const colorFlag=row.count && await presetColorsSupported(link) ? 128 : 0;
  for(let i=0;i<row.count;++i) {
    const bytes=new Uint8Array(row.wide?1249:737);
    for(let off=0;off<bytes.length;off+=128) {
      checkpoint();
      const part=await change(link,6,row,[i,off&255,(off>>8)|colorFlag]);
      if(part.length!==Math.min(128,bytes.length-off)) throw Error("Incomplete bank read.");
      bytes.set(part,off);
    }
    if(bytes[0]>=40 || positions[bytes[0]]) throw Error("Duplicate preset.");
    positions[bytes[0]]=checkPreset(bytes.slice(1));
  }
  return positions;
}
export async function importPositions(link,row,name,positions) {
  if(!row.wide && positions.some(p=>p?.length===1248)) throw Error("LLP6 requires COMPUTE 0.9.0.");
  if (!link.demo && positions.some(p=>p && (p[429]>25 || (p[430]&7)>4 || (p[431]&7)>4))) {
    const {smartGateSupported}=await import("./llfx.js?v=lib6-1");
    if (!await smartGateSupported?.(link)) throw Error("Bank requires extended Smart Gate support.");
  }
  const stride=row.wide?1248:736;
  const bytes=new Uint8Array(positions.filter(Boolean).length*(stride+1));
  let at=0;
  const fallback=positions.some(p=>p?.[432]&presetColorFlag) && !await presetColorsSupported(link);
  positions.forEach((p,i)=>{
    if(!p) return;
    bytes[at++]=i;
    bytes.set(row.wide ? expandPreset(p) : checkPreset(p),at);
    if(fallback) bytes[at+432]&=~presetColorFlag;
    at+=stride;
  });
  if (!row.wide && !link.demo && positions.some(p=>p && (p[424]&12))) {
    const {readFirmwareInfo}=await import("./firmware-info.js?v=editor-081");
    if ((await readFirmwareInfo(link))?.abi!=="1.5") throw Error("This bank contains Split/Merge controls requiring COMPUTE 0.8.8.");
  }
  if(!validName(name) || positions.length!==40 || row.uid) throw Error("Invalid new bank.");
  if(Math.ceil(at/((stride+1)*(row.wide?3:5)))>row.free) throw Error("Not enough free memory for this bank.");
  if(!bytes.length) return change(link,1,row,enc.encode(name));
  return importBankRows(link,bytes,[...command(7,row),...le32(crc32(bytes)),...enc.encode(name)]);
}
export function bankControls($,transact,modules,catalog=()=>[],maintenanceMute=()=>false,dialogs) {
  const panel=$("banks");
  if(!panel) return ()=>{};
  const select=$("bank-list");
  let banks=[],current,key=null;
  const ask=dialogs?.confirm ?? (message=>window.confirm(message));
  function nameFor(value,except,action) {
    const available=name=>!banks.some(b=>b!==except && b.name.toUpperCase()===name.toUpperCase());
    if (dialogs) return dialogs.name(action==="Create"?"New bank":action+" bank",action,value,31,text=>{
      if (!validName(text.trim())) return "Use 1–31 printable ASCII characters.";
      if (!available(text.trim())) return "A bank with this name already exists.";
    }).then(name=>name?.trim());
    for(;;) {
      const name=prompt("Bank name · up to 31 printable ASCII characters",value);
      if(name===null) return;
      value=name.trim();
      if(validName(value) && available(value)) return value;
      alert("Choose a different name using printable ASCII characters.");
    }
  }
  const dirty=b=>!b.dirty || !b.policy || ask("Discard unsaved changes and switch banks?","Switch bank","Discard and switch");
  select.onchange=async()=>{
    const row=banks[Number(select.value)];
    select.value=current.index;
    if(row===current || !await dirty(current)) return;
    transact(link=>selectBank(link,row));
  };
  $("bank-new").onclick=async()=>{
    const name=await nameFor("New bank",null,"Create");
    if(name) transact(link=>change(link,1,banks.find(b=>!b.uid),enc.encode(name)));
  };
  $("bank-rename").onclick=async()=>{
    const name=await nameFor(current.name,current,"Rename");
    if(name && name!==current.name) transact(link=>renameBank(link,current,name));
  };
  $("bank-delete").onclick=async()=>{
    const old=current;
    if(!await ask("Delete "+old.name+" and "+old.count+" saved presets? This cannot be undone.","Delete bank","Delete") || !await dirty(old)) return;
    transact(async link=>{
      await selectBank(link,banks[0]);
      const next=await readBanks(link);
      if(next[0].active!==0 || next[old.index].uid!==old.uid || next[old.index].count!==old.count ||
          next[old.index].name!==old.name) throw Error("Bank changed. Deletion cancelled.");
      await deleteBank(link,next[old.index]);
    });
  };
  $("bank-export").onclick=()=>transact(async link=>{
    const row=current;
    const read=checkpoint=>exportPositions(link,row,checkpoint);
    let positions;
    if(row.count && maintenanceMute()) {
      const {withMaintenanceMute}=await import("./llfx.js?v=lib6-1");
      positions=await withMaintenanceMute(link,true,read);
    } else positions=await read();
    const doc=await makeLLB(row.name,positions);
    const a=document.createElement("a");
    a.href=URL.createObjectURL(new Blob([JSON.stringify(doc)],{type:"application/json"}));
    a.download=row.name.replace(/[^\w -]/g,"_")+".llb";a.click();
    setTimeout(()=>URL.revokeObjectURL(a.href),30000);
    return "Exported "+row.count+" saved presets. Modules are not included.";
  });
  $("bank-import").onclick=()=>$("bank-file").click();
  $("bank-file").onchange=()=>{
    const file=$("bank-file").files[0];$("bank-file").value="";
    if(!file) return;
    transact(async link=>{
      if(file.size>73728) throw Error("The .llb file exceeds 72 KiB.");
      const bank=await parseLLB(JSON.parse(await file.text()));
      const available=(rows,id)=>rows.some(e=>e.id===id && !e.damaged && !e.incompatible);
      const missing=bank.ids.filter(id=>!available(modules(),id)).map(id=>{
        const entry=catalog().find(e=>e.id===id) || modules().find(e=>e.id===id);
        return (entry?.name||"LLFX")+" · 0x"+id.toString(16).padStart(8,"0");
      });
      const ir=bank.irSlots.length ? await installedEffects(link,true,12) : [];
      for(const slot of bank.irSlots) if(!available(ir,slot)) missing.push("CAB IR · slot "+slot);
      const message=missing.length ? "Missing resources\n"+missing.join("\n") : "";
      if(message && !await ask(message+"\nImport anyway? Their parameters will be kept.","Import bank","Import anyway")) return;
      const name=await nameFor(bank.name,null,"Import");
      if(name) {
        await importPositions(link,banks.find(b=>!b.uid),name,bank.positions);
        return "Imported "+name+". "+message;
      }
    });
  };
  const cached=(device,s)=>key && current && key.owner===device && key.bank===s.bank &&
    key.library===s.library && key.free===s.free ? banks : undefined;
  const sync=async (link,device,s,defer=false)=>{
    const enabled=!!device?.demo || device?.firmwareInfo?.layout==="LIB6";
    panel.hidden=!enabled;
    if(!enabled) {key=null;return;}
    if(defer) {
      key=current=null;
      banks=[];
      panel.inert=true;
      select.replaceChildren(new Option("Reading banks…",""));
      $("bank-space").textContent="";
      return;
    }
    // A normal parameter edit changes the sound revision but not the directory.
    if(cached(device,s)) {
      for(const row of banks) {row.rev=s.rev;row.dirty=s.dirty;}
      return banks;
    }
    const rows=await readBanks(link);
    if(rows[0].rev!==s.rev) throw Object.assign(Error("Bank changed."),{pedalStatus:5});
    panel.inert=false;
    banks=rows;current=rows[rows[0].active];key={bank:s.bank,library:s.library,owner:device,free:s.free};
    select.replaceChildren(...rows.filter(b=>b.uid).map(b=>new Option(b.name+" · "+b.count+"/40 · "+b.pages*sectorBytes/1024+" KiB",b.index)));
    select.value=current.index;
    $("bank-space").textContent=(current.free*sectorBytes/1024).toFixed(2)+" KiB free";
    $("bank-delete").disabled=$("bank-rename").disabled=!current.index;
    $("bank-import").disabled=$("bank-new").disabled=rows.every(b=>b.uid);
    return banks;
  };
  sync.cached=cached;
  sync.action=(action,uid,report)=>{
    const row=banks.find(b=>b.uid===uid);
    if(!row)return;
    if(action==="rename") {
      const name=nameFor(row.name,row);
      if(name && name!==row.name)transact(link=>renameBank(link,row,name),report);
    } else if(action==="activate" && dirty(current))transact(link=>selectBank(link,row),report);
  };
  return sync;
}
