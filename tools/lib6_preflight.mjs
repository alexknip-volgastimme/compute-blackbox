// SPDX-License-Identifier: GPL-3.0-only
// No USB, network or file writes. Both directions use the actual installer planners.
import {readFileSync as file} from "node:fs";
import {pathToFileURL} from "node:url";
import {sha256hex} from "../web/pxpkg.js";
import {loadBuild} from "../web/catalog.js";
import {deviceArchive,verifiedArchive} from "../web/recovery.js";
import {checkNativeBackup,nativeStart,serviceImage,transitionPlan,up6,down6,stock6} from "../web/stock-plan.js";
import {verifyTransition} from "../web/transition.js";

const local=path=>new Uint8Array(file(new URL("../web/"+path,import.meta.url)));
const require=(ok,message)=>{if(!ok) throw Error(message);};
export async function preflight(source,repeat,profile) {
  const raw=await verifiedArchive(source);
  const modern=nativeStart(raw)===0x6000;
  require(profile===(modern?"Modern":"Legacy"),"Wrong hardware profile");
  const version=await checkNativeBackup(source,loadBuild);
  require(version!=="0.8.6-lib6","Expected LIB5");
  const sha=await sha256hex(source);
  await verifiedArchive(repeat);
  require(sha===await sha256hex(repeat),"Captures differ. Inspect the changes before planning a migration.");
  const jedec=new DataView(source.buffer,source.byteOffset).getUint32(8,true);
  const images={};
  for (const [name,ids] of Object.entries({up6,down6,stock6})) {
    const bytes=local(name+"-"+(modern?"modern":"v4")+".bin");
    images[name]=await serviceImage(bytes,ids[+modern]);
  }
  const to=await loadBuild("0.8.6-lib6",modern),back=await loadBuild(version,modern);
  const up=await transitionPlan(source,repeat,images.up6,to);
  const next=await deviceArchive({bytes:up.target,jedec,sha256:await sha256hex(up.target)});
  require(await checkNativeBackup(next,loadBuild)===to.version,"Target package mismatch");
  const down=await transitionPlan(next,next,images.down6,back);
  // Logical objects, bank positions, settings and protected ranges must
  // match even when a repack changes the physical order of object pages.
  verifyTransition(raw,down,"LIB5");
  return {profile,jedec:jedec.toString(16),source:version,sourceBuild:back.build,archiveSHA256:sha,
    targetBuild:to.build,packageSHA256:to.sha256,services:[up.service,down.service,stock6[+modern]],
    objects:up.logical.files.size,presets:up.logical.banks[0].positions.filter(Boolean).length,
    freePagesLIB6:up.free,returnFreePagesLIB5:down.free,roundTrip:"offline only",writes:0};
}

if (process.argv[1] && import.meta.url===pathToFileURL(process.argv[1]).href) {
  const [profile,a,b]=process.argv.slice(2);
  require(process.argv.length===5 && ["Legacy","Modern"].includes(profile) && a!==b,
    "Usage: node tools/lib6_preflight.mjs Legacy|Modern first.compute-device second.compute-device");
  globalThis.fetch=async path=>new Response(local(path));
  console.log(JSON.stringify(await preflight(new Uint8Array(file(a)),new Uint8Array(file(b)),profile),null,2));
}
