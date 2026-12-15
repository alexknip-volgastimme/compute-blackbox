// SPDX-License-Identifier: GPL-3.0-only
import {UPGRADE,Updater} from "./pxota.js?v=unified-3";
import {migrationPlan,migrationStarted,unifiedID,factoryID,rollbackID,stockID,loaderID,usbID,previousUSB,previousBackup,backupID,checkStage,readSnapshot,backupPlan,targets,targetFor,firmwareURL,officialImage,serviceImage,stockPlan} from "./stock-plan.js?v=unified-3";
import {factoryBank,editorURL,fetchEditor} from "./stock-assets.js?v=restore-6";
import {verifyFactorySounds} from "./stock-sounds.js";
import {sha256hex} from "./pxpkg.js?v=unified-3";
import {verifiedArchive,backupDevice} from "./recovery.js?v=universal-1";
import {storageRequest} from "./llfx.js?v=unified-3";
import {audioBlocked,selectedLink,operationRoute,opBackup,capabilities,handoff} from "./stock-midi.js?v=unified-ports-1";
import {makeBackup,parseBackup} from "./storage.js?v=unified-panel-1";


const wait=ms=>new Promise(resolve=>setTimeout(resolve,ms));
const check=(ok,message)=>{ if (!ok) throw Error(message); };
const same=(a,b)=>a.length===b.length && a.every((v,i)=>v===b[i]);

// Paint the instruction before a blocking browser permission or confirmation.
const painted=()=>new Promise(resolve=>requestAnimationFrame(()=>requestAnimationFrame(()=>resolve())));
async function approve(progress,message) {
  progress(null,message);
  await painted();
  return confirm(message);
}

async function source(file,signal) {
  if (file) {
    check(file.size===700436,"Choose the original V20 FWSC (700436 bytes).");
    return officialImage(new Uint8Array(await file.arrayBuffer()));
  }
  const response=await fetch(firmwareURL,{credentials:"omit",referrerPolicy:"no-referrer",
    signal:signal ? AbortSignal.any([signal,AbortSignal.timeout(20000)]) : AbortSignal.timeout(20000)});
  const size=response.headers.get("content-length");
  check(response.ok && (!size || Number(size)===700436),"V20 download failed.");
  const bytes=new Uint8Array(700436);
  let offset=0;
  for await (const chunk of response.body) {
    check(offset+chunk.length<=bytes.length,"Invalid V20 download.");
    bytes.set(chunk,offset);
    offset+=chunk.length;
  }
  check(offset===bytes.length,"Incomplete V20 download.");
  return officialImage(bytes);
}

// A file choice takes precedence immediately, including during downloads.
function originals($) {
  const cache={};
  return async progress=>{
    const inputs=[$("stock-fw"),$("stock-am4")];
    let controller, changed;
    const onChange=()=>{ controller?.abort(); changed?.(); };
    inputs.forEach(input=>{ input.disabled=false; input.addEventListener("change",onChange); });
    try {
      for (;;) {
        const fw=inputs[0].files[0], assets=Array.from(inputs[1].files);
        const fwKey=fw || null, amKey=assets.length ? assets : null;
        progress(1,"Checking the firmware and factory sounds. You can choose downloaded files above.");
        controller=new AbortController();
        const signal=controller.signal;
        let wake;
        const choice=new Promise(resolve=>{ wake=resolve; });
        changed=wake;
        const load=async(key,keyValue,read)=>{
          const old=cache[key];
          const sameKey=key=== "am4" && keyValue && old?.key ?
            keyValue.length===old.key.length && keyValue.every((file,i)=>file===old.key[i]) : old?.key===keyValue;
          if (old && sameKey) return old.value;
          const value=await read();
          if (!signal.aborted) cache[key]={key:keyValue,value};
          return value;
        };
        const pending=Promise.all([
          load("fw",fwKey,()=>source(fw,signal)),
          load("am4",amKey,async()=>factoryBank(assets.length ? assets : [await fetchEditor(signal)]))
        ]).then(values=>({values}),error=>({error}));
        const result=await Promise.race([pending,choice.then(()=>null)]);
        if (!result) continue;
        changed=null;
        if (result.error) {
          controller.abort();
          $("stock-local").open=true;
          throw Error((fw || assets.length ? result.error.message : "Automatic download failed or timed out.")+
            " Choose the original files above and retry.");
        }
        cache.fw={key:fwKey,value:result.values[0]};
        cache.am4={key:amKey,value:result.values[1]};
        return {image:cache.fw.value,bank:cache.am4.value};
      }
    } finally {
      controller?.abort();
      inputs.forEach(input=>{input.removeEventListener("change",onChange); input.disabled=true;});
    }
  };
}

