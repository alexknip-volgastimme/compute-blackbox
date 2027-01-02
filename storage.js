// SPDX-License-Identifier: GPL-3.0-only
import {midiPage,midiState,transferMicroBank, requireSnapshot32, validatePreset, effectCapabilities, storageRequest as request, resourceReader, installedEffects, presetBank, readPreset, writePreset,
  upload, validateResource, restoreImpulse, removeImpulse, removeEffect, le32, editorState, editorEdit, edit, workingPreset, writeWorkingPreset, presetNumber, presetColorsSupported} from "./llfx.js?v=editor-081";
import {downloadModule,checkModule} from "./module-library.js?v=ui-081";
import {crc16,sha256hex} from "./pxpkg.js";

import {readFirmwareInfo} from "./firmware-info.js?v=editor-081";
import {readUsage} from "./memory.js?v=editor-081";
import {readBanks,makeLLB,parseLLB,exportPositions,importPositions,restoreCursor,selectBank} from "./preset-banks.js";
import {planPacking} from "./packing.js";
import {pages6,expandPreset,presetFile,upgradeLLP,validMicroBank,olderPalettePreset} from "./lib6.js";
import {presetColorFlag} from "./preset-colors.js";
import {crc32} from "./stock-assets.js?v=native-5";
import {freePages,planPacked} from "./lib5-space.js";

