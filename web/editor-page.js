import {Updater} from "./pxota.js?v=identity-1";
import {identifyEditor} from "./editor-firmware.js?v=ota-1";
import {firmwareDetails} from "./firmware-info.js?v=editor-081";
import {bindTelemetryPreference} from "./telemetry.js?v=installation-statistics-02";
import {dumpNor, bluetoothDiagnostic, hardwareDspDiagnostic} from "./llfx.js?v=dma-085";
import {startCopilot} from "./copilot.js?v=editor-081";
import { startEditor } from "./editor.js?v=lib6-1";

const $ = id => document.getElementById(id);
import {pedalSession,usePedal} from "./pedal-session.js?v=editor-081";
let device, copilot, stage=false, probing=false, writing=false;

import {connectBluetooth,bluetoothHelp} from "./bluetooth-editor.js?v=lib6-1";
const historyLines=[];
function recordConnection(line) {
  historyLines.push(line);
  if (historyLines.length>800) historyLines.shift();
  $("connection-text").value=historyLines.join("\n");
  $("copy-connection").disabled=false;
  $("copy-result").textContent="";
}
$("copy-connection").onclick=async()=>{
  const text=$("connection-text");
  try {
    await navigator.clipboard.writeText(text.value);
    $("copy-result").textContent="Copied";
  } catch {
    text.focus();
    text.select();
    $("copy-result").textContent="Use your browser’s Copy command.";
  }
};
let readingReport=false;
let wireless=null, reconnectPedal=null;
function releaseWireless(reason) {
  const prior=wireless;
  wireless=null;
  prior?.disconnect(reason);
}
function connectedLink(selected) {
  if (selected.transport==="Bluetooth") {
    if (selected!==wireless?.device || wireless.link.lost) throw new Error("Disconnected — Reconnect");
    return wireless.link;
  }
  return session.connectedLink(selected);
}
const session=pedalSession(()=>{},port=>{
  if (!device || device.transport==="Bluetooth") return;
  if (port.id && port.id!==device.inputId && port.id!==device.outputId) return;
  if ((writing && !readingReport) || probing) return;
  device=null; $("state").textContent=stage ? "USB disconnected · reconnect" : "Waiting for USB"; render();
});
async function selectedLink(selected) {
  if (selected.transport==="Bluetooth") return connectedLink(selected);
  try { return await session.selectedLink(selected); }
  catch(error) {
    device=null; $("state").textContent="Check USB connection"; render();
    throw error;
  }
}
let editor;
function stageText(selected,label) {
  if (selected && (device!==selected || selected.transport!=="Bluetooth")) return;
  $("state").textContent=label+(selected ? " · Bluetooth · "+selected.name : "");
  copilot?.update(stage,device,probing || writing,$("state").textContent);
}
function render(){
  if (!stage && !editor) editor=startEditor(connectedLink,stageText,(selected,listener)=>
    selected.transport==="Bluetooth" ? wireless?.watchEvents(listener) : session.watchEvents(selected,listener));
  editor?.update(stage ? null : device,writing || probing);
  copilot?.update(stage,device,writing || probing,$("state").textContent);
  const id=device?.id;
  const reconnect=$("state").textContent.includes("Reconnect");
  $("connect").textContent=$("cp-connect").textContent=device ? "Disconnect" : reconnect ? "Reconnect" : "Connect";
  $("cp-connect-pedal").textContent=reconnect ? "Reconnect pedal" : "Connect pedal";
  $("connect").disabled=writing || probing;
  $("transport").disabled=$("cp-transport").disabled=writing || probing;
  $("usb-note").hidden=device?.transport!=="Bluetooth";
  $("usb-note").textContent=device?.wirelessLibrary
    ? "USB required for preset files, diagnostics and firmware."
    : "USB required for module and resource transfers, preset files, diagnostics and firmware.";
  $("nor-tools").hidden=!device?.norDump || device.transport==="Bluetooth";
  $("dump-nor").disabled=writing || probing || $("nor-tools").hidden;
  const hasDsp=device?.firmwareInfo.version.includes(".hwdsp.") && device.transport==="USB";
  $("diag-hwdsp").hidden=$("diag-hwdsp").disabled=!hasDsp;
  if (!hasDsp && $("diag-scope").value==="hwdsp") $("diag-scope").value="full";
  $("read-bt").disabled=writing || probing || !device || device.transport==="Bluetooth";
  $("copy-bt").disabled=$("read-bt").disabled;
  $("diag-scope").disabled=readingReport;
  const hardwareDsp=$("diag-scope").value==="hwdsp";
  $("hwdsp-test-row").hidden=$("hwdsp-mode-row").hidden=!hardwareDsp;
  $("hwdsp-test").disabled=$("hwdsp-mode").disabled=readingReport;
  if (!device) {
    $("bt-report").textContent="";
    $("bt-message").textContent=readingReport ? "Disconnected. Read the report again." : "";
  }
  $("devinfo").hidden=!id;
  $("pedal-version").textContent=id ? "COMPUTE "+device.firmwareInfo.version : "";
  $("ota-warning").hidden=!device?.otaPending;
  $("firmware-details").textContent=id ? firmwareDetails(device) : "";
  if (id) {
    $("d-model").textContent="COMPUTE";
    $("d-port").textContent=device.name;
    $("d-fw").textContent=device.firmwareInfo.version;
  }
}
// Auto-connect only on the editor page. Never run the installer's broad
// MIDI search, prompt for a permission or queue behind a firmware transfer.
let usbOpening, usbAccess, usbTimer, usbPaused=false;
function openUSB() {
  return usbOpening ??= session.open().then(updater=>{
    usbAccess=updater.access;
    usbAccess.addEventListener?.("statechange",({port})=>{
      if (port.state==="connected") scheduleUSB();
    });
    return updater;
  }).catch(error=>{usbOpening=null;throw error;});
}
function autoAllowed() {
  return !usbPaused && !device && !stage && !probing && !writing && !document.hidden &&
    $("transport").value==="USB" && !!navigator.locks;
}
function scheduleUSB(delay=200) {
  clearTimeout(usbTimer);
  if (usbAccess && autoAllowed()) usbTimer=setTimeout(autoUSB,delay);
}
function computePorts(ports) {
  return [...ports.values()].filter(p=>p.state==="connected" && /\bCOMPUTE\b/i.test(p.name) &&
    !/ota|loader|recovery/i.test(p.name));
}
async function autoUSB() {
  if (!autoAllowed()) return;
  const inputs=computePorts(usbAccess.inputs), outputs=computePorts(usbAccess.outputs);
  if (inputs.length!==1 || outputs.length!==1) return;
  try {
    const acquired=await usePedal(async()=>{
      if (!autoAllowed()) return true;
      probing=true;
      render();
      try {
        const match=await new Updater({inputs,outputs}).find();
        if (!match) return true;
        const {id,link,name}=match;
        try {
          const selected={id,name,transport:"USB",inputId:link.input.id,outputId:link.output.id};
          await identifyEditor(selected,link);
          if (!link.lost && !stage && !document.hidden) {
            device=selected;
            $("state").textContent="USB connected";
          }
        } finally {link.close();}
        return true;
      } finally {probing=false;render();}
    },true);
    if (!acquired) scheduleUSB(1000);
  } catch { /* Leave Connect available for manual diagnosis. */ }
}
async function startUSB() {
  if (!navigator.requestMIDIAccess || !navigator.permissions?.query || !autoAllowed()) return;
  try {
    const permission=await navigator.permissions.query({name:"midi",sysex:true});
    if (permission.state!=="granted" || !autoAllowed()) return;
    await openUSB();
    scheduleUSB();
  } catch { /* Permission checks are optional. Only Connect may prompt. */ }
}
async function connect() {
  if (probing || writing) return;
  if ($("transport").value==="USB") usbPaused=!!device;
  if (device) {
    probing=true;
    render();
    try {
      await editor?.idle();
      await usePedal(()=>{
        reconnectPedal=wireless?.pedal || null;
        releaseWireless("manual disconnect");
        device=null;
        $("state").textContent="Disconnected";
      });
    } finally {probing=false;render();}
    return;
  }
  probing = true;
  $("bt-report").textContent="";
  $("bt-message").textContent="";
  releaseWireless();
  device = null;
  $("state").textContent = "Searching…";
  render();
  try {
    const bluetooth=$("transport").value==="Bluetooth";
    // Invoke the chooser in the original click event, before waiting for locks.
    if (bluetooth) {
      wireless=await connectBluetooth(pedal=>{
        if (wireless?.pedal!==pedal) return;
        reconnectPedal=pedal;
        wireless=device=null;
        $("state").textContent="Disconnected — Reconnect";
        render();
      },label=>stageText(null,label),reconnectPedal,async({device:selected,link,log})=>{
        await editor?.idle();
        await usePedal(async()=>{
          await identifyEditor(selected,link);
          const info=selected.firmwareInfo;
          log("Firmware "+info.version+" · "+info.profile+" · "+info.build);
          if (!stage) await editor.initialize(selected,link);
        });
      },recordConnection);
      reconnectPedal=null;
      device=wireless.device;
      stageText(device,!stage ? "Ready" : "Synchronizing");
      return;
    }
    if (!navigator.requestMIDIAccess) throw new Error("USB MIDI requires Chrome or Edge with MIDI access.");
    await editor?.idle();
    const updater=await openUSB();
    await usePedal(async()=>{
      const selected=await updater.identify();
      if (!selected) throw Error("Pedal not found");
      selected.transport="USB";
      const link=await selectedLink(selected);
      try { await identifyEditor(selected,link); }
      finally { link.close(); }
      device=selected;
      $("state").textContent="USB connected";
    });
  } catch (error) {
    releaseWireless();
    device=null;
    $("state").textContent = error.message;
  } finally {
    probing = false;
    render();
  }
}
$("dump-nor").onclick=async ()=>{
  if ($("dump-nor").disabled) return;
  const selected=device, bar=$("nor-progress"), result=$("nor-result"), file=$("nor-file");
  if (file.href) URL.revokeObjectURL(file.href);
  file.hidden=true;
  file.removeAttribute("href");
  writing=true; render();
  bar.hidden=false; bar.value=0; result.textContent="Pausing audio…";
  try {
    await editor?.idle();
    await usePedal(async ()=>{
      const link=await selectedLink(selected);
      try {
        const dump=await dumpNor(link,(id,size,pass,done)=>{
          bar.value=pass*size+done;
          result.textContent="JEDEC "+id.toString(16).toUpperCase()+" · "+size+" bytes · Pass "+(pass+1)+"/2 · "+Math.floor(100*done/size)+"%";
        });
        file.href=URL.createObjectURL(new Blob([dump.bytes],{type:"application/octet-stream"}));
        file.hidden=false;
        result.textContent="Verified · JEDEC "+dump.jedec.toString(16).toUpperCase()+" · "+dump.bytes.length+" bytes · SHA-256 "+dump.sha256;
      } finally {
        if (link.lost) {device=null; $("state").textContent="Check USB connection";}
        link.close();
      }
    });
  } catch(error) {result.textContent=error.message;}
  finally {writing=false;render();}
};
$("read-bt").onclick=()=>readReport(false);
$("copy-bt").onclick=()=>readReport(true);
$("diag-scope").onchange=()=>{
  $("bt-report").textContent="";
  $("bt-message").textContent="";
  render();
};
async function readReport(copy) {
  if (!device || device.transport==="Bluetooth" || probing || writing) return;
  const selected=device, selection=$("diag-scope").value;
  const scope=copy && selection==="dma" ? "full" : selection;
  const current=()=>device===selected && $("diag-scope").value===selection;
  const report=$("bt-report"), message=$("bt-message");
  readingReport=writing=true;
  report.textContent="";
  message.textContent="Reading…";
  render();
  try {
    await editor?.idle();
    const diagnostic=await usePedal(async () => {
      if (!current()) return;
      const link=await selectedLink(selected);
      try {
        if (!current()) return;
        if (scope==="hwdsp") {
          const test=Number($("hwdsp-test").value), isolated=$("hwdsp-mode").value==="isolated";
          return await hardwareDspDiagnostic(link,test,isolated,count=>{
            if (current()) message.textContent="Measuring Hardware DSP · "+count+" completed";
          });
        }
        const result=await bluetoothDiagnostic(link,scope);
        if (result.adaptive) result.chain=editor?.diagnosticContext(selected);
        return result;
      } finally {
        if (link.lost && device===selected) {
          device=null;
          $("state").textContent="Check USB connection";
        }
        link.close();
      }
    });
    if (!current()) return;
    const time=new Date().toISOString();
    const format=scope==="hwdsp" ? (await import("./hardware-dsp-report.js?v=editor-081")).formatHardwareDsp :
      (await import("./bluetooth-report.js?v=dma-095-fix")).formatBluetoothReport;
    if (!current()) return;
    const table=[];
    const text=format(diagnostic,selected,scope,table)+"\nRead at "+time;
    if (table.length) {
      // Scroll just the numeric columns on a narrow screen. Keep the report's
      // plain text intact for both clipboard and manual selection.
      const grid=document.createElement("span");
      grid.className="dma-table";
      grid.tabIndex=0;
      grid.setAttribute("role","region");
      grid.setAttribute("aria-label","DMA candidates");
      grid.textContent=table.join("\n");
      const at=text.indexOf(grid.textContent);
      report.replaceChildren(text.slice(0,at),grid,text.slice(at+grid.textContent.length));
    } else report.textContent=text;
    message.textContent="Read at "+time;
    if (!copy) return;
    try {
      await navigator.clipboard.writeText(text);
      if (current()) message.textContent="Report copied. Read at "+time;
    } catch {
      if (!current()) return;
      const range=document.createRange();
      range.selectNodeContents(report);
      const selection=window.getSelection();
      selection.removeAllRanges();
      selection.addRange(range);
      message.textContent="Read at "+time+". Report selected. Use your browser’s Copy command.";
    }
  } catch (error) {
    if (current()) message.textContent="Read failed. "+error.message;
  } finally {
    readingReport=writing=false;
    render();
    if (!device) message.textContent="Disconnected. Reconnect and read the report again.";
  }
}
function selectTransport(value) {
  $("transport").value=$("cp-transport").value=value;
  $("nomidi").hidden=value==="Bluetooth" ? !!navigator.bluetooth?.requestDevice : !!navigator.requestMIDIAccess;
  $("transport-help").textContent=value==="Bluetooth" ? bluetoothHelp : "USB MIDI requires Chrome or Edge with MIDI access.";
  if (!device) $("state").textContent=$("nomidi").hidden ? "Waiting for "+value : $("transport-help").textContent;
  render();
}
for (const selector of [$("transport"),$("cp-transport")]) selector.onchange=()=>{
  releaseWireless("transport changed");
  device=null;
  reconnectPedal=null;
  selectTransport(selector.value);
  if (selector.value==="USB") {usbPaused=false;startUSB();}
};
$("connect").onclick = connect;
bindTelemetryPreference($("installation-statistics"));
const views={sound:"live-editor",library:"module-library",memory:"memory-view",settings:"settings"};
for (const name of Object.keys(views)) $("tab-"+name).onclick=()=>{
  document.body.classList.remove("inspecting");
  for (const [tab,id] of Object.entries(views)) {
    $(id).hidden=tab!==name;
    $("tab-"+tab).setAttribute("aria-pressed",String(tab===name));
  }
  if (name==="library") editor?.refreshLibrary();
  if (name==="settings") editor?.refreshSettings();
  if (name==="memory") editor?.refreshMemory();
  else editor?.closeMemory();
};
function route() {
  const open=location.hash==="#copilot";
  if (open!==stage) {
    stage=open;
    if (device?.transport==="Bluetooth") $("state").textContent="Synchronizing · Bluetooth · "+device.name;
    if (!copilot) copilot=startCopilot({connect,onStage:stageText,openLink:connectedLink,
      disconnect:message=>{releaseWireless(message);device=null;$("state").textContent=message;render();}});
    document.body.classList.toggle("cp-open",open);
    if (open) editor?.closeMemory();
    $("editor-view").hidden=open;
    $("copilot").hidden=!open;
    if (!open) startUSB();
    document.title=open ? "COMPUTE — Copilot" : "COMPUTE — LLFX Preset Editor";
    render();
  }
  for (const name of Object.keys(views))
    if (location.hash==="#"+name) $("tab-"+name).click();
}
window.addEventListener("hashchange",route);
route();
selectTransport(!navigator.requestMIDIAccess && navigator.bluetooth?.requestDevice ? "Bluetooth" : "USB");
window.addEventListener("pagehide",()=>{
  if (!wireless) return;
  releaseWireless("page hidden");
  device=null;
  $("state").textContent="Disconnected — Reconnect";
  render();
});
window.addEventListener("beforeunload",e=>{ if(writing){e.preventDefault();e.returnValue="";} });
render();

document.addEventListener("visibilitychange",()=>{if (!document.hidden && !device) startUSB();});
startUSB();
