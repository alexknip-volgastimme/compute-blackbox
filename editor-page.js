import {readFirmwareInfo,installedLabel,firmwareDetails} from "./firmware-info.js?v=first-connect-1";
import {bindTelemetryPreference} from "./telemetry.js?v=installation-statistics-02";
import { orderedModules } from "./module-library.js?v=midi-list-072";
import { dumpNor, bluetoothDiagnostic, hardwareDspDiagnostic, upload, effectCapabilities, installedEffects, removeEffect, activateEffect } from "./llfx.js?v=events-0715";
import {formatHardwareDsp} from "./hardware-dsp-report.js?v=hwdsp-1";
import {formatBluetoothReport} from "./bluetooth-report.js?v=events-0715";
import {startCopilot} from "./copilot.js?v=blefix-1";
import { startEditor } from "./editor.js?v=controls-1";

const $ = id => document.getElementById(id);
import {pedalSession,usePedal} from "./pedal-session.js?v=identity-1";
let device, catalog, copilot, stage=false, probing=false, writing=false;

import {connectBluetooth,bluetoothHelp} from "./bluetooth-editor.js?v=events-0715";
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
  if (device?.transport==="Bluetooth") return;
  if (device && port.id && port.id!==device.inputId && port.id!==device.outputId) return;
  if ((writing && !readingReport) || probing) return;
  device=null; $("state").textContent=stage ? "USB disconnected · reconnect" : "Check USB connection"; render();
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
const hasStore=id=>["BlackBox_971","BlackBox_972","BlackBox_973","BlackBox_974","BlackBox_975"].includes(id?.text);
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
  $("dump-nor").disabled=writing || probing || !device?.norDump || device.transport==="Bluetooth";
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
  $("pedal-version").textContent=id ? installedLabel(device) : "";
  $("firmware-details").textContent=id ? firmwareDetails(device) : "";
  if (id) {
    $("d-model").textContent=hasStore(id) || id.text==="BlackBox_970" ? "COMPUTE" : "Unknown";
    $("d-port").textContent=device.name;
    $("d-fw").textContent=device.firmwareInfo?.version ?? "Unknown";
  }
  $("legacy-manager").hidden=!device || !!device.editor;
  const persistent=hasStore(id), slots=device?.slots || 2;
  const selector=$("effect-slot");
  if (selector.options.length!==slots) {
    const keep=Number(selector.value)||1;
    selector.replaceChildren(...Array.from({length:slots},(_,i)=>new Option(String(i+1),String(i+1))));
    selector.value=String(Math.min(keep,slots));
  }
  if (Number(selector.value)>2) $("effect-route").value="serial";
  $("persist-effect").disabled=writing || probing || !persistent || !$("effect-file").files?.length;
  $("installed-effects").hidden=!persistent;
  $("effect-list").disabled=writing || probing || !catalog?.length;
  $("activate-effect").hidden=!["BlackBox_972","BlackBox_973","BlackBox_974","BlackBox_975"].includes(id?.text);
  $("activate-effect").disabled=writing || probing || !catalog?.length;
  $("remove-effect").disabled=writing || probing || !persistent || !catalog?.length;
  for (const control of ["effect-slot","effect-route","effect-file"]) $(control).disabled=writing;
  $("effect-route").disabled=writing || Number(selector.value)>2;
}
function showCatalog(entries) {
  catalog = entries && orderedModules(entries);
  const list = $("effect-list");
  list.replaceChildren();
  for (const item of catalog || []) {
    const label = item.damaged ? "Damaged effect " + item.id : item.name;
    const parts=[item.category==="Other" ? "" : item.category, label, "v"+item.version];
    list.add(new Option(parts.filter(Boolean).join(" · "), String(item.id)));
  }
  if (!entries?.length) list.add(new Option(entries ? "No installed effects" : "Catalog unavailable", ""));
}
async function connect() {
  if (probing || writing) return;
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
  showCatalog(null);
  $("effect-status").textContent = "";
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
          Object.assign(selected,await effectCapabilities(link));
          if (selected.firmwareInfoAvailable) selected.firmwareInfo=await readFirmwareInfo(link,true,true);
          const info=selected.firmwareInfo;
          log(info ? "Firmware "+info.version+" · "+info.profile+" · "+info.build : "Firmware version unavailable");
          if (!stage && selected.editor) await editor.initialize(selected,link);
          else if (!selected.editor && (!stage || !selected.copilot)) showCatalog(await installedEffects(link));
        });
      },recordConnection);
      reconnectPedal=null;
      device=wireless.device;
      stageText(device,device.editor && !stage ? "Ready" : "Synchronizing");
      return;
    }
    if (!navigator.requestMIDIAccess) throw new Error("USB MIDI requires Chrome or Edge with MIDI access.");
    await editor?.idle();
    const updater=await session.open();
    await usePedal(async()=>{
      device=await updater.identify();
      if (device) device.transport="USB";
      $("state").textContent=device ? "USB connected" : "Pedal not found";
      if (hasStore(device?.id)) {
        const link = await selectedLink(device);
        try {
          if (["BlackBox_972","BlackBox_973","BlackBox_974","BlackBox_975"].includes(device.id.text)) Object.assign(device, await effectCapabilities(link));
          if (device.firmwareInfoAvailable) device.firmwareInfo=await readFirmwareInfo(link,true);
          if (!device.editor && (!stage || !device.copilot)) showCatalog(await installedEffects(link, ["BlackBox_972","BlackBox_973","BlackBox_974","BlackBox_975"].includes(device.id.text)));
        }
        catch (error) { $("effect-status").textContent=error.message; }
        finally { link.close(); }
      }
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
async function effectAction(action) {
  if (writing || probing || !device || !hasStore(device.id)) return;
  const selected=device, file=$("effect-file").files[0], slot=Number($("effect-slot").value);
  const parallel=$("effect-route").value==="parallel";
  const entry=catalog?.find(item=>String(item.id)===$("effect-list").value);
  const status=$("effect-status");
  writing=true; render();
  try {
    await editor?.idle();
    await usePedal(async()=>{
      const link=await selectedLink(selected);
      try {
        if (action==="install") {
          if (!file) throw Error("Select a local LLFX file.");
          const limit=["BlackBox_972","BlackBox_973","BlackBox_974","BlackBox_975"].includes(selected.id.text) ? 65534 : 4096;
          if (file.size<68 || file.size>limit) throw Error("This pedal accepts LLFX files from 68 to "+limit+" bytes.");
          await upload(link,new Uint8Array(await file.arrayBuffer()),slot,parallel,true,{installed:catalog ?? []});
          status.textContent=file.name+" installed on the pedal.";
        } else {
          if (!entry) throw Error("Select an installed effect.");
          if (action==="activate") await activateEffect(link,entry,slot,parallel);
          else await removeEffect(link,entry);
          status.textContent=action==="activate" ? entry.name+" loaded." : "Effect removed.";
        }
      } finally {
        showCatalog(null);
        if (!link.lost) {
          try {showCatalog(await installedEffects(link,["BlackBox_972","BlackBox_973","BlackBox_974","BlackBox_975"].includes(selected.id.text)));}
          catch(error) {status.textContent+=" Catalog unavailable. "+error.message;}
        } else {
          device=null;
          $("state").textContent="Check USB connection";
        }
        link.close();
      }
    });
  } catch(error) {status.textContent=error.message;}
  finally {writing=false;render();}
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
  const selected=device, scope=$("diag-scope").value;
  const current=()=>device===selected && $("diag-scope").value===scope;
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
        return await bluetoothDiagnostic(link,scope);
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
    const text=(scope==="hwdsp" ? formatHardwareDsp(diagnostic,selected) :
      formatBluetoothReport(diagnostic,selected,scope))+"\nRead at "+time;
    report.textContent=text;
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
};
$("connect").onclick = connect;
$("effect-slot").onchange = render;
$("effect-file").onchange = render;
bindTelemetryPreference($("installation-statistics"));
$("persist-effect").onclick = () => effectAction("install");
$("activate-effect").onclick = () => effectAction("activate");
$("remove-effect").onclick = () => effectAction("remove");

const views={sound:"live-editor",library:"module-library",memory:"memory-view",settings:"settings"};
for (const name of Object.keys(views)) $("tab-"+name).onclick=()=>{
  document.body.classList.remove("inspecting");
  for (const [tab,id] of Object.entries(views)) {
    $(id).hidden=tab!==name;
    $("tab-"+tab).setAttribute("aria-pressed",String(tab===name));
  }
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
