// SPDX-License-Identifier: GPL-3.0-only
// LIB2/LIB3 → LIB4 transformation from Unified v2.1 (83e016a).
import {crc16} from "./pxpkg.js";
import {crc32} from "./stock-assets.js?v=native-5";
const u32=(bytes,offset)=>new DataView(bytes.buffer,bytes.byteOffset).getUint32(offset,true);
const u16=(bytes,offset)=>new DataView(bytes.buffer,bytes.byteOffset).getUint16(offset,true);
const equal=(a,b)=>a.length===b.length && a.every((v,i)=>v===b[i]);
function check(ok,message) { if (!ok) throw Error(message); }

// JLFS user bank and the validated Unified v2.1 extents.
const resources=[[0xbf,0xdf],[0xe7,0xee],[0xf6,0xfb]].flatMap(([a,b])=>Array.from({length:b-a},(_,i)=>a+i));
// Append only. LIB3 object sector indices must not shift.
const vm=[0xa4,...Array.from({length:20},(_,i)=>0xa6+i)];
const extra=[0xe5,0xf0,0xf1,0xf2,0xf3,0xf4,0xf5,0xfb,0xfc,...vm];
export function checkVm(raw,expanded) {
  for (const i of vm) {
    const data=sector(raw,i);
    check(expanded ? u32(data,0)!==0x55aaaa55 && data.subarray(3840).every(b=>b===255) :
      data.every(b=>b===255),"Unexpected VM data at 0x"+(i*4096).toString(16)+". Keep the original layout.");
  }
}
const sector=(raw,i)=>raw.subarray(i*4096,(i+1)*4096);
export const physical=i=>i<8 ? resources[i] : i<80 ? 64+i : i<116 ? resources[i-72] : extra[i-116];
export class LibraryError extends Error {
  constructor(state,message) { super(message); this.state=state; }
}

// Mirror store_import() in m6_store.h. A legacy mount can be entirely
// in RAM until the first edit commits LIB2. Never write the source.
function importPairs(raw,offset) {
  const dir=new Uint8Array(4096), view=new DataView(dir.buffer);
  let found=false, malformed=false;
  for (let i=0;i<4;i++) {
    let best;
    for (const index of [64+i*4,66+i*4]) {
      const h=sector(raw,64+index);
      if (u32(h,0)!==0x3646584c) continue;
      const gen=u32(h,4), id=u32(h,12), version=u32(h,16), size=u32(h,20), crc=u32(h,24);
      if ((gen^u32(h,8))!==-1 || crc16(h.subarray(4,28))!==u32(h,28) ||
          (id ? !version || size<68 || size>4096 : size || crc || version)) {
        malformed=true;
        continue;
      }
      if (!best || ((gen-best.gen)|0)>0) best={gen,id,version,size,crc,index};
    }
    if (!best) continue;
    found=true;
    const {gen,id,version,size,crc,index}=best;
    view.setUint32(4,Math.max(gen,u32(dir,4)),true);
    if (!id) continue;
    const at=12+40*i;
    [id,version,gen,crc].forEach((value,k)=>view.setUint32(at+k*4,value,true));
    view.setUint16(at+16,size,true);
    dir[at+18]=1;
    dir[offset+index]=i+1;
    if (size>3584) dir[offset+index+1]=i+1;
  }
  if (!found && malformed) throw new LibraryError("damaged","Legacy module headers failed verification.");
  return found ? dir : null;
}

function libraryCheck(ok,message) {
  if (!ok) throw new LibraryError("damaged",message);
}

export function resourceLabel({entry,file}) {
  const kind=entry[11]>>>6, offset=kind===1 ? 20 : 40;
  const name=kind===2 ? "Micro Presets" : new TextDecoder().decode(file.subarray(offset,offset+20))
    .split("\0")[0].replace(/[^ -~]/g,"?").trim() || (kind ? "IR" : "LLFX");
  return name+" (ID 0x"+u32(entry,0).toString(16).padStart(8,"0")+", v"+u32(entry,4)+")";
}

