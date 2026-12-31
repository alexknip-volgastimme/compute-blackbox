import {editorLayout,decodeModuleUI} from "./module-ui.js?v=ui-081";
// SPDX-License-Identifier: GPL-3.0-only
import {sha256hex} from "./pxpkg.js";

import {categories,categoryAliases} from "./llfx-categories.js?v=llfx-colors-01";

const categoryIndex = name => {
  const key=name?.trim().toUpperCase();
  return Object.hasOwn(categoryAliases,key) ? categoryAliases[key] : categories.length-1;
};
export function categoryName(name) { return categories[categoryIndex(name)].name; }
export function panelButton(name) { return categories[categoryIndex(name)].button; }
export function categoryColor(name) {
  const rgb=Number.parseInt(categories[categoryIndex(name)].rgb565,16);
  const channel=(shift,max)=>Math.round(((rgb>>shift)&max)*255/max);
  return `rgb(${channel(11,31)} ${channel(5,63)} ${channel(0,31)})`;
}

export function moduleOrigin(row,catalog) {
  if (!row) return undefined;
  return row.origin || catalog.find(item=>item.id===row.id && item.version===row.version)?.origin;
}

const moduleNames=new Intl.Collator("en",{sensitivity:"base",numeric:true});
export function libraryName(name) {
  const subtitle=name.indexOf(" — ");
  return subtitle<0 ? name.toUpperCase() : name.slice(0,subtitle).toUpperCase()+name.slice(subtitle);
}
export function orderedModules(entries,catalog=[]) {
  return entries.map(row=>{
    const published=catalog.find(item=>item.id===row.id && item.version===row.version);
    return {...row,name:libraryName(row.name),category:categoryName(row.category),origin:moduleOrigin(row,catalog),
      packageBytes:row.packageBytes ?? published?.packageBytes,
      stateBytes:row.stateBytes ?? published?.stateBytes,
      splitStateBytes:row.splitStateBytes ?? published?.splitStateBytes};
  })
    .sort((a,b)=>categoryIndex(a.category)-categoryIndex(b.category) || moduleNames.compare(a.name,b.name) ||
      b.version-a.version || a.id-b.id);
}

function exchangeBytes(b,d,state) {
  const stride=16*(b[d+12]&127)+(b[d+12]&128 ? 0 : 8*b[60]);
  return Math.ceil(state/16)*16+2*stride+16*b[d+15]*(b[61]+1);
}

function metadataFlag(b,flag) {
  if (b.length<68 || b[6]<4 || !(b[4]&128)) return false;
  const v=new DataView(b.buffer,b.byteOffset,b.byteLength);
  const labels=68+24*b[32], end=labels+v.getUint32(64,true);
  if (end>b.length-4 || end<labels+12) return false;
  const start=end-v.getUint16(end-2,true);
  return start>=labels && start+10<=end-2 && !!(b[start+9]&flag);
}

export const minimumDmaDeclared=b=>metadataFlag(b,64);
export const realFft2048Declared=b=>b[35]===1 && metadataFlag(b,128);
export const splitFft256Declared=b=>b[35]===2 && metadataFlag(b,128);
export function asyncDuckDeclared(b) {
  if (b.length<68 || b[6]<4 || b.length<68+24*b[32]) return false;
  for (let i=0;i<b[32];++i) if (b[68+24*i+19]===11) return true;
  return false;
}
export function requiresMenuUI(b) {
  if (!metadataFlag(b,16)) return false;
  const view=new DataView(b.buffer,b.byteOffset,b.byteLength);
  const end=68+24*b[32]+view.getUint32(64,true)-2;
  return !!(b[end-view.getUint16(end-2,true)]&64);
}

function menuLayout(b) {
  if (!metadataFlag(b,16)) return null;
  const view=new DataView(b.buffer,b.byteOffset,b.byteLength);
  const end=68+24*b[32]+view.getUint32(64,true)-2;
  return decodeModuleUI(b.subarray(end-view.getUint16(end-2,true),end-2),b[32]);
}

export function requiresWidgetHints(b) {
  return menuLayout(b)?.fields.some(f=>f.widget>=4) ?? false;
}

export function requiresGraph(b) {
  return !!menuLayout(b)?.sequence?.title;
}

export function requiresGraphLabels(b) {
  return menuLayout(b)?.sequence?.alternate!==undefined;
}

export function requiresReferences(b) {
  return menuLayout(b)?.version===3;
}

