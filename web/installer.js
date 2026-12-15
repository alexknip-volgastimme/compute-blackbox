import {bindTelemetryPreference, firmwareInstalled} from "./telemetry.js?v=installation-statistics-02";
// SPDX-License-Identifier: GPL-3.0-only
// Adapted from the pinned browser installer. Connect and reconnect only identify the pedal.
import {backupDevice, inspectDevice, inspectFactory} from "./recovery.js?v=1";
import { NEW_LAYOUT, IS_OTA, matchingLoader, m6SourceOK } from "./pxota.js?v=unified-3";
import { loadBuild, installerChoices, defaultVersion } from "./catalog.js?v=unified-default-1";

import {pedalSession,usePedal} from "./pedal-session.js?v=unified-3";
import {makeBackup,parseBackup,prepareRestore,restore,clear,basicFiles,replaceBasic} from "./storage.js?v=unified-panel-1";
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
let updater, device, build, renderStock, identifyStock;
let writing = false, probing = false, selection = 0;

function log(text) {
  $("log").textContent += "[" + new Date().toLocaleTimeString() + "] " + text + "\n";
  $("log").scrollTop = $("log").scrollHeight;
}
const bridgeSource = (id,product) => product==="BlackBox_972" && id?.model==="BlackBox" && [20,21].includes(id.version);
const bridgeLoader = (id,product) => product==="BlackBox_972" && id?.text==="ota-OpenPocket_900";
const migration=(id,pkg)=>pkg?.layout==="LIB4" &&
  ["BlackBox_020","BlackBox_972","BlackBox_973","ota-COMPUTE-From20_003","ota-COMPUTE-Backup_003"].includes(id?.text);
