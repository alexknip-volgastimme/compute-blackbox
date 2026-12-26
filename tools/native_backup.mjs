// SPDX-License-Identifier: GPL-3.0-only
// Strictly offline. Reuse the browser's boot, radio, object and package
// validators. Never accept addresses, executable code or URLs from a backup.
import {readFileSync} from "node:fs";
import {loadBuild} from "../web/catalog.js";
import {nativeStart,readSnapshot,up6,down6,checkStage,serviceImage} from "../web/stock-plan.js";
import {readLibrary} from "../web/lib6.js";
import {ufwEntries} from "../web/pxpkg.js";

globalThis.fetch=async path=>new Response(readFileSync(new URL("../web/"+path,import.meta.url)));
const bytes=new Uint8Array(readFileSync(0));
if (process.argv[2]==="stage") {
  const modern=Number(process.argv[3]), live=new Uint8Array(1<<20);
  if (bytes.length!==0x5000 || ![0,1].includes(modern)) throw Error("Invalid stage.");
  live.set(bytes,0xe0000);
  for (const [name,ids] of [["up6",up6],["down6",down6]]) {
    const path="../web/"+name+"-"+(modern?"modern":"v4")+".bin";
    const ufw=await serviceImage(new Uint8Array(readFileSync(new URL(path,import.meta.url))),ids[modern]);
    try { checkStage(live,ufw,true); } catch { continue; }
    process.stdout.write("verified");
    break;
  }
} else {
  let matched=false;
  const {raw,layout,staged}=await readSnapshot(bytes,"",[]);
  if (staged || !["LIB5","LIB6"].includes(layout) || !bytes.subarray(12,-32).every((x,i)=>x===raw[i]))
    throw Error("A direct, idle LIB5 or LIB6 capture is required.");
  readLibrary(raw,layout);
  const start=nativeStart(raw), end=layout==="LIB6"?0x54000:0x48000;
  for (const version of layout==="LIB6"?["0.8.6-lib6"]:["0.8.5-lib6-proxy","0.8.4-dma","0.8.3-fix"]) {
    const {image}=await loadBuild(version,start===0x6000);
    const app=ufwEntries(image).find(e=>e.type===0 && e.name==="flash.bin");
    if (app?.crcOk && app.len===end && raw.subarray(start,end).every((x,i)=>x===image[app.off+start+i])) {
      process.stdout.write("verified");
      matched=true;
      break;
    }
  }
  if (!matched) throw Error("Unrecognized package.");
}