async function fetchService(service) {
  const paths={[unifiedID]:"unified-v3.bin",[factoryID]:"factory-v3.bin",[rollbackID]:"rollback-v3.bin",[backupID]:"backup-usb-v2.bin",[previousBackup]:"backup-usb.bin",
    [usbID]:"stock-usb-v2.bin",[previousUSB]:"stock-usb-020.bin",[loaderID]:"stock-020.bin"};
  check(paths[service],"Unknown USB service.");
  const response=await fetch("./"+paths[service],{cache:"no-store"});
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
    const route=await capabilities(link,device.id,device.storageOnly);
    check(route===device.route,"Firmware capabilities changed. Reconnect.");
    if (route==="editor") {
      const bytes=await opBackup(link,device.id,p=>progress(2+7*p,"Reading and checking all 52 editor slots…"));
      await save(await file("op-presets.json"),bytes);
    } else if (route==="store") {
      let data;
      try { data=await makeBackup(link,msg=>progress(3,msg)); }
      catch (error) {
        if (!audioBlocked(error)) throw error;
        // The firmware may fail restarting audio after any storage read.
        // Leave the preset alone and capture NOR with audio stopped instead.
        return false;
      }
      const saved=await save(await file("compute-backup"),new Uint8Array(await data.arrayBuffer()));
      await parseBackup(new Blob([saved]));
    } else {
      throw Error("No verified staging protocol.");
    }
    return true;
  } finally { link.close(); }
}

// The compatible app first pulls both header blocks, checks the loader,
// then rereads it before erasing its own reserved scratch. No flash.bin.
export function stageGuard(size,factory=false) {
  const requests=(factory?[0,512,1024]:[0,512,1024,1024]).map(addr=>[addr,512]);
  for (let i=1056;i<size;i+=512) requests.push([i,Math.min(512,size-i)]);
  requests.push([0xe0000000,8]);
  let step=0;
  return ({addr,len,fl})=>{
    const matches=pair=>pair && pair[0]===addr && pair[1]===len;
    if (!fl && matches(requests[step])) ++step;
    else check(!fl && matches(requests[step-1]),"Unexpected OTA staging sequence. Reconnect and check the pedal.");
  };
}

async function stageBackup(selected,file,progress) {
  const saved=await userBackup(selected,file,progress);
  const note=saved ? "User data saved." : "Audio blocked the separate preset copy. The service will back up the pedal with audio stopped.";
  return approve(progress,note+" The temporary service replaces 20 KiB of update space. Its original bytes will not be in the backup. Continue?");
}

