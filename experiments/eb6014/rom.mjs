// SPDX-License-Identifier: GPL-3.0-only
// Offline damage assessment only. No USB library, device handle or write mode.
// Inputs are independent CNOR0001 captures, never a raw unbound BIN.
import {readFileSync} from "node:fs";
import {pathToFileURL} from "node:url";
import {verifiedArchive} from "../../web/recovery.js";
import {sha256hex} from "../../web/pxpkg.js";
import {officialImage,readSnapshot,targets} from "../../web/stock-plan.js";
import {factoryBank} from "../../web/stock-assets.js";
import {EB,inspectV20} from "../../build/previews/eb6014/diagnose.js";
import {backupHead,settings,noRequests} from "../../build/previews/eb6014/stock-plan.js";

const check=(ok,message)=>{if(!ok) throw Error(message);};
const same=(a,b)=>a.length===b.length && a.every((v,i)=>v===b[i]);
const blank=p=>p.every(v=>v===255);
async function capture(bytes) {
  const raw=await verifiedArchive(bytes);
  const id=new DataView(bytes.buffer,bytes.byteOffset).getUint32(8,true);
  check(id===EB,"Unsupported NOR JEDEC 0x"+id.toString(16).toUpperCase());
  noRequests(raw);
  return raw;
}

export async function planV20(current,own,firmware,assets) {
  const live=await capture(current), before=await capture(own);
  const image=await officialImage(firmware,20), bank=await factoryBank([assets]);
  check(same(live.subarray(0,0x4000),image.subarray(0,0x4000)),"Different boot configuration");
  for(const [a,b] of [[0,0x4000],[0xa5000,0xbf000],[0xfd000,0x100000]])
    check(same(live.subarray(a,b),before.subarray(a,b)),"Device or protected data differs");
  check(blank(live.subarray(0xa6000,0xbd000)),"Occupied VM or recovery service");
  check(backupHead(live)===0xbd000,"Missing local BD000 RF journal");
  settings(live);
  const journal=live.subarray(0xbd000,0xbe000), vm=live.subarray(0xa5000,0xa6000);
  check(blank(vm) || same(vm,journal),"Ambiguous local RF journal");
  const stock=await sha256hex(before.subarray(0,0xa5000))===targets[20].imageSHA;
  check(same(live.subarray(0xe0000,0xe5000),before.subarray(0xe0000,0xe5000)),
    "Changed OTA scratch or interrupted transaction");
  if(stock) await inspectV20(before);
  else {
    check(blank(live.subarray(0xe0000,0xe5000)),"Occupied OTA scratch");
    const source=await readSnapshot(own,"",[]);
    check(!source.staged && source.layout==="LIB5" &&
      await sha256hex(before.subarray(0x4000,0x48000))===
        "3204987a919c66f9cbcf1d248f3685270164afd94ff248fd22e0ec2c2a15858f",
      "Expected a direct 0.8.2-dma Legacy backup");
  }
  for(const a of [0xa3000,0xa4000]) {
    const page=live.subarray(a,a+4096);
    check(same(page,before.subarray(a,a+4096)) &&
      (blank(page) || same(page,image.subarray(a,a+4096))),"Unconfirmed V20 tail at 0x"+a.toString(16));
  }
  const target=live.slice();
  target.set(image.subarray(0x4000),0x4000);
  target.set(journal,0xa5000); // Always from the current pedal, never the backup.
  target.set(bank,0xbf000);
  await inspectV20(target);
  const sectors=[];
  for(let a=0;a<target.length;a+=4096) {
    if(same(target.subarray(a,a+4096),live.subarray(a,a+4096))) continue;
    check((a>=0x4000 && a<0xa5000) || (a===0xa5000 && blank(vm)) ||
      (a>=0xbf000 && a<0xfd000),"Outside V20 dry-run window");
    sectors.push(a);
  }
  // These are differences, not a physical sequence or a writable Plan.
  return {sectors,targetSHA:await sha256hex(target)};
}

if(process.argv[1] && import.meta.url===pathToFileURL(process.argv[1]).href) {
  const args=process.argv.slice(2);
  check(args.length===4 && args.every(a=>!a.startsWith("-")),
    "Dry run only. Expected current.compute-device own.compute-device V20.fwsc M-EFCS.zip");
  const [current,own,fw,zip]=args.map(p=>new Uint8Array(readFileSync(p)));
  const {sectors,targetSHA}=await planV20(current,own,fw,new Blob([zip]));
  console.log("DRY RUN ONLY · EB6014 · V20 factory differences (no write order)");
  console.log(sectors.map(a=>"0x"+a.toString(16)).join(" "));
  console.log("Predicted SHA-256",targetSHA);
}
