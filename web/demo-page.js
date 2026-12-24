// SPDX-License-Identifier: GPL-3.0-only
// This entry point never starts the USB/BLE session or telemetry.
import {startEditor} from "./editor.js?v=editor-081";
import {effectCapabilities} from "./llfx.js?v=editor-081";
import {downloadModule} from "./module-library.js?v=ui-081";
import {DemoPedal} from "./demo-pedal.js?v=editor-081";

const $=id=>document.getElementById(id);
const hide=element=>{if(element)element.style.display="none";};
const pedal=new DemoPedal();
document.title="COMPUTE — Demo Editor";
document.querySelector(".appbar h1+span").textContent="Demo Editor";
const installerLink=document.querySelector('.appbar a[href="index.html"]');
installerLink.textContent="Real editor";
installerLink.href="editor.html";
hide($("transport"));hide($("connect"));hide($("pedal-version"));
hide(document.querySelector('.tabs a[href="#copilot"]'));
hide($("nomidi"));
hide($("installation-statistics").closest("p"));
hide($("settings").querySelector("details"));
hide(document.querySelector(".preset-files"));
hide($("nam-upgrade").parentElement.querySelector("p"));
hide($("nam-upgrade"));hide($("nam-backup"));
$("state").textContent="DEMO · Loading virtual pedal…";
$("tone-import").querySelector('[value="import"]').textContent="Import to demo";
const notice=document.createElement("p");
notice.className="note";
notice.textContent="Virtual pedal · No audio or hardware access. Everything resets when you reload.";
document.querySelector(".device-bar").after(notice);
const reset=document.createElement("button");
reset.type="button";reset.className="alt";reset.textContent="Reset demo";
reset.onclick=()=>{if(confirm("Reset the demo and discard all changes?"))location.reload();};
document.querySelector(".device-bar").append(reset);

const device={...await effectCapabilities(pedal.link()),demo:true,transport:"Demo",name:"Virtual pedal",
  inputId:"compute-demo",outputId:"compute-demo",id:{text:"DEMO"}};
const catalogUrl=new URL("./modules/catalog.json",import.meta.url);
const editor=startEditor(()=>pedal.link(),undefined,undefined,catalogUrl);
const views={sound:"live-editor",library:"module-library",memory:"memory-view",settings:"settings"};
function show(name) {
  document.body.classList.remove("inspecting");
  for(const [tab,id] of Object.entries(views)){
    $(id).hidden=tab!==name;
    $("tab-"+tab).setAttribute("aria-pressed",String(tab===name));
  }
  if(name==="library")editor.refreshLibrary();
  if(name==="settings")editor.refreshSettings();
  if(name==="memory")editor.refreshMemory();else editor.closeMemory();
}
for(const name of Object.keys(views))$("tab-"+name).onclick=()=>show(name);
function route(){show(Object.hasOwn(views,location.hash.slice(1))?location.hash.slice(1):"sound");}
route();window.addEventListener("hashchange",route);
try {
  const catalog=await editor.initialCatalog;
  const names=["FET COMP","CHORUS ENSEMBLE","SCHWARZLOCH","KENTAUR","PITSCHMASCHINE","GLITSCHMASCHINE","NAM"];
  const modules=await Promise.allSettled(names.map(async name=>{
    const row=catalog.find(m=>m.name===name);
    if(!row)throw Error("Module unavailable");
    return pedal.install(await downloadModule(row));
  }));
  pedal.seed(modules.slice(0,3).filter(r=>r.status==="fulfilled").map(r=>r.value));
  if(modules.some(r=>r.status==="rejected"))notice.textContent+=" Some starter modules are unavailable; use Library to install them.";
} catch {
  notice.textContent+=" Starter library unavailable; try refreshing the Library.";
}
$("state").textContent="DEMO · Virtual pedal connected";
editor.update(device,false);
