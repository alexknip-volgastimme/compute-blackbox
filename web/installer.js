import {bindTelemetryPreference, firmwareInstalled} from "./telemetry.js?v=installation-statistics-02";
// SPDX-License-Identifier: GPL-3.0-only
// Adapted from the pinned browser installer. Connect and reconnect only identify the pedal.
import {migrationPlan, captureDevice, inspectDevice, requireMigrationBackup, factoryReady, restorePlan, restoreDevice, isCapture, isRestore} from "./recovery.js?v=web-recovery-1";
import { NEW_LAYOUT, IS_OTA, matchingLoader, m6SourceOK } from "./pxota.js?v=web-recovery-1";
import { loadBuild, installerChoices, defaultVersion } from "./catalog.js?v=m12-memory-01";

import {pedalSession,usePedal} from "./pedal-session.js?v=web-recovery-1";
import {makeBackup,parseBackup,prepareRestore,restore,clear,basicFiles,replaceBasic} from "./storage.js?v=m12-adaptive-recovery-01";
const $ = id => document.getElementById(id);
const STEPS = ["start", "verify", "loader", "write", "reboot", "done"];
const labels = ["Start", "Verify", "Loader", "Write", "Restart", "Done"];
let stepAt = -1;
function drawSteps() {
  $("steps").innerHTML = labels.map((s, i) =>
    `<span class="${i < stepAt ? "done" : i === stepAt ? "on" : ""}">${s}</span>`).join("");
}
function progress(kind, n) {
  const k = STEPS.indexOf(kind);
  if (k >= 0 && k !== stepAt) { stepAt = k; drawSteps(); }
  const est = kind === "verify" ? 40 : kind === "write" ? 2700 : 0;   // requests: step 1 ~30, step 2 ~2 x 1300
  const base = { start: 0, verify: 2, loader: 8, write: 12, reboot: 96, done: 100 }[kind] ?? 0;
  const span = kind === "verify" ? 6 : kind === "write" ? 84 : 0;
  const pct = base + (est && typeof n === "number" ? Math.min(1, n / est) * span : 0);
  $("bar").style.width = pct.toFixed(1) + "%";
}

const picker = $("firmware-version");
let updater, device, build;
let writing = false, probing = false, selection = 0;

