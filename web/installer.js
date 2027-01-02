import {bindTelemetryPreference, firmwareInstalled} from "./telemetry.js?v=installation-statistics-02";
// SPDX-License-Identifier: GPL-3.0-only
// Adapted from the pinned browser installer. Connect and reconnect only identify the pedal.
import {backupDevice, inspectDevice, inspectFactory, extractPresets} from "./recovery.js?v=editor-081";
import {lib6Writers,layoutServices,migrationServices} from "./stock-plan.js?v=ota-1";
import {recoveryReader,chooseBackupFolder,stockUI,installUnified,verifyUpgrade,modernHint,factorySource} from "./stock.js?v=stock-3235794434a5";
import * as midi from "./stock-midi.js?v=ota-1";
import { Updater, IS_OTA, IS_OPENPOCKET, matchingLoader, m6SourceOK } from "./pxota.js?v=ota-1";
import {readFirmwareInfo,installedLabel} from "./firmware-info.js?v=editor-081";
import {loadBuild,installerChoices,installerVersion,installerChannel,recoveryVersions} from "./catalog.js?v=dist-b4d44d6f7d9e";
import * as ota from "./ota-recovery.js?v=ota-1";

import {pedalSession,usePedal} from "./pedal-session.js?v=editor-081";
import {checkRefresh,planUpgrade,verifyRestore,makeBackup,parseBackup,prepareRestore,restore,clear,basicFiles,replaceBasic} from "./storage.js?v=dist-b4d44d6f7d9e";
const $ = id => document.getElementById(id);
const STEPS = ["start", "verify", "loader", "write", "reboot", "done"];
const labels = ["Connecting", "Verifying", "Preparing", "Installing", "Restarting", "Completed"];
let stepAt = -1, percent = 0;
function drawSteps(withBasic=false) {
  const last=stepAt===STEPS.indexOf("done") ? "Installing Basic Pack…" : "Basic Pack";
  const stages=withBasic ? [...labels.slice(0,-1),last] : labels;
  $("steps").innerHTML = stages.map((s, i) =>
    `<span class="${i < stepAt ? "done" : i === stepAt ? "on" : ""}">${s}</span>`).join("");
}
function setPercent(pct) {
  percent=Math.max(percent,Math.min(100,pct));
  pct=percent;
  $("bar").style.width = pct.toFixed(1) + "%";
  $("install-progress-bar").setAttribute?.("aria-valuenow",pct.toFixed(1));
}
function progress(kind, n, withBasic=false, exact) {
  if (kind==="start") percent=0;
  const k = STEPS.indexOf(kind);
  if (k >= 0 && (k !== stepAt || kind==="start")) { stepAt = k; drawSteps(withBasic); }
  const est = kind === "verify" ? 40 : kind === "write" ? 2700 : 0;   // requests: step 1 ~30, step 2 ~2 x 1300
  const base = { start: 0, verify: 2, loader: 8, write: 12, reboot: 96, done: 100 }[kind] ?? 0;
  const span = kind === "verify" ? 6 : kind === "write" ? 84 : 0;
  const pct = base + (est && typeof n === "number" ? Math.min(1, n / est) * span : 0);
  $("install-progress").hidden=false;
  setPercent((exact ?? pct)*(withBasic ? 0.75 : 1));
}

let updater, device, build, renderStock;
let recovery={};
const ordinary=id=>/^ota-OpenPocket_90[67]$/.test(id?.text);
async function unique(selected) {
  const listener=selected.input.onmidimessage;
  try {
    if (!await midi.uniqueTarget(updater.access,{...selected,auto:true}))
      throw Error("Multiple MIDI routes. Connect only the original pedal.");
  } finally { selected.input.onmidimessage=listener; }
}
let writing = false, probing = false, cleanRequested = false;

function log(text) {
  $("log").textContent += "[" + new Date().toLocaleTimeString() + "] " + text + "\n";
  $("log").scrollTop = $("log").scrollHeight;
}
const factory6=(selected,pkg)=>pkg?.layout==="LIB6" && factorySource(selected?.id);
const transition=(selected,pkg)=>pkg?.layout==="LIB6" &&
  (lib6Writers.includes(selected?.id.text) || /^BlackBox_97[45]$/.test(selected?.id.text));
