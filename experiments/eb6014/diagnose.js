// SPDX-License-Identifier: GPL-3.0-only
import {crc16,sha256hex} from "./pxpkg.js";
import {verifiedArchive,inspectDevice} from "./recovery.js";
import {backupHead,knownHead,lib5Factory,nativeFactory,
        readSnapshot,settings,targets} from "./stock-plan.js";

export const EB=0xeb6014;
const prefix="32c2186875342fe1c89c537a6429590ca92b9b3151c1e5e6db4a54e4a72be957";
const continuation="53d670ce90e2d651913b2417f8c10ea611db6277c5700873502e6818fe3652f8";
const blank=p=>p.every(v=>v===255);
const same=(p,q)=>p.length===q.length && p.every((v,i)=>v===q[i]);
const hex=(v,n=5)=>"0x"+v.toString(16).padStart(n,"0").toUpperCase();
const check=(value,message)=>{if(!value) throw Error(message);};
const view=p=>new DataView(p.buffer,p.byteOffset,p.byteLength);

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

// Full factory window includes body, erased gaps, pin and every request byte.
// The two hashes are for an unbound V20 operation, never a live Resume.
const stagedHash=new Map([
  ["da97cebbf398144a75e66afec41ae29086287d6d4902db3fd73afeac08ec470b",nativeFactory],
  ["75cdd3eb0955630bfa2a4d2b660a7887502d1d3b39ed806819763c8e44ec9b48",lib5Factory]
]);
export async function inspectV20(raw,log=()=>{}) {
  check(raw.length===0x100000 && await knownHead(raw)===0x4000,"Unconfirmed Legacy SPL");
  check(await sha256hex(raw.subarray(0,0xa5000))===targets[20].imageSHA,"Unconfirmed V20 flash.bin");
  const sector=a=>raw.subarray(a,a+4096);
  const staged=!blank(raw.subarray(0xba000,0xbd000));
  const vm=backupHead(raw,staged?undefined:0xa5000);
  settings(raw);
  let service;
  if(staged) {
    service=stagedHash.get(await sha256hex(raw.subarray(0xba000,0xbd000)));
    check(service,"Unsupported migration service or restart record at 0xBA000");
    log("Staged backup · "+service);
    check(vm===0xbd000 && blank(raw.subarray(0xbcd00,0xbcd40)),"Missing saved RF or transaction already started");
  } else log("Direct V20 layout · no staged service");
  // Check all candidates for active requests before classifying stale fragments.
  for(let p=0x1f00;p<0xff000;p+=4096) {
    if(staged && p===0xbcf00) continue;
    const r=raw.subarray(p,p+80);
    check(view(r).getUint16(6,true)!==0x5441 || view(r).getUint16(0,true)!==crc16(r.subarray(2)),
      "Pending OTA at "+hex(p));
  }
  const ordinary=a=>blank(sector(a)) || same(sector(a),sector(vm));
  const unknown=a=>"Unknown VM data at "+hex(a);
  for(let a=0xa5000;a<0xb7000;a+=4096) check(ordinary(a),unknown(a));
  const fragments=![0xb7000,0xb8000,0xb9000].every(ordinary);
  if(fragments) {
    for(const a of [0xb7000,0xb8000]) {
      const p=sector(a);
      check(loader(p,a,19969) && await sha256hex(p.subarray(32))===prefix,unknown(a));
    }
    check(await sha256hex(sector(0xb9000))===continuation,unknown(0xb9000));
  }
  log("OTA fragments · "+(fragments?"B7000 + B8000 + B9000 match modeled vendor pattern":"none"));
  log("Legacy V20 · RF records, BTIF, settings and boot checks passed");
  return {service,fragments,vm};
}

export async function analyze(bytes,log) {
  const raw=await verifiedArchive(bytes), chip=view(bytes).getUint32(8,true);
  log("CNOR0001 · SHA-256 verified · 1 MiB · JEDEC "+hex(chip,6));
  checkChip(chip);
  check(await knownHead(raw)===0x4000,"Unsupported native profile");
  if(await sha256hex(raw.subarray(0,0xa5000))===targets[20].imageSHA)
    return inspectV20(raw,log);
  const info=await inspectDevice(bytes);
  check(info.layout==="LIB5","Unknown or interrupted application. Keep the original safety copy.");
  const snapshot=await readSnapshot(bytes,"",[]);
  check(!snapshot.staged && snapshot.layout==="LIB5","Expected direct Legacy LIB5 backup");
  log(info.info+" · direct backup · B7000–B9FFF owned by LIB5");
}
