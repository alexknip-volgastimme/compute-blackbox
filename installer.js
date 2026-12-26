import {bindTelemetryPreference, firmwareInstalled} from "./telemetry.js?v=installation-statistics-02";
// SPDX-License-Identifier: GPL-3.0-only
// Adapted from the pinned browser installer. Connect and reconnect only identify the pedal.
import {backupDevice, inspectDevice, inspectFactory} from "./recovery.js?v=editor-081";
import {lib5Factory,lib6Writers,layoutServices,migrationServices} from "./stock-plan.js?v=editor-081";
import {chooseBackupFolder,stockUI,installUnified,modernHint} from "./stock.js?v=stock-25908118650d";
import * as midi from "./stock-midi.js?v=editor-081";
import { Updater, IS_OTA, matchingLoader, m6SourceOK } from "./pxota.js?v=identity-1";
import {readFirmwareInfo,installedLabel} from "./firmware-info.js?v=editor-081";
import {loadBuild,defaultVersion,installerChoices,installerLinkChoice} from "./catalog.js?v=dist-99735d265039";

import {pedalSession,usePedal} from "./pedal-session.js?v=editor-081";
import {checkRefresh,makeBackup,parseBackup,prepareRestore,restore,clear,basicFiles,replaceBasic} from "./storage.js?v=dist-99735d265039";
const $ = id => document.getElementById(id);
const STEPS = ["start", "verify", "loader", "write", "reboot", "done"];
const labels = ["Connecting", "Verifying", "Preparing", "Installing", "Restarting", "Completed"];
let stepAt = -1;
function drawSteps(withBasic=false) {
  const last=stepAt===STEPS.indexOf("done") ? "Installing Basic Pack…" : "Basic Pack";
  const stages=withBasic ? [...labels.slice(0,-1),last] : labels;
  $("steps").innerHTML = stages.map((s, i) =>
    `<span class="${i < stepAt ? "done" : i === stepAt ? "on" : ""}">${s}</span>`).join("");
}
function setPercent(pct) {
  $("bar").style.width = pct.toFixed(1) + "%";
  $("install-progress-bar").setAttribute?.("aria-valuenow",pct.toFixed(1));
}
function progress(kind, n, withBasic=false) {
  const k = STEPS.indexOf(kind);
  if (k >= 0 && (k !== stepAt || kind==="start")) { stepAt = k; drawSteps(withBasic); }
  const est = kind === "verify" ? 40 : kind === "write" ? 2700 : 0;   // requests: step 1 ~30, step 2 ~2 x 1300
  const base = { start: 0, verify: 2, loader: 8, write: 12, reboot: 96, done: 100 }[kind] ?? 0;
  const span = kind === "verify" ? 6 : kind === "write" ? 84 : 0;
  const pct = base + (est && typeof n === "number" ? Math.min(1, n / est) * span : 0);
  $("install-progress").hidden=false;
  setPercent(withBasic && kind==="done" ? 0 : pct);
}

let updater, device, build, renderStock;
let writing = false, probing = false, selection = 0, cleanRequested = false;
const cleanSessions=new Set();

function log(text) {
  $("log").textContent += "[" + new Date().toLocaleTimeString() + "] " + text + "\n";
  $("log").scrollTop = $("log").scrollHeight;
}
const factory6=(selected,pkg)=>pkg?.layout==="LIB6" &&
  ["BlackBox_020","BlackBox_023",lib5Factory].includes(selected?.id?.text);
const transition=(selected,pkg)=>!!selected && !!pkg && (lib6Writers.includes(selected.id?.text) ||
  (pkg.layout==="LIB6" && /^BlackBox_97[45]$/.test(selected.id?.text)) ||
  (pkg.layout==="LIB5" && /^BlackBox_97[67]$/.test(selected.id?.text)));
const cleanRequired=(selected,pkg)=>!!selected && !!pkg &&
  !transition(selected,pkg) && (pkg.layout==="LIB5" ? selected.firmwareInfo?.layout!=="LIB5" : selected.firmwareInfo?.layout==="LIB5");
