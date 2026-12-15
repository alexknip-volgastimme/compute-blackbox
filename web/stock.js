// SPDX-License-Identifier: GPL-3.0-only
import {UPGRADE,Updater} from "./pxota.js?v=universal-1";
import {stockID,loaderID,usbID,targets,targetFor,firmwareURL,officialImage,serviceImage,stockPlan} from "./stock-plan.js?v=universal-1";
import {factoryBank,editorURL,fetchEditor} from "./stock-assets.js";
import {verifyFactorySounds} from "./stock-sounds.js";
import {backupDevice} from "./recovery.js?v=universal-1";
import {storageRequest} from "./llfx.js?v=nor-dump-01";
import {selectedLink,opBackup,capabilities,handoff} from "./stock-midi.js?v=universal-1";
import {makeBackup,parseBackup} from "./storage.js?v=m12-adaptive-recovery-01";


const wait=ms=>new Promise(resolve=>setTimeout(resolve,ms));
const check=(ok,message)=>{ if (!ok) throw Error(message); };
const same=(a,b)=>a.length===b.length && a.every((v,i)=>v===b[i]);

async function source(file) {
  if (file) {
    check(file.size<=2<<20,"FWSC exceeds the size limit.");
    return officialImage(new Uint8Array(await file.arrayBuffer()));
  }
  let bytes;
  try {
    const response=await fetch(firmwareURL,{credentials:"omit",referrerPolicy:"no-referrer",
      signal:AbortSignal.timeout(20000)});
    check(response.ok && Number(response.headers.get("content-length"))===700436);
    bytes=new Uint8Array(await response.arrayBuffer());
  } catch {
    throw Error("Automatic download unavailable. Download V20 and M-EFCS ZIP using the links, then select both files.");
  }
  return officialImage(bytes);
}

async function files(fw,assets,service) {
  const image=await source(fw);
  if (!assets.length) {
    try { assets=[await fetchEditor()]; }
    catch { throw Error("Download the M-EFCS Windows ZIP and select it here. No installation needed."); }
  }
  const bank=await factoryBank(assets);
  const response=await fetch(service===usbID ? "./stock-usb-020.bin" : "./stock-020.bin",{cache:"no-store"});
  check(response.ok,"Recovery service unavailable.");
  const ufw=await serviceImage(new Uint8Array(await response.arrayBuffer()),service);
  return {image,bank,ufw};
}

async function save(handle,bytes) {
  const stream=await handle.createWritable();
  try { await stream.write(bytes); await stream.close(); }
  catch (e) { await stream.abort().catch(()=>{}); throw e; }
  const readback=new Uint8Array(await (await handle.getFile()).arrayBuffer());
  check(same(bytes,readback),"Backup file did not verify. Restore cancelled.");
  return readback;
}

const errors=["","Device or layout mismatch","Invalid service","Read failed","Device data changed",
  "V20 or AM4 checksum mismatch","Staging area mismatch","Temporary service verification failed",
  "Transfer interrupted or corrupted","Sector verification failed","Final readback failed","Temporary service cleanup failed"];

async function capture(device,progress) {
  const link=await selectedLink(device);
  try {
    check(["nor","usb"].includes(await capabilities(link,device.id)),"NOR read access changed.");
    return (await backupDevice(link,(_,size,pass,n)=>progress((pass+n/size)/2))).bytes;
  } finally { link.close(); }
}

async function userBackup(device,file,progress) {
  const link=await selectedLink(device);
  try {
    const route=await capabilities(link,device.id);
    check(route===device.route,"Firmware capabilities changed. Reconnect.");
    if (route==="editor") {
      const bytes=await opBackup(link,device.id,p=>progress(2+7*p,"Reading and checking all 52 editor slots…"));
      await save(await file("op-presets.json"),bytes);
    } else if (route==="store") {
      const data=await makeBackup(link,msg=>progress(3,msg));
      const saved=await save(await file("compute-backup"),new Uint8Array(await data.arrayBuffer()));
      await parseBackup(new Blob([saved]));
    } else {
      throw Error("No verified staging protocol.");
    }
  } finally { link.close(); }
}

// The compatible app first pulls both header blocks, checks the loader,
// then rereads it before erasing its own reserved scratch. No flash.bin.
export function stageGuard(size) {
  const requests=[0,512,1024,1024].map(addr=>[addr,512]);
  for (let i=1056;i<size;i+=512) requests.push([i,Math.min(512,size-i)]);
  requests.push([0xe0000000,8]);
  let step=0;
  return ({addr,len,fl})=>{
    const matches=pair=>pair && pair[0]===addr && pair[1]===len;
    if (!fl && matches(requests[step])) ++step;
    else check(!fl && matches(requests[step-1]),"Unexpected OTA staging sequence. Reconnect and check the pedal.");
  };
}