function log(text) {
  $("log").textContent += "[" + new Date().toLocaleTimeString() + "] " + text + "\n";
  $("log").scrollTop = $("log").scrollHeight;
}
const hasStore = id => ["BlackBox_971", "BlackBox_972", "BlackBox_973","BlackBox_974"].includes(id?.text);
const session=pedalSession(log, ()=>{
  if (writing || probing) return;
  device=null; $("state").textContent="Check USB connection"; render();
});
function render() {
  const id = device?.id;
  const service=isCapture(id)||isRestore(id);
  const loader = id && IS_OTA(id) && !service;
  const blocked = id && NEW_LAYOUT(id);
  $("connect").disabled = writing || probing || !navigator.requestMIDIAccess;
  picker.disabled = writing;
  $("basic-modules").disabled = writing || !build;
  for (const action of ["backup","restore","clear"])
    $(action).disabled=writing || probing || !["BlackBox_972","BlackBox_973","BlackBox_974"].includes(id?.text);
  for (const action of ["backup","restore","factory","legacy","rom"])
    $("device-"+action).disabled = writing || probing || (action==="rom" && !hasStore(id) && !service);
  $("device-migrate").disabled=writing || probing || (!isRestore(id) && !["BlackBox_972","BlackBox_973","BlackBox_974"].includes(id?.text));
  $("device-verify").disabled=writing || probing;
  $("devinfo").hidden = !id;
  $("bbwarn").hidden = !blocked;
  $("install").hidden = !!loader;
  $("m6-bridge").hidden = !id || loader || blocked || m6SourceOK(id, build?.product);
  $("install").disabled = writing || probing || !build || id?.model !== "BlackBox" || blocked || !m6SourceOK(id, build?.product);
  $("resume").hidden = !loader;
  $("resume").disabled = writing || probing || !build || !loader || !matchingLoader(id, build?.product);
  if (device) {
    $("d-model").textContent = service ? id.text : loader ? "Loader" : "M-VAVE Black Box";
    $("d-fw").textContent = id.text;
    $("d-port").textContent = device.name;
  }
}
async function loadManifest() {
  const token = ++selection;
  build = null;
  $("pkgver").textContent = "Checking SHA-256…";
  $("msg").textContent = "";
  render();
  try {
    if (!installerChoices().some(entry => entry.version === picker.value)) throw new Error("This firmware is not available in the public installer");
    const verified = await loadBuild(picker.value);
    if (token !== selection) return;
    build = verified;
    $("pkgver").textContent = verified.displayLabel;
    log(verified.label + " · SHA-256 " + verified.sha256);
  } catch (error) {
    if (token !== selection) return;
    $("pkgver").textContent = "Package verification failed";
    $("msg").textContent = error.message;
  }
  render();
}
async function connect() {
  if (probing || writing) return;
  probing = true;
  device = null;
  render();
  $("state").textContent = "Searching…";
  try {
    updater=await session.open();
    device = await usePedal(()=>updater.identify());
    $("state").textContent = device ? "Connected" : "Pedal not found";
    log(device ? device.id.text + " · " + device.name : "No response" + updater.seen());
  } catch (error) {
    $("state").textContent = "MIDI error";
    $("msg").textContent = error.message;
  } finally {
    probing = false;
    render();
  }
}
async function install(resume) {
  if (writing || probing || !device || !build) return;
  const selected = device;
  const version = picker.value;
  const legacy = hasStore(device.id) && device.id.text > build.product;
  if (!confirm((legacy ? "This rollback erases installed effects. " : "") + (resume ? "Resume writing " : "Write ") + build.displayLabel + " to " + selected.id.text + "?")) return;
  const withBasic=$("basic-modules").checked;
  let flashed=false;
  writing = true;
  render();
  $("msg").textContent = "";
  $("state").textContent = "Updating";
  progress("start");
  try {
    await usePedal(async()=>{
      const modules=withBasic ? await basicFiles() : null;
      const dev = await updater.find();
      if (!dev || dev.id.text !== selected.id.text || dev.link.input.id !== selected.inputId || dev.link.output.id !== selected.outputId) {
        dev?.link.close();
        throw new Error("The device changed. Reconnect the pedal.");
      }
      if (resume) {
        if (!matchingLoader(dev.id, build.product)) { dev.link.close(); throw new Error("Unknown update loader"); }
        dev.link.close();
        if (!await updater.resume(build.image, build.product, progress)) throw new Error("Update loader disconnected");
      } else {
        await updater.installOn(dev, build.image, build.product, progress);
      }
      flashed=true;
      firmwareInstalled(version);
      if (modules) {
        const back=await updater.identify();
        if (back?.id.text!==build.product ||
            (!resume && (back.inputId!==selected.inputId || back.outputId!==selected.outputId)))
          throw Error("Cannot verify the original pedal after restart.");
        const link=await session.selectedLink(back);
        try {
          const choice=await confirmStorage("Install basic modules?",
            "This will replace the installed effects with the "+modules.length+" basic modules. Your presets, IRs and imported NAM captures will be kept.","Install");
          if (choice) {
            if (choice.save) await saveBackup(link);
            await replaceBasic(link,modules,storageStatus,picker.value);
            storageStatus("Installed all "+modules.length+" basic modules.");
          } else storageStatus("Module replacement cancelled.");
        } finally { link.close(); }
      }
    });
    $("msg").textContent = "Installed " + build.displayLabel + ". Check the version on the pedal display.";
  } catch (error) {
    $("msg").textContent = (flashed ? "Firmware installed. Basic module replacement stopped. " : "Update stopped. ") + error.message;
  } finally {
    log($("msg").textContent);
    writing = false;
    await connect();
  }
}
async function saveBackup(link) {
  const blob=await makeBackup(link,storageStatus);
  const archive=await parseBackup(blob);
  const download=$("download-backup");
  if (!download.hidden) URL.revokeObjectURL(download.href);
  download.href=URL.createObjectURL(blob);
  download.download="COMPUTE_Backup_"+archive.created.slice(0,10)+".compute-backup";
  download.hidden=false;
  download.click();
}
function storageStatus(text) {
  $("storage-status").textContent=text;
}
function confirmStorage(title,warning,action,summary="") {
  const dialog=$("storage-confirm");
  $("confirm-title").textContent=title;
  $("confirm-warning").textContent=warning;
  $("confirm-summary").hidden=!summary;
  $("confirm-summary").textContent=summary;
  $("confirm-apply").textContent=action;
  $("save-first").checked=true;
  dialog.returnValue="cancel";
  return new Promise(resolve=>{
    dialog.onclose=()=>resolve(dialog.returnValue==="apply" && {save:$("save-first").checked});
    dialog.showModal();
  });
}
async function manage(action,file) {
  if (writing || probing || !device) return;
  const selected=device;
  writing=true;
  render();
  try {
    await usePedal(async()=>{
      const link=await session.selectedLink(selected);
      try {
        if (action==="backup") {
          await saveBackup(link);
          storageStatus("Backup ready for download.");
          return;
        }
        let archive,choice;
        if (action==="restore") {
          storageStatus("Checking backup and pedal compatibility…");
          archive=await parseBackup(file);
          await prepareRestore(link,archive,storageStatus);
          const count=kind=>archive.files.filter(f=>f.kind===kind).length;
          choice=await confirmStorage("Restore backup?",
            "This will replace all installed modules, presets and user data with the contents of the selected backup.","Restore",
            archive.compute+" · "+archive.created.slice(0,10)+" · "+count("fx")+" modules · "+count("ir")+" IRs · "+count("preset")+" presets");
        } else {
          choice=await confirmStorage("Factory reset?",
            "This will permanently delete all installed LLFX modules, presets, user micro presets, IRs and NAM captures, and reset pedal settings to defaults. The installed firmware is kept.","Reset");
        }
        if (!choice) { storageStatus("Cancelled."); return; }
        if (choice.save) await saveBackup(link);
        if (archive) await restore(link,archive,storageStatus);
        else await clear(link,storageStatus);
        storageStatus(archive ? "Backup restored." : "Factory reset complete. Ready for a new preset.");
      } finally { link.close(); }
    });
  } catch (error) {
    storageStatus("Operation stopped. "+error.message);
  } finally {
    log($("storage-status").textContent);
    writing=false;
    await connect();
  }
}
$("backup").onclick=()=>manage("backup");
$("clear").onclick=()=>manage("clear");
$("restore").onclick=()=>$("backup-file").click();
$("backup-file").onchange=event=>{
  const file=event.target.files[0];
  event.target.value="";
  if (file) return manage("restore",file);
};
const recoveryResult = $("device-result");
let pendingRestore;
function selectSafety() {
  const input=$("device-file");
  input.accept=".compute-device";
  input.multiple=false;
  input.value="";
  input.onchange=()=>input.files[0] && recovery("verify",input.files[0]);
  input.click();
}
$("device-verify").onclick=selectSafety;