function directoryFormat(v2,expanded,packed,six) {
  const slots=expanded ? 144 : v2 ? 114 : 78, width=v2 ? 20 : 40;
  const offset=12+slots*width, end=six ? 3380 : (offset+slots+2+3)&~3;
  const magic=six ? 0x3642494c : packed ? 0x3542494c : expanded ? 0x3442494c : v2 ? 0x3342494c : 0x3242494c;
  return {slots,width,offset,end,magic};
}

function directoryCopies(page,{magic,end},strict=false) {
  let dir, recognized=false;
  for (const candidate of [page(0),page(1)]) {
    if (u32(candidate,0)!==magic) continue;
    recognized=true;
    if ((u32(candidate,4)^u32(candidate,8))!==-1 ||
        crc16(candidate.subarray(4,end))!==u32(candidate,end)) continue;
    if (magic===0x3642494c)
      libraryCheck(u32(candidate,3044)===0x01900601 && u32(candidate,4)>0 && u32(candidate,4)<=0x3fffffff,"Unknown LIB6 schema.");
    if ((strict || magic===0x3642494c) && dir && u32(dir,4)===u32(candidate,4))
      libraryCheck(equal(dir.subarray(0,end),candidate.subarray(0,end)),"Ambiguous library directory.");
    if (!dir || ((u32(candidate,4)-u32(dir,4))|0)>0) dir=candidate;
  }
  return {dir,recognized};
}

// Inspection only. Look at both physical roots, even when the application
// is unreadable or describes a different generation from the stored data.
export function snapshotDirectory(raw) {
  libraryCheck(raw.length===0x100000,"Expected a full 1 MiB snapshot.");
  let result, recognized=false;
  for(let gen=2;gen<=6;gen++) {
    const format=directoryFormat(gen>=3,gen>=4,gen>=5,gen===6);
    const page=i=>sector(raw,gen===2 ? 64+i : physical(i));
    const copy=directoryCopies(page,format,true);
    recognized ||= copy.recognized;
    if(!copy.dir) continue;
    libraryCheck(!result,"Conflicting library generations in this snapshot.");
    result={layout:"LIB"+gen,dir:copy.dir,
      owners:copy.dir.subarray(format.offset,format.offset+(gen===6 ? 150 : format.slots+2))};
    libraryCheck(!result.owners[0] && !result.owners[1] && result.owners.every(x=>
      x<=format.slots || gen>=5 && x===255 || gen===6 && x===254),"Invalid library allocation.");
  }
  libraryCheck(result || !recognized,"Neither directory copy passed revision and CRC checks.");
  return result;
}