const hasStore = id => ["BlackBox_971", "BlackBox_972","BlackBox_973","BlackBox_974"].includes(id?.text);
const session=pedalSession(log, ()=>{
  if (writing || probing) return;
  device=null; $("state").textContent="Check USB connection"; render();
});
function render() {
  const id = device?.id;
  renderStock?.(device,writing || probing);
  const loader = id && IS_OTA(id);
  const blocked = id && NEW_LAYOUT(id);
  const unconfirmed=!!device?.problem || restoreOnly;
  $("connect").disabled = writing || probing || !navigator.requestMIDIAccess;
  picker.disabled = writing;
  $("basic-modules").disabled = writing || !build;
  for (const action of ["backup","restore","clear"])
    $(action).disabled=writing || probing || unconfirmed || !["BlackBox_972","BlackBox_973","BlackBox_974"].includes(id?.text);
  for (const action of ["backup","restore","factory","legacy","rom"])
    $("device-"+action).disabled = writing || probing || (action==="rom" && (unconfirmed || !hasStore(id)));
  $("devinfo").hidden = restoreOnly || !id;
  $("bbwarn").hidden = !blocked;
  $("install").hidden = !!loader;
  $("m6-bridge").hidden = !bridgeSource(id,build?.product);
  $("install").disabled = legacyLink || writing || probing || unconfirmed || !build || id?.model !== "BlackBox" || blocked || !(migration(id,build) || m6SourceOK(id, build?.product) || bridgeSource(id,build?.product));
  $("resume").hidden = !loader;
  $("resume").disabled = writing || probing || restoreOnly || !build || !loader || !(migration(id,build) || matchingLoader(id, build?.product) || bridgeLoader(id,build?.product));
  if (device) {
    $("d-model").textContent = loader ? "Loader" : "M-VAVE Black Box";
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
    if (!choices.some(entry => entry.version === picker.value)) throw new Error("This firmware is not available in the public installer");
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
async function connect(manual) {
  if (probing || writing) return;
  probing = true;
  device = null;
  render();
  $("state").textContent = "Searching…";
  try {
    updater=await session.open();
    device = await usePedal(()=>identifyStock ? identifyStock($,updater,manual) : updater.identify());
    if (identifyStock) {
      $("connect").textContent=device ? "Reconnect" : "Connect";
      $("state").textContent=device ? "Connected · "+device.id.text : "Check MIDI ports";
    } else $("state").textContent=device ? "Connected" : "Pedal not found";
    log(device ? device.id.text + " · " + device.name : "No response" + updater.seen());
  } catch (error) {
    $("state").textContent = "MIDI error";
    $(identifyStock ? "stock-message" : "msg").textContent = error.message;
  } finally {
    probing = false;
    render();
  }
}
async function install(resume) {
  if (writing || probing || !device || !build || (legacyLink && !resume)) return;
  const selected = device;
  const version = picker.value;
  const legacy = hasStore(device.id) && device.id.text > build.product;
  const bridge=bridgeSource(selected.id,build.product) || (resume && bridgeLoader(selected.id,build.product));
  const migrate=migration(selected.id,build);
  if (!confirm((migrate ? "Choose a private backup folder. The temporary service may replace OTA scratch before the snapshot. Keep the saved files for Resume. " +
      (selected.id.text==="BlackBox_020" ? "This replaces the stock firmware and sound bank. " : "") : bridge ? "This installs a preparation firmware first and removes factory sounds and presets. " : legacy ? "This rollback erases installed effects. " : "") + (resume ? "Resume writing " : "Write ") + build.displayLabel + " to " + selected.id.text + "?")) return;
  const withBasic=$("basic-modules").checked;
  let flashed=false;
  writing = true;
  render();
  $("msg").textContent = "";
  $("state").textContent = "Updating";
  progress("start");
  try {
    const folder=migrate ? await window.showDirectoryPicker({mode:"readwrite",id:"compute-backups"}) : null;
    await usePedal(async()=>{
      const modules=withBasic ? await basicFiles() : null;
      const dev = await updater.find();
      if (!dev || dev.id.text !== selected.id.text || dev.link.input.id !== selected.inputId || dev.link.output.id !== selected.outputId) {
        dev?.link.close();
        throw new Error("The device changed. Reconnect the pedal.");
      }
      if (migrate) {
        const pair={...selected,input:dev.link.input,output:dev.link.output,auto:true};
        dev.link.close();
        const {installUnified}=await import("./stock.js?v=unified-panel-1");
        const {conflictingTarget}=await import("./stock-midi.js?v=unified-ports-1");
        const other=await conflictingTarget(updater.access,pair);
        if (other) throw Error("Another MIDI route answered as "+other.id.text+" ("+
          other.input.name+" / "+other.output.name+"). Disable duplicate routes or disconnect the other pedal and reconnect.");
        await installUnified(updater,pair,build,folder,(pct,label)=>{
          $("msg").textContent=label;
          progress(pct<24?"verify":pct<40?"loader":pct<96?"write":"reboot");
          $("bar").style.width=pct+"%";
        });
        progress("done");
      } else if (bridge) {
        const preparation=await loadBuild("m5-dma16-01");
        $("msg").textContent="Preparing the pedal for "+build.displayLabel+"…";
        if (resume) {
          dev.link.close();
          if (!await updater.resume(preparation.image,preparation.product,progress)) throw Error("Preparation interrupted. Reconnect and use Resume update.");
        } else await updater.installOn(dev,preparation.image,preparation.product,progress);
        $("msg").textContent="Preparation complete. Installing "+build.displayLabel+"…";
        const prepared=await updater.find(id=>id.text===preparation.product);
        if (!prepared || prepared.link.input.id!==selected.inputId || prepared.link.output.id!==selected.outputId) {
          prepared?.link.close();
          throw Error("Preparation completed. Reconnect the pedal and click Install to continue.");
        }
        await updater.installOn(prepared,build.image,build.product,progress);
      } else if (resume) {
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
            (!migrate && !resume && (back.inputId!==selected.inputId || back.outputId!==selected.outputId)))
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
          choice=await confirmStorage("Restore user data?",
            "This will replace all installed modules, presets and user data with the contents of the selected backup.","Restore",
            archive.compute+" · "+archive.created.slice(0,10)+" · "+count("fx")+" modules · "+count("ir")+" IRs · "+count("preset")+" presets");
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
        const link = await session.selectedLink(selected);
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
      const {info,kind} = factory ? {info:await inspectFactory(bytes),kind:"factory"} : await inspectDevice(bytes,hash);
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
const linkedVersion = new URLSearchParams(window.location.search).get("version");
const choices = installerChoices();
const query=new URLSearchParams(window.location.search);
const experimentalStock=query.get("restore")==="experimental";
const legacyLink=experimentalStock && ["m12-nor-dump-02","m5-dma16-01","m12-dma-live-04"].includes(linkedVersion);
const restoreOnly=experimentalStock && !legacyLink;
$("advanced").hidden=restoreOnly || query.get("recovery")!=="advanced";
if (restoreOnly) {
  document.title="Backup & Restore · COMPUTE";
  for (const el of document.querySelectorAll("[data-install]")) el.hidden=true;
  for (const id of ["stock-heading","stock-intro","stock-help"]) $(id).hidden=false;
  $("connect-note").textContent="Close the editor and USB audio apps. Connect one Black Box by USB and allow MIDI access. Keep the pedal powered.";
  $("connect").disabled=true;
} else bindTelemetryPreference($("installation-statistics"));
if (legacyLink) {
  // Explicit recovery links may only finish the named interrupted update.
  choices.splice(0,choices.length,{version:linkedVersion,series:"M12",title:"Resume · "+linkedVersion});
}
$("firmware-m12").hidden = !choices.some(build => build.series === "M12");
$("firmware-earlier").hidden = !choices.some(build => build.series !== "M12");
for (const { version, title, series } of choices)
  $(series==="M12" ? "firmware-m12" : "firmware-earlier").append(new Option(title, version));
picker.value = choices.some(build => build.version === linkedVersion) ? linkedVersion : defaultVersion;
picker.onchange = loadManifest;
window.addEventListener("beforeunload", e => { if (writing) { e.preventDefault(); e.returnValue = ""; } });
drawSteps();
export const ready=restoreOnly ? Promise.resolve() : loadManifest();

if (restoreOnly) {
  const {stockUI}=await import("./stock.js?v=unified-panel-1");
  const midi=await import("./stock-midi.js?v=unified-ports-1");
  identifyStock=midi.identifyStock;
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
      const pair=device?.input?.state==="connected" && device.output.state==="connected" ? device : null;
      if (device) await connect(pair);
      else render();
    }
  });
  render();
}