const migration=(selected,pkg)=>{
  const id=selected?.id;
  return factory6(selected,pkg) || transition(selected,pkg) || ["LIB4","LIB5"].includes(pkg?.layout) && (migrationServices.includes(id?.text) ||
    (id && (id.model==="BlackBox" || id.model==="") &&
     (id.text!==pkg.product || cleanRequested || cleanRequired(selected,pkg))));
};
const hasStore = id => ["BlackBox_971", "BlackBox_972","BlackBox_973","BlackBox_974","BlackBox_975","BlackBox_976","BlackBox_977"].includes(id?.text);
const session=pedalSession(log, ()=>{
  if (writing || probing) return;
  device=null; $("state").textContent="Check USB connection"; render();
});
function render() {
  const id = device?.id;
  renderStock?.(device,writing || probing);
  const loader = id && IS_OTA(id);
  const unconfirmed=!!device?.problem;
  $("connect").disabled = writing || probing || !navigator.requestMIDIAccess;
  $("connect").className= id || !$("stock-ports").hidden ? "alt connected" : "go";
  $("connect-note").hidden=!!id || !$("stock-ports").hidden;
  $("state").className="pill"+(id && !unconfirmed ? " ok" : unconfirmed ? " warn" : "");
  const installed=device?.firmwareInfo;
  const crossing=transition(device,build);
  const canReset=build?.layout!=="LIB6" || installed?.layout==="LIB6";
  if (crossing || !canReset) cleanRequested=false;
  $("migration-note").hidden=!crossing;
  $("keep-data").hidden = !build || legacyLink || installed?.layout!=="LIB5" ||
    build.layout!=="LIB5" || (installed.version===build.version && installed.build===build.build);
  $("firmware-version").disabled=legacyLink || writing || probing;
  if (legacyLink || crossing) $("basic-modules").checked=false;
  $("basic-modules").disabled = legacyLink || crossing || writing || !build;
  for (const action of ["backup","restore","clear"])
    $(action).disabled=writing || probing || unconfirmed || !["BlackBox_972","BlackBox_973","BlackBox_974","BlackBox_975","BlackBox_976","BlackBox_977"].includes(id?.text);
  for (const action of ["backup","restore","factory","legacy","rom"])
    $("device-"+action).disabled = writing || probing || (action==="rom" && (unconfirmed || !hasStore(id)));
  $("devinfo").hidden = !id;
  $("install").hidden = !!loader;
  const clean=(factory6(device,build) || cleanRequired(device,build)) && !loader;
  $("mode-label").hidden=!!loader || legacyLink || clean || crossing || !canReset;
  $("clean-install").disabled=writing || probing || !!loader || legacyLink || !build || clean || crossing || !canReset;
  $("clean-install").checked=clean || cleanRequested;
  $("install").textContent=$("clean-install").checked ? "Clean Install" : "Install COMPUTE";
  $("clean-install-note").hidden=!(clean || cleanRequested || (loader && migration(device,build)));
  $("install").disabled = legacyLink || writing || probing || unconfirmed || !build || !id || !(migration(device,build) || m6SourceOK(id, build?.product));
  $("resume").hidden = !loader || layoutServices.includes(id?.text);
  $("resume").disabled = writing || probing || !build || !loader || !(migration(device,build) || matchingLoader(id, build?.product));
  $("resume-with-backup").hidden=crossing || !migrationServices.includes(id?.text) || !build;
  $("resume-with-backup").disabled=$("resume").disabled;
  if (device) $("d-fw").textContent=installedLabel(device);
}
async function loadManifest() {
  const token = ++selection;
  build = null;
  $("pkgver").textContent = "Checking package…";
  $("msg").textContent = "";
  render();
  try {
    const verified = await loadBuild(legacyLink ? linkedVersion : selectedVersion, !legacyLink && modernHint(device?.id));
    if (token !== selection) return;
    build = verified;
    $("pkgver").textContent = legacyLink ? "Resume interrupted update" : verified.label;
    log(verified.label + " · SHA-256 " + verified.sha256);
  } catch (error) {
    if (token !== selection) return;
    $("pkgver").textContent = "Package verification failed";
    $("msg").textContent = error.message;
  }
  render();
}
async function connect(manual) {
  if (probing || writing) return;
  probing = true;
  device = null;
  render();
  $("state").textContent = "Searching…";
  try {
    updater=await session.open();
    device=await usePedal(async()=>{
      const selected=await midi.identifyStock($,updater,manual);
      if (["BlackBox_974","BlackBox_975","BlackBox_976","BlackBox_977"].includes(selected?.id.text)) {
        const link=await midi.selectedLink(selected);
        try { selected.firmwareInfo=await readFirmwareInfo(link); }
        finally { link.close(); }
      }
      return selected;
    });
    if (!legacyLink && (!build || modernHint(device?.id)!==(["BlackBox_975","BlackBox_977"].includes(build.product)))) await loadManifest();
    const installed=device?.firmwareInfo;
    if (installed?.layout==="LIB5" && build?.version===defaultVersion &&
        (["0.8.1","0.8.2-dma","0.8.3","0.8.4-dma","0.8.5-lib6-proxy"].includes(installed.version) ||
         (installed.version===build.version && installed.build!==build.build)))
      $("basic-modules").checked=false;
    $("connect").textContent=device ? "Reconnect" : "Connect";
    $("state").textContent=device ? "Connected" : "Choose MIDI ports";
    log(device ? "Protocol ID: " + device.id.text + " · " + device.name : "No response" + updater.seen());
  } catch (error) {
    $("state").textContent = "MIDI error";
    $("msg").textContent = error.message;
  } finally {
    probing = false;
    render();
  }
}
async function install(resume,withBackup=false) {
  if (writing || probing || !device || !build || (legacyLink && !resume)) return;
  const selected = device;
  const migrate=migration(selected,build);
  const started=performance.now();
  const reset=cleanRequired(selected,build) || cleanRequested;
  const reset6=!resume && reset && !migrate && build.layout==="LIB6" && selected.firmwareInfo?.layout==="LIB6";
  const withBasic=!legacyLink && $("basic-modules").checked;
  let flashed=false, cancelled=false;
  const firmwareProgress=(kind,n)=>progress(reset6 && kind==="done" ? "reboot" : kind,n,withBasic);
  writing = true;
  render();
  $("msg").textContent = "";
  $("state").textContent = "Updating";
  firmwareProgress("start");
  try {
    const folder=factory6(selected,build) ? await chooseBackupFolder() : transition(selected,build) ? await chooseBackupFolder(resume) : withBackup ? await chooseBackupFolder(true) : null;
    await usePedal(async()=>{
      const modules=withBasic ? await basicFiles() : null;
      const other=await midi.conflictingTarget(updater.access,selected);
      if (other) throw Error("Another MIDI route answered. Select the pedal's MIDI ports.");
      const pinned=midi.pinnedUpdater(updater,selected);
      let returned;
      if (!resume && !migrate && build.layout==="LIB6") {
        const source=await midi.selectedLink(selected);
        try { await checkRefresh(source); } finally {source.close();}
      }
      if(reset6) {
        const choice=await confirmStorage("Clean Install?",
          "Delete all banks, modules, presets and settings after restart? The installer will first create a backup.","Clean Install");
        if(!choice) throw Error("Clean Install cancelled.");
        const source=await midi.selectedLink(selected);
        try { await saveBackup(source); } finally {source.close();}
      }
      if (migrate) {
        const writer=new Updater(updater.access,log,{...updater.t,perRequest:0});
        returned=await installUnified(writer,selected,build,folder,(pct,label)=>{
          $("msg").textContent=label;
          if (pct===null) return;
          firmwareProgress(pct<14?"verify":pct<40?"loader":pct<96?"write":"reboot");
          setPercent(pct);
        },reset,log,{cleanSessions,resumeFromBackup:withBackup});
        build=returned.build;
        $("pkgver").textContent=build.displayLabel;
        if (!withBasic) progress("done");
      } else {
        if (resume) {
          if (!matchingLoader(selected.id,build.product)) throw Error("Choose the original firmware for Resume.");
          if (!await pinned.resume(build.image,build.product,firmwareProgress)) throw Error("Update loader disconnected");
        } else await pinned.installOn(await pinned.find(),build.image,build.product,firmwareProgress);
      }
      flashed=true;
      if(reset6) {
        const back=await pinned.identify();
        if(back?.id.text!==build.product) throw Error("Check the pedal after restart. Reset cancelled.");
        const link=await midi.selectedLink({...back,input:updater.access.inputs.get(back.inputId),output:updater.access.outputs.get(back.outputId)});
        try {
          const info=await readFirmwareInfo(link,undefined,true);
          if(info?.build!==build.build || info.layout!=="LIB6") throw Error("Unexpected build. Reset cancelled.");
          await clear(link,storageStatus);
          returned={...back,clean:true};
        } finally { link.close(); }
        if(!modules) progress("done");
      }
      firmwareInstalled(build.version);
      if (modules) {
        progress("done",undefined,true);
        const warning="Please wait. Do not disconnect USB.";
        $("msg").textContent=warning;
        const back=returned || await pinned.identify();
        if (back?.id.text!==build.product ||
            !back.inputId || !back.outputId)
          throw Error("Cannot verify the original pedal after restart.");
        const link=await midi.selectedLink({...back,input:updater.access.inputs.get(back.inputId),output:updater.access.outputs.get(back.outputId)});
        try {
          const choice=returned?.clean || await confirmStorage("Install basic modules?",
            "This will replace the installed effects with the "+modules.length+" basic modules. Your presets, IRs and imported NAM captures will be kept.","Install");
          if (choice) {
            if (choice.save) await saveBackup(link);
            let current=0;
            await replaceBasic(link,modules,text=>{
              storageStatus(text);
              if (text.startsWith("Installing ")) {
                current++;
                setPercent(100*(current-1)/modules.length);
                $("msg").textContent=warning+" · "+current+"/"+modules.length+" · "+text.slice("Installing ".length);
              }
            },build.build ? build : build.version);
            storageStatus("Installed all "+modules.length+" basic modules.");
          } else {
            cancelled=true;
            storageStatus("Module replacement cancelled.");
          }
        } finally { link.close(); }
      }
    });
    cleanRequested=false;
    if (cancelled) {
      $("msg").textContent="Firmware installed. Basic Pack installation cancelled.";
      return;
    }
    if (withBasic) {
      setPercent(100);
      drawSteps();
    }
    $("msg").textContent = "Completed · Package sent · " + build.displayLabel + " · "+((performance.now()-started)/1000).toFixed(1)+" s";
  } catch (error) {
    log(error.message);
    const details=/\b(?:LIB\d|NOR|SPL|JLFS|VM|Legacy|Modern)\b/i.test(error.message) ?
      "Could not verify the device or complete the transfer. Reconnect and check the pedal status." : error.message;
    $("msg").textContent = error.name==="AbortError" ?
      (flashed ? "Firmware installed. Basic Pack installation cancelled." : resume ? "Resume cancelled." : "Folder selection cancelled. Nothing written.") :
      (flashed ? "Firmware installed. Basic module replacement stopped. " : "Update stopped. ") + details;
  } finally {
    log($("msg").textContent);
    $("install-progress").hidden=true;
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
      const link=await midi.selectedLink(selected);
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
          choice=await confirmStorage("Restore user data?",
            "This will replace all installed modules, presets and user data with the contents of the selected backup.","Restore",
            archive.compute+" · "+archive.created.slice(0,10)+" · "+count("fx")+" modules · "+count("ir")+" IRs · "+count("preset")+" presets"+(archive.banks ? " in the active bank · "+archive.banks.length+" banks" : ""));
        } else {
          choice=await confirmStorage("Reset COMPUTE data?",
            "This will permanently delete all installed LLFX modules, presets, user micro presets, IRs and NAM captures, and reset pedal settings to defaults. The installed firmware is kept.","Reset");
        }
        if (!choice) { storageStatus("Cancelled."); return; }
        if (choice.save) await saveBackup(link);
        if (archive) await restore(link,archive,storageStatus);
        else await clear(link,storageStatus);
        storageStatus(archive ? "Backup restored." : "COMPUTE data cleared. Ready for a new preset.");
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
// Local file conversion is independent of the connected pedal and Restore.
$("nam-backup").onchange=async ({target})=>{
  const file=target.files[0];
  if (!file) return;
  target.value="";
  target.disabled=true;
  const result=$("nam-upgrade-result"), download=$("nam-download");
  if (!download.hidden) URL.revokeObjectURL(download.href);
  download.hidden=true;
  result.hidden=false;
  result.textContent="Checking backup and NAM engines…";
  try {
    const {upgradeNamBackup}=await import("./nam-backup.js?v=editor-081");
    const {copy,count}=await upgradeNamBackup(file,parseBackup);
    download.href=URL.createObjectURL(copy);
    download.download=file.name.replace(/\.compute-backup$/i,"")+"-NAM-v5.compute-backup";
    download.hidden=false;
    download.click();
    result.textContent=`Updated ${count} NAM bank(s) in the copy. Keep the original. Restoring replaces all pedal data.`;
  } catch (error) {
    result.textContent=error.message;
  } finally { target.disabled=false; }
};
const recoveryResult = $("device-result");
const tool = "python3 tools/device_recovery.py ";
async function recovery(action, file) {
  if (writing || probing) return;
  const selected = device;
  const bar = $("device-progress"), download = $("device-download");
  if (download.href) URL.revokeObjectURL(download.href);
  download.removeAttribute("href");
  download.hidden = true;
  recoveryResult.textContent = "";
  writing = true;
  render();
  try {
    if (action === "rom") {
      if (!hasStore(selected?.id) || !window.confirm("Stop audio and enter USB ROM recovery? Start the local tool first.")) return;
      await usePedal(()=>updater.uboot(id=>id.text===selected.id.text, selected));
      device = null;
      $("state").textContent = "USB ROM requested";
      recoveryResult.textContent = "Follow the local tool. Reconnect after the pedal restarts.";
    } else if (action === "backup") {
      if (selected?.id.text !== "BlackBox_972")
        throw new Error("Connect the USB NOR diagnostic build, or run "+tool+"backup in ROM mode.");
      const result = await usePedal(async()=>{
        const link = await midi.selectedLink(selected);
        try {
          return await backupDevice(link,(jedec,size,pass,done)=>{
            bar.hidden = false;
            bar.value = pass*size+done;
            recoveryResult.textContent = "JEDEC "+jedec.toString(16)+" · Pass "+(pass+1)+"/2 · "+Math.floor(done*100/size)+"%";
          });
        } finally {
          if (link.lost) { device=null; $("state").textContent="Check USB connection"; }
          link.close();
        }
      });
      download.href = URL.createObjectURL(new Blob([result.bytes],{type:"application/octet-stream"}));
      download.download = "COMPUTE-"+new Date().toISOString().slice(0,10)+".compute-device";
      download.hidden = false;
      download.click();
      recoveryResult.textContent = result.info+" Verified 1 MiB · NOR SHA-256 "+result.hash;
    } else {
      const factory = action==="factory";
      if (file.size > 2097152) throw new Error("File exceeds the recovery size limit.");
      const bytes = new Uint8Array(await file.arrayBuffer());
      const raw = !factory && bytes.length === 1048576;
      const hash = raw ? window.prompt("Enter the SHA-256 recorded when you captured this BIN.") : null;
      const {info,kind,layout} = factory ? {info:await inspectFactory(bytes),kind:"factory"} : await inspectDevice(bytes,hash);
      if (layout==="LIB5" || layout==="LIB6") {
        const probe=raw ? "Use the original .compute-device archive for the read-only ROM comparison." :
          "Read-only ROM comparison:\n"+tool+"probe-layout ./backup.compute-device";
        recoveryResult.textContent=info+" Use native Backup & Restore to write a "+layout+" archive. "+probe;
        return;
      }
      if (kind==="unknown" || (kind==="stock" && action==="legacy")) {
        recoveryResult.textContent = info+" Automatic restore unavailable.";
        return;
      }
      const proof = kind==="stock" ? " --stock-proof ./BlackBox.fwsc" : "";
      const args = factory ? "factory ./BlackBox.fwsc --assets ./M-EFCS.zip" :
        action+" "+(raw ? "./COMPUTE-NOR.bin --sha256 "+hash.trim() : "./backup.compute-device");
      const note = factory ? "Full recovery needs the official AM4 bank. Firmware alone may leave sounds unavailable." :
        "The utility checks this backup against the connected pedal. Restore replaces firmware and user data.";
      recoveryResult.textContent = info+" "+note+" Use your local paths in this dry run:\n"+tool+args+proof;
    }
  } catch (error) {
    recoveryResult.textContent = error.message;
  } finally {
    bar.hidden = true;
    writing = false;
    render();
  }
}
$("device-backup").onclick = ()=>recovery("backup");
$("device-rom").onclick = ()=>recovery("rom");
for (const action of ["restore","legacy","factory"]) {
  $("device-"+action).onclick = ()=>{
    const input = $("device-file");
    input.accept = action==="factory" ? ".fwsc" : ".compute-device,.bin";
    input.value = "";
    input.onchange = ()=>input.files[0] && recovery(action,input.files[0]);
    recoveryResult.textContent = action==="factory" ? "Select the official FWSC. The local tool reads M-EFCS from a folder or ZIP." :
      action==="legacy" ? "Select your verified pre-expansion COMPUTE backup. This reverts the device to that snapshot." :
      "Select a full device backup. For stock firmware use --stock-proof with the original FWSC.";
    input.click();
  };
}
$("nomidi").hidden = !!navigator.requestMIDIAccess;
$("connect").onclick = ()=>connect();

$("install").onclick = () => install(false);
$("resume").onclick = () => install(true);
$("resume-with-backup").onclick = () => install(true,true);
const query=new URLSearchParams(window.location.search);
const linkedVersion=query.get("version");
// Only a matching interrupted loader may resume a pinned archive image.
const experimentalStock=query.get("recovery")==="advanced" && query.get("restore")==="experimental";
const legacyLink=experimentalStock && ["m12-nor-dump-02","m5-dma16-01","m12-dma-live-04"].includes(linkedVersion);
const choices=installerChoices();
const picker=$("firmware-version");
$("version-control").hidden=legacyLink || choices.length<2;
const linkedChoice=installerLinkChoice(linkedVersion);
let selectedVersion=linkedChoice?.version ?? choices[0].version;
picker.replaceChildren(...choices.map(({version,label})=>new Option(version+" · "+label,version)));
let linkedOption;
if (linkedChoice && !choices.some(row=>row.version===selectedVersion)) {
  linkedOption=new Option(linkedChoice.version+" · "+linkedChoice.label,linkedChoice.version);
  linkedOption.hidden=true;
  linkedOption.disabled=true;
  picker.append(linkedOption);
}
picker.value=selectedVersion;
picker.onchange=()=>{
  if (writing || probing || legacyLink || !choices.some(row=>row.version===picker.value)) return;
  selectedVersion=picker.value;
  linkedOption?.remove();
  $("basic-modules").checked=false;
  cleanRequested=false;
  const url=new URL(window.location.href);
  url.searchParams.set("version",selectedVersion);
  history.replaceState(null,"",url);
  return loadManifest();
};
$("advanced").hidden=query.get("recovery")!=="advanced";
if (!$("advanced").hidden) $("advanced-options").open=true;
$("clean-install").onchange=()=>{
  cleanRequested=$("clean-install").checked;
  render();
};
bindTelemetryPreference($("installation-statistics"));
window.addEventListener("beforeunload", e => { if (writing) { e.preventDefault(); e.returnValue = ""; } });
drawSteps();
export const ready=loadManifest();

{
  function reconnect(pair) {
    $("stock-message").textContent="";
    $("stock-progress").hidden=true;
    $("stock-backup").value="";
    return connect(pair);
  }
  $("device-action").onchange=()=>{
    $("stock-message").textContent="";
    $("stock-progress").hidden=true;
    render();
  };
  $("connect").onclick=()=>reconnect();
  $("stock-pair").onclick=()=>reconnect({inputId:$("stock-in").value,outputId:$("stock-out").value});
  $("stock-in").onchange=$("stock-out").onchange=()=>{
    device=null;
    $("state").textContent="Connect selected ports";
    render();
  };
  renderStock=stockUI($,async action=>{
    if (writing || probing || !device) return;
    writing=true;
    render();
    try {
      if (!await usePedal(()=>midi.uniqueTarget(updater.access,device))) {
        device=null;
        $("state").textContent="Choose MIDI ports";
        $("stock-message").textContent="Cannot identify a single pedal. Choose its MIDI input and output. No changes were made.";
        $("stock-ports").hidden=false;
        $("stock-ports").open=true;
        return;
      }
      await action({selected:device,session,updater,lock:usePedal});
    } finally {
      writing=false;
      const pair=device && !device.auto && device.input.state==="connected" && device.output.state==="connected" ? device : null;
      if (device) await connect(pair);
      else render();
    }
  });
  render();
}
