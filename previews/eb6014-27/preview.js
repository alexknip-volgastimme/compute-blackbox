// SPDX-License-Identifier: GPL-3.0-only
import {identifyStock,selectedLink} from "./stock-midi.js";
import {installedLabel,readFirmwareInfo} from "./firmware-info.js";
import {backupDevice} from "./recovery.js";
import {analyze,diagnosticVersion} from "./diagnose.js?v=27.2";
import {nativeFactory,lib5Factory,lib5Stock,officialImage,firmwareURL,serviceImage} from "./stock-plan.js";
import {factoryBank,editorURL} from "./stock-assets.js";
import {verifyFactorySounds} from "./stock-sounds.js";
import {sha256hex} from "./pxpkg.js";

const $=id=>document.getElementById(id);
const log=s=>{ $("log").textContent+=s+"\n"; };
const logHeader="EB6014 diagnostics · "+diagnosticVersion+" · read-only";
const status=s=>{ $("status").textContent=s; };
const services=new Map();
let selected,busy=false;
$("fw").href=firmwareURL;
$("zip").href=editorURL;
const paths=new Map([[nativeFactory,"factory-v5.bin"],[lib5Factory,"factory-lib5-modern.bin"],
                     [lib5Stock,"rollback-lib5-v4.bin"]]);
function controls() {
  const id=selected?.id.text;
  for(const button of document.querySelectorAll("button")) button.disabled=busy;
  $("backup").disabled=busy || !(paths.has(id) || id==="BlackBox_974");
  $("sounds").disabled=busy || id!=="BlackBox_020";
}
function action(id,fn) {
  $(id).onclick=async()=>{
    if(busy) return;
    busy=true;
    controls();
    const name=$(id).textContent;
    status(name+"…");
    if(id==="check") $("log").textContent=logHeader+"\n";
    log("› "+name);
    try {
      await fn();
      if(id==="check") log("Result · recognized backup (diagnostics only)");
      status(name+" complete");
    } catch(e) {
      log((id==="check" ? "Result · refused · " : "Stopped · ")+e.message);
      status(e.message);
    }
    finally { busy=false; controls(); }
  };
}
async function loadServices() {
  for(const [id,path] of paths) {
    if(services.has(id)) continue;
    const r=await fetch(path,{cache:"no-store"});
    if(!r.ok) throw Error("Missing RAM service "+id);
    services.set(id,await serviceImage(new Uint8Array(await r.arrayBuffer()),id));
    log(id+" · reference SHA verified");
  }
}
function file(id,max) {
  const f=$(id).files[0];
  if(!f || f.size>max) throw Error("Select the original "+id+" file.");
  return f;
}
async function detect(manual=false) {
  selected=null;
  $("device").textContent="No device selected";
  const access=await navigator.requestMIDIAccess({sysex:true});
  const dev=await identifyStock($,{access},manual?{inputId:$("stock-in").value,outputId:$("stock-out").value}:null);
  if(!dev) throw Error("Select a single responding MIDI pair.");
  if(dev.id.text==="BlackBox_974") {
    const link=await selectedLink(dev);
    try { dev.firmwareInfo=await readFirmwareInfo(link); } finally { link.close(); }
  }
  selected=dev;
  $("device").textContent=installedLabel(dev)+" · "+dev.id.text;
  log("USB MIDI · "+(dev.id.text==="BlackBox_020" ? "Stock V20" : "identity received"));
  log("JEDEC requires a NOR capture. No service started.");
}
action("detect",()=>detect());
action("pair",()=>detect(true));
action("check",async()=>{
  const bytes=new Uint8Array(await file("archive",0x100000+44).arrayBuffer());
  await analyze(bytes,log);
});
action("resources",async()=>{
  await officialImage(new Uint8Array(await file("firmware",700436).arrayBuffer()),20);
  log("Original V20 · FWSC and flash.bin verified");
  await factoryBank([file("assets",256<<20)]);
  log("AM4 · amp/cab and preset files verified");
  await loadServices();
  log("Reference services only · EB6014 writes blocked");
});
action("backup",async()=>{
  const staged=paths.has(selected.id.text);
  const handle=await showSaveFilePicker({suggestedName:"BlackBox-"+Date.now()+
    (staged?".staged":"")+".compute-device"});
  const link=await selectedLink(selected);
  let capture;
  try {
    capture=await backupDevice(link,(id,n,pass,done)=>status("Reading NOR · pass "+(pass+1)+" · "+Math.floor(100*done/n)+"%"));
  } finally { link.close(); }
  if((await handle.getFile()).size) throw Error("Choose a new file. Existing backups must be preserved.");
  const out=await handle.createWritable();
  await out.write(capture.bytes);
  await out.close();
  const saved=new Uint8Array(await (await handle.getFile()).arrayBuffer());
  if(await sha256hex(saved)!==await sha256hex(capture.bytes)) throw Error("Backup readback failed.");
  log((staged?"Staged":"Direct")+" archive saved and verified. Keep it private.");
  await analyze(saved,log);
});
action("sounds",async()=>{
  await verifyFactorySounds({find:async()=>({link:await selectedLink(selected)})},
    p=>status("Checking sounds · "+Math.floor(100*p)+"%"));
  log("All 20 amps, 20 cabinets and 80 presets match.");
});
$("copy").onclick=()=>navigator.clipboard.writeText($("log").textContent)
  .then(()=>status("Log copied"),()=>status("Select the log text to copy it."));
log(logHeader);
