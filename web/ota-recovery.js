// SPDX-License-Identifier: GPL-3.0-only
// One ordinary OTA per browser origin. Migration journals remain separate.
// Every mutation runs under the Installer / Editor pedal lock.
import {editorExtensions,storageRequest,dumpNor} from "./llfx.js?v=editor-081";
import {sha256hex,ufwEntries,crc16} from "./pxpkg.js";
import {checkNativeBackup,checkStage} from "./stock-plan.js?v=ota-1";
import {deviceArchive} from "./recovery.js?v=editor-081";
import {matchingLoader} from "./pxota.js?v=ota-1";
import {firmwareVersion} from "./firmware-version.js?v=1";

const key="compute.ordinary-ota.v1";
const check=(ok,message)=>{if (!ok) throw Error(message);};
const ports=d=>[d.inputId,d.outputId];
const same=(a,b)=>a?.length===2 && a.every((v,i)=>v===b[i]);
const changed="Update identity changed. Reconnect the original pedal.";
const missing="No verified update record. Use the original browser profile or Advanced Recovery.";
const pin=b=>({version:b.version,profile:b.profile,product:b.product,build:b.build,sha256:b.sha256});
export function pending() {
  const raw=globalThis.localStorage?.getItem(key);
  if (raw==null) return null;
  const r=JSON.parse(raw);
  check(r && firmwareVersion(r.version) && /^[a-f0-9]{64}$/.test(r.sha256) &&
    ["Legacy","Modern"].includes(r.profile) && r.product===(r.profile==="Modern"?"BlackBox_977":"BlackBox_976") &&
    ["staging","loader","writing","reboot"].includes(r.phase) && r.app?.length===2 &&
    /^[a-f0-9]{12,40}$/.test(r.build) && r.source?.profile===r.profile,missing);
  return r;
}
function persist(r) {
  const data=JSON.stringify(r);
  localStorage.setItem(key,data);
  check(localStorage.getItem(key)===data,"Enable persistent site storage before updating.");
  return pending();
}
function verify(r,b) {
  check(r && Object.entries(pin(b)).every(([k,v])=>v===r[k]),"Resume requires the exact original FWSC and profile.");
}
function current(r) {
  check(JSON.stringify(r)===JSON.stringify(pending()),"Update changed in another tab. Reconnect.");
}
function finish(r) {
  current(r);
  localStorage.removeItem(key);
  check(!pending(),"Could not clear the local update record.");
}
export function loaderData(b) {
  const e=ufwEntries(b.image)?.find(x=>x.type===100);
  check(e?.crcOk && e.len>=136 && e.off>=1024,"Invalid OTA loader.");
  const end=e.off+e.len;
  return {stage:b.image.subarray(e.off-1024,end),
    diagnostic:/UFS[78]OTR1/.test(new TextDecoder().decode(b.image.subarray(e.off+72,e.off+140))),
    crc:crc16(b.image.subarray(e.off+32,end))};
}
export async function status(link,loader=false) {
  if (!loader && !((await editorExtensions(link))&8)) return null;
  const data=await storageRequest(link,9,0x4f54,[],1);
  check(data.length===(loader?20:8),"Unknown OTA status.");
  const v=new DataView(data.buffer,data.byteOffset);
  return {state:data[0],flags:data[1],uid:v.getUint32(2,true),body:v.getUint16(6,true),
    build:new TextDecoder().decode(data.subarray(8)),echo:data.slice(2,8)};
}
function identify(r,d) {
  if (!r) return;
  check(d.id.text===r.product && (r.uid && d.ota ? r.uid===d.ota.uid : same(r.app,ports(d))),changed);
}
export function matches(info,b) {
  return info?.version===b.version && info.build===b.build && info.profile===b.profile &&
    info.layout==="LIB6" && info.abi===b.llfxAbi;
}
export function inspectApp(d,b,r) {
  identify(r,d);
  if (d.ota?.state===1 && d.ota.flags===7 && d.ota.uid)
    return {cancel:true,message:"Application running with an unfinished update. Verify and cancel it to keep this firmware."};
  if (d.ota?.state)
    return {message:"OTA or storage integrity is uncertain. Keep the loader intact. Open Advanced Recovery."};
  if (!r) return {};
  verify(r,b);
  if (matches(d.firmwareInfo,b) && ["writing","reboot"].includes(r.phase) &&
      (!d.ota || d.ota.flags===7)) {
    finish(r);
    return {done:true,message:"Completed · Verified COMPUTE "+b.version+" after restart."};
  }
  return {cancel:true,message:"Application returned. Check and cancel to keep it. If older firmware reports storage unavailable, close Editor and restart the pedal only after confirming the app is running. Then reconnect to Resume."};
}
export async function inspectLoader(link,d,b,r) {
  check(r,missing);
  verify(r,b);
  check(matchingLoader(d.id,b.product),changed);
  const {crc,diagnostic}=loaderData(b);
  let uid=r.uid;
  if (diagnostic) {
    const s=await status(link,true);
    check(s.state===1 && s.flags===1 && s.body===crc && s.build===b.build &&
      s.uid && (!uid || s.uid===uid),changed);
    uid=s.uid;
  } else {
    // Older loaders cannot report a silicon ID. Never switch an observed
    // loader pair, even if a different device has the same product string.
    check(same(r.loader || r.app,ports(d)) || (!r.loader && r.phase==="loader" && d.handoff),changed);
  }
  current(r);
  return persist({...r,uid,loader:ports(d)});
}
export function begin(d,b) {
  check(!pending(),"An update is already pending. Reconnect.");
  check(d.id.text===b.product && d.firmwareInfo?.profile===b.profile &&
    d.firmwareInfo.layout==="LIB6" && (!d.ota || (!d.ota.state && d.ota.uid)),changed);
  return persist({...pin(b),source:d.firmwareInfo,app:ports(d),uid:d.ota?.uid || 0,phase:"staging"});
}
export function guard(updater,b,r,unique) {
  verify(r,b);
  const advance=phase=>{
    current(r);
    r=persist({...r,phase});
  };
  const write=updater.write.bind(updater);
  updater.write=async (d,image,step)=>{
    try {
      check(image===b.image,changed);
      await unique(d);
      r=await inspectLoader(d.link,{...d,handoff:r.phase==="loader" && !r.loader},b,r);
      if (!loaderData(b).diagnostic && ["writing","reboot"].includes(r.phase)) {
        // Old ROM-compatible loaders also answer identity while busy.
        // Serve only the pinned file and only from a new UFW header read.
        const serve=updater.serve.bind(updater);
        let first=true;
        updater.serve=(...args)=>serve(...args,request=>{
          if (first) check(request.addr===0 && request.len===512,
            "Loader is still requesting data. Keep power connected and reconnect.");
          first=false;
        });
      }
      advance("writing");
    } catch (error) { d.link.close(); throw error; }
    return write(d,image,step);
  };
  return step=>{
    if (step==="loader") advance("loader");
    if (step==="reboot") advance("reboot");
  };
}
export async function cancel(link,d,r,load,versions,progress,unique) {
  current(r);
  identify(r,d);
  const s=await status(link);
  check(!s || (s.uid && s.uid===d.ota?.uid && s.state===d.ota.state && s.flags===7),changed);
  const capture=await dumpNor(link,progress);
  const bytes=capture.bytes.slice();
  if (s?.state===1) {
    let found=false;
    for (const version of r ? [r.version] : versions) {
      try {
        const b=await load(version,d.firmwareInfo.profile==="Modern");
        if (r) verify(r,b);
        const {crc,stage}=loaderData(b);
        if (s.body!==crc) continue;
        checkStage(bytes,stage);
        found=true;
        break;
      } catch (error) { if (r) throw error; }
    }
    check(found,"Unrecognized staging data. Recovery was left intact.");
    // Normalize only the checked copy. The pedal retains the loader.
    bytes.fill(255,0xe0000,0xe5000);
  } else check(r && !s?.state,"Unknown transaction.");
  const archive=await deviceArchive({...capture,bytes,sha256:await sha256hex(bytes)});
  check(await checkNativeBackup(archive,load)===d.firmwareInfo.version,changed);
  current(r);
  if (s?.state===1) {
    await unique(d);
    const fresh=await status(link);
    check(fresh?.state===1 && fresh.flags===7 && fresh.uid===s.uid && fresh.body===s.body,changed);
    await storageRequest(link,9,0x4f43,[...s.echo],1);
    const after=await status(link);
    check(after?.uid===s.uid && !after.state && after.flags===7,"Cancel unconfirmed. Reconnect.");
  }
  if (r) finish(r);
}
