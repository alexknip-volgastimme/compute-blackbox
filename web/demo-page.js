// SPDX-License-Identifier: GPL-3.0-only
// This entry point never starts the USB/BLE session or telemetry.
import {startEditor} from "./editor.js?v=lib6-1";
import {effectCapabilities} from "./llfx.js?v=editor-081";
import {downloadModule} from "./module-library.js?v=ui-081";
import {demoPresetControls} from "./demo-presets.js?v=preset-colors-099h";
import {demoColors,demoDialogs} from "./demo-ui.js";
import {demoStore} from "./demo-store.js";
import {DemoPedal} from "./demo-pedal.js?v=lib6-1";

const $=id=>document.getElementById(id);
const hide=element=>{if(element)element.style.display="none";};
const pedal=new DemoPedal();
document.title="COMPUTE — Demo Editor";
document.querySelector(".appbar h1+span").textContent="Demo Editor";
const installerLink=document.querySelector('.appbar a[href="index.html"]');
installerLink.textContent="Real editor";
installerLink.href="editor.html";
hide($("open-demo"));
hide($("transport"));hide($("connect"));hide($("pedal-version"));
hide(document.querySelector('.tabs a[href="#copilot"]'));
hide($("nomidi"));
hide($("installation-statistics").closest("p"));
hide($("settings").querySelector("details"));

$("state").textContent="DEMO · Loading virtual pedal…";
$("tone-import").querySelector('[value="import"]').textContent="Import to demo";
const notice=document.createElement("p");
notice.className="note";
notice.textContent="Virtual pedal · No audio or hardware access. Saved in this browser.";
document.querySelector(".device-bar").after(notice);
const reset=document.createElement("button");
reset.type="button";reset.className="alt";reset.textContent="Reset demo";
reset.disabled=true;
document.querySelector(".device-bar").append(reset);

const device={...await effectCapabilities(pedal.link()),demo:true,transport:"Demo",name:"Virtual pedal",
  inputId:"compute-demo",outputId:"compute-demo",id:{text:"DEMO"}};
const catalogUrl=new URL("./modules/catalog.json",import.meta.url);
const editor=startEditor(()=>pedal.link(),undefined,undefined,catalogUrl,{dialogs:demoDialogs,paintColors:demoColors()});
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
const warn=message=>{notice.textContent=message;};
let storage;
try {storage=await demoStore(pedal,warn);}
catch(error) {warn("Demo storage unavailable. Changes are temporary. "+error.message);}
if(!storage?.loaded) {
  try {
    const [catalog,basic]=await Promise.all([editor.initialCatalog,fetch("./basic/manifest.json").then(r=>r.json())]);
    const names=["FET COMP","CHORUS ENSEMBLE","SCHWARZLOCH","KENTAUR","PITSCHMASCHINE","GLITSCHMASCHINE","NAM",
      "JVM AMP","CABINET","SPEKTRALMASCHINE","DIGITAL DELAY"];
    const modules=await Promise.allSettled(names.map(async name=>{
      const row=catalog.find(m=>m.name===name);
      const starter=basic.modules.find(m=>m.name===name);
      const source=starter ? {...starter,url:new URL("./basic/"+starter.file,import.meta.url)} : row;
      return pedal.install(await downloadModule(source));
    }));
    const chain=(...ids)=>ids.map(i=>modules[i].value);
    pedal.examples([["Clean Space",chain(0,1,2)],["Drive",chain(3,7,8)],["Spectral Fork",chain(9,10,2),true]]);
    if(modules.some(r=>r.status==="rejected"))notice.textContent+=" Some starter modules are unavailable.";
  } catch {notice.textContent+=" Starter library unavailable.";}
  if(pedal.modules.size)storage?.save();
}
if(storage) {
  pedal.onChange=storage.save;
  reset.disabled=false;
  reset.onclick=async()=>{
    if(await demoDialogs.confirm("Erase all virtual banks, effects and settings?","Reset demo","Reset"))storage.reset();
  };
}

// Master EQ is panel-only on 0.9.4. Match the panel's three preference slots.
pedal.eq??={selected:0,slots:Array.from({length:3},()=>[12,12,12,48,7])};
const eq=document.createElement("details");
const title=document.createElement("summary");title.textContent="Master EQ";
const picker=document.createElement("select");
picker.setAttribute("aria-label","Master EQ");
["Off","EQ 1","EQ 2","EQ 3"].forEach((name,i)=>picker.add(new Option(name,i)));
picker.value=pedal.eq.selected;
const fields=document.createElement("div");fields.className="row";
function renderEQ() {
  fields.replaceChildren();
  const values=pedal.eq.slots[pedal.eq.selected-1];
  if(!values)return;
  ["Low","Mid","High","Frequency","Q"].forEach((name,i)=>{
    const label=document.createElement("label"),range=document.createElement("input"),out=document.createElement("output");
    Object.assign(range,{type:"range",min:i===4?4:0,max:[24,24,24,90,100][i],value:values[i]});
    range.setAttribute("aria-label",name);
    const display=n=>i<3?(n-12)+" dB":i===4?(n/10).toFixed(1):
      Math.round(n<=48?80*10**(n/48):800*7.5**((n-48)/42))+" Hz";
    out.textContent=display(values[i]);
    range.oninput=()=>{out.textContent=display(values[i]=+range.value);};
    range.onchange=()=>storage?.save();
    label.append(name,range,out);fields.append(label);
  });
}
picker.onchange=()=>{pedal.eq.selected=+picker.value;renderEQ();storage?.save();};
eq.append(title,picker,fields);$("settings").append(eq);renderEQ();
$("state").textContent="DEMO · Virtual pedal connected";
demoPresetControls(pedal,editor,device);
editor.update(device,false);
