// SPDX-License-Identifier: GPL-3.0-only
import {crc16,sha256hex} from "./pxpkg.js";
import {verifiedArchive,inspectDevice} from "./recovery.js";
import {backupHead,knownHead,lib5Factory,nativeFactory,
        readSnapshot,settings,targets} from "./stock-plan.js";

export const EB=0xeb6014;
export const diagnosticVersion="27.2";
const prefix="32c2186875342fe1c89c537a6429590ca92b9b3151c1e5e6db4a54e4a72be957";
const continuation="53d670ce90e2d651913b2417f8c10ea611db6277c5700873502e6818fe3652f8";
const blank=p=>p.every(v=>v===255);
const same=(p,q)=>p.length===q.length && p.every((v,i)=>v===q[i]);
const hex=(v,n=5)=>"0x"+v.toString(16).padStart(n,"0").toUpperCase();
const check=(value,message)=>{if(!value) throw Error(message);};
const view=p=>new DataView(p.buffer,p.byteOffset,p.byteLength);
// The shared validators use slice() to copy before decoding. Node Buffers
// override slice() to alias the original, so always use a plain typed view.
const bytesView=p=>new Uint8Array(p.buffer,p.byteOffset,p.byteLength);

export function checkChip(id) {
  check([EB,0x856014,0xef4014,0xc84014,0xc22014].includes(id),"Unsupported NOR JEDEC "+hex(id,6));
}

// Vendor V20 rewrites the outer 32 bytes. Admit only the observed padding,
// even if a different residue and a new CRC would make another legal JLFS head.
function loader(p,a,n) {
  const d=view(p);
  return d.getUint16(0,true)===crc16(p.subarray(2,32)) && d.getUint16(2,true)===65535 &&
    d.getUint32(4,true)===a && d.getUint32(8,true)===n && d.getUint32(12,true)===0xffffff41 &&
    same(p.subarray(16,32),new TextEncoder().encode("LOADER.BIN\0SHA-2"));
}

const factoryStart=0xba000, savedVM=0xbd000, restartAt=0xbcf00;
const restartSize=80, lengthField=0x2c;
const referenceLength=173;
// Full unbound factory windows with a 173-byte VM journal. Only the
// restart length and the CRC16 that covers it can vary.
const stagedHash=new Map([
  ["da97cebbf398144a75e66afec41ae29086287d6d4902db3fd73afeac08ec470b",nativeFactory],
  ["75cdd3eb0955630bfa2a4d2b660a7887502d1d3b39ed806819763c8e44ec9b48",lib5Factory]
]);

async function factoryService(raw) {
  const window=new Uint8Array(raw.subarray(factoryStart,savedVM));
  const record=window.subarray(restartAt-factoryStart,restartAt-factoryStart+restartSize);
  const fields=view(record);
  fields.setUint32(lengthField,referenceLength,true);
  fields.setUint16(0,crc16(record.subarray(2)),true);
  const service=stagedHash.get(await sha256hex(window));
  check(service,"Unsupported migration service or restart record at 0xBA000");
  return service;
}

function journalLength(sector) {
  const d=view(sector);
  check(d.getUint32(0,true)===0x55aaaa55,"Missing VM journal header");
  let end=4;
  while(end+4<=sector.length && d.getUint32(end,true)!==0xffffffff) {
    // Low byte of the value's CRC16, then a 12-bit key and 12-bit length.
    const n=d.getUint32(end,true)>>>20, next=end+4+n;
    check(n && next<=sector.length,"Invalid VM journal record length");
    check((crc16(sector.subarray(end+4,next))&255)===sector[end],"Invalid VM journal record checksum");
    end=next;
  }
  check(blank(sector.subarray(end)),"Non-erased data after VM journal");
  return end;
}