export function readDirectory(raw,v2,expanded=false,packed=false,lib6Pages=null) {
  const format=directoryFormat(v2,expanded,packed,!!lib6Pages);
  const {slots,width,offset}=format;
  const page=i=>sector(raw,lib6Pages ? lib6Pages[i] : v2 ? physical(i) : 64+i);
  let {dir,recognized}=directoryCopies(page,format);
  let state="valid";
  if (!dir && !v2 && !recognized) {
    dir=importPairs(raw,offset);
    if (dir) state="legacy";
  }
  if (!dir) {
    if (recognized) throw new LibraryError("damaged","Neither directory copy passed revision and CRC checks.");
    const blank=p=>p.every(x=>x===255);
    if (!blank(page(0)) || !blank(page(1)))
      throw new LibraryError("unknown","The browser cannot identify this library format.");
    for (let i=2;i<slots+2;i++) if (!blank(page(i)))
      throw new LibraryError("missing","Library data exists without a directory.");
    state="uninitialized";
    dir=new Uint8Array(4096);
  }
  const owners=dir.subarray(offset,offset+(lib6Pages ? 150 : slots+2));
  libraryCheck(!owners[0] && !owners[1] && owners.every(x=>x<=slots || packed && x===255 || lib6Pages && x===254),"Invalid library allocation.");
  const files=new Map();
  const shared=new Map();
  let bytes=0;
  for (let i=0;i<slots;i++) {
    const entry=dir.subarray(12+i*width,32+i*width);
    const id=u32(entry,0), size=u16(entry,16), legacy=packed ? 0 : entry[18];
    const kind=packed ? entry[11]>>>6 : entry[19], key=kind+"/"+id;
    const tail=packed ? size%3840 : 0, tailSector=packed ? entry[18] : 0;
    const tailOffset=packed ? entry[19]*16 : 0;
    const blocks=[];
    owners.forEach((owner,s)=>{if(owner===i+1) blocks.push(s);});
    if (!id && !blocks.length && !(packed && (size || tailSector || tailOffset))) continue;
    libraryCheck(id && !files.has(key) && size>=68 && size<=65534 && kind<=2 && legacy<=1 &&
      (packed ? Math.floor(size/3840) : Math.ceil((size+legacy*256)/3840))===blocks.length,"Invalid library entry "+i);
    const file=new Uint8Array(size);
    let at=0;
    for (const s of blocks) {
      const start=at ? 0 : legacy*256;
      const data=page(s).subarray(start,Math.min(3840,start+size-at));
      file.set(data,at);
      at+=data.length;
    }
    if (packed) {
      if (tail) {
        const used=shared.get(tailSector) ?? [];
        const end=tailOffset+Math.ceil(tail/16)*16;
        libraryCheck(tailSector>=2 && owners[tailSector]===255 && end<=3840 &&
          used.every(([start,stop])=>tailOffset>=stop || start>=end),"Invalid shared library page.");
        shared.set(tailSector,[...used,[tailOffset,end]]);
        file.set(page(tailSector).subarray(tailOffset,tailOffset+tail),at);
      } else libraryCheck(!tailSector && !tailOffset,"Unexpected library tail.");
    }
    const magic=u32(file,0), label=resourceLabel({entry,file});
    libraryCheck(crc32(file.subarray(0,-4))===u32(entry,12) && u32(file,size-4)===u32(entry,12),
      label+" · CRC32 checksum mismatch at entry "+i);
    libraryCheck(kind===0 ? magic===0x58464c4c && u32(file,12)===id && u32(file,16)===u32(entry,4) :
      kind===1 ? magic===0x3152494c && u16(file,6)+1===id : [0x3155504d,0x3255504d].includes(magic),
      label+" · File header or identity mismatch at entry "+i);
    files.set(key,{entry,file,i});
    bytes+=size;
  }
  if (packed) libraryCheck(owners.every((owner,i)=>owner!==255 || shared.has(i)),"Unreferenced shared library page.");
  return {state,owners,files,bytes,revision:u32(dir,4),...(lib6Pages ? {dir} : {})};
}

// Pure transformation on a private copy. The actual USB writer additionally
// checks the source, device identity, allowed extents and transaction pin.
export function expandLibrary(raw,fromV2=false,clean=false,packed=false) {
  check(!packed || clean,"LIB5 requires Clean Install.");
  const old=clean ? {files:new Map(),owners:new Uint8Array(146),revision:0} : readDirectory(raw,fromV2);
  const target=new Uint8Array(raw);
  if (clean) {
    target.fill(255,0x48000,0xa3000);
    for (const i of resources) sector(target,i).fill(255);
  }
  for (const i of extra) sector(target,i).fill(255);
  if (!fromV2) {
    for (const i of resources) sector(target,i).fill(255);
    for (let s=2;s<8;s++) if (old.owners[s]) sector(target,physical(s)).set(sector(raw,64+s).subarray(0,3840));
  }
  const dir=new Uint8Array(3044), view=new DataView(dir.buffer);
  view.setUint32(0,packed ? 0x3542494c : 0x3442494c,true);
  view.setUint32(4,old.revision,true);
  view.setUint32(8,~old.revision,true);
  for (const {entry,i} of old.files.values()) dir.set(entry,12+20*i);
  dir.set(old.owners,2892);
  view.setUint32(3040,crc16(dir.subarray(4,3040)),true);
  for (const s of [0,1]) sector(target,physical(s)).set(dir);
  const next=readDirectory(target,true,true,packed);
  for (const [key,{file}] of old.files) check(equal(next.files.get(key).file,file),"Migration mismatch.");
  return target;
}
