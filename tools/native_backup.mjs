// SPDX-License-Identifier: GPL-3.0-only
// Strictly offline. Reuse the browser's boot, radio, object and package
// validators. Never accept addresses, executable code or URLs from a backup.
import {readFileSync} from "node:fs";
import {loadBuild} from "../web/catalog.js";
import {checkNativeBackup,up6,down6,checkStage,serviceImage} from "../web/stock-plan.js";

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
  await checkNativeBackup(bytes,loadBuild);
  process.stdout.write("verified");
}