async function startService(updater,device,ufw,progress) {
  const next=handoff(updater,device);
  const link=await selectedLink(device);
  try {
    check(await capabilities(link,device.id)===device.route,"Firmware capabilities changed. Reconnect.");
    check(link.send(UPGRADE),"USB disconnected.");
    await wait(updater.t.afterUpgrade);
    const first=await updater.serve(link,ufw,0xe0000000,updater.t.step1Idle,
      n=>progress(24+Math.min(3,n/10),"Starting the temporary USB MIDI service…"),stageGuard(ufw.length));
    check(first.finished,"Service interrupted. Reconnect and use Restore Stock again.");
  } finally { link.close(); }
  await wait(updater.t.afterStep1);
  return next(usbID,updater.t.loaderWait);
}

async function leave(device) {
  const link=await selectedLink(device);
  try {
    check(await capabilities(link,device.id)==="usb","Temporary service unavailable.");
    await storageRequest(link,62,0x5354);
    await wait(1000);
  } finally { link.close(); }
}

async function verify(device,progress) {
  await verifyFactorySounds({find:async match=>match(device.id) && {link:await selectedLink(device)}},
    p=>progress(90+10*p,"Reading back 20 amps, 20 cabinets and 80 presets…"));
  progress(100,"Black Box V20 answered. All 120 factory sounds match M-EFCS. Check the audio on the pedal.");
}

async function restore({selected,updater:base,file,fw,assets,backup,progress,version}) {
  const updater=new Updater(base.access,base.log,base.t);
  const profile=targetFor(version);
  const {route}=selected;
  if (route==="verify") return verify(selected,progress);
  const resume=route==="resume" || route==="usb";
  const direct=route==="nor";
  check(resume || direct || ["editor","store"].includes(route),"Unsupported device or layout.");
  progress(1,"Checking service, official firmware and factory sounds…");
  const {image,bank,ufw}=await files(fw,assets,route==="resume" ? loaderID : usbID);
  let service=selected, archive,transfer;
  if (resume && (backup || route==="resume")) {
    check(backup?.size===0x10002c,"Select the .compute-device file saved at the start of this restore.");
    archive=new Uint8Array(await backup.arrayBuffer());
  } else if (direct) {
    archive=await save(await file("compute-device"),await capture(selected,
      p=>progress(2+11*p,"Backing up and verifying 1 MiB…")));
    transfer=await stockPlan(archive,image,bank,ufw,version);
    if (!confirm("Experimental · Restore Black Box V20? This erases the current firmware, effects, presets and user data. Keep power and USB connected.")) return false;
    const fresh=await capture(selected,p=>progress(13+11*p,"Checking that the pedal has not changed…"));
    check(same(fresh,archive),"NOR changed since backup. Start again with the same pedal.");
    service=await startService(updater,selected,ufw,progress);
  } else {
    if (!resume) {
      await userBackup(selected,file,progress);
      if (!confirm("Start the temporary USB service? The verified local backup contains "+
        ({editor:"52 presets",store:"modules, presets and settings"})[route]+
        ". This firmware must use its 20 KiB OTA scratch before the full NOR can be read. The app stays in place. Stock installation needs a separate confirmation.")) return false;
      service=await startService(updater,selected,ufw,progress);
    }
    archive=await save(await file("compute-device"),await capture(service,
      p=>progress(27+10*p,"Saving and verifying 1 MiB including the temporary service…")));
  }
  if (!transfer) {
    const continuing=resume && !!backup;
    transfer=await stockPlan(archive,image,bank,ufw,version,!continuing);
    if (!confirm("Experimental · "+(continuing?"Resume":"Restore")+" Black Box V20? This erases firmware, effects, presets and user data. Keep power and USB connected.")) {
      if (!continuing) await leave(service);
      return false;
    }
    if (!continuing) {
      const fresh=await capture(service,p=>progress(37+7*p,"Checking that the pedal has not changed…"));
      check(same(fresh,archive),"NOR changed since backup. Start again with the same pedal.");
    }
  }
  const next=handoff(updater,service);
  const link=await selectedLink(service);
  try {
    check(await capabilities(link,service.id)===(route==="resume"?"resume":"usb"),"Service changed.");
    const result=await updater.write({link,id:service.id},transfer,(_,n)=>progress(45+Math.min(43,n*43/3571),
      n<1804 ? "Verifying the device and transfer…" : "Writing and checking V20 and the factory bank…"));
    check(result.finished,(errors[result.refused] || "Transfer stopped")+". Keep power connected. Reconnect and select Restore Stock with the original backup.");
  } finally { link.close(); }
  progress(89,"Waiting for Black Box V20 to restart…");
  await wait(updater.t.afterWrite);
  await verify(await next(profile.product,updater.t.backWait),progress);
}

