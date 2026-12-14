// SPDX-License-Identifier: GPL-3.0-only
import {UPGRADE,portPairs} from "./pxota.js?v=stock-20-1";
import {stockID,loaderID,firmwareURL,officialImage,serviceImage,stockPlan} from "./stock-plan.js";
import {factoryBank,editorURL,fetchEditor} from "./stock-assets.js";
import {verifyFactorySounds} from "./stock-sounds.js";
import {backupDevice} from "./recovery.js?v=1";
import {effectCapabilities} from "./llfx.js?v=nor-dump-01";
import {loadBuild} from "./catalog.js?v=stock-20-1";
import {makeBackup,parseBackup} from "./storage.js?v=m12-adaptive-recovery-01";

const preparation="m12-nor-dump-02";
const wait=ms=>new Promise(resolve=>setTimeout(resolve,ms));
const check=(ok,message)=>{ if (!ok) throw Error(message); };
const same=(a,b)=>a.length===b.length && a.every((v,i)=>v===b[i]);

function single(updater) {
  const pairs=portPairs(updater.access);
  check(pairs.length===1 && pairs[0].known,
    "Connect only one Black Box. Disconnect other USB MIDI devices.");
}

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

async function files(fw,assets) {
  const image=await source(fw);
  if (!assets.length) {
    try { assets=[await fetchEditor()]; }
    catch { throw Error("Download the M-EFCS Windows ZIP and select it here. No installation needed."); }
  }
  const bank=await factoryBank(assets);
  const response=await fetch("./stock-020.bin",{cache:"no-store"});
  check(response.ok,"Recovery service unavailable.");
  const ufw=await serviceImage(new Uint8Array(await response.arrayBuffer()));
  return {image,bank,ufw};
}

async function capture(session,selected,progress) {
  const link=await session.selectedLink(selected);
  try {
    check((await effectCapabilities(link))?.norDump,
      "This build cannot back up the full NOR before staging. Reconnect the preparation build and try again.");
    return await backupDevice(link,(_,size,pass,n)=>progress((pass+n/size)/2));
  } finally { link.close(); }
}

async function save(handle,bytes) {
  const stream=await handle.createWritable();
  try { await stream.write(bytes); await stream.close(); }
  catch (e) { await stream.abort().catch(()=>{}); throw e; }
  const readback=new Uint8Array(await (await handle.getFile()).arrayBuffer());
  check(same(bytes,readback),"Backup file did not verify. Restore cancelled.");
  return readback;
}

// A separate normal COMPUTE update is needed only on builds without NOR
// readback. Save and reopen the user archive before offering that update.
async function prepare(session,selected,updater,file,progress) {
  const link=await session.selectedLink(selected);
  try {
    if ((await effectCapabilities(link))?.norDump) return true;
    progress(2,"Backing up modules, presets and user settings before preparation…");
    const data=await makeBackup(link,msg=>progress(2,msg));
    const saved=await save(await file("compute-backup"),new Uint8Array(await data.arrayBuffer()));
    const archive=await parseBackup(new Blob([saved]));
    check(/^0\.2\.2 m12-[a-z0-9-]+$/.test(archive.compute),
      "This build cannot be prepared automatically. No firmware update started.");
  } finally { link.close(); }
  const build=await loadBuild(preparation);
  check(build.product===selected.id.text,"Incompatible preparation package.");
  if (!confirm("Install experimental COMPUTE "+preparation+" first? Your user backup was verified. "+
    "This normal firmware update writes the COMPUTE app and OTA staging area. Your current build cannot read the full NOR. "+
    "Full backup and physical V20 checks will run afterwards, before a separate Stock confirmation.")) return false;
  single(updater);
  const dev=await updater.find(id=>id.text===selected.id.text);
  if (!dev || dev.link.input.id!==selected.inputId || dev.link.output.id!==selected.outputId) {
    dev?.link.close();
    throw Error("Reconnect the original COMPUTE pedal.");
  }
  try {
    await updater.installOn(dev,build.image,build.product,(step,n)=>{
      const part={start:3,verify:4,loader:5,write:6+Math.min(7,n/200),reboot:13,done:14};
      progress(part[step],"Preparing COMPUTE for full NOR backup…");
    });
  } catch (e) {
    throw Error(e.message+" If the COMPUTE loader is connected, select "+preparation+" and Resume update. Then choose Restore Stock.");
  } finally { dev.link.close(); }
  single(updater);
  return true;
}

const errors=["","Device or layout mismatch","Invalid service","Read failed","Device data changed",
  "V20 or AM4 checksum mismatch","Staging area mismatch","Temporary service verification failed",
  "Transfer interrupted or corrupted","Sector verification failed","Final readback failed","Temporary service cleanup failed"];

