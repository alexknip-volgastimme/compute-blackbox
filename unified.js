// SPDX-License-Identifier: GPL-3.0-only
// LIB2/LIB3 → LIB4 transformation from Unified v2.1 (83e016a).
import {crc16,sha256hex} from "./pxpkg.js";
import {crc32} from "./stock-assets.js";
const u32=(bytes,offset)=>new DataView(bytes.buffer,bytes.byteOffset).getUint32(offset,true);
const u16=(bytes,offset)=>new DataView(bytes.buffer,bytes.byteOffset).getUint16(offset,true);
const equal=(a,b)=>a.length===b.length && a.every((v,i)=>v===b[i]);
function check(ok,message) { if (!ok) throw Error(message); }

// Only the 44 complete factory model/IR sectors qualified on the test board.
// Never infer eligibility from erased bytes. No factory payload ships with us.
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
const physical=i=>i<8 ? resources[i] : i<80 ? 64+i : i<116 ? resources[i-72] : extra[i-116];
export async function verifyBank(raw) {
  const bank=new Uint8Array(resources.length*4096);
  resources.forEach((s,i)=>bank.set(sector(raw,s),4096*i));
  check(["e9f360373c8bb4b7edd3d26d4002af2955d977099a30375bc628754e3a7bc72a","e534158d8ec518edc797a5133fc0bef22b59b59b77f0fbfa6a83cb60b05832e1"].includes(await sha256hex(bank)),
        "Unqualified factory resource bank. Keep the legacy layout.");
}

export function readDirectory(raw,v2,expanded=false) {
  const slots=expanded ? 144 : v2 ? 114 : 78, width=v2 ? 20 : 40;
  const offset=12+slots*width, end=(offset+slots+2+3)&~3;
  const page=i=>sector(raw,v2 ? physical(i) : 64+i);
  let dir;
  for (const candidate of [page(0),page(1)]) {
    if (u32(candidate,0)!==(expanded ? 0x3442494c : v2 ? 0x3342494c : 0x3242494c) ||
        (u32(candidate,4)^u32(candidate,8))!==-1 ||
        crc16(candidate.subarray(4,end))!==u32(candidate,end)) continue;
    if (!dir || ((u32(candidate,4)-u32(dir,4))|0)>0) dir=candidate;
  }
  if (!dir && !v2 && raw.subarray(0x40000,0x90000).every(x=>x===255)) dir=new Uint8Array(4096);
  check(dir,"No verified library directory. Repair or initialize on legacy firmware first.");
  const owners=dir.subarray(offset,offset+slots+2);
  check(!owners[0] && !owners[1] && owners.every(x=>x<=slots),"Invalid library allocation.");
  const files=new Map();
  let bytes=0;
  for (let i=0;i<slots;i++) {
    const entry=dir.subarray(12+i*width,32+i*width);
    const id=u32(entry,0), size=u16(entry,16), legacy=entry[18], kind=entry[19], key=kind+"/"+id;
    const blocks=[];
    owners.forEach((owner,s)=>{if(owner===i+1) blocks.push(s);});
    if (!id && !blocks.length) continue;
    check(id && !files.has(key) && size>=68 && size<=65534 && kind<=2 && legacy<=1 &&
      Math.ceil((size+legacy*256)/3840)===blocks.length,"Invalid library entry "+i);
    const file=new Uint8Array(size);
    let at=0;
    for (const s of blocks) {
      const start=at ? 0 : legacy*256;
      const data=page(s).subarray(start,Math.min(3840,start+size-at));
      file.set(data,at);
      at+=data.length;
    }
    const magic=u32(file,0);
    check((kind===0 ? magic===0x58464c4c && u32(file,12)===id && u32(file,16)===u32(entry,4) :
      kind===1 ? magic===0x3152494c && u16(file,6)+1===id : [0x3155504d,0x3255504d].includes(magic)) &&
      crc32(file.subarray(0,-4))===u32(entry,12) && u32(file,size-4)===u32(entry,12),
      "Library checksum or identity mismatch at entry "+i);
    files.set(key,{entry,file,i});
    bytes+=size;
  }
  return {owners,files,bytes,revision:u32(dir,4)};
}

// Pure transformation on a private copy. The actual USB writer additionally
// checks the source, device identity, allowed extents and transaction pin.
export function expandLibrary(raw,fromV2=false) {
  checkVm(raw,false);
  const old=readDirectory(raw,fromV2), target=new Uint8Array(raw);
  for (const i of extra) sector(target,i).fill(255);
  if (!fromV2) {
    for (const i of resources) sector(target,i).fill(255);
    for (let s=2;s<8;s++) if (old.owners[s]) sector(target,physical(s)).set(sector(raw,64+s).subarray(0,3840));
  }
  const dir=new Uint8Array(3044), view=new DataView(dir.buffer);
  view.setUint32(0,0x3442494c,true);
  view.setUint32(4,old.revision,true);
  view.setUint32(8,~old.revision,true);
  for (const {entry,i} of old.files.values()) dir.set(entry,12+20*i);
  dir.set(old.owners,2892);
  view.setUint32(3040,crc16(dir.subarray(4,3040)),true);
  for (const s of [0,1]) sector(target,physical(s)).set(dir);
  const next=readDirectory(target,true,true);
  for (const [key,{file}] of old.files) check(equal(next.files.get(key).file,file),"Migration mismatch.");
  return target;
}