export async function inspectV20(raw,log=()=>{}) {
  raw=bytesView(raw);
  check(raw.length===0x100000 && await knownHead(raw)===0x4000,"Unconfirmed Legacy SPL");
  check(await sha256hex(raw.subarray(0,0xa5000))===targets[20].imageSHA,"Unconfirmed V20 flash.bin");
  log("Factory OS · Stock V20 (Legacy)");
  const sector=a=>raw.subarray(a,a+4096);
  const staged=!blank(raw.subarray(factoryStart,savedVM));
  const vm=staged || !blank(sector(savedVM)) ? savedVM : 0xa5000;
  let failure;
  async function report(label,validate) {
    try {
      const value=await validate();
      log(label+" · "+(value ?? "valid"));
      return value;
    } catch (error) {
      failure ??= error;
      log(label+" · failed ("+error.message+")");
    }
  }
  const service=await report("Factory service",()=>staged?factoryService(raw):"none (direct backup)");
  const length=await report("VM journal length (bytes)",()=>journalLength(sector(vm)));
  if(staged) {
    const record=raw.subarray(restartAt,restartAt+restartSize), fields=view(record);
    const savedLength=fields.getUint32(lengthField,true), crc=fields.getUint16(0,true);
    log("Restart VM length (bytes) · "+savedLength);
    await report("Restart CRC16",()=>{
      check(crc===crc16(record.subarray(2)),"Invalid restart record CRC16");
    });
    // Stock retires the request by clearing this field.
    if(crc===0) await report("Restart record",()=>check(false,"Retired restart record"));
    if(length!==undefined) await report("Restart VM length match",()=>{
      check(savedLength===length,"Restart record VM length mismatch");
    });
  } else {
    log("Restart VM length · not applicable");
    log("Restart CRC16 · not applicable");
  }
  await report("Calibration, BTIF and protected layout",()=>{
    check(backupHead(raw,staged?undefined:0xa5000)===vm,"Missing saved RF at 0xBD000");
  });
  await report("Settings",()=>settings(raw));
  await report("Other OTA requests",()=>{
    for(let p=0x1f00;p<0xff000;p+=4096) {
      if(staged && p===restartAt) continue;
      const r=raw.subarray(p,p+restartSize);
      check(view(r).getUint16(6,true)!==0x5441 || view(r).getUint16(0,true)!==crc16(r.subarray(2)),
        "Pending OTA at "+hex(p));
    }
  });
  const ordinary=a=>blank(sector(a)) || (length!==undefined && same(sector(a),sector(vm)));
  const unknown=a=>"Unknown VM data at "+hex(a);
  await report("Other VM sectors",()=>{
    for(let a=0xa5000;a<0xb7000;a+=4096) check(ordinary(a),unknown(a));
  });
  const fragments=![0xb7000,0xb8000,0xb9000].every(ordinary);
  await report("OTA fragments",async()=>{
    if(!fragments) return "none";
    for(const a of [0xb7000,0xb8000]) {
      const p=sector(a);
      check(loader(p,a,19969) && await sha256hex(p.subarray(32))===prefix,unknown(a));
    }
    check(await sha256hex(sector(0xb9000))===continuation,unknown(0xb9000));
    return "B7000 + B8000 + B9000 match the V20 vendor pattern";
  });
  if(failure) throw failure;
  return {service:staged?service:undefined,fragments,vm};
}

export async function analyze(bytes,log=()=>{}) {
  bytes=bytesView(bytes);
  const raw=await verifiedArchive(bytes), chip=view(bytes).getUint32(8,true);
  log("JEDEC ID · "+hex(chip,6));
  log("NOR size · 1 MiB (CNOR0001 SHA-256 verified)");
  checkChip(chip);
  check(await knownHead(raw)===0x4000,"Unsupported native profile");
  if(await sha256hex(raw.subarray(0,0xa5000))===targets[20].imageSHA)
    return inspectV20(raw,log);
  const info=await inspectDevice(bytes);
  check(info.layout==="LIB5","Unknown or interrupted application. Keep the original safety copy.");
  log("Factory OS · none (COMPUTE Legacy LIB5)");
  const snapshot=await readSnapshot(bytes,"",[]);
  check(!snapshot.staged && snapshot.layout==="LIB5","Expected direct Legacy LIB5 backup");
  log("Factory service · none (direct backup)");
  log("VM journal length · not checked (Legacy LIB5)");
  log("Restart VM length and CRC16 · not applicable");
  log("Calibration, BTIF and protected layout · valid");
  log("OTA fragments · not applicable (B7000–B9FFF owned by LIB5)");
}