async function restore({selected,session,updater,file,fw,assets,backup,progress}) {
  single(updater);
  const resume=selected.id.text===loaderID;
  if (selected.id.text!==stockID) {
    check(resume || selected.id.text==="BlackBox_972","Requires compatible COMPUTE or the Restore Stock service.");
    progress(1,"Checking service, official firmware and factory sounds…");
    const {image,bank,ufw}=await files(fw,assets);
    let archive;
    if (resume) {
      check(backup?.size===0x10002c,"Select the .compute-device file saved at the start of this restore.");
      archive=new Uint8Array(await backup.arrayBuffer());
    } else {
      if (!await prepare(session,selected,updater,file,progress)) return false;
      const result=await capture(session,selected,p=>progress(14+14*p,"Backing up and verifying 1 MiB…"));
      archive=await save(await file("compute-device"),result.bytes);
    }
    const transfer=await stockPlan(archive,image,bank,ufw);
    progress(28,"Backup verified. Waiting for confirmation.");
    if (!confirm("Experimental · "+(resume?"Resume":"Restore")+" Black Box V20? This erases COMPUTE firmware, effects, presets and user data. Keep power and USB connected. The backup contains private device data.")) return false;
    if (!resume) {
      const fresh=await capture(session,selected,p=>progress(28+13*p,"Checking that the pedal has not changed…"));
      check(same(fresh.bytes,archive),"NOR changed since backup. Start again with the same pedal.");
      single(updater);
      const link=await session.selectedLink(selected);
      try {
        check(link.send(UPGRADE),"USB disconnected.");
        await wait(updater.t.afterUpgrade);
        const first=await updater.serve(link,ufw,0xe0000000,updater.t.step1Idle,
          n=>progress(41+Math.min(4,n/10),"Starting the temporary USB MIDI service…"));
        check(first.finished,"Service interrupted. Reconnect and use Restore Stock again.");
      } finally { link.close(); }
      await wait(updater.t.afterStep1);
    }
    const dev=resume ? {link:await session.selectedLink(selected)} :
      await updater.waitFor(id=>id.text===loaderID,updater.t.loaderWait);
    check(dev,"Recovery service not detected. Keep power connected. Reconnect USB and choose Restore Stock.");
    try {
      single(updater);
      const result=await updater.write(dev,transfer,(_,n)=>progress(45+Math.min(43,n*43/3571),
        n<1804 ? "Verifying the device and transfer…" : "Writing and checking V20 and the factory bank…"));
      check(result.finished,(errors[result.refused] || "Transfer stopped")+". Keep power connected. Reconnect and select Restore Stock with the original backup.");
    } finally { dev.link.close(); }
    progress(89,"Waiting for Black Box V20 to restart…");
    await wait(updater.t.afterWrite);
    const back=await updater.waitFor(id=>id.text===stockID,updater.t.backWait);
    check(back,"No V20 handshake. Boot is unconfirmed. Keep power connected and reconnect USB.");
    back.link.close();
  }
  single(updater);
  await verifyFactorySounds(updater,p=>progress(90+10*p,"Reading back 20 amps, 20 cabinets and 80 presets…"));
  progress(100,"Black Box V20 answered. All 120 factory sounds match M-EFCS. Check the audio on the pedal.");
  return true;
}

export function stockUI($,run) {
  $("stock-fw-link").href=firmwareURL;
  $("stock-am4-link").href=editorURL;
  $("stock-card").hidden=false;
  $("stock-go").onclick=async()=>{
    await run(async context=>{
      const id=context.selected.id.text;
      const progress=(value,message)=>{
        $("stock-bar").style.width=value.toFixed(1)+"%";
        $("stock-progress").setAttribute("aria-valuenow",value.toFixed(1));
        $("stock-message").textContent=message;
      };
      try {
        progress(0,"Preparing…");
        let file;
        if (id==="BlackBox_972") {
          check(window.showDirectoryPicker,"Use desktop Chrome or Edge to save and verify the backup.");
          const folder=await window.showDirectoryPicker({mode:"readwrite",id:"compute-backups"});
          const base="COMPUTE-"+Date.now()+"-"+crypto.randomUUID().slice(0,8);
          file=extension=>folder.getFileHandle(base+"."+extension,{create:true});
        }
        const ok=await context.lock(()=>restore({...context,file,progress,fw:$("stock-fw").files[0],
          assets:Array.from($("stock-am4").files),backup:$("stock-backup").files[0]}));
        if (!ok) progress(0,"Stock restore cancelled. Keep your saved backups.");
      } catch (error) {
        $("stock-message").textContent=error.name==="AbortError" ? "Cancelled." : error.message;
      }
    });
  };
  return (id,busy)=>{
    const verify=id===stockID, resume=id===loaderID;
    const unsupported=id && !verify && !resume && id!=="BlackBox_972";
    $("stock-compatibility").hidden=!unsupported;
    if (unsupported) $("stock-compatibility").textContent=id==="ota-OpenPocket_902" ?
      "If preparation stopped, choose m12-nor-dump-02 below and use Resume update." :
      "This restore requires COMPUTE M12 on the original V20 layout. V22 and later use a different boot area.";
    $("stock-go").disabled=busy || !id || unsupported;
    $("stock-go").textContent=verify ? "Verify Stock" : resume ? "Resume Restore Stock" : "Restore Stock";
    $("stock-files").hidden=verify || !!unsupported;
    $("stock-start").hidden=resume;
    $("installCard").hidden=resume;

    $("stock-resume").hidden=!resume;
    for (const name of ["stock-fw","stock-am4","stock-backup"]) $(name).disabled=busy;
  };
}