async function recoverRead(selected,safety=false) {
  const bar=$("device-progress"), download=$("device-download");
  const result=await captureDevice(updater,session,selected,(jedec,size,pass,done)=>{
    bar.hidden=false;
    bar.value=pass*size+done;
    recoveryResult.textContent="JEDEC "+jedec.toString(16)+" · Pass "+(pass+1)+"/2 · "+Math.floor(done*100/size)+"%";
  },()=>window.confirm("Run temporary USB capture service? Audio will stop and the pedal will restart. This clears 20 KiB of OTA scratch before reading. For untouched physical bytes use ROM backup."));
  if (download.href) URL.revokeObjectURL(download.href);
  download.href=URL.createObjectURL(new Blob([result.bytes],{type:"application/octet-stream"}));
  download.download="COMPUTE-"+(safety?"safety-":"")+new Date().toISOString().replaceAll(":","-")+".compute-device";
  download.hidden=false;
  download.click();
  recoveryResult.textContent=result.info+" Verified 1 MiB · NOR SHA-256 "+result.hash+
    (result.staged?" · OTA scratch cleared before capture.":"");
  if (result.staged) {
    device=null;
    const back=await updater.waitFor(id=>id.text==="BlackBox_972",updater.t.backWait);
    if (!back) throw Error("Backup complete. Reconnect before continuing.");
    back.link.close();
    device={id:back.id,name:back.name,inputId:back.link.input.id,outputId:back.link.output.id};
  }
  return result.bytes;
}