export function stockUI($,run) {
  $("stock-fw-link").href=firmwareURL;
  $("stock-am4-link").href=editorURL;
  $("stock-blocked").textContent=targets[23].blocked;
  $("stock-card").hidden=false;
  $("stock-leave").onclick=()=>run(async ({selected,lock})=>{
    try {
      check(selected.route==="usb","Connect the temporary USB service.");
      await lock(()=>leave(selected));
      $("stock-message").textContent="Service cancelled. Reconnect to check the original firmware.";
    } catch { $("stock-message").textContent="Cannot confirm cancellation. Reconnect and resume with the original backup."; }
  });
  $("stock-go").onclick=()=>run(async context=>{
    const route=context.selected.route;
    const progress=(value,message)=>{
      $("stock-progress").hidden=value===0;
      $("stock-bar").style.width=value.toFixed(1)+"%";
      $("stock-progress").setAttribute("aria-valuenow",value.toFixed(1));
      $("stock-message").textContent=message;
    };
    try {
      const version=$("stock-version").value;
      targetFor(version);
      progress(0,"Preparing…");
      const backup=route==="usb" || route==="resume" ? $("stock-backup").files[0] : null;
      let file;
      if (route!=="verify" && route!=="resume" && !backup) {
        check(window.showDirectoryPicker,"Use desktop Chrome or Edge to save and verify the backup.");
        const folder=await window.showDirectoryPicker({mode:"readwrite",id:"compute-backups"});
        const base="BlackBox-"+Date.now()+"-"+crypto.randomUUID().slice(0,8);
        file=extension=>folder.getFileHandle(base+"."+extension,{create:true});
      }
      const ok=await context.lock(()=>restore({...context,file,progress,version,fw:$("stock-fw").files[0],
        assets:Array.from($("stock-am4").files),backup}));
      if (ok===false) progress(0,"Stock restore cancelled. Keep your saved backups.");
    } catch (error) {
      if (/download|FWSC|M-EFCS|AM4|ZIP|firmware file/i.test(error.message)) $("stock-local").open=true;
      $("stock-message").textContent=error.name==="AbortError" ? "Cancelled." : error.message;
    }
  });
  return (device,busy)=>{
    const route=device?.route, verify=route==="verify", resume=route==="usb" || route==="resume";
    const hint=device?.problem || ({
      layout:"This firmware reports the newer factory layout. SPL changes are blocked.",
      editor:"We’ll save all 52 presets, then ask permission to start the backup service.",
      store:"We’ll save your user data, then ask permission to start the backup service.",
      nor:"Full backup available. You’ll confirm before any changes.",
      verify:"V20 is installed. Check all 120 factory sounds without changing the pedal.",
      usb:"If writing started, select the original .compute-device file. If it hasn’t started, leave this empty to back up the pedal or return to its current firmware.",
      resume:"Select the original backup to resume."
    })[route];
    $("stock-compatibility").hidden=!hint;
    $("stock-compatibility").textContent=hint || "";
    $("stock-step").textContent=verify ? "Check factory sounds" : resume ? "Continue restore" : "Choose firmware";
    $("stock-target").hidden=$("stock-blocked").hidden=verify || resume;
    $("stock-go").disabled=busy || !route || route==="layout";
    $("stock-go").textContent=verify ? "Verify Stock" : resume ? "Resume restore" : "Restore Stock";
    $("stock-files").hidden=!device || verify || !!device.problem || route==="layout";
    $("stock-version").disabled=busy || resume || verify;
    $("stock-resume").hidden=!resume;
    const toggleLeave=()=>{ $("stock-leave").hidden=route!=="usb" || !!$("stock-backup").files.length; };
    $("stock-backup").onchange=toggleLeave;
    toggleLeave();
    for (const name of ["stock-fw","stock-am4","stock-backup","stock-in","stock-out","stock-pair","stock-leave"]) $(name).disabled=busy;
  };
}