export function requiresPanelUI(b) {
  const ui=menuLayout(b);
  if (!ui) return false;
  return ui.fields.some(f=>f.group===62) || ui.sections.some(g=>g.inline);
}

export function moduleMemory(bytes) {
  const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  const stateBytes=view.getUint16(26,true)+65536*view.getUint16(38,true);
  let splitStateBytes=0;
  if (bytes[35]===2 || bytes[35]===3) {
    const labels=bytes[6]>=4 ? 68+24*bytes[32]+view.getUint32(64,true) : 64+16*bytes[32];
    const payload=bytes[6]>=4 ? Math.ceil(labels/16)*16 : labels;
    splitStateBytes=view.getUint32(payload+4,true);
    if (bytes[35]===3) splitStateBytes=exchangeBytes(bytes,payload,splitStateBytes);
  }
  return {packageBytes:bytes.length,stateBytes,splitStateBytes};
}
export function memoryDetails(row) {
  if (!Number.isInteger(row.packageBytes) || !Number.isInteger(row.stateBytes)) return "";
  const size=bytes=>(bytes/1024).toFixed(1)+" KiB";
  return "File "+size(row.packageBytes)+" · State "+size(row.stateBytes)+
    (row.splitStateBytes ? " + split state "+size(row.splitStateBytes) : "");
}

// The public editor and its library come from the same Pages deployment.
export const catalogURL=import.meta.url.startsWith("http")
  ? new URL("./modules/catalog.json",import.meta.url).href
  : "https://raw.githubusercontent.com/alexknip-volgastimme/compute-blackbox/main/web/modules/catalog.json";
export const isCommunityId=id=>Number.isInteger(id) && id>=0x60000000 && id<=0x6fffffff;
export const communityCatalogURL="https://alexknip-volgastimme.github.io/COMPUTE-community/modules/catalog.json";

function validDeveloper(name) {
  return typeof name==="string" && name.trim() && !/[\x00-\x1f\x7f-\x9f]/.test(name) &&
    name.isWellFormed() && new TextEncoder().encode(name).length<=64;
}

// Only the Community loader supplies the official rows. The source is never
// selected by a field in a downloaded manifest.
export async function moduleCatalog(url=catalogURL,legacy=false,official=null) {
  // GitHub raw caches branch URLs for five minutes even across page reloads.
  const request=legacy ? new URL("../compat/abi14/catalog.json",url) : new URL(url);
  request.searchParams.set("refresh",crypto.randomUUID());
  const response=await fetch(request,{cache:"no-store",signal:AbortSignal.timeout(15000)});
  if (!response.ok) throw new Error("Could not read the GitHub LLFX catalog");
  const catalog=await response.json();
  if (catalog.format!==1 || !Array.isArray(catalog.modules)) throw new Error("Invalid LLFX catalog");
  const seen=new Set(official?.map(row=>row.id));
  return catalog.modules.map(m=>{
    if (seen.has(m.id) || isCommunityId(m.id)!==(official!==null))
      throw Error("Duplicate or reserved LLFX ID");
    seen.add(m.id);
    if (m.developer!==undefined && !validDeveloper(m.developer)) throw Error("Invalid LLFX developer");
    if (official!==null) {
      const project=new URL(m.project);
      if (!["1.4","1.5","1.6"].includes(m.abi) || project.protocol!=="https:" || project.username || project.password ||
          typeof m.description!=="string" || !m.description.trim() || m.description.length>1000 ||
          m.origin!=="Community" || !Number.isInteger(m.packageBytes) || m.packageBytes<68 || m.packageBytes>65534 ||
          !Number.isInteger(m.stateBytes) || m.stateBytes<0 || !Number.isInteger(m.splitStateBytes) ||
          m.splitStateBytes<0 || Math.ceil(m.stateBytes/16)*16+m.splitStateBytes>0x3e000)
        throw Error("Invalid Community module listing");
    }
    if (typeof m.name!=="string" || !m.name || typeof m.category!=="string" || !m.category ||
        (m.origin!==undefined && official===null && !["LEGACY","COMPUTE"].includes(m.origin)) ||
        !Number.isInteger(m.id) || m.id<=0 || m.id>0xffffffff || !Number.isInteger(m.version) || m.version<=0 || m.version>0xffffffff ||
        typeof m.file!=="string" || !/^[\w./-]+\.llfx$/i.test(m.file) || m.file.includes("..") || m.file.startsWith("/") ||
        !/^[a-f0-9]{64}$/.test(m.sha256)) throw new Error("Invalid module listing");
    const file=new URL(m.file,legacy && m.archived ? request : url);
    file.searchParams.set("sha256",m.sha256);
    return {...m,name:libraryName(m.name),category:categoryName(m.category),panelButton:panelButton(m.category),url:file.href};
  });
}

