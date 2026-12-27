// SPDX-License-Identifier: GPL-3.0-only
// A transaction can outlive the browser. The folder contains no executable
// instructions. Always derive both the target and the pin again from the NOR.
import {sha256hex} from "./pxpkg.js";
import {makeLLB} from "./preset-banks.js";
import {readLibrary} from "./lib6.js";
import {transitionPlan} from "./stock-plan.js?v=backup-089-pono";
import {verifiedArchive} from "./recovery.js?v=editor-081";
const json=value=>new TextEncoder().encode(JSON.stringify(value));
function base64(bytes) {
  let s="";
  for(let i=0;i<bytes.length;i+=8192) s+=String.fromCharCode(...bytes.slice(i,i+8192));
  return btoa(s);
}
async function documentFor(bytes,plan,build) {
  const {logical:l,chosen,layout,service}=plan;
  const raw=await verifiedArchive(bytes);
  const banks=await Promise.all(l.banks.map(async b=>({
    uid:b.uid,index:b.index,selected:b.selected,document:await makeLLB(b.name,b.positions)
  })));
  const content={format:"COMPUTE migration",version:1,layout,service,profile:build.profile,
    firmware:build.version,packageSHA:build.sha256,sourceSHA:await sha256hex(bytes),
    transferSHA:await sha256hex(plan.transfer),targetSHA:await sha256hex(plan.target),chosen,active:l.active,
    prefs:base64(raw.slice(0x9a000,0x9b000)),banks,
    work:l.work ? {...l.work,preset:base64(l.work.preset)} : null,
    files:[...l.files.values()].map(o=>({slot:o.i,entry:base64(o.entry),data:base64(o.file)}))};
  return {content,sha256:await sha256hex(json(content))};
}
export async function saveTransition(folder,base,bytes,plan,build,save) {
  await save(await folder.getFileHandle(base+".compute-device",{create:true}),bytes);
  await saveManifest(folder,base,bytes,plan,build,save);
}
// The LIB6 upgrade has already saved and reread the Full Backup before
// checking compatibility. Never reopen that safety copy for writing.
export async function saveManifest(folder,base,bytes,plan,build,save) {
  const write=async(ext,data)=>save(await folder.getFileHandle(base+"."+ext,{create:true}),data);
  const doc=await documentFor(bytes,plan,build);
  for(const b of doc.content.banks) await write(b.uid+".llb",json(b.document));
  // Publish the manifest last. save() reads back every byte after close.
  await write("migration.json",json(doc));
}
export async function recoverTransition(folder,live,service,build,resolveBuild) {
  for await (const [file,handle] of folder.entries()) {
    if(handle.kind!=="file" || !file.endsWith(".migration.json")) continue;
    try {
      const metadata=await handle.getFile();
      if(metadata.size>2**21) continue;
      const doc=JSON.parse(await metadata.text()), c=doc.content;
      if(await sha256hex(json(c))!==doc.sha256) continue;
      // Only a verified pending migration may use its archived target.
      // Resolve through the pinned catalog, never a path from the folder.
      const candidate=resolveBuild && (c.firmware!==build.version || c.packageSHA!==build.sha256) ?
        await resolveBuild(c.firmware,c.packageSHA) : build;
      if(c.packageSHA!==candidate.sha256) continue;
      const original=await (await folder.getFileHandle(file.slice(0,-15)+".compute-device")).getFile();
      if(original.size!==0x10002c) continue;
      const bytes=new Uint8Array(await original.arrayBuffer());
      const plan=await transitionPlan(bytes,live,service,candidate,c.chosen,true);
      if((await documentFor(bytes,plan,candidate)).sha256===doc.sha256)
        return resolveBuild ? {plan,build:candidate} : plan;
    } catch { /* A closed or damaged transaction in the same folder. */ }
  }
  throw Error("Select the original verified backup folder and the exact firmware package for this pedal.");
}
export function verifyTransition(raw,plan,layout) {
  const same=(a,b)=>a?.length===b?.length && a.every((v,i)=>v===b[i]);
  const expected=readLibrary(plan.target,layout),live=readLibrary(raw,layout);
  if(live.active!==expected.active || live.files.size!==expected.files.size ||
     live.banks.length!==expected.banks.length ||
     [...expected.files].some(([key,o])=>o.i!==live.files.get(key)?.i || !same(o.file,live.files.get(key)?.file)) ||
     expected.banks.some((b,i)=>b.index!==live.banks[i].index || b.selected!==live.banks[i].selected || b.uid!==live.banks[i].uid || b.name!==live.banks[i].name ||
       b.positions.some((p,j)=>p ? !same(p,live.banks[i].positions[j]) : live.banks[i].positions[j])) ||
     !!expected.work!==!!live.work ||
     [[0,layout==="LIB6"?0x54000:0x48000],[0xa3000,0xa4000],[0xa5000,0xa6000],[0xba000,0xbf000],
       [0xdf000,0xe5000],[0xe6000,0xe7000],[0xee000,0xf0000],[0xfd000,0x100000]]
       .some(([a,b])=>!same(plan.target.subarray(a,b),raw.subarray(a,b))) ||
     (expected.work && (!live.work || !same(expected.work.preset,live.work.preset) ||
       live.work.origin!==expected.work.origin || live.work.dirty!==expected.work.dirty)) ||
     !same(plan.target.subarray(0x9a000,0x9b000),raw.subarray(0x9a000,0x9b000)))
    throw Error("Restarted pedal data differs from the migration plan. Keep the original backup.");
}