async function startService(updater,device,ufw,progress,state,id=usbID) {
  const next=handoff(updater,device);
  const link=await selectedLink(device);
  try {
    check(await capabilities(link,device.id,device.storageOnly)===device.route,"Firmware capabilities changed. Reconnect.");
    state.starting=true;
    state.findService=()=>next(id,3000);
    check(link.send(UPGRADE),"USB disconnected.");
    await wait(updater.t.afterUpgrade);
    const first=await updater.serve(link,ufw,0xe0000000,updater.t.step1Idle,
      n=>progress(24+Math.min(3,n/10),"Starting the temporary USB MIDI service…"),stageGuard(ufw.length,id===factoryID));
    check(first.finished,"Service interrupted. Reconnect and retry the operation.");
  } finally { link.close(); }
  await wait(updater.t.afterStep1);
  state.service=await next(id,updater.t.loaderWait);
  state.starting=false;
  return state.service;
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

async function restore({selected,updater,file,original,backup,progress,version,state}) {
  const profile=targetFor(version);
  const {route}=selected;
  if (route==="verify") return verify(selected,progress);
  const resume=route==="resume" || route==="usb";
  const direct=route==="nor";
  check(resume || direct || ["editor","store"].includes(route),"Unsupported device or layout.");
  const {image,bank}=original;
  progress(1,"Checking the USB service…");
  const serviceID=resume ? selected.id.text : selected.id.text==="BlackBox_974" ? rollbackID : usbID;
  const ufw=await fetchService(serviceID);
  let service=selected, archive,transfer;
  if (resume && (backup || route==="resume")) {
    check(backup?.size===0x10002c,"Select the .compute-device file saved at the start of this restore.");
    archive=new Uint8Array(await backup.arrayBuffer());
  } else if (direct) {
    archive=await save(await file("compute-device"),await capture(selected,
      p=>progress(2+11*p,"Backing up and verifying 1 MiB…")));
    progress(13,"Checking the bootloader, application and radio calibration…");
    transfer=await stockPlan(archive,image,bank,ufw,version);
    if (!await approve(progress,"Experimental · Restore Black Box V20? This erases the current firmware, effects, presets and user data. Keep power and USB connected.")) return false;
    const fresh=await capture(selected,p=>progress(13+11*p,"Checking that the pedal has not changed…"));
    check(same(fresh,archive),"NOR changed since backup. Start again with the same pedal.");
    service=await startService(updater,selected,ufw,progress,state,serviceID);
  } else {
    if (!resume) {
      if (!await stageBackup(selected,file,progress)) return false;
      service=await startService(updater,selected,ufw,progress,state,serviceID);
    }
    archive=await save(await file("staged.compute-device"),await capture(service,
      p=>progress(27+10*p,"Saving and verifying 1 MiB including the temporary service…")));
  }
  if (!transfer) {
    const continuing=resume && !!backup;
    progress(37,"Checking the bootloader, application and radio calibration…");
    transfer=await stockPlan(archive,image,bank,ufw,version,!continuing);
    if (!await approve(progress,"Experimental · "+(continuing?"Resume":"Restore")+" Black Box V20? This erases firmware, effects, presets and user data. Keep power and USB connected.")) {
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
    state.writing=true;
    const result=await updater.write({link,id:service.id},transfer,(_,n)=>progress(45+Math.min(43,n*43/3604),
      n<1820 ? "Verifying the device and transfer…" : "Writing and checking V20 and the factory bank…"));
    if (result.refused && result.refused<=6 && !resume) state.writing=false;
    check(result.finished,(errors[result.refused] || "Transfer stopped")+".");
    state.finished=true;
  } finally { link.close(); }
  progress(89,"Waiting for Black Box V20 to restart…");
  await wait(updater.t.afterWrite);
  await verify(await next(profile.product,updater.t.backWait),progress);
}

async function returnToApp(updater,service,original) {
  const next=handoff(updater,service);
  await leave(service);
  if (original) await next(original.id.text,updater.t.backWait);
}

async function fullBackup({selected,updater,file,progress,state}) {
  const direct=selected.route==="nor", connected=selected.route==="usb";
  check(direct || connected || ["store","editor"].includes(selected.route),"No supported NOR read protocol.");
  let service=selected,reader;
  if (!direct) {
    const readerID=connected ? selected.id.text : selected.id.text==="BlackBox_974" ? rollbackID : usbID;
    reader=await fetchService(readerID);
    if (!connected) {
      if (!await stageBackup(selected,file,progress)) return false;
      service=await startService(updater,selected,reader,progress,state,readerID);
    }
  }
  const start=direct ? 1 : 28;
  const archive=await capture(service,p=>progress(start+(90-start)*p,"Reading 1 MiB twice and checking both passes…"));
  const raw=await verifiedArchive(archive);
  if (!direct) {
    checkStage(raw,reader);
    // A reconnected reader could be in the middle of a stock installation.
    if (connected) await readSnapshot(archive,"",[reader]);
  }
  progress(92,"Saving and reading back the archive, BIN and SHA-256…");
  const prefix=direct ? "" : "staged.";
  await save(await file(prefix+"compute-device"),archive);
  const bin=await file(prefix+"bin");
  await save(bin,raw);
  const sum=await sha256hex(raw);
  await save(await file(prefix+"bin.sha256"),new TextEncoder().encode(sum+"  "+bin.name+"\n"));
  if (!direct) {
    progress(97,"Returning to the installed firmware…");
    await returnToApp(updater,service,connected ? null : selected);
    state.service=null;
    state.returned=true;
  }
  progress(100,direct ? "Full backup verified. Saved .compute-device, BIN and SHA-256. Flash was unchanged." :
    "Staged backup verified. It includes the service in 20 KiB of OTA scratch. Check that the pedal restarted.");
}

async function restoreBackup({selected,updater,file,progress,image,checksum,state,backup}) {
  const direct=selected.route==="nor", connected=selected.route==="writer";
  check(direct || connected || ["store","editor"].includes(selected.route),"No compatible restore service.");
  check(image && [0x100000,0x10002c].includes(image.size),"Choose a 1 MiB BIN or .compute-device file from this pedal.");
  progress(1,"Checking the backup, layout and USB service checksums…");
  let hash="";
  if (image.size===0x100000) {
    check(checksum?.size<=512,"Choose the original .sha256 file for this BIN.");
    hash=(await checksum.text()).trim().split(/\s+/)[0];
  }
  check(selected.id.text!==factoryID,"Resume Unified via Install firmware.");
  const services=await Promise.all([backupID,previousBackup,usbID,previousUSB,unifiedID,rollbackID].map(fetchService));

  const snapshot=await readSnapshot(new Uint8Array(await image.arrayBuffer()),hash,services);
  const writerID=connected ? selected.id.text : snapshot.expanded || selected.id.text==="BlackBox_974" ? unifiedID : backupID;
  const writer=services[writerID===unifiedID?4:writerID===previousBackup?1:0];
  let service=selected, before;
  if (!connected) {
    if (direct) {
      before=await save(await file("compute-device"),await capture(selected,
        p=>progress(2+11*p,"Saving a verified rollback backup…")));
      await backupPlan(snapshot,before,writer);
      if (!await approve(progress,"Backup verified. Restore "+image.name+" and replace the installed firmware, presets and user data? Keep USB and power connected.")) return false;
      const fresh=await capture(selected,p=>progress(13+11*p,"Checking that the pedal has not changed…"));
      check(same(before,fresh),"The pedal changed after backup. Start again.");
    } else {
      if (!await stageBackup(selected,file,progress)) return false;
    }
    service=await startService(updater,selected,writer,progress,state,writerID);
  }
  const live=await capture(service,p=>progress(27+10*p,"Checking the physical layout and pedal identity…"));
  const safety=connected && backup ? new Uint8Array(await backup.arrayBuffer()) : null;
  const {transfer,resume}=await backupPlan(snapshot,live,writer,true,safety);
  if (!resume && safety) check(false,"Write has not started. Clear the safety copy selection.");
  state.writing=resume;
  if (!resume && !direct) await save(await file("staged.compute-device"),live);
  if (before) {
    const current=(await verifiedArchive(live)).slice();
    current.fill(255,0xe0000,0xe5000);
    check(same(current,await verifiedArchive(before)),"Pedal data changed while starting the service.");
  }
  if (!direct && !await approve(progress,(resume?"Resume":"Restore")+" "+image.name+"? This replaces firmware, presets and user data. "+
    (snapshot.staged?"The service in the backup will be removed. ":"")+"Keep the pedal powered and connected.")) return false;
  const fresh=await capture(service,p=>progress(37+8*p,"Rechecking the pedal before writing…"));
  check(same(live,fresh),"The pedal changed. Reconnect and verify again.");
  const next=handoff(updater,service);
  const link=await selectedLink(service);
  try {
    check(await capabilities(link,service.id)==="writer","Restore service changed.");
    state.writing=true;
    const result=await updater.write({link,id:service.id},transfer,(_,n)=>
      progress(45+Math.min(50,n*50/3460),n<1729?"Verifying all sectors…":"Writing and checking sectors…"));
    if (result.refused && result.refused<=6 && !resume) state.writing=false;
    check(result.finished,"Restore interrupted.");
    state.finished=true;
  } finally { link.close(); }
  progress(96,"Sectors verified. Waiting for the restored application…");
  await wait(updater.t.afterWrite);
  await next(snapshot.product,updater.t.backWait);
  progress(100,"Restore verified. "+snapshot.product+" answered after restart. Check your presets and audio.");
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
  const prepare=originals($);

  $("stock-go").onclick=()=>run(async context=>{
    const {lock}=context;
    let {selected}=context, {route}=selected;
    const action=$("device-action").value;
    const stock=action==="stock";
    const {access,log,t}=context.updater;
    const updater=new Updater(access,log,t);
    const connected=route==="usb" || route==="writer";
    const state={service:connected ? selected : null,writing:route==="resume"};
    let percent=0,stage="Preparing";
    const progress=(value,message)=>{
      if (value!==null) {
        stage=message;
        percent=Math.max(percent,Math.min(100,value));
      }
      $("stock-progress").hidden=!percent;
      $("stock-bar").style.width=percent.toFixed(1)+"%";
      $("stock-progress").setAttribute("aria-valuenow",percent.toFixed(1));
      $("stock-message").textContent=message;
    };
    const stop=async()=>{
      if (state.writing || state.finished || state.returned) return;
      if (state.starting && !state.service) state.service=await state.findService().catch(()=>null);
      if (!state.service) return;
      progress(null,"Returning to the installed firmware…");
      try {
        await returnToApp(updater,state.service,connected ? null : selected);
        state.returned=true;
      } catch { state.returnFailed=true; }
    };
    const outcome=()=>{
      if (state.finished || route==="verify") return stock ?
        "Reconnect and run Verify Stock. Startup and sounds are not confirmed." :
        "Sectors verified. Reconnect and check the restored version.";
      if (state.writing) return "Keep power connected. Reconnect and "+(stock ?
        "select the original .compute-device file to resume." : "resume Restore Backup with the same target file.");
      if (state.returned) return connected ? "Return requested. Check the pedal after restart." :
        "The original firmware restarted. Keep your backup and retry.";
      if (state.starting || state.returnFailed || state.service) return "Keep power connected. Reconnect and choose Return to current firmware. If writing already started, resume with the original file.";
      return "No firmware was written.";
    };
    try {
      const version=$("stock-version").value;
      if (stock) targetFor(version);
      progress(1,"Checking the selected pedal…");
      if (route==="app") {
        route=await lock(()=>operationRoute(selected));
        check(route!=="layout","Newer factory layout. A safe SPL change is not available.");
        selected={...selected,route};
      }
      const backup=(stock && (route==="usb" || route==="resume") || route==="writer" && selected.id.text===unifiedID) ? $("stock-backup").files[0] : null;
      const image=$("image-file").files[0], checksum=$("raw-sha").files[0];
      if (action==="backup") {
        check(image && [0x100000,0x10002c].includes(image.size),"Choose a backup from this pedal.");
        check(image.size!==0x100000 || checksum?.size<=512,"Choose the original .sha256 file for this BIN.");
      }
      const original=stock && route!=="verify" ? await prepare(progress) : null;
      let file;
      if (route!=="verify" && route!=="resume" && !backup) {
        check(window.showDirectoryPicker,"Use desktop Chrome or Edge to save and verify the backup.");
        progress(1,"Select a folder to save your device backup.");
        await painted();
        // A network download can outlive Chrome's transient user activation.
        if (navigator.userActivation && !navigator.userActivation.isActive) {
          progress(null,"Files verified. Click again to select a folder for the backup.");
          return;
        }
        const folder=await window.showDirectoryPicker({mode:"readwrite",id:"compute-backups"});
        const base="BlackBox-"+Date.now()+"-"+crypto.randomUUID().slice(0,8);
        file=extension=>folder.getFileHandle(base+"."+extension,{create:true});
      }
      const options={selected,updater,file,progress,state};
      const ok=await lock(async()=>{
        try {
          const execute=()=>action==="full" ? fullBackup(options) :
            action==="backup" ? restoreBackup({...options,image,checksum,backup}) :
            restore({...options,version,original,backup});
          let done;
          try { done=await execute(); }
          catch (error) {
            // Even NOR_CLOSE may fail to restart the live DMA. Allow the
            // separate, confirmed storage path only before staging begins.
            if (route!=="nor" || state.starting || state.service || state.writing ||
                !audioBlocked(error)) throw error;
            options.selected={...selected,route:"store",storageOnly:true};
            done=await execute();
          }
          if (done===false) await stop();
          return done;
        } catch (error) {
          await stop();
          throw error;
        }
      });
      if (ok===false) progress(null,"Cancelled before continuing. "+outcome());
    } catch (error) {
      const reason=error.name==="AbortError" ? "Selection cancelled." : error.message;
      progress(null,stage.replace(/[….]$/,"")+" — "+reason+" "+outcome());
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
    const available=!!route;
    const hint=({
      app:"Compatibility is checked before any changes are made.",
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
    const needsSafety=writer && device.id.text===unifiedID;
    const factoryMigration=writer && device.id.text===factoryID;
    $("stock-files").hidden=(!stock && !needsSafety) || !available || verify;
    $("stock-local").hidden=!stock;
    if (factoryMigration) {
      $("stock-go").disabled=true;
      $("stock-compatibility").textContent="Open Install firmware, select Unified and resume with the original folder. Return is possible only before writing starts.";
    }
    $("image-files").hidden=stock || full || !available;
    const showHash=()=>{ $("raw-check").hidden=$("image-file").files[0]?.size!==0x100000; };
    $("image-file").onchange=()=>{ $("raw-sha").value=""; showHash(); };
    showHash();
    $("stock-version").disabled=busy || resume || verify;
    $("stock-resume").hidden=!resume && !needsSafety;
    $("stock-leave").hidden=!writer && route!=="usb";
    $("stock-next").hidden=!available || verify || resume || writer;
    $("stock-next").textContent=(stock ? "V20 restores 20 amps, 20 cabinets and 80 presets. " : "")+
      "Select a folder to save your device backup when prompted.";
    for (const name of ["image-file","raw-sha","stock-fw","stock-am4","stock-backup","stock-in","stock-out","stock-pair","stock-leave"]) $(name).disabled=busy;
  };
}

// Called under the same USB lock as Install firmware. Resume reconstructs
// the plan from the file verified before the first destructive write.
export async function installUnified(updater,selected,build,folder,progress) {
  const factory=[stockID,factoryID].includes(selected.id.text);
  const id=factory ? factoryID : unifiedID;
  const connected=selected.id.text===id;
  const ufw=await fetchService(id);
  const state={};
  const base="COMPUTE-"+Date.now()+"-"+crypto.randomUUID().slice(0,8);
  const file=ext=>folder.getFileHandle(base+"."+ext,{create:true});
  const route=await operationRoute(selected);
  const direct=route==="nor";
  let service=selected, safety;
  if (!connected) {
    check(factory ? route==="verify" : direct || route==="store","Unconfirmed migration source.");
    selected={...selected,route};
    if (direct) {
      safety=await save(await file("compute-device"),await capture(selected,
        p=>progress(12*p,"Verifying the original NOR…")));
    } else if (!factory) {
      await userBackup(selected,file,progress);
    }
    service=await startService(updater,selected,ufw,progress,state,id);
  }
  let plan;
  try {
    plan=await prepareMigration(service,safety,connected,folder,file,ufw,build,factory,progress);
  } catch (error) {
    // A data check or local save may fail after staging. An unbound
    // service can retire its request. Never cancel an active Resume.
    if (!connected) {
      try { await returnToApp(updater,service,selected); }
      catch { throw Error(error.message+" Reconnect to Backup & Restore and choose Return to current firmware."); }
    }
    throw error;
  }
  const next=handoff(updater,service);
  const link=await selectedLink(service);
  try {
    check(await capabilities(link,service.id)==="writer","Migration service changed.");
    const result=await updater.write({link,id:service.id},plan.transfer,(_,n)=>
      progress(40+Math.min(54,n*54/3650),n<1800?"Verifying migration…":"Writing and checking Unified…"));
    check(result.finished,(errors[result.refused] || "Migration interrupted")+". Keep power connected. Reconnect and use Resume with the same folder.");
  } finally { link.close(); }
  progress(96,"Waiting for Unified…");
  await wait(updater.t.afterWrite);
  await next(build.product,updater.t.backWait);
}

async function prepareMigration(service,safety,connected,folder,file,ufw,build,factory,progress) {
  const live=await capture(service,p=>progress(27+10*p,"Reading the staged NOR twice…"));
  const started=migrationStarted(await verifiedArchive(live),factory);
  if (started) {
    check(connected,"Unexpected active migration.");
    for await (const [name,handle] of folder.entries()) {
      if (handle.kind!=="file" || !name.endsWith(".compute-device")) continue;
      const saved=await handle.getFile();
      if (saved.size!==0x10002c) continue;
      const bytes=new Uint8Array(await saved.arrayBuffer());
      try { return await migrationPlan(bytes,live,ufw,build,factory); }
      catch { /* Another pedal or operation. */ }
    }
    throw Error("Select the original safety copy folder and the same firmware for Resume.");
  } else if (!safety) {
    safety=await save(await file("staged.compute-device"),live);
  }
  return migrationPlan(safety,live,ufw,build,factory);
}