export function checkModule(b,wet=true,split=wet,extended=true,hostControls=true,levelControls=true,tailControls=true,pitchUnits=true,nativeClock=true,attackRetrig=true,sequence=true,namDual=true,classicPitch=true,microPresets=true,metadata=true,rawInput=true,snapshot32=true,midiIO=true,managedVoice=true,auxAudio=true,rawSplit=true,moduleUI=true,audioHeadroom=true,sequenceUI=true,sharedTables=true,retainedBypassState=true,archive=false) {
  const v=new DataView(b.buffer,b.byteOffset,b.byteLength);
  if (b.length<68 || b.length>65534 || v.getUint32(0)!==0x4c4c4658 || v.getUint32(8,true)!==b.length)
    throw new Error("Invalid LLFX file");
  let crc=0xffffffff;
  for (const value of b.subarray(0,-4)) {
    crc^=value;
    for (let i=0;i<8;i++) crc=(crc>>>1)^((crc&1) ? 0xedb88320 : 0);
  }
  if ((~crc>>>0)!==v.getUint32(b.length-4,true)) throw new Error("LLFX CRC mismatch");
  if ((b[34]&128) && !audioHeadroom) throw new Error("Update firmware for LLFX audio headroom.");
  const nam=b[33]===5 || b[33]===7;
  const exchange=b[35]===3 && b[6]>=4;
  const sequencePort=b[33]===4 || b[33]===6;
  if (b[33]===6 && !classicPitch) throw new Error("Update firmware to m8-classic-01 or later for PITSCHMASCHINE.");
  if (sequencePort && !sequence)
    throw new Error("PITSCHMASCHINE requires firmware m8-pitsch-02 or later.");
  const hasMetadata=!!(b[4]&128), wideSnapshot=!!(b[4]&64), large=!!(b[4]&32), container=b[4]&31;
  if (large && (b[6]!==6 || !wideSnapshot)) throw Error("Invalid 64-byte snapshot flags.");
  if (wideSnapshot && (!snapshot32 || b[6]<4 || nam))
    throw new Error("Module requires firmware with 32-byte LLFX snapshots.");
  if (hasMetadata && (!metadata || b[6]<4)) throw new Error("Module requires firmware with LLFX metadata support.");
  if ((container!==1 && !(microPresets && container===2)) || b[5]!==1 || (![1,2,3,4,5,6].includes(b[6]) || (b[6]>=4 && !extended)) || b[7]!==1 || v.getUint32(20,true)!==48000 ||
      v.getUint16(24,true)!==16 || (b[33]!==1 && !(namDual && nam && b[6]>=4 && !b[35] && v.getUint16(36,true)===8 && !v.getUint32(60,true)) && !(b[33]===2 && hostControls) && !(b[33]===3 && nativeClock) && !(sequencePort && sequence && nativeClock && b[6]>=4 && !b[35] && !v.getUint32(60,true))) || ((b[34]&97)!==1 || ((b[34]>>1)&15)>(b[6]>=5?12:0)) || ((exchange || b[6]===3 || (b[6]>=4 && b[35]===2)) ? ((!exchange && (!split || b[35]!==2)) || v.getUint16(36,true)!==0 || ![32,64,128].includes(b[60]) || b[61]<2 || b[61]>8 || v.getUint16(62,true)!==16) : b[35] && (!wet || b[35]!==1 || ![2,4,5,6].includes(b[6]) ||
      ![32,64,128].includes(b[60]) || b[61]!==2 || !v.getUint16(62,true)))) throw new Error("Incompatible LLFX audio profile");
  if ((!b[35] && v.getUint16(60,true)) || (b[6]===1 && v.getUint16(38,true))) throw new Error("Incompatible LLFX ABI");
  const code=v.getUint16(28,true), entry=v.getUint16(30,true);
  const state=v.getUint16(26,true)+65536*v.getUint16(38,true);
  const packed=b[6]>=4, stride=packed ? 24 : 16, start=packed ? 68 : 64;
  const labels=start+stride*b[32];
  const paired=b[6]>=5 && b[32] && b[labels-5]===12;
  if (b[32]>(packed ? (wideSnapshot ? 255 : sequencePort ? 192 : 128) : 8) || labels>b.length-4) throw new Error("Invalid LLFX descriptors");
  const labelBytes=packed ? v.getUint32(64,true) : 0;
  const end=labels+labelBytes;
  if (end>b.length-4) throw new Error("Invalid LLFX label length");
  const payload=packed ? Math.ceil(end/16)*16 : end;
  if (b.subarray(end,payload).some(value=>value!==0)) throw new Error("Invalid LLFX alignment padding");
  let extra=sequencePort ? 64 : 0;
  if (b[35]===2 || exchange) {
    const d=payload;
    if (d+20>b.length || v.getUint32(d)!==(exchange ? 0x53504c32 : 0x53504c31)) throw new Error("Invalid split descriptor");
    const tailState=v.getUint32(d+4,true), constants=v.getUint16(d+8,true), tail=v.getUint16(d+10,true);
    const selector=b[d+12], enable=b[d+13];
    if (!tailState || tailState>0x3e000 || ((constants|code)&3) || (tail&1) || tail>=code || tail===entry ||
        enable>=b[32] || !b[d+14] || b[d+14]>8 || !b[d+15] ||
        (!exchange && (selector>=b[32] || selector===enable || b[d+15]!==1)))
      throw new Error("Invalid SPL1 bounds");
    const control=start+stride*enable+(packed ? 12 : 8);
    if (exchange) {
      const max=v.getUint16(control+2,true);
      if (v.getUint16(control,true) || !max || max>255 || b[control+6]!==1 ||
          exchangeBytes(b,d,tailState)>0x3e000) throw Error("Invalid SPL2 mode or allocation");
    } else if (v.getUint16(control,true)!==0 || v.getUint16(control+2,true)!==1 ||
        v.getUint16(control+4,true)!==0 || b[control+6]!==1 || v.getUint16(start+stride*selector+(packed ? 14 : 10),true)>31)
      throw new Error("Invalid SPL1 controls");
    extra=16+constants;
  }
  const bank=payload+extra+code, width=large ? 64 : wideSnapshot ? 32 : sequencePort ? 24 : b[6]===1 ? 8 : 16;
  const bankBytes=container===2 ? v.getUint16(b.length-6,true) : 0;
  if (container===2 && (bank+10>b.length-4 || v.getUint32(bank)!==0x4d505231 ||
      b[bank+4]!==1 || !b[bank+5] || b[bank+5]>32 || b[bank+6]!==width ||
      b[bank+7]!==b[32] || bankBytes!==10+b[bank+5]*(16+width))) throw Error("Invalid micro preset bank");
  if (state>0x3e000 || entry>=code || ((entry|code)&1) || bank+bankBytes+4!==b.length)
    throw new Error("Invalid LLFX bounds");
  if (packed && !b[35] && code>=16 && (entry<16 || nam) &&
      String.fromCharCode(...b.subarray(payload,payload+16))==="LLFX-LATENCY-R0\x01")
    throw Error("Incompatible LLFX dynamic latency entry");
  if (sequencePort && b.subarray(payload+code,payload+code+64).some(v=>v>24 && v<232))
    throw new Error("Invalid factory pitch sequence");
  function label(offset,length) {
    const field=b.subarray(offset,offset+length), end=field.indexOf(0);
    return end>0 && field.subarray(0,end).every(x=>x>=32 && x<=126);
  }
  if (!v.getUint32(12,true) || !v.getUint32(16,true) || !label(40,20)) throw new Error("Invalid LLFX identity");
  const tables=new Map();
  let bit=0, usedLabels=0, levels=0, native=0, tails=false, duck=false;
  for (let i=0; i<b[32]; ++i) {
    const offset=start+stride*i, wide=b[6]>=2;
    const nameWidth=wide && !packed ? 8 : 12, values=offset+nameWidth;
    const [min,max,initial,step]=wide ?
      [v.getUint16(values,true),v.getUint16(values+2,true),v.getUint16(values+4,true),b[values+6]] :
      b.slice(offset+12,offset+16);
    if (!label(offset,nameWidth) || (wide && b[values+7]>12) || min>initial ||
        initial>max || !step || (max-min)%step || (initial-min)%step) throw new Error("Invalid LLFX control");
    for (let j=0;bankBytes && j<b[bank+5];++j) {
      const row=bank+8+j*(16+width), data=row+16;
      const shift=packed ? (b[offset+20]|((b[offset+21]&224)<<3)) : i*(wide ? 16 : 8);
      const bits=packed ? (b[offset+21]&31) : wide ? 16 : 8;
      let value=0;
      for(let k=0;k<bits;++k) value+=((b[data+((shift+k)>>3)]>>((shift+k)%8))&1)*2**k;
      if (!label(row,16) || value<min || value>max || (value-min)%step) throw Error("Invalid micro preset");
    }
    const unit=wide ? b[values+7] : 0;
    const numericTable=unit===9 || unit===10;
    if (unit===12) {
      if (!paired || i+1!==b[32] || b[33]!==3 || !(native&1) || min || max!==1 || step!==1 || v.getUint16(offset+22,true))
        throw Error("Invalid Sync switch");
    } else if (unit===11) {
      if (duck || !packed || b[35]!==1 || min || max!==100 || initial || step!==1 || v.getUint16(offset+22,true))
        throw new Error("Invalid async DUCK control");
      duck=true;
    } else if (numericTable) {
      if (tails || b[33]<3 || !packed || !v.getUint16(offset+22,true)) throw new Error("Invalid physical display");
    } else if (unit>=6) {
      if (unit===7 && max===2 && !attackRetrig) throw new Error("STUTTER requires firmware m8-stutter-01 or later");
      const flag=1<<(unit-6);
      if (b[33]<3 || (native & flag) || min!==Number((sequencePort || paired) && unit===6) || (max!==(unit===6 ? 18 : 1) && !(unit===7 && max===2)) || step!==1 ||
          (packed && v.getUint16(offset+22,true))) throw new Error("Invalid native clock or hold control");
      native|=flag;
    } else if (tails && !(packed && i+2+Number(paired)>=b[32] &&
        new TextDecoder().decode(b.subarray(offset,offset+(i+1+Number(paired)===b[32] ? 7 : 11)))===(i+1+Number(paired)===b[32] ? "FOOT CC" : "FOOT SOURCE"))) throw new Error("Unexpected control after Tails");
    else if (wide && b[values+7]===5) {
      if (min!==0 || max!==100 || step!==1) throw new Error("Invalid LLFX pitch range");
      if (!pitchUnits) throw new Error("Pitch display requires firmware m8-polyharm-01 or later");
    } else if (wide && b[values+7]===4) {
      if (b[35]>1 || !v.getUint16(62,true) || min!==0 || max!==1 || step!==1)
        throw new Error("Invalid LLFX Tails control");
      tails=true;
    } else if (wide && b[values+7]>=2) {
      const flag=1<<(b[values+7]-2);
      if ((levels & flag) || min!==0 || max!==67 || step!==1) throw new Error("Invalid LLFX level control");
      levels|=flag;
    }
    if (packed) {
      const bits=b[offset+21]&31, names=v.getUint16(offset+22,true);
      if ((b[offset+20]|((b[offset+21]&224)<<3))!==bit || !bits || bits>16 || bit+bits>8*width || max>=2**bits)
        throw new Error("Invalid LLFX bit field");
      bit+=bits;
      if (names) {
        const count=1+(max-min)/step;
        const shape=(numericTable ? -count : count);
        const compact=b[6]>=5 && (names&32768);
        if (compact && numericTable) throw Error("Invalid compact physical table");
        if ((compact ? names&32767 : names)!==1+usedLabels) {
          if (tables.get(names)!==shape) throw new Error("Invalid LLFX choice table reference");
          if (!sharedTables) throw new Error("Shared LLFX tables require firmware m12-qm-opt-01 or later");
          continue;
        }
        tables.set(names,shape);
        if (compact) {
          usedLabels+=compactScale(b,labels+usedLabels,end,count);
          continue;
        }
        if (count>255 || usedLabels+(numericTable ? 2 : 12)*count>labelBytes)
          throw new Error("Invalid LLFX choice table");
        if (numericTable) usedLabels+=2*count;
        else for (let j=0;j<count;j++,usedLabels+=12)
          if (!label(labels+usedLabels,12)) throw new Error("Invalid LLFX choice name");
      }
    }
  }
  if ((b[33]===3 || sequencePort) && !native) throw new Error("Missing native control");
  if ((levels || duck) && levels!==3) throw new Error("Incomplete LLFX level pair");
  if (levels && !levelControls) throw new Error("Dry/Wet controls require firmware m8-wet-01 or later");
  if (!b[35] && v.getUint16(62,true) && !tails) throw new Error("Missing LLFX Tails control");
  if (tails && !tailControls) throw new Error("Tails control requires firmware m8-tails-01 or later");
  if (hasMetadata) {
    const start=labels+usedLabels, size=labelBytes-usedLabels, base=10+14*b[32];
    const panel=(b[start+9]&16) ? v.getUint16(end-4,true) : 0;
    const editor=panel && editorLayout(b,end-2-panel,start,b[32]);
    const extra=panel+(editor?.size??0);
    for(let i=0;i<b[32];i++) if(b[start+18+14*i]>(editor?2:1)) throw Error("Invalid control visibility");
    if (b[start+9]&16) {
      if (!moduleUI) throw Error("Module requires M12 declarative controls");
      if (extra<13 || extra>size-2) throw Error("Invalid LLFX UI length");
      const ui=b.subarray(end-2-panel,end-4);
      if ((ui[0]&128) && !sequenceUI) throw Error("This module requires firmware with the onboard sequence editor.");
      const {sequence:seq,fields,version,placements=[]}=decodeModuleUI(ui,b[32]);
      let sync=0;
      for (const [k,{group,widget,alternate,zero}] of fields.entries()) {
        const d=68+24*k, unit=b[d+19];
        if (zero!==undefined && (zero<v.getUint16(d+12,true) || zero>v.getUint16(d+14,true)))
          throw Error("Invalid graph zero");
        if (alternate!==undefined) {
          const src=68+24*alternate;
          if (unit || v.getUint16(start+10+14*k+6,true) || !v.getUint16(d+22,true) || v.getUint16(src+12,true) ||
              v.getUint16(src+14,true)!==1 || b[src+18]!==1) throw Error("Invalid alternate choices");
        }
        if ((unit===7 || unit===8 || b[start+10+14*k+8]) && placements.some(p=>p.field===k))
          throw Error("Invalid LLFX UI reference");
        if (version>=2 && (group===63 ? unit!==4 && sync++ : unit===4 || unit===(paired?12:6)))
          throw Error("Invalid LLFX setup");
        if ((widget===2 && !v.getUint16(d+22,true)) ||
            (widget===6 && v.getUint16(d+14,true)-v.getUint16(d+12,true)!==b[d+18]) ||
            (widget===7 && (!v.getUint16(d+22,true) || unit>=9)) ||
            (widget===3 && (v.getUint16(d+12,true)!==0 || v.getUint16(d+14,true)!==48 || b[d+18]!==1)))
          throw Error("Invalid control widget");
      }
      if (!!(b[start+9]&1)!==!!(seq && seq.pattern>=0)) throw Error("Invalid sequence service");
      if (ui[0]&128) {
        if (seq.pattern>=0 && !sequencePort) throw Error("Missing factory pattern port");
        if (seq.alternate!==undefined) {
          const at=68+24*seq.alternate;
          if (v.getUint16(at+12,true) || v.getUint16(at+14,true)!==1 || b[at+18]!==1)
            throw Error("Invalid graph label selector");
        }
        if (seq.length>=0) {
          const at=68+24*seq.length;
          if (v.getUint16(at+12,true)<2 || v.getUint16(at+14,true)!==seq.steps.length || b[at+18]!==1)
            throw Error("Invalid sequence length control");
        }
        if ((ui[8]&1) && (b[35] || nam || !(v.getUint16(26,true) || v.getUint16(38,true))))
          throw Error("Invalid sequence playhead port");
      }
    }
    let dmaBytes=0;
    if (b[start+9]&64) {
      const at=start+base+(wideSnapshot ? 1+b[32] : 0)+(b[start+9]&4 ? 7 : 0)+(b[start+9]&8 ? 7 : 0);
      const sizes=[8,16,32,64,128];
      const count=b[at+1];
      dmaBytes=2+5*count;
      if (!sizes.includes(b[at]) || count>16 || at+dmaBytes>end-2-extra)
        throw Error("Invalid LLFX minimum DMA declaration");
      for (let d=at+2;d<at+dmaBytes;d+=5) {
        const field=b[d+1]-1, kind=b[d+2], match=v.getUint16(d+3,true);
        if (!sizes.includes(b[d]) || field<0 || field>=b[32] || kind>1 ||
            (b[35]===2 && [b[payload+12],b[payload+13]].includes(field)))
          throw Error("Invalid LLFX minimum DMA condition");
        const control=68+24*field+12;
        if (nam && b[control+8]+b[control+9]>24)
          throw Error("NAM DMA condition outside the copied port");
        const min=v.getUint16(control,true), max=v.getUint16(control+2,true), step=b[control+6];
        const values=kind ? Array.from({length:16},(_,i)=>i).filter(i=>match&(1<<i)) : [match];
        if (!values.length || values.some(i=>i<min || i>max || (i-min)%step))
          throw Error("Invalid LLFX minimum DMA value");
      }
    }
    if (size<base+2 || v.getUint32(start)!==0x4c4d4431 || v.getUint16(end-2,true)!==size ||
        size!==base+extra+dmaBytes+2+(wideSnapshot ? 1+b[32] : 0)+(b[start+9]&4 ? 7 : 0)+(b[start+9]&8 ? 7 : 0)+b[start+8]*(6+2*b[32])) throw new Error("Invalid LLFX metadata length");
    const stride=6+2*b[32];
    for(let i=0;i<b[start+8];i++) {
      const row=end-2-extra-(i+1)*stride;
      const limit=({80:128,78:128,87:192,88:256,90:b[6]===6?512:0})[b[row]];
      if(!limit || !b[row+1] || b[row+1]>limit || !v.getUint32(row+2,true)) throw Error("Invalid migration layout");
      for(let d=row+6;d<row+stride;d+=2) {
        const bit=b[d]+(b[d+1]>>5)*256,width=b[d+1]&31;
        if(width>16 || (!width && bit) || bit+width>limit) throw Error("Invalid migration field");
      }
    }
    if (b[start+9]&128) {
      if (b[35]===2 ? b[60]!==128 : b[35]!==1 || state<4*2050)
        throw new Error("Invalid hardware FFT profile");
    }
    if (b[start+9]&32) {
      if (!retainedBypassState) throw Error("Module requires firmware with retained bypass state (m12-bypass-state-01 or later).");
      if (b[35] || nam || state<16) throw Error("Invalid retained bypass state profile");
    }
    if (b[start+9]&8) {
      if (!auxAudio) throw Error("Firmware requires LLFX resource declarations support.");
      const at=start+base+(wideSnapshot ? 1+b[32] : 0)+(b[start+9]&4 ? 7 : 0);
      for (const i of [at+1,at+4]) {
        const field=b[i], mask=v.getUint16(i+1,true);
        if (field>b[32] || (field ? !mask : mask>1) || (mask && !exchange && (b[35] || nam || v.getUint16(62,true))))
          throw Error("Invalid AUX audio request");
      }
    }
    if (b[start+9]&4) {
      if (!midiIO) throw new Error("Module requires firmware with LLFX MIDI I/O.");
      const midi=start+base+(wideSnapshot ? 1+b[32] : 0), flags=b[midi];
      if ((flags&8) && !(archive && b[6]===4 && flags<16 && (flags&2))) throw Error("Incompatible mono MIDI voice request.");
      if (flags>=16 && (b[6]<5 || !(flags&2) || flags>>4>12 || !managedVoice))
        throw Error("Incompatible MIDI voice allocation.");
      if (!(flags&3) || b[midi+1]>15 || b[midi+2]>15 ||
          v.getUint16(midi+5,true)>511 || nam || ((flags&4) && b[35]!==2))
        throw new Error("Invalid LLFX MIDI configuration");
    }
    if (wideSnapshot) {
      const schema=b[start+base], occupied=new Uint8Array(width*8), ranks=new Uint8Array(255);
      for (let i=0;i<b[32];++i) {
        const d=start+10+14*i, offset=b[d]|((b[d+1]&224)<<3), bits=b[d+1]&31, rank=b[d+2];
        const max=v.getUint16(68+24*i+14,true), introduced=b[start+base+1+i];
        if (rank>=b[32] || ranks[rank]++ || Boolean(bits)!==Boolean(schema) ||
            Boolean(introduced)!==Boolean(schema) || introduced>schema ||
            bits>16 || offset+bits>width*8 || (!bits && b[d+1]) || (bits && max>=2**bits))
          throw new Error("Invalid wide LLFX stable layout");
        for (let bit=offset;bit<offset+bits;++bit)
          if (occupied[bit]++) throw new Error("Overlapping LLFX stable coordinates");
      }
      if (!b[32] && schema) throw new Error("Invalid empty stable layout");
    }
    if (b[start+9]&2) {
      if (!rawInput) throw new Error("Module requires firmware with LLFX RAW INPUT support.");
      if (b[35]===2 && !rawSplit) throw new Error("Module requires firmware with RAW INPUT for SPL1.");
      if ((b[35] && b[35]!==2 && !exchange) || nam) throw new Error("LLFX RAW INPUT requires a CPU0 process or SPL1 head.");
    }
  } else if (usedLabels!==labelBytes) throw new Error("Invalid LLFX choice length");
  moduleDeveloper(b);
  return {id:v.getUint32(12,true),version:v.getUint32(16,true)};
}
// The LLFX image must have passed the container bounds and CRC checks.
// Never scan control labels, constants or arbitrary instruction bytes.
export function moduleDeveloper(b) {
  const v=new DataView(b.buffer,b.byteOffset,b.byteLength);
  const split=b[35]===2 || b[35]===3;
  const payload=b[6]>=4 ? Math.ceil((68+24*b[32]+v.getUint32(64,true))/16)*16 : 64+16*b[32];
  const start=payload+(split ? 16 : 0), size=v.getUint16(28,true), end=start+size;
  if (size<8 || String.fromCharCode(...b.subarray(end-8,end))!=="LLFXDEV1") return;
  const length=b[end-9], record=4*Math.ceil((9+length)/4), name=end-9-length;
  if (!length || length>64 || record>=size || v.getUint16(30,true)>=size-record ||
      (split && v.getUint16(payload+10,true)>=size-record) || b.subarray(end-record,name).some(Boolean))
    throw Error("Invalid LLFX developer record");
  const value=new TextDecoder("utf-8",{fatal:true,ignoreBOM:true}).decode(b.subarray(name,end-9));
  if (!validDeveloper(value)) throw Error("Invalid LLFX developer");
  return value;
}