const settingsPage=build=>midiPage(build.split(" ")[0]);
const encode=new TextEncoder(), decode=new TextDecoder();
const word=(bytes,offset)=>new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength).getUint32(offset,true);
const digest=value=>sha256hex(encode.encode(JSON.stringify(value)));
const userNam=e=>e.name.startsWith("NAM ") && ((e.id>>>28)===3 || (e.id>>>31)===1);
async function info(link) {
  let b;
  try { b=await request(link,43); }
  catch (error) {
    if ([1,5].includes(error.pedalStatus)) throw Error("Storage management requires firmware m8-storage-01 or later.");
    throw error;
  }
  if (b.length<11 || ![78,114,144].includes(b[8])) throw Error("Install firmware with COMPUTE storage management first.");
  const end=b.indexOf(0,9);
  if (end<0 || (b.length!==end+1 && b.length!==end+5)) throw Error("Invalid storage info");
  return {microGeneration:b.length===end+5 ? word(b,end+1) : 0,prefs:word(b,0),revision:word(b,4),capacity:b[8],build:decode.decode(b.slice(9,end))};
}
// UFS7/8 requires a provisioned directory. Ask the running app to
// mount the directory and preset banks before arming a fresh update.
export async function checkRefresh(link) {
  const d=await info(link);
  if (d.capacity!==144 || !d.revision) throw Error("LIB6 storage is unavailable. No update was started.");
}
async function directory(link) {
  const effects=await installedEffects(link);
  const irs=await installedEffects(link,true,12);
  return [...effects.map(e=>({...e,kind:"fx"})),...irs.map(e=>({...e,kind:"ir"}))];
}
async function resource(link,e) {
  const read=resourceReader(link,e);
  let file;
  for (let offset=0;!file || offset<file.length;offset+=128) {
    const b=await read(offset), size=b[0]+256*b[1];
    if (!file) file=new Uint8Array(size);
    if (!size || size!==file.length || b.length!==2+Math.min(128,size-offset)) throw Error("Incomplete resource: "+e.name);
    file.set(b.subarray(2),offset);
  }
  return file;
}
function base64(bytes) {
  let s="";
  for (const byte of bytes) s+=String.fromCharCode(byte);
  return btoa(s);
}
async function entry(kind,id,version,bytes) {
  return {kind,id,version,sha256:await sha256hex(bytes),data:base64(bytes)};
}
// Read-only export. Sending a preset back through the upload protocol
// reuses the live audio transfer buffer. Verify the device's LLP CRC here.
function checkExport(bytes) {
  const size=bytes.length;
  const magic=size===1260 ? 0x36504c4c : size===748 ? 0x35504c4c : size===712 ? 0x34504c4c : size===584 ? 0x33504c4c : 0;
  if (!magic || word(bytes,0)!==magic || word(bytes,4)!==size ||
      word(bytes,size-4)!==crc16(bytes.subarray(4,size-4))) throw Error("Damaged preset export.");
}
const taggedPrefs=word=>((word^0x43540000)>>>20)===0;
const latencyPrefs=word=>((word^0x43540000)>>>17)&7;
// Mirror prefs_valid() in firmware/core/m7_panel.h.
export function validPrefs(word) {
  return Number.isInteger(word) && word>=0 && word<=0xffffffff &&
    ([0xffffffff,0x46464f4c,0x4c495601,0x4c495600].includes(word) ||
     (taggedPrefs(word) && latencyPrefs(word)<5 && ((word>>>14)&7)<=4 &&
      ((word>>>8)&3)<3 && ((word>>>11)&3)<3 && ((word&255)>>2)<=51));
}
// Retired mono producers may be preserved in a backup. Device validation
// still runs before any restore writes or clears the library.
const archivedModule=bytes=>checkModule(bytes,...Array(25).fill(true),true);
export async function makeBackup(link,status) {
  const device=await info(link), bank=await presetBank(link), files=[];
  const entries=await directory(link);
  if(device.microGeneration) entries.push({name:"Micro Presets",id:1,version:1,kind:"micro",generation:device.microGeneration});
  for (const e of entries) {
    status("Reading "+e.name);
    let bytes;
    try { bytes=await resource(link,e); }
    catch (error) {
      const code=({2:"FX_ABI",6:"FX_MODE",9:"FX_DAMAGED",16:"FX_AUDIO_BUSY"})[error.pedalStatus];
      throw Error("STORAGE_READ "+e.name+" (ID "+e.id+", v"+e.version+") · "+
        (code ? code+" ("+error.pedalStatus+"). The running firmware refused export. Try Full Backup." : error.message));
    }
    if (e.kind==="fx") {
      const module=archivedModule(bytes);
      if (module.id!==e.id || module.version!==e.version) throw Error("Module directory changed: "+e.name);
    }
    const version=e.kind==="micro" && word(bytes,0)===0x3255504d ? 2 : e.version;
    files.push(await entry(e.kind,e.id,version,bytes));
  }
  const extendedColors=await presetColorsSupported(link);
  for (const slot of bank.occupied) {
    status("Reading preset "+presetNumber(slot-1));
    const bytes=await readPreset(link,slot,bank.generation,45,extendedColors);
    checkExport(bytes);
    files.push(await entry("preset",slot,bytes.length===1260 ? 6 : bytes.length===748 ? 5 : bytes.length===712 ? 4 : 3,bytes));
  }
  if ((await effectCapabilities(link)).workingPreset) {
    const meta=await request(link,54);
    if (meta.length) {
      if (meta.length!==6 || meta[0]>40 || meta[1]>1) throw Error("Invalid working preset");
      const bytes=await workingPreset(link,meta,extendedColors);
      checkExport(bytes);
      if (String(await request(link,54))!==String(meta)) throw Error("Working preset changed during backup. Retry.");
      files.push({...await entry("working",0,bytes.length===1260 ? 6 : bytes.length===748 ? 5 : 4,bytes),origin:meta[0],dirty:meta[1]});
    }
  }
  const end=await info(link), last=await presetBank(link);
  if (end.revision!==device.revision || end.prefs!==device.prefs || JSON.stringify(bank)!==JSON.stringify(last))
    throw Error("Pedal changed during backup. Retry.");
  const firmware=await readFirmwareInfo(link,undefined,true),layout=firmware?.layout;
  const content={format:layout==="LIB6" ? 3 : layout==="LIB5" ? 2 : 1,compute:device.build,llfx:firmware?.abi??"1.4",created:new Date().toISOString(),
    prefs:device.prefs,active:bank.active,scene:bank.scene,files};
  if (settingsPage(device.build)) {
    const settings=await midiState(link,(await editorState(link)).rev,settingsPage(device.build));
    content.midi=settings.global;
    if (settings.liveFsw!==undefined) content.liveFsw=settings.liveFsw;
    if (settings.recallScene!==undefined) content.recallScene=settings.recallScene;
  }
  if (content.format>=2) content.layout=layout;
  if (content.format===3) {
    const rows=await readBanks(link);
    content.activeBank=rows[0].active;
    if(firmware?.abi!=="1.6" && !files.some(f=>f.kind==="working") && (await editorState(link,true,true,true,true)).dirty)
      content.dirtyWithoutWork=true;
    content.banks=[];
    for(const row of rows.filter(r=>r.uid)) {
      status("Backing up "+row.name);
      const positions=await exportPositions(link,row);
      content.banks.push({index:row.index,selected:row.wide && row.index===content.activeBank && bank.active!==null ? bank.active-1 : row.wide && !positions[row.selected] ? 40 : row.selected,document:await makeLLB(row.name,positions)});
    }
    const after=await readBanks(link);
    if(after[0].rev!==rows[0].rev || (await info(link)).revision!==device.revision ||
       JSON.stringify(await presetBank(link))!==JSON.stringify(bank)) throw Error("Bank changed during backup.");
  }
  // STORAGE_INFO exposes the raw NOR word even when prefs_load() uses
  // defaults. Keep the original as metadata only. Never send it to the settings writer.
  if (!validPrefs(device.prefs)) {
    content.sourcePrefs=device.prefs;
    content.prefs=0xffffffff;
  }
  return new Blob([JSON.stringify({content,sha256:await digest(content)})],{type:"application/json"});
}
export async function parseBackup(file) {
  if (file.size>2*1024*1024) throw Error("Backup exceeds device capacity.");
  const {content:b,sha256}=JSON.parse(await file.text());
  if (!b || (b.format!==1 && !(b.format===2 && b.layout==="LIB5") && !(b.format===3 && b.layout==="LIB6")) || !["1.4","1.5","1.6"].includes(b.llfx) || !Array.isArray(b.files) || b.files.length>185 ||
      typeof b.compute!=="string" || !Number.isFinite(Date.parse(b.created)) || await digest(b)!==sha256)
    throw Error("Incompatible or damaged COMPUTE backup.");
  if (b.scene!==undefined && ![0,1,2,3].includes(b.scene)) throw Error("Invalid active scene.");
  if (b.recallScene!==undefined && ![0,1].includes(b.recallScene)) throw Error("Invalid Recall Scene setting");
  if (b.liveFsw!==undefined && ![0,1,2,3].includes(b.liveFsw)) throw Error("Invalid Live FSW setting");
  if (b.midi!==undefined && (!Array.isArray(b.midi) || ![8,10].includes(b.midi.length) ||
      b.midi.some((n,i)=>!Number.isInteger(n) || n<0 || n>(i ? 128 : 16) ||
        (i && n<128 && b.midi.indexOf(n,1)!==i)))) throw Error("Invalid MIDI settings");
  if (!validPrefs(b.prefs)) {
    if (!Number.isInteger(b.prefs) || b.prefs<0 || b.prefs>0xffffffff) throw Error("Invalid panel settings word.");
    b.sourcePrefs=b.prefs;
    b.prefs=0xffffffff;
  }
  if(b.format===3) {
    const names=new Set(),indices=new Set();
    if(!Array.isArray(b.banks) || !b.banks.length || b.banks.length>8) throw Error("Invalid bank list.");
    for(const row of b.banks) {
      const {name,positions}=await parseLLB(row.document);
      if(!Number.isInteger(row.index) || row.index<0 || row.index>=8 || names.has(name) ||
         indices.has(row.index) || (!row.index && name!=="DEFAULT")) throw Error("Invalid bank identity.");
      if(row.selected!==undefined && (!Number.isInteger(row.selected) || row.selected!==40 && !positions[row.selected]))
        throw Error("Invalid bank selection.");
      row.name=name;row.positions=positions;
      names.add(name);indices.add(row.index);
    }
    if(!indices.has(0) || !indices.has(b.activeBank)) throw Error("Missing DEFAULT or active bank.");
  }
  const keys=new Set();
  for (const f of b.files) {
    const key=f.kind+"/"+f.id;
    if (keys.has(key) || !Number.isInteger(f.id) || typeof f.data!=="string") throw Error("Invalid backup entry.");
    keys.add(key);
    f.bytes=Uint8Array.from(atob(f.data),c=>c.charCodeAt(0));
    if (await sha256hex(f.bytes)!==f.sha256) throw Error("Checksum mismatch: "+key);
    if (f.kind==="fx") {
      const m=archivedModule(f.bytes);
      if (m.id!==f.id || m.version!==f.version) throw Error("Module identity mismatch.");
    } else if (f.kind==="micro") {
      if (f.id!==1 || !validMicroBank(f.bytes,f.version)) throw Error("Invalid Micro Preset library");
    } else if (f.kind==="ir") {
      if (f.bytes.length<172 || word(f.bytes,0)!==0x3152494c || word(f.bytes,8)!==f.bytes.length || crc32(f.bytes.subarray(0,-4))!==word(f.bytes,f.bytes.length-4) || f.version!==1 || f.id<0 || f.id>=32 || f.id!==new DataView(f.bytes.buffer).getUint16(6,true)) throw Error("Invalid IR slot.");
    } else if (f.kind==="working") {
      if (f.id!==0 || !((f.version===6 && f.bytes.length===1260) || (f.version===4 && f.bytes.length===712) || (f.version===5 && f.bytes.length===748)) || !Number.isInteger(f.origin) ||
          f.origin<0 || f.origin>40 || ![0,1].includes(f.dirty)) throw Error("Invalid working preset.");
    } else if (f.kind!=="preset" || f.id<1 || f.id>40 || !((f.version===6 && f.bytes.length===1260) || (f.version===5 && f.bytes.length===748) || (f.version===3 && f.bytes.length===584) || (f.version===4 && f.bytes.length===712)))
      throw Error("Invalid preset record.");
  }
  const work=b.files.find(f=>f.kind==="working");
  if (work && work.origin<40 && !keys.has("preset/"+(work.origin+1))) throw Error("Missing working preset origin.");
  if (b.active!==null && (!Number.isInteger(b.active) || !keys.has("preset/"+b.active))) throw Error("Missing active preset.");
  return b;
}
const sectors=n=>Math.ceil(n/3840);
async function preflight(link,files,available,status,instances=new Map(),retained=null,six=false) {
  if (retained) {
    for (const f of files) {
      retained=planPacked(retained,available,f.bytes.length,undefined,six ? 0 : 1,144);
      if (!retained) throw Error(six ? "Not enough LIB6 storage." : "Not enough free sectors for a LIB5 transaction.");
    }
  } else if (files.reduce((n,f)=>n+sectors(f.bytes.length),0)>available) throw Error("Not enough pedal storage.");
  for (const f of files) {
    status("Checking "+(f.name || f.kind+" "+f.id));
    if (f.kind==="micro") {
      if (!(await effectCapabilities(link)).microPresets) throw Error("Firmware requires Micro Preset support.");
      await transferMicroBank(link,f.bytes,true);
      continue;
    }
    if (f.kind==="fx" && (f.bytes[4]&64)) await requireSnapshot32(link);
    await validateResource(link,f.bytes,f.kind==="ir",f.kind==="fx" ? instances.get(f.id) : undefined);
  }
}
function ordered(files,retained=[]) {
  const occupied=new Map();
  for(const row of retained) if(row.tail)
    occupied.set(row.tail,(occupied.get(row.tail)??0)+Math.ceil((row.size%3840)/16)*16);
  return planPacking(files.map(f=>f.bytes.length),[...occupied.values()]).map(i=>files[i]);
}
function resources(b) {
  const objects=b.files.filter(f=>!["working","preset"].includes(f.kind));
  return b.format===3 ? ordered(objects) : objects;
}
function singleBankBackup(b) {
  return ((b.format===1 && b.layout===undefined) || (b.format===2 && b.layout==="LIB5")) &&
    b.llfx!=="1.6" && b.banks===undefined && b.activeBank===undefined &&
    !b.files.some(f=>(f.kind==="preset" || f.kind==="working") && f.version>=6);
}
async function checkArchiveLayout(link,archive) {
  const firmware=await readFirmwareInfo(link,undefined,true),layout=firmware?.layout;
  if(archive.llfx==="1.6" && firmware?.abi!=="1.6") throw Error("LLP6 backups require COMPUTE 0.9.0.");
  if (archive.llfx==="1.5" && !["1.5","1.6"].includes(firmware?.abi))
    throw Error("Restore this backup on COMPUTE 0.8.8 or later. Older firmware cannot read all presets and modules.");
  if(layout==="LIB6" && firmware.abi==="1.6" && singleBankBackup(archive)) return true;
  if(layout==="LIB6" || archive.format===3) {
    if(layout!=="LIB6" || archive.format!==3 || archive.layout!=="LIB6")
      throw Error("This user backup requires firmware with the same LIB storage generation.");
    return true;
  }
  const packed=layout==="LIB5";
  if (packed!==(archive.format===2 && archive.layout==="LIB5"))
    throw Error("This user backup requires firmware with the same LIB storage generation.");
  return packed;
}
// Source records remain available for retry. Bank rows retain USB route
// extensions not present in the 0.8.9 portable LLP export.
export function planUpgrade(source,automatic=false) {
  if(!automatic && singleBankBackup(source)) {
    const positions=Array(40).fill(null);
    for(const f of source.files) if(f.kind==="preset")
      positions[f.id-1]=upgradeLLP(f.bytes).slice(8,-4);
    source={...source,format:3,layout:"LIB6",activeBank:0,
      banks:[{index:0,name:"DEFAULT",positions}]};
  }
  if(source.format!==3 || source.layout!=="LIB6") throw Error("Expected a complete LIB6 backup.");
  const banks=source.banks.map(b=>({...b,positions:b.positions.map(p=>p&&expandPreset(p))}));
  if(automatic && source.dirtyWithoutWork) throw Error("Save your edited preset before installing. This firmware does not export unsaved changes with Keep Last State off.");
  const active=banks.find(b=>b.index===source.activeBank);
  if(!active) throw Error("Missing active bank.");
  const files=source.files.map(f=>{
    if(f.kind==="fx") checkModule(f.bytes);
    if(!["preset","working"].includes(f.kind)) return f;
    let bytes=upgradeLLP(f.bytes);
    if(f.kind==="working" && f.version!==6 && !f.dirty && active.positions[f.origin]) {
      const row=bytes.slice(8,-4);
      row[432]|=active.positions[f.origin][432]&48;
      bytes=presetFile(row);
    }
    if(f.kind==="preset") {
      const row=active.positions[f.id-1];
      if(!row) throw Error("Missing active bank position.");
      const p=bytes.slice(8,-4);
      if(f.version!==6) p[432]|=row[432]&48;
      // The portable active preset includes a pending scene.
      active.positions[f.id-1]=p;
      bytes=presetFile(p);
    }
    return {...f,version:6,bytes};
  });
  if(active.positions.filter(Boolean).length!==files.filter(f=>f.kind==="preset").length)
    throw Error("Inconsistent active bank.");
  const pages=banks.reduce((n,b)=>n+Math.ceil(b.positions.filter(Boolean).length/3),0);
  // Mirror the actual copy-on-write allocator, including RF-sensitive
  // sector headers. Old and new tails coexist until directory commit.
  const occupied=new Set([0,1,149]),tails=new Map();
  let peak=0;
  function allocate(data,at,lo) {
    const rf=at+4<=data.length && word(data,at)===0x55aaaa55;
    for(let i=lo;i<150;i++) {
      const s=pages6[i];
      if(occupied.has(i) || rf && (s>=163 && s<190 || s===231 || s===232)) continue;
      occupied.add(i);
      return i;
    }
    throw Error("Not enough storage for safe placement of all pages. Keep the original backup.");
  }
  let simulated=[];
  for(const f of resources(source)) {
    const before=1024-freePages(simulated,1024);
    peak=Math.max(peak,before+sectors(f.bytes.length));
    simulated=planPacked(simulated,1024,f.bytes.length,undefined,0,144);
    if(!simulated) throw Error("Not enough storage directory slots.");
  }
  const required=Math.max(peak,pages+1024-freePages(simulated,1024));
  if(required>147) throw Error("Not enough storage. Restore requires "+required+" pages, "+(required-147)*3840+" additional usable bytes.");
  for(const {bytes} of resources(source)) {
    let lo=2,at=0;
    for(;at+3840<=bytes.length;at+=3840) lo=allocate(bytes,at,lo)+1;
    if(at===bytes.length) continue;
    const tail=Math.ceil((bytes.length-at)/16)*16;
    let best=0,from=0;
    for(const [page,n] of tails)
      if(n+tail<=3840 && (n>best || n===best && page<from)) {best=n;from=page;}
    const target=allocate(bytes,at,2);
    if(from) {occupied.delete(from);tails.delete(from);}
    tails.set(target,best+tail);
  }
  return {...source,banks,files,llfx:"1.6",required};
}
export async function verifyRestore(link,expected,status) {
  status("Reading back restored data");
  const extendedColors=await presetColorsSupported(link);
  const actual=await parseBackup(await makeBackup(link,status));
  const fail=what=>{throw Error("Restore verification failed for "+what+". Keep the original backup.");};
  for(const key of ["prefs","activeBank","active","scene","liveFsw","recallScene"])
    if(expected[key]!==undefined && expected[key]!==actual[key]) fail(key);
  if(expected.midi?.some((v,i)=>actual.midi?.[i]!==v)) fail("MIDI");
  if(actual.banks.length!==expected.banks.length) fail("banks");
  for(const bank of expected.banks) {
    const row=actual.banks.find(b=>b.index===bank.index);
    if(row?.name!==bank.name || bank.selected!==undefined && bank.selected!==row.selected) fail(bank.name);
    bank.positions.forEach((p,i)=>{
      const got=row.positions[i];
      if(!!got!==!!p || p?.some((v,j)=>got[j]!==(!extendedColors && j===432 ? v&~presetColorFlag : v))) fail(bank.name+" / "+i);
    });
  }
  for(const f of expected.files) {
    const match=actual.files.find(g=>g.kind===f.kind && g.id===f.id);
    const bytes=!extendedColors && (f.kind==="preset" || f.kind==="working") ? olderPalettePreset(f.bytes) : f.bytes;
    if(!match || match.bytes.length!==bytes.length || match.bytes.some((x,i)=>x!==bytes[i]) ||
       f.origin!==match.origin || f.dirty!==match.dirty) fail(f.kind+" "+f.id);
  }
}
export async function prepareRestore(link,b,status) {
  const d=await info(link);
  const packed=await checkArchiveLayout(link,b);
  const wide=packed && (await readFirmwareInfo(link,undefined,true))?.abi==="1.6";
  if(wide) b=planUpgrade(b);
  if ((b.liveFsw>1 || b.recallScene) && settingsPage(d.build)<11) throw Error("Update firmware to restore conditional Live FSW or Recall Scene.");
  if (b.liveFsw && settingsPage(d.build)<10) throw Error("Update firmware to restore Live FSW.");
  if (b.midi && !settingsPage(d.build)) throw Error("Update firmware to restore global MIDI settings.");
  if (taggedPrefs(b.prefs) && latencyPrefs(b.prefs)) {
    const caps=await effectCapabilities(link);
    if (!caps.globalMidi || (await editorState(link,false,false,false,false,null,true)).latencyOverride===undefined)
      throw Error("Firmware requires Latency Override support.");
  }
  if (taggedPrefs(b.prefs) && (b.prefs&0x1c000) &&
      !(await effectCapabilities(link)).masterRange) throw Error("Firmware requires Master Range support.");
  if (taggedPrefs(b.prefs) && (b.prefs&0x3800) &&
      !(await effectCapabilities(link)).midiIO) throw Error("Firmware requires MIDI routing support.");
  if ((b.files.some(f=>f.kind==="working") || (b.prefs!==0xffffffff && taggedPrefs(b.prefs) && (b.prefs&0x700))) &&
      !(await effectCapabilities(link)).workingPreset) throw Error("Firmware requires working preset support.");
  const instances=new Map();
  for (const f of b.files.filter(f=>f.kind==="preset" || f.kind==="working")) {
    await validatePreset(link,f.bytes);
    // LLP file header (8), MIDI assignments (32), then 16 instance records.
    for (let i=0;i<16;++i) {
      const slot=f.bytes.subarray(40+i*24,40+(i+1)*24), id=word(slot,0);
      if (!id) continue;
      if (!instances.has(id)) instances.set(id,[]);
      instances.get(id).push(slot);
    }
  }
  let available=d.capacity;
  if(b.format===3) {
    available=147;
    for(const bank of b.banks) {
      if(!wide) available-=Math.ceil(bank.positions.filter(Boolean).length/5);
      if(bank.index===b.activeBank)
        bank.positions.forEach((p,i)=>{
          if(!!p!==b.files.some(f=>f.kind==="preset" && f.id===i+1)) throw Error("Inconsistent active bank.");
        });
    }
  }
  await preflight(link,resources(b),available,status,instances,packed ? [] : null,b.format===3);
  return {mounted:!!d.revision};
}
async function remove(link,entries,status) {
  for (const e of entries) {
    status("Removing "+e.name);
    await (e.kind==="ir" ? removeImpulse : removeEffect)(link,e);
  }
}
export async function clear(link,status,preserve=false) {
  const d=await info(link);
  const entries=d.revision ? await directory(link) : [];
  if(!d.revision && (await readFirmwareInfo(link,undefined,true))?.abi!=="1.6") throw Error("Storage unavailable.");
  status("Clearing presets and settings");
  await request(link,47,preserve?0x906:d.revision?0:0x907);
  await remove(link,entries,status);
  if ((await directory(link)).length) throw Error("The pedal library changed during reset. Run Factory reset again.");
}
export async function restore(link,b,status) {
  const packed=await checkArchiveLayout(link,b);
  const wide=packed && (await readFirmwareInfo(link,undefined,true))?.abi==="1.6";
  if(wide) b=planUpgrade(b);
  await clear(link,status,wide);
  const presets=b.files.filter(f=>f.kind==="preset");
  const content=b.format===3 ? [...resources(b),...(b.activeBank===0 ? presets : [])] : b.files;
  for (const f of content) {
    status("Restoring "+f.kind+" "+f.id);
    if (f.kind==="micro") await transferMicroBank(link,f.bytes);
    if (f.kind==="fx") await upload(link,f.bytes,1,false,true);
    if (f.kind==="ir") await restoreImpulse(link,f.bytes);
    if (f.kind==="preset") await writePreset(link,f.id,(await presetBank(link)).generation,f.bytes);
  }
  if(b.format===3) {
    for(const bank of b.banks) {
      status("Restoring "+bank.name);
      if(bank.index) {
        const row=(await readBanks(link))[bank.index];
        await importPositions(link,row,bank.name,bank.positions);
      } else if(b.activeBank) {
        for(const [i,p] of bank.positions.entries()) if(p) {
          const file=presetFile(p);
          await writePreset(link,i+1,(await presetBank(link)).generation,file);
        }
      }
    }
    if(wide) {
      const banks=[...b.banks].sort((a,c)=>(a.index===b.activeBank)-(c.index===b.activeBank));
      for(const bank of banks) {
        const pos=bank.index===b.activeBank && b.active!==null ? b.active-1 : bank.selected??40;
        await restoreCursor(link,(await readBanks(link))[bank.index],pos);
      }
    } else if(b.activeBank) await selectBank(link,(await readBanks(link))[b.activeBank]);
  }
  await request(link,49,0,le32(b.prefs));
  if (b.midi) await editorEdit(link,(await editorState(link)).rev,edit.globalCc,b.midi);
  if (b.liveFsw!==undefined) await editorEdit(link,(await editorState(link)).rev,edit.panel,[1,b.liveFsw]);
  if (b.recallScene!==undefined) await editorEdit(link,(await editorState(link)).rev,edit.panel,[2,b.recallScene]);
  // BANK_CURSOR has selected the baseline. Restore the actual working
  // sound directly, even when the saved route would exceed DSP limits.
  const working=b.files.find(f=>f.kind==="working");
  if (b.active!==null && !(wide && working)) {
    try { await editorEdit(link,(await editorState(link)).rev,edit.load,[b.active-1]); }
    catch (error) { throw Error("Storage restored, but preset "+presetNumber(b.active-1)+" could not be recalled. "+error.message); }
  }
  if(wide && !working && b.active!==null && b.scene!==undefined && (await editorState(link)).scene!==b.scene)
    await editorEdit(link,(await editorState(link)).rev,edit.scene,[b.scene]);
  if (working) {
    status("Restoring working preset");
    await writeWorkingPreset(link,working.bytes,working.origin,working.dirty);
    await request(link,57);
  }
}
const basicManifestSHA256="e50169b519e1edddce54208c8a103fed4f6f77dc2a03b75969eda7d41e49de33";
export async function basicFiles(version,abi) {
  // Installer calls supply the target ABI. A version alone selects an offline archive.
  const legacy=abi ? abi!=="1.6" : version!==undefined;
  const digest=legacy ? "ec29546e048d97cbc75c838256f75bd467e8ba251c82f0372bd0ee11b6126076" : basicManifestSHA256;
  const dir=new URL(legacy ? "./compat/abi14/" : "./basic/",import.meta.url);
  const manifest=new URL("manifest.json",dir);
  manifest.searchParams.set("sha256",digest);
  manifest.searchParams.set("refresh",crypto.randomUUID());
  const response=await fetch(manifest,{cache:"no-store"});
  if (!response.ok) throw Error("Basic module manifest unavailable.");
  const bytes=new Uint8Array(await response.arrayBuffer());
  if (await sha256hex(bytes)!==digest) throw Error("Basic module manifest SHA-256 mismatch.");
  const m=JSON.parse(decode.decode(bytes));
  if (m.format!==1 || !Array.isArray(m.modules) || !m.modules.length || new Set(m.modules.map(e=>e.id)).size!==m.modules.length) throw Error("Invalid basic module manifest.");
  // Only offline archive tooling supplies an early firmware version.
  const archive=/^0\.[0-6]\./.test(version) ? await import("./foot-compat.js?v=midi-list-072") : null;
  return Promise.all(m.modules.map(async entry=>{
    const row={...entry,url:new URL(entry.file,dir)};
    const e=archive ? archive.compatibleModule(row,version) : row;
    return {...e,kind:"fx",bytes:await downloadModule(e)};
  }));
}
export async function replaceBasic(link,files,status,build) {
  const d=await info(link), entries=await directory(link);
  if (typeof build==="string" ? !d.build.endsWith(" "+build) : d.build!==build.version+" "+build.build) throw Error("Unexpected firmware build after restart.");
  const firmware=await readFirmwareInfo(link,undefined,true),layout=firmware?.layout;
  if (!["1.5","1.6"].includes(firmware?.abi) && files.some(f=>f.bytes[6]===5)) throw Error("Basic Pack requires LLFX ABI 1.5.");
  const six=layout==="LIB6",packed=six || layout==="LIB5";
  let available=d.capacity, retained=null;
  if (packed) {
    const usage=await readUsage(link);
    if (usage.revision!==d.revision) throw Error("The pedal library changed during Basic Pack verification.");
    const keep=new Set(entries.filter(userNam).map(e=>e.id));
    retained=usage.entries.filter(e=>e.kind==="ir" || e.kind==="micro" || keep.has(e.id));
    if(six) {
      available=147-usage.banks/3840;
      files=ordered(files,retained);
    }
  } else {
    available-=d.microGeneration ? 1 : 0;
    for (const e of entries.filter(e=>e.kind==="ir" || userNam(e))) {
      const b=await resourceReader(link,e)(0); available-=sectors(b[0]+256*b[1]);
    }
  }
  await preflight(link,files,available,status,new Map(),retained,six);
  const bank=await presetBank(link);
  await remove(link,entries.filter(e=>e.kind==="fx" && !userNam(e)),status);
  for (const f of files) {
    status("Installing "+f.name);
    await upload(link,f.bytes,1,false,true);
  }
  // Persistent installs leave the running graph alone. Rebind the saved preset
  // once the complete kit is present, including its missing-module placeholders.
  const current=await presetBank(link);
  if (bank.active!==null && current.active===bank.active && current.generation===bank.generation) {
    try { await editorEdit(link,(await editorState(link)).rev,edit.load,[bank.active-1]); }
    catch (error) { throw Error("All basic modules installed. Could not recall preset "+presetNumber(bank.active-1)+". "+error.message); }
  }
}