const migration=(selected,pkg)=>factory6(selected,pkg) || transition(selected,pkg);
const hasRomKey = id => !!id && IS_OPENPOCKET(id);
const session=pedalSession(log, ()=>{
  if (writing || probing) return;
  device=null; $("state").textContent="Check USB connection"; render();
});
function render() {
  const id = device?.id;
  renderStock?.(device,writing || probing);
  const loader = id && IS_OTA(id);
  const unconfirmed=!!device?.problem;
  $("version-current").disabled=$("version-previous").disabled=writing || probing || !!recovery.block;
  $("connect").disabled = writing || probing || !navigator.requestMIDIAccess;
  $("connect").className= id || !$("stock-ports").hidden ? "alt connected" : "go";
  $("connect-note").hidden=!!id || !$("stock-ports").hidden;
  $("state").className="pill"+(id && !unconfirmed ? " ok" : unconfirmed ? " warn" : "");
  const installed=device?.firmwareInfo;
  $("verify-upgrade").hidden=installed?.abi!=="1.6" || installed.build!==build?.build;
  $("verify-upgrade").disabled=writing || probing || unconfirmed;
  const crossing=transition(device,build);
  const clean=factory6(device,build);
  const canReset=!loader && !legacyLink && installed?.layout==="LIB6" && build?.layout==="LIB6";
  if (!canReset) cleanRequested=false;
  $("migration-note").hidden=!(crossing || clean);
  $("keep-data").hidden=!canReset;
  $("compat-note").hidden=installed?.abi!=="1.4" || build?.llfxAbi!=="1.5" || cleanRequested;
  const relocating=canReset && !cleanRequested && build.llfxAbi==="1.6" && installed.abi!=="1.6";
  if (legacyLink || crossing || relocating) $("basic-modules").checked=false;
  $("basic-modules").disabled=legacyLink || crossing || relocating || writing || probing || !build || !id;
  for (const action of ["backup","restore","clear"])
    $(action).disabled=writing || probing || unconfirmed || !["BlackBox_972","BlackBox_973","BlackBox_974","BlackBox_975","BlackBox_976","BlackBox_977"].includes(id?.text);
  for (const action of ["backup","reader","presets","restore","factory","legacy","rom","helper"])
    $("device-"+action).disabled = writing || probing || (["backup","reader"].includes(action) && (!id || unconfirmed)) || (action==="reader" && device?.route!=="app") || (action==="rom" && (unconfirmed || !hasRomKey(id)));
  $("devinfo").hidden = !id;
  $("install").hidden = !!loader;
  $("mode-label").hidden=!canReset;
  $("clean-install").disabled=writing || probing || !canReset;
  $("clean-install").checked=cleanRequested;
  $("install").textContent=cleanRequested ? "Clean Install" : "Install COMPUTE";
  $("clean-install-note").hidden=!(cleanRequested || (loader && migration(device,build)));
  $("install").disabled = (installed?.abi==="1.6" && build?.llfxAbi!=="1.6") || legacyLink || writing || probing || unconfirmed || !build || !id || !(migration(device,build) || m6SourceOK(id, build?.product));
  $("resume").hidden = !loader || layoutServices.includes(id?.text);
  $("resume").disabled = writing || probing || !build || !loader || !(migration(device,build) || matchingLoader(id, build?.product));
  $("resume-with-backup").hidden=clean || crossing || !migrationServices.includes(id?.text) || !build;
  $("resume-with-backup").disabled=$("resume").disabled;
  $("ota-state").textContent=writing ? "" : recovery.message || "";
  $("ota-state").hidden=!$("ota-state").textContent;
  $("cancel-ota").hidden=!recovery.cancel || !id;
  $("cancel-ota").disabled=writing || probing;
  if (recovery.block) {
    for (const action of ["install","clean-install","basic-modules","clear","restore"])
      $(action).disabled=true;
    if (!recovery.resume) $("resume").disabled=true;
  }
  if (device) $("d-fw").textContent=installedLabel(device);
}
async function loadManifest() {
  const version=targetVersion;
  const modern=legacyLink ? false : factorySource(device.id) ? null : modernHint(device.id);
  if (build?.version===version && (modern===null ? build.packageFor :
      build.image && modern===["BlackBox_975","BlackBox_977"].includes(build.product))) return;
  build=null;
  $("package-status").hidden=false;
  $("pkgver").textContent="Checking package…";
  try {
    build=await loadBuild(version,modern);
    $("package-status").hidden=selectable;
    $("pkgver").textContent=legacyLink ? "Resume interrupted update" : build.label;
    if (build.sha256) log(build.label+" · SHA-256 "+build.sha256);
  } catch (error) {
    $("pkgver").textContent="Package verification failed";
    $("msg").textContent=error.message;
  }
}
async function connect(manual) {
  if (probing || writing) return;
  probing = true;
  device = null;
  recovery={};
  render();
  $("state").textContent = "Searching…";
  try {
    updater=await session.open();
    device=await usePedal(async()=>{
      const selected=await midi.identifyStock($,updater,manual);
      if (["BlackBox_974","BlackBox_975","BlackBox_976","BlackBox_977"].includes(selected?.id.text)) {
        const link=await midi.selectedLink(selected);
        try {
          selected.firmwareInfo=await readFirmwareInfo(link);
          if (selected.firmwareInfo?.layout==="LIB6") selected.ota=await ota.status(link);
        }
        finally { link.close(); }
      }
      return selected;
    });
    if (device && !device.problem) {
      const tracked=ordinary(device.id) || /^BlackBox_97[67]$/.test(device.id.text);
      const r=tracked ? ota.pending() : null;
      if (r) {
        targetVersion=r.version;
        cleanRequested=$("basic-modules").checked=false;
        showVersion();
      }
      await loadManifest();
      if (ordinary(device.id)) {
        await usePedal(async()=>{
          await unique(device);
          const link=await midi.selectedLink(device);
          try { await ota.inspectLoader(link,device,build,r); }
          finally { link.close(); }
        });
        recovery={block:true,resume:true,message:"Update loader ready. Resume COMPUTE "+r.version+" with the original package."};
      } else if (tracked && (r || device.ota?.state)) {
        await usePedal(async()=>{
          await unique(device);
          const link=await midi.selectedLink(device);
          try {
            device.firmwareInfo=await readFirmwareInfo(link,undefined,true);
            device.ota=await ota.status(link);
            if (r && !device.ota && ota.matches(device.firmwareInfo,build)) await checkRefresh(link);
            recovery=ota.inspectApp(device,build,r);
            recovery.block=!recovery.done;
          } finally { link.close(); }
        });
      }
    }
    $("connect").textContent=device ? "Reconnect" : "Connect";
    $("state").textContent=recovery.done ? "Completed" : recovery.resume ? "Loader ready" :
      recovery.block ? "Check update" : device ? "Connected" : "Choose MIDI ports";
    log(device ? "Protocol ID: " + device.id.text + " · " + device.name : "No response" + updater.seen());
  } catch (error) {
    recovery={block:true,message:error.message};
    $("state").textContent = "Update unconfirmed";
    $("msg").textContent = error.message;
  } finally {
    probing = false;
    render();
  }
}
async function install(resume,withBackup=false) {
  if (writing || probing || !device || !build || (legacyLink && !resume) ||
      (recovery.block && !(resume && recovery.resume))) return;
  const selected = device;
  const started=performance.now();
  const reset=cleanRequested;
  const relocate=!resume && !reset && build.layout==="LIB6" && build.llfxAbi==="1.6" &&
    /^BlackBox_97[67]$/.test(selected.id.text) && selected.firmwareInfo?.abi!=="1.6";
  const migrate=relocate || migration(selected,build);
  const reset6=!resume && reset && !migrate && build.layout==="LIB6" && selected.firmwareInfo?.layout==="LIB6";
  const withBasic=!relocate && !legacyLink && !recovery.resume && $("basic-modules").checked;
  let flashed=false, cancelled=false, recovered=false, warning, completed;
  let track;
  const firmwareProgress=(kind,n)=>{
    track?.(kind);
    progress(reset6 && kind==="done" ? "reboot" : kind,n,withBasic);
  };
  writing = true;
  render();
  $("msg").textContent = "";
  $("state").textContent = "Updating";
  firmwareProgress("start");
  try {
    const folder=migrate ? await chooseBackupFolder(resume,factory6(selected,build)) : withBackup ? await chooseBackupFolder(true) : null;
    await usePedal(async()=>{
      const modules=withBasic ? await basicFiles(build.version,build.llfxAbi) : null;
      const other=await midi.conflictingTarget(updater.access,{...selected,auto:true});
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
        let stage;
        returned=await installUnified(writer,selected,build,folder,(pct,label)=>{
          if (stage!==label && pct!==null) log("Stage · "+label);
          stage=label;
          $("msg").textContent=label;
          if (pct===null) return;
          progress(pct<14?"verify":pct<40?"loader":pct<96?"write":"reboot",undefined,withBasic,pct);
        },reset,log);
        warning=returned.warning;
        if (returned.build.version!==targetVersion) {
          recovered=true;
          return;
        }
        build=returned.build;
        $("pkgver").textContent=build.displayLabel;
        if (!withBasic) progress("done");
      } else {
        if (build.layout==="LIB6") {
          if (!resume) {
            const link=await midi.selectedLink(selected);
            try {
              const info=await readFirmwareInfo(link,undefined,true);
              const live=await ota.status(link);
              if (!info || info.build!==selected.firmwareInfo?.build || live?.uid!==selected.ota?.uid || live?.state)
                throw Error("Pedal changed. Reconnect before updating.");
            } finally { link.close(); }
          }
          await unique(selected);
          const r=resume ? ota.pending() : ota.begin(selected,build);
          track=ota.guard(pinned,build,r,unique);
        }
        if (resume) {
          if (!matchingLoader(selected.id,build.product)) throw Error("Choose the original firmware for Resume.");
          if (!await pinned.resume(build.image,build.product,firmwareProgress)) throw Error("Update loader disconnected");
        } else await pinned.installOn(await pinned.find(),build.image,build.product,firmwareProgress);
        if (track) {
          const back=await pinned.find();
          try {
            await unique(back);
            back.firmwareInfo=await readFirmwareInfo(back.link,undefined,true);
            back.ota=await ota.status(back.link);
            if (!back.ota) await checkRefresh(back.link);
            if (!ota.inspectApp(back,build,ota.pending()).done)
              throw Error("Could not confirm the requested firmware. Reconnect to check the update.");
          } finally { back.link.close(); }
        }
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
                setPercent(75+25*(current-1)/modules.length);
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
    if (recovered) {
      $("msg").textContent="Interrupted installation recovered. Click Install COMPUTE to update.";
      return;
    }
    if (cancelled) {
      $("msg").textContent="Firmware installed. Basic Pack installation cancelled.";
      return;
    }
    if (withBasic) {
      setPercent(100);
      drawSteps();
    }
    completed = "Completed · Package sent · " + build.displayLabel + " · "+((performance.now()-started)/1000).toFixed(1)+" s";
    if (warning) completed+=" · "+warning;
  } catch (error) {
    log(error.message);
    const details=!relocate && !lib6Writers.includes(selected.id.text) && /\b(?:LIB\d|NOR|SPL|JLFS|VM|Legacy|Modern)\b/i.test(error.message) ?
      "Could not verify the device or complete the transfer. Reconnect and check the pedal status." : error.message;
    $("msg").textContent = error.name==="AbortError" ?
      (flashed ? "Firmware installed. Basic Pack installation cancelled." : resume ? "Resume cancelled." : "Folder selection cancelled. Nothing written.") :
      (flashed ? "Firmware installed. Basic module replacement stopped. " : track ? "Update unconfirmed. Keep power connected. " : "Update stopped. ") + details;
  } finally {
    const outcome=$("msg").textContent;
    const sent=flashed && build;
    const expected=sent && !legacyLink && sent.layout==="LIB6" ? sent : null;
    if (expected) $("msg").textContent="Verifying "+expected.label+" after restart…";
    $("install-progress").hidden=true;
    writing = false;
    await connect();
    if (expected) {
      const info=device?.firmwareInfo;
      if (device?.id.text!==expected.product || info?.build!==expected.build ||
          info.version!==expected.version || info.profile!==expected.profile ||
          info.layout!==expected.layout || info.abi!==expected.llfxAbi) {
        const detail=completed ? warning : outcome.replace(/^Firmware installed\. /,"");
        $("msg").textContent="Package sent. Could not confirm "+expected.label+" after restart. Reconnect to check the installed version."+
          (detail ? " "+detail : "");
      } else {
        $("msg").textContent=completed || outcome;
        firmwareInstalled(expected.version);
      }
    } else if (sent) {
      if (completed) $("msg").textContent=completed;
      firmwareInstalled(sent.version);
    }
    log($("msg").textContent);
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
function confirmStorage(title,warning,action,summary="",mounted=true) {
  const dialog=$("storage-confirm");
  $("confirm-title").textContent=title;
  $("confirm-warning").textContent=warning;
  $("confirm-summary").hidden=!summary;
  $("confirm-summary").textContent=summary;
  $("confirm-apply").textContent=action;
  $("save-first").checked=mounted;
  if ($("save-first").parentElement) $("save-first").parentElement.hidden=!mounted || action==="Clean Install";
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
      if (action==="verify") {
        storageStatus("Checking the original backup…");
        const warning=await verifyUpgrade(selected,build,file,
          p=>storageStatus("Verifying installation… "+Math.floor(p*100)+"%"));
        storageStatus("Verified firmware, banks, working preset, library and settings. "+(warning || ""));
        return;
      }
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
          const {mounted}=await prepareRestore(link,archive,storageStatus);
          const count=kind=>archive.files.filter(f=>f.kind===kind).length;
          choice=await confirmStorage("Restore user data?",
            (mounted ? "This will replace all installed modules, presets and user data with the contents of the selected backup." : "Initialize storage and recover from the selected backup. Keep your original file.")+
            (archive.dirtyWithoutWork ? " The source firmware omitted unsaved edits. Only saved data can be recovered." : ""),"Restore",
            archive.compute+" · "+archive.created.slice(0,10)+" · "+count("fx")+" modules · "+count("ir")+" IRs · "+count("preset")+" presets"+(archive.banks ? " in the active bank · "+archive.banks.length+" banks" : ""),mounted);
        } else {
          choice=await confirmStorage("Reset COMPUTE data?",
            "This will permanently delete all installed LLFX modules, presets, user micro presets, IRs and NAM captures, and reset pedal settings to defaults. The installed firmware is kept.","Reset");
        }
        if (!choice) { storageStatus("Cancelled."); return; }
        if (choice.save) await saveBackup(link);
        if (archive) {
          await restore(link,archive,storageStatus);
          if(selected.firmwareInfo?.abi==="1.6") await verifyRestore(link,planUpgrade(archive),storageStatus);
        }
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
$("verify-upgrade").onclick=()=>$("upgrade-file").click();
$("upgrade-file").onchange=event=>{
  const file=event.target.files[0];
  event.target.value="";
  if (file) return manage("verify",file);
};
$("clear").onclick=()=>manage("clear");
$("restore").onclick=()=>$("backup-file").click();
$("backup-file").onchange=event=>{
  const file=event.target.files[0];
  event.target.value="";
  if (file) return manage("restore",file);
};
const recoveryResult = $("device-result");
const tool = "python3 tools/device_recovery.py ";
async function advancedRecovery(action, file) {
  if (writing || probing) return;
  const selected = device;
  const bar = $("device-progress"), download = $("device-download");
  const presets=$("preset-downloads");
  for(const a of presets.querySelectorAll("a")) URL.revokeObjectURL(a.href);
  presets.replaceChildren();
  const staged=action==="reader" || ["writer","usb","resume"].includes(selected?.route) || /^ota-/i.test(selected?.id.text || "");
  function offer(bytes) {
    download.href=URL.createObjectURL(new Blob([bytes],{type:"application/octet-stream"}));
    download.textContent="Save verified device backup";
    download.download="COMPUTE-"+Date.now()+(staged?".staged":"")+".compute-device";
    download.hidden=false;
    download.click();
  }
  if (download.href) URL.revokeObjectURL(download.href);
  download.removeAttribute("href");
  download.hidden = true;
  recoveryResult.textContent = "";
  writing = true;
  render();
  try {
    if (action==="helper") {
      recoveryResult.textContent="Downloading and verifying the ROM backup helper…";
      const {romBackupHelper}=await import("./rom-backup.js");
      download.href=URL.createObjectURL(await romBackupHelper());
      download.download="blackbox-rom-backup.pyz";
      download.textContent="Download ROM backup helper again";
      download.hidden=false;
      download.click();
      recoveryResult.textContent="Helper verified. Start it from the download folder before entering ROM.";
    } else if (action === "rom") {
      if (!hasRomKey(selected?.id) || !window.confirm("Stop audio and enter USB ROM recovery? Start the local tool first.")) return;
      await usePedal(()=>updater.uboot(id=>id.text===selected.id.text, selected));
      device = null;
      $("state").textContent = "USB ROM requested";
      recoveryResult.textContent = "Follow the local tool. Reconnect after the pedal restarts.";
    } else if (action==="reader" || action==="backup") {
      if(!selected) throw Error("Connect and select the pedal's USB MIDI ports.");
      await usePedal(async()=>{
        if(!await midi.uniqueTarget(updater.access,selected)) throw Error("Choose one pedal's MIDI input and output.");
        if(action==="reader") {
          let savedHash;
          const done=await recoveryReader(updater,selected,(pct,label)=>{
            recoveryResult.textContent=label;
            if(pct!==null) {bar.hidden=false;bar.max=100;bar.value=pct;}
          },result=>{offer(result.bytes); savedHash=result.hash;});
          recoveryResult.textContent=done ? "Verified staged backup. The installed firmware restarted. NOR SHA-256 "+savedHash : "Cancelled.";
          if(done) {device=null; $("state").textContent="Reconnect after restart";}
          return;
        }
        const link=await midi.selectedLink(selected);
        try {
          const result=await backupDevice(link,(jedec,size,pass,done,passes=2)=>{
            bar.hidden=false;bar.max=passes*size;bar.value=pass*size+done;
            recoveryResult.textContent="JEDEC "+jedec.toString(16)+" · Pass "+(pass+1)+"/"+passes+" · "+Math.floor(done*100/size)+"%";
          });
          offer(result.bytes);
          recoveryResult.textContent=(staged ? "Running service snapshot. " : "")+result.info+
            " Verified 1 MiB · NOR SHA-256 "+result.hash;
        } finally {
          if(link.lost) {device=null; $("state").textContent="Check USB connection";}
          link.close();
        }
      });
    } else {
      const factory = action==="factory";
      if (file.size > 2097152) throw new Error("File exceeds the recovery size limit.");
      const bytes = new Uint8Array(await file.arrayBuffer());
      const raw = !factory && bytes.length === 1048576;
      const hash = raw ? window.prompt("Enter the SHA-256 recorded when you captured this BIN.") : null;
      if(action==="presets") {
        const {layout,files}=await extractPresets(bytes,hash);
        for(const file of files) {
          const row=document.createElement("li"), link=document.createElement("a");
          link.href=URL.createObjectURL(new Blob([file.bytes]));
          link.download=file.name;
          link.textContent=file.label+" · "+file.name;
          row.append(link); presets.append(row);
        }
        recoveryResult.textContent=layout+(files.length ? " · Download the recovered banks or working preset." : " · No saved presets.");
        return;
      }
      const {info,kind,layout} = factory ? {info:await inspectFactory(bytes),kind:"factory"} : await inspectDevice(bytes,hash);
      if (layout && !(kind==="legacy" && layout==="LIB2")) {
        recoveryResult.textContent=info+" Use Extract presets for local recovery. Restore Backup checks the complete image and the connected pedal before allowing a write.";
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
    if(error.backup) offer(error.backup);
    recoveryResult.textContent=error.message+(download.hidden ? "" : " Verified snapshot available below.")+
      (action==="reader" ? " If the reader has started, reconnect and use Save device backup." : "");
  } finally {
    bar.hidden = true;
    writing = false;
    render();
  }
}
$("device-backup").onclick = ()=>advancedRecovery("backup");
$("device-helper").onclick = ()=>advancedRecovery("helper");
$("device-reader").onclick = ()=>advancedRecovery("reader");
$("device-rom").onclick = ()=>advancedRecovery("rom");
for (const action of ["restore","legacy","factory","presets"]) {
  $("device-"+action).onclick = ()=>{
    const input = $("device-file");
    input.accept = action==="factory" ? ".fwsc" : ".compute-device,.bin";
    input.value = "";
    input.onchange = ()=>input.files[0] && advancedRecovery(action,input.files[0]);
    recoveryResult.textContent = action==="presets" ? "Select a .compute-device archive or a raw BIN with its original SHA-256." : action==="factory" ? "Select the official FWSC. The local tool reads M-EFCS from a folder or ZIP." :
      action==="legacy" ? "Select a pre-expansion COMPUTE backup to check it locally." :
      "Select a full device backup. For stock firmware use --stock-proof with the original FWSC.";
    input.click();
  };
}
$("nomidi").hidden = !!navigator.requestMIDIAccess;
$("connect").onclick = ()=>connect();

$("install").onclick = () => install(false);
$("cancel-ota").onclick=async()=>{
  if (!device || !recovery.cancel || writing || probing ||
      !confirm("Check the full device backup and cancel this update? Audio pauses during verification. Keep USB connected.")) return;
  const selected=device;
  writing=true;
  render();
  let message;
  try {
    await usePedal(async()=>{
      await unique(selected);
      const link=await midi.selectedLink(selected);
      try {
        await ota.cancel(link,selected,ota.pending(),loadBuild,recoveryVersions,(_id,size,pass,n)=>{
          $("msg").textContent="Checking device · "+Math.floor(50*(pass+n/size))+"%";
        },unique);
      } finally { link.close(); }
    });
    message="Update cancelled. Installed firmware and user data kept.";
  } catch (error) {
    message="Cancellation unconfirmed. "+error.message;
  } finally {
    writing=false;
    await connect();
    $("msg").textContent=message;
  }
};
$("resume").onclick = () => install(true);
$("resume-with-backup").onclick = () => install(true,true);
const query=new URLSearchParams(window.location.search);
const linkedVersion=query.get("version");
// Only a matching interrupted loader may resume a pinned archive image.
const experimentalStock=query.get("recovery")==="advanced" && query.get("restore")==="experimental";
const legacyLink=experimentalStock && ["m12-nor-dump-02","m5-dma16-01","m12-dma-live-04"].includes(linkedVersion);
let targetVersion=legacyLink ? linkedVersion : installerVersion(linkedVersion);
const selectable=Object.values(installerChoices).includes(targetVersion);
$("version-control").hidden=!selectable;
$("package-status").hidden=selectable;
$("version-channel").hidden=legacyLink;
function showVersion() {
  $("version-current").checked=targetVersion===installerChoices.current;
  $("version-previous").checked=targetVersion===installerChoices.previous;
  $("version-channel").textContent=installerChannel(targetVersion);
  $("pkgver").textContent=legacyLink ? "Resume interrupted update" : "COMPUTE "+targetVersion;
}
for (const [channel,version] of Object.entries(installerChoices)) {
  const radio=$("version-"+channel);
  radio.value=version;
  $(channel+"-version").textContent=version;
  radio.onchange=async()=>{
    if (!selectable || writing || probing || !radio.checked || version===targetVersion) return;
    targetVersion=version;
    build=null;
    cleanRequested=false;
    $("basic-modules").checked=false;
    $("msg").textContent="";
    showVersion();
    query.set("version",version);
    window.history?.replaceState(null,"","?"+query+window.location.hash);
    probing=!!device && !device.problem;
    render();
    if (!probing) return;
    try { await loadManifest(); }
    finally { probing=false; render(); }
  };
}
showVersion();
try {
  const r=ota.pending();
  if (r && !legacyLink) recovery={block:true,message:"Unfinished COMPUTE "+r.version+" update. Connect the original pedal to check progress."};
} catch (error) { recovery={block:true,message:error.message}; }
if (query.get("recovery")==="advanced") $("advanced-options").open=true;
$("clean-install").onchange=()=>{
  cleanRequested=$("clean-install").checked;
  render();
};
bindTelemetryPreference($("installation-statistics"));
window.addEventListener("beforeunload", e => { if (writing) { e.preventDefault(); e.returnValue = ""; } });
drawSteps();
export const ready=Promise.resolve();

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