export async function downloadModule(entry,{reinstall=false}={}) {
  // Retry operations must not reuse a stale raw.githubusercontent.com cache key.
  const request=new URL(entry.url,catalogURL);
  request.searchParams.set("refresh",crypto.randomUUID());
  const response=await fetch(request,{cache:"no-store"});
  if (!response.ok) throw new Error("Module download failed");
  const b=new Uint8Array(await response.arrayBuffer());
  // An explicit reinstall trusts the LLFX CRC and identity instead of the
  // catalog SHA. Install, Update and standalone downloads remain strict.
  if ((!reinstall || isCommunityId(entry.id)) && await sha256hex(b)!==entry.sha256) throw new Error("Module SHA-256 mismatch");
  const file=checkModule(b);
  if (entry.developer!==undefined && moduleDeveloper(b)!==entry.developer)
    throw Error("Catalog and LLFX developer disagree");
  if (isCommunityId(entry.id)) {
    const memory=moduleMemory(b);
    if (entry.abi!==b[5]+"."+b[6] || moduleDeveloper(b)!==entry.developer || Object.keys(memory).some(k=>memory[k]!==entry[k]))
      throw Error("Community metadata and module disagree");
  }
  if (file.id!==entry.id || file.version!==entry.version) throw new Error("Catalog and module disagree");
  return b;
}