async function recovery(action,file,files) {
  if (writing || probing) return;
  const selected=device;
  if (action!=="verify") {
    pendingRestore=null;
    $("device-verify").hidden=true;
  }
  recoveryResult.textContent="";
  writing=true;
  render();
  try {
    if (action==="rom") {
      if (!(hasStore(selected?.id)||isRestore(selected?.id)||isCapture(selected?.id)) ||
          !window.confirm("Stop audio and enter emergency USB ROM recovery? Start the local tool first.")) return;
      await usePedal(()=>updater.uboot(id=>id.text===selected.id.text,selected));
      device=null;
      $("state").textContent="USB ROM requested";
      recoveryResult.textContent="Follow the local tool. Reconnect after the pedal restarts.";
      return;
    }
    if (action==="factory") {
      const fw=files.find(f=>/\.fwsc$/i.test(f.name)), copy=files.find(f=>/\.compute-device$/i.test(f.name));
      if (!fw || fw.size>2097152 || copy?.size!==1048620)
        throw Error("Select the V21 FWSC, current device backup and both AM4 files together.");
      recoveryResult.textContent=await factoryReady(new Uint8Array(await fw.arrayBuffer()),
        new Uint8Array(await copy.arrayBuffer()),files);
      return;
    }
    if (!selected) throw Error("Connect one COMPUTE pedal first.");
    if (action==="backup") {
      await usePedal(()=>recoverRead(selected));
      return;
    }
    if (action==="migrate") {
      const resume=isRestore(selected.id);
      if (!resume && !window.confirm("Read and save a private 1 MiB backup before installing Unified v2.1? Audio will pause.")) return;
      const safety=resume ? null : await usePedal(()=>recoverRead(selected,true));
      pendingRestore={device,migrate:true,safety,info:"Unified v2.1 replaces the factory sound bank and historical presets, and reuses 84 KiB of empty VM. Keep the legacy backup for rollback."};
      $("device-verify").hidden=false;
      recoveryResult.textContent=resume ? "Select the original safety copy to resume migration." :
        "Save your safety copy. Click Verify safety copy and reopen the saved file.";
      return;
    }
    if (file.size!==1048576 && file.size!==1048620) throw Error("Select a complete device backup.");
    const bytes=new Uint8Array(await file.arrayBuffer());
    if (action==="verify") {
      const job=pendingRestore;
      if (!job || job.device!==selected) throw Error("Device changed. Start recovery again.");
      if (job.safety) await requireMigrationBackup(bytes,job.safety);
      const plan=job.migrate ? await migrationPlan(bytes) : await restorePlan(job.target,bytes,job.hash);
      if (!plan.changes.length && !isRestore(selected.id)) {
        recoveryResult.textContent="Already matches. No restore needed.";
        return;
      }
      const addresses=plan.changes.slice(0,6).map(a=>"0x"+a.toString(16)).join(", ");
      if (!window.confirm(job.info+(job.migrate ? "\n"+plan.summary+"\nInstall Unified v2.1? " : "\nReplace firmware and ALL user data with the selected snapshot? ")+plan.changes.length+
          " sectors differ from the safety copy. "+addresses+"\nKeep power and USB connected.")) {
        recoveryResult.textContent="Cancelled before restore.";
        return;
      }
      pendingRestore=null;
      $("device-verify").hidden=true;
      recoveryResult.textContent="Starting restore service…";
      try {
        await usePedal(()=>restoreDevice(updater,session,selected,plan,n=>{
          recoveryResult.textContent="Checking and restoring · "+n+" USB blocks";
        }));
        recoveryResult.textContent="Verified and restarted. Reconnect to continue. "+(plan.summary||"");
      } finally { device=null; $("state").textContent="Reconnect"; }
      return;
    }
    const hash=bytes.length===1048576 ? window.prompt("SHA-256 recorded at capture") : null;
    const target=await inspectDevice(bytes,hash);
    if (!target.modern || (action==="legacy" && target.unified))
      throw Error("Select your verified pre-migration legacy M12 backup.");
    let safety;
    if (!isRestore(selected.id)) {
      if (!window.confirm(target.info+"\nRead a fresh safety copy before restoring?")) return;
      safety=await usePedal(()=>recoverRead(selected,true));
      const plan=await restorePlan(bytes,safety,hash);
      if (!plan.changes.length) {
        recoveryResult.textContent="Already matches. No restore needed.";
        return;
      }
    }
    pendingRestore={device,target:bytes,hash,safety,info:target.info};
    $("device-verify").hidden=false;
    recoveryResult.textContent=safety ? "Save the safety copy, then select it to verify before restoring." :
      "Resume with the safety copy from the original restore.";
  } catch (error) {
    recoveryResult.textContent=error.message;
  } finally {
    $("device-progress").hidden=true;
    writing=false;
    render();
  }
}
$("device-migrate").onclick=()=>recovery("migrate");
$("device-backup").onclick=()=>recovery("backup");
$("device-rom").onclick=()=>recovery("rom");
for (const action of ["restore","legacy","factory"]) {
  $("device-"+action).onclick=()=>{
    const input=$("device-file");
    input.multiple=action==="factory";
    input.accept=input.multiple ? ".fwsc,.bin,.compute-device" : ".compute-device,.bin";
    input.value="";
    input.onchange=()=>input.files[0] && recovery(action,input.files[0],Array.from(input.files));
    recoveryResult.textContent=action==="factory" ? "Select your V21 FWSC, device backup and two M-EFCS AM4 files." :
      action==="legacy" ? "Select the pre-migration legacy backup." : "Select your own full device backup.";
    input.click();
  };
}
$("nomidi").hidden = !!navigator.requestMIDIAccess;
$("connect").onclick = connect;
bindTelemetryPreference($("installation-statistics"));
$("install").onclick = () => install(false);
$("resume").onclick = () => install(true);
const linkedVersion = new URLSearchParams(window.location.search).get("version");
const choices = installerChoices();
$("firmware-m12").hidden = !choices.some(build => build.series === "M12");
$("firmware-earlier").hidden = !choices.some(build => build.series !== "M12");
for (const { version, title, series } of choices)
  $(series==="M12" ? "firmware-m12" : "firmware-earlier").append(new Option(title, version));
picker.value = choices.some(build => build.version === linkedVersion) ? linkedVersion : defaultVersion;
picker.onchange = loadManifest;
window.addEventListener("beforeunload", e => { if (writing) { e.preventDefault(); e.returnValue = ""; } });
drawSteps();
export const ready=loadManifest();
