// SPDX-License-Identifier: GPL-3.0-only
import {UPGRADE,Updater} from "./pxota.js?v=universal-1";
import {stockID,loaderID,usbID,backupID,checkStage,readSnapshot,backupPlan,targets,targetFor,firmwareURL,officialImage,serviceImage,stockPlan} from "./stock-plan.js?v=backup-1";
import {factoryBank,editorURL,fetchEditor} from "./stock-assets.js";
import {verifyFactorySounds} from "./stock-sounds.js";
import {sha256hex} from "./pxpkg.js?v=recovery-01";
import {verifiedArchive,backupDevice} from "./recovery.js?v=universal-1";
import {storageRequest} from "./llfx.js?v=nor-dump-01";
import {selectedLink,opBackup,capabilities,handoff} from "./stock-midi.js?v=backup-1";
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
  return {image,bank,ufw:await fetchService(service)};
}

async function fetchService(service) {
  const path=service===backupID ? "./backup-usb.bin" : service===usbID ? "./stock-usb-020.bin" : "./stock-020.bin";
  const response=await fetch(path,{cache:"no-store"});
  check(response.ok,"USB service unavailable.");
  return serviceImage(new Uint8Array(await response.arrayBuffer()),service);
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
    check(["nor","usb","writer"].includes(await capabilities(link,device.id)),"NOR read access changed.");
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

async function startService(updater,device,ufw,progress,id=usbID) {
  const next=handoff(updater,device);
  const link=await selectedLink(device);
  try {
    check(await capabilities(link,device.id)===device.route,"Firmware capabilities changed. Reconnect.");
    check(link.send(UPGRADE),"USB disconnected.");
    await wait(updater.t.afterUpgrade);
    const first=await updater.serve(link,ufw,0xe0000000,updater.t.step1Idle,
      n=>progress(24+Math.min(3,n/10),"Starting the temporary USB MIDI service…"),stageGuard(ufw.length));
    check(first.finished,"Service interrupted. Reconnect and retry the operation.");
  } finally { link.close(); }
  await wait(updater.t.afterStep1);
  return next(id,updater.t.loaderWait);
}

async function leave(device) {
  const link=await selectedLink(device);
  try {
    check(["usb","writer"].includes(await capabilities(link,device.id)),"Temporary service unavailable.");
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
  const updater=base;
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

const stagingNotice="The temporary USB service will replace 20 KiB of OTA scratch. Its original bytes cannot be read. The staged backup includes the service. Keep USB and power connected. Continue?";

async function returnToApp(updater,service,original) {
  const next=handoff(updater,service);
  await leave(service);
  if (original) await next(original.id.text,updater.t.backWait);
}

async function fullBackup({selected,updater,file,progress}) {
  const direct=selected.route==="nor", connected=selected.route==="usb";
  check(direct || connected || ["store","editor"].includes(selected.route),"No supported NOR read protocol.");
  let service=selected,reader;
  if (!direct) {
    reader=await fetchService(usbID);
    if (!connected) {
      await userBackup(selected,file,progress);
      if (!confirm(stagingNotice)) return false;
      service=await startService(updater,selected,reader,progress);
    }
  }
  let returnable=!direct && !connected;
  try {
    const start=direct ? 1 : 28;
    const archive=await capture(service,p=>progress(start+(90-start)*p,"Reading 1 MiB twice and checking both passes…"));
    const raw=await verifiedArchive(archive);
    if (!direct) {
      checkStage(raw,reader);
      // A reconnected reader could be in the middle of a stock installation.
      if (connected) await readSnapshot(archive,"",[reader]);
      returnable=true;
    }
    progress(92,"Saving and reading back the archive, BIN and SHA-256…");
    const prefix=direct ? "" : "staged.";
    await save(await file(prefix+"compute-device"),archive);
    const bin=await file(prefix+"bin");
    await save(bin,raw);
    const sum=await sha256hex(raw);
    await save(await file(prefix+"bin.sha256"),new TextEncoder().encode(sum+"  "+bin.name+"\n"));
  } finally {
    if (returnable) {
      progress(97,"Returning to the installed firmware…");
      await returnToApp(updater,service,connected ? null : selected);
    }
  }
  progress(100,direct ? "Full backup verified. Saved .compute-device, BIN and SHA-256. Flash was unchanged." :
    "Staged backup verified. It includes the service in 20 KiB of OTA scratch. Check that the pedal restarted.");
}

async function restoreBackup({selected,updater,file,progress,image,checksum}) {
  const direct=selected.route==="nor", connected=selected.route==="writer";
  check(direct || connected || ["store","editor"].includes(selected.route),"No compatible restore service.");
  check(image && [0x100000,0x10002c].includes(image.size),"Choose a 1 MiB BIN or .compute-device file from this pedal.");
  progress(1,"Checking the backup, layout and USB service checksums…");
  let hash="";
  if (image.size===0x100000) {
    check(checksum?.size<=512,"Choose the original .sha256 file for this BIN.");
    hash=(await checksum.text()).trim().split(/\s+/)[0];
  }
  const [writer,reader]=await Promise.all([fetchService(backupID),fetchService(usbID)]);
  const snapshot=await readSnapshot(new Uint8Array(await image.arrayBuffer()),hash,[reader,writer]);
  let service=selected, before;
  if (!connected) {
    if (direct) {
      before=await save(await file("compute-device"),await capture(selected,
        p=>progress(2+11*p,"Saving a verified rollback backup…")));
      await backupPlan(snapshot,before,writer);
      if (!confirm("Start the temporary USB service in reserved OTA scratch? A verified backup has been saved. You’ll confirm separately before replacing the firmware.")) return false;
      const fresh=await capture(selected,p=>progress(13+11*p,"Checking that the pedal has not changed…"));
      check(same(before,fresh),"The pedal changed after backup. Start again.");
    } else {
      await userBackup(selected,file,progress);
      if (!confirm(stagingNotice)) return false;
    }
    service=await startService(updater,selected,writer,progress,backupID);
  }
  let returnable=!connected;
  try {
    const live=await capture(service,p=>progress(27+10*p,"Checking the physical layout and pedal identity…"));
    const {transfer,resume}=await backupPlan(snapshot,live,writer,true);
    returnable=!resume;
    if (!resume && !direct) await save(await file("staged.compute-device"),live);
    if (before) {
      const current=(await verifiedArchive(live)).slice();
      current.fill(255,0xe0000,0xe5000);
      check(same(current,await verifiedArchive(before)),"Pedal data changed while starting the service.");
    }
    if (!confirm((resume?"Resume":"Restore")+" "+image.name+"? This replaces firmware, presets and user data. "+
      (snapshot.staged?"The service in the backup will be removed. ":"")+"Keep the pedal powered and connected.")) return false;
    const fresh=await capture(service,p=>progress(37+8*p,"Rechecking the pedal before writing…"));
    check(same(live,fresh),"The pedal changed. Reconnect and verify again.");
    const next=handoff(updater,service);
    const link=await selectedLink(service);
    try {
      check(await capabilities(link,service.id)==="writer","Restore service changed.");
      returnable=false;
      const result=await updater.write({link,id:service.id},transfer,(_,n)=>
        progress(45+Math.min(50,n*50/3460),n<1729?"Verifying all sectors…":"Writing and checking sectors…"));
      check(result.finished,"Restore interrupted. Reconnect and choose Restore Backup with the same file.");
    } finally { link.close(); }
    progress(96,"Sectors verified. Waiting for the restored application…");
    await wait(updater.t.afterWrite);
    await next(snapshot.product,updater.t.backWait);
    progress(100,"Restore verified. "+snapshot.product+" answered after restart. Check your presets and audio.");
  } finally {
    if (returnable) await returnToApp(updater,service,connected ? null : selected);
  }
}

export function stockUI($,run) {
  $("stock-fw-link").href=firmwareURL;
  $("stock-am4-link").href=editorURL;
  $("stock-blocked").textContent=targets[23].blocked;
  $("stock-card").hidden=false;
  $("stock-leave").onclick=()=>run(async ({selected,lock})=>{
    try {
      check(["usb","writer"].includes(selected.route),"Connect the temporary USB service.");
      await lock(()=>leave(selected));
      $("stock-message").textContent="Service cancelled. Reconnect to check the original firmware.";
    } catch { $("stock-message").textContent="Cannot confirm cancellation. Reconnect and resume with the original backup."; }
  });
  $("stock-go").onclick=()=>run(async context=>{
    const route=context.selected.route;
    const action=$("device-action").value;
    const stock=action==="stock";
    const progress=(value,message)=>{
      $("stock-progress").hidden=value===0;
      $("stock-bar").style.width=value.toFixed(1)+"%";
      $("stock-progress").setAttribute("aria-valuenow",value.toFixed(1));
      $("stock-message").textContent=message;
    };
    try {
      const version=$("stock-version").value;
      if (stock) targetFor(version);
      progress(0,"Preparing…");
      const backup=stock && (route==="usb" || route==="resume") ? $("stock-backup").files[0] : null;
      let file;
      if (route!=="verify" && route!=="resume" && !backup) {
        check(window.showDirectoryPicker,"Use desktop Chrome or Edge to save and verify the backup.");
        const folder=await window.showDirectoryPicker({mode:"readwrite",id:"compute-backups"});
        const base="BlackBox-"+Date.now()+"-"+crypto.randomUUID().slice(0,8);
        file=extension=>folder.getFileHandle(base+"."+extension,{create:true});
      }
      const options={...context,file,progress,updater:new Updater(context.updater.access,context.updater.log,context.updater.t)};
      const ok=await context.lock(()=>{
        if (action==="full") return fullBackup(options);
        if (action==="backup") return restoreBackup({...options,image:$("image-file").files[0],checksum:$("raw-sha").files[0]});
        return restore({...options,version,fw:$("stock-fw").files[0],assets:Array.from($("stock-am4").files),backup});
      });
      if (ok===false) progress(0,"Cancelled. Keep your saved backups.");
    } catch (error) {
      if (stock && /download|FWSC|M-EFCS|AM4|ZIP|firmware file/i.test(error.message)) $("stock-local").open=true;
      $("stock-message").textContent=error.name==="AbortError" ? "Cancelled." : error.message;
    }
  });
  return (device,busy)=>{
    const route=device?.route, verify=route==="verify", writer=route==="writer";
    const choices=$("device-action");
    if (writer) choices.value="backup";
    if (verify || route==="resume" || (route==="usb" && choices.value==="backup")) choices.value="stock";
    choices.disabled=busy || writer || verify || route==="resume";
    choices.querySelector('[value="backup"]').disabled=route==="usb";
    const stock=choices.value==="stock", full=choices.value==="full";
    const resume=stock && (route==="usb" || route==="resume");
    const available=!!route && route!=="layout";
    const hint=device?.problem || ({
      layout:"Newer factory layout. This installer cannot safely change the SPL or read this device over MIDI.",
      editor:"We’ll save 52 presets before requesting access to 20 KiB of OTA scratch.",
      store:"We’ll save user data first. The temporary service replaces 20 KiB of OTA scratch.",
      nor:full?"Two reads, no Flash writes. Save .compute-device, BIN and SHA-256 together.":"Full backup available. We’ll save it before making changes.",
      verify:"V20 is installed. Check all 120 factory sounds without changing the pedal.",
      usb:full?"This staged backup includes 20 KiB of temporary service data. The pedal will restart.":"If writing started, select the original .compute-device file. Otherwise leave it empty to back up the pedal or return to its current firmware.",
      writer:"Select the same target backup to continue. Return to firmware is possible only before writing starts.",
      resume:"Select the original backup to resume."
    })[route];
    $("stock-compatibility").hidden=!hint;
    $("stock-compatibility").textContent=hint || "";
    $("stock-step").textContent=verify ? "Check factory sounds" : resume || writer ? "Continue restore" : "Choose operation";
    $("stock-target").hidden=$("stock-blocked").hidden=!stock || verify || resume;
    $("stock-go").disabled=busy || !available;
    $("stock-go").textContent=full ? "Full Backup" : !stock ? "Restore Backup" :
      verify ? "Verify Stock" : resume ? "Resume restore" : "Restore Stock";
    $("stock-files").hidden=!stock || !available || verify;
    $("image-files").hidden=stock || full || !available;
    const showHash=()=>{ $("raw-check").hidden=$("image-file").files[0]?.size!==0x100000; };
    $("image-file").onchange=()=>{ $("raw-sha").value=""; showHash(); };
    showHash();
    $("stock-version").disabled=busy || resume || verify;
    $("stock-resume").hidden=!resume;
    const toggleLeave=()=>{ $("stock-leave").hidden=!writer && (route!=="usb" || (stock && !!$("stock-backup").files.length)); };
    $("stock-backup").onchange=toggleLeave;
    toggleLeave();
    for (const name of ["image-file","raw-sha","stock-fw","stock-am4","stock-backup","stock-in","stock-out","stock-pair","stock-leave"]) $(name).disabled=busy;
  };
}