// Validate runs without expanding them on the install path. The editor and
// the offline control index request strings by supplying a destination.
export function compactScale(b,start,end,count,choices=null) {
  const view=new DataView(b.buffer,b.byteOffset,b.byteLength), dec=new TextDecoder();
  const invalid=()=>{throw Error("Invalid compact LLFX scale");};
  if (count>255 || !count || start<0 || end>b.length) invalid();
  let at=start;
  while (count) {
    if (at+2>end) invalid();
    const n=b[at++], flags=b[at++], digits=(flags&7)-1, len=flags>>5;
    if (!n || n>count) invalid();
    count-=n;
    if (!flags) {
      if (at+12*n>end) invalid();
      for (let i=0;i<n;i++,at+=12) {
        const bytes=b.subarray(at,at+12), zero=bytes.indexOf(0);
        if (zero<1 || bytes.subarray(0,zero).some(c=>c<32 || c>126)) invalid();
        if (choices) choices.push(dec.decode(bytes.subarray(0,zero)));
      }
      continue;
    }
    const linear=flags&16, size=linear ? 4 : 2*n;
    if (digits<0 || digits>4 || len>5-Number(digits>0) || at+len+size>end) invalid();
    const suffix=b.subarray(at,at+len);
    if (suffix.some(c=>c<32 || c>126)) invalid();
    at+=len;
    const value=i=>linear ? view.getInt16(at,true)+i*view.getInt16(at+2,true) : view.getInt16(at+2*i,true);
    if (value(n-1)<-32768 || value(n-1)>32767) invalid();
    if (choices) for (let i=0;i<n;i++) {
      const v=value(i), sign=(flags&8) && v>0 ? "+" : "";
      choices.push(sign+(v/10**digits).toFixed(digits)+dec.decode(suffix));
    }
    at+=size;
  }
  return at-start;
}
