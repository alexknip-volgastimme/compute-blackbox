// SPDX-License-Identifier: GPL-3.0-only
import {cc} from "../midi-defaults.js";
import {bankMessages,Draft,ID,original,plus,models,STRIDE,slot,sequence,hex,validSysEx,actions,assigned,templates,
  triggers,banks,types,initial,polarity,letters,loadSettings} from "./settings.js?v=090";
import {identify,readDevice,writeDevice,plan} from "./protocol.js?v=073";
import {ports,openUSB} from "./usb.js?v=073";

const $=id=>document.getElementById(id);
const range=(n,first=0)=>Array.from({length:n},(_,i)=>i+first);
const channels=range(16,1), numbers=range(128);
const backupKey=()=> "compute.chocolate.original."+draft.id;
const filename=()=>draft.model.name.replace(" ","-")+"-"+draft.id;
let draft=new Draft(), group=0, key=0, copiedSwitch, copiedGroup, endpoint=0;
let port, baseline, previous, conflict=false, identity="", busy=false, pending=false, backedUp=false;
draft.template("Scenes",0); // Offline example only. Discard on connect unless edited.

function node(tag,props,...children) {
  const element=Object.assign(document.createElement(tag),props);
  element.append(...children);
  return element;
}
const line=(...children)=>node("div",{className:"line"},...children);
const fields=(...children)=>node("div",{className:"line fields"},...children);
const hint=text=>node("p",{className:"hint"},text);
const title=text=>node("h2",{},text);
const button=(name,onclick,disabled=false)=>node("button",{onclick,disabled,type:"button",className:"small"},name);
function select(name,items,index,change) {
  const input=node("select",{ariaLabel:name});
  items.forEach((text,i)=>input.add(new Option(String(text),i)));
  input.selectedIndex=index;
  input.onchange=()=>{
    const index=Array.from($("workspace").querySelectorAll("select")).indexOf(input);
    change(input.selectedIndex);
    const next=$("workspace").querySelectorAll("select")[index];
    if (next?.ariaLabel===name) next.focus({preventScroll:true});
  };
  return node("label",{},name,input);
}
function report(text,error=false) {
  $("status").textContent=conflict && !error ? "Device changed. Save your draft, then Read from Device or load a file." : text;
  $("status").classList.toggle("error",error);
}
function edit(operation) {
  try {
    operation();
    pending=true;
    report("Draft changed · Save Settings to keep a file or Write to Device to apply.");
  } catch (error) { report(error.message,true); }
  render();
}
function field(name,p,items=numbers,after=()=>{}) {
  return select(name,items,draft.bytes[p],v=>edit(()=>{
    draft.put(p,v);
    after(v);
  }));
}

function describe(bytes,s,b) {
  const seq=sequence(bytes,s,b);
  if (!seq.length) return "Empty";
  const p=seq[0], type=bytes[p+2], n=bytes[p+3], v=bytes[p+4];
  const raw=draft.model.payload(s,b);
  const label=type===4 && !validSysEx(bytes.subarray(raw+1,raw+1+bytes[raw])) ? "Custom MIDI" : "SysEx";
  return ["PC "+n,"CC"+n+" · "+v,"Note On "+n,"Note Off "+n,label][type]+
    (seq.length>1 ? " +"+(seq.length-1) : "");
}

function drawSwitches(mode) {
  const data=draft.bytes;
  const switches=Array.from(letters,(letter,i)=>{
    const m=draft.model, s=m.at(group,i), n=4*group+i;
    let summary, caption;
    if (mode<2 || (m===original && mode===11)) {
      summary=m===original ? (mode===11 ? "CC" : "PC")+" · "+letter : mode ? "CC "+n : "PC "+n;
      caption="Channel "+(data[draft.model.channel]+1);
    } else if (mode===m.custom) {
      summary=custom[data[m.command+2*i]];
      caption=data[3+2*i] ? "Toggle" : "Momentary";
    } else if (mode===m.advanced) {
      const t=data[s], a=assigned(data,s);
      summary=a?.name || describe(data,s,0);
      caption=a ? describe(data,s,0)+(a.release ? " / 0" : "") : behavior()[t];
      if (!a && banks[t].length===2) caption+=" · "+describe(data,s,1);
    } else {
      summary=m.modes[mode];
      caption="Preserved";
    }
    const sw=button("",()=>{key=i;render();});
    sw.setAttribute("aria-pressed",i===key);
    sw.append(node("b",{},letter),node("i",{ariaHidden:"true"}),node("strong",{},summary),node("small",{},caption));
    return sw;
  });
  $("switches").replaceChildren(...switches);
  const template=mode===draft.model.advanced && Object.keys(templates).find(name=>
    templates[name].every((action,i)=>assigned(data,draft.model.at(group,i))===action));
  $("context").textContent=template==="Scenes" ?
    "Set LIVE FSW to PRESETS on COMPUTE to switch presets with Black Box and select scenes with Chocolate." :
    template==="Performance" ? "FX Foot 1 and 2 require FOOT SOURCE and FOOT CC assignments in the corresponding effects." : "";
  $("context").hidden=!$("context").textContent;
  for (const btn of $("templates").querySelectorAll("button")) btn.setAttribute("aria-pressed",btn.textContent===template);
}

const controllers=numbers.map(n=>"CC "+n);
const custom=[...controllers,"Aftertouch","Start","Stop","Continue","Active Sensing","Reset"];
const expressionCommands=[...controllers,"Select Preset","Aftertouch"];
expressionCommands[cc.expression]+=" · Expression";

const behavior=()=>draft.model===original ? ["Single Step","Toggle","Press/Release","Auto-repeat","Short/Long Press"] : triggers;

function drawControls(mode) {
  const m=draft.model, data=draft.bytes, limit=m.limits[mode], advanced=mode===m.advanced;
  const count=limit ? data[limit]+1 : 1;
  group=Math.min(group,count-1);
  const ids=m.editable.includes(mode) ? m.editable : [...m.editable,mode];
  const items=ids.map(v=>m.modes[v]+(m.editable.includes(v) ? "" : " · preserved"));
  const controls=$("controls"), options=$("group-options");
  controls.replaceChildren(select("Mode",items,ids.indexOf(mode),i=>{
    if (m.editable.includes(ids[i])) edit(()=>{
      if (!draft.full && !pending) draft=new Draft(null,draft.id);
      draft.put(0,ids[i]);
      group=0;
    });
  }),field("MIDI Channel",m.channel,channels));
  if (limit) {
    controls.append(field("Groups",limit,range(advanced ? 8 : 32,1),v=>{
      if (advanced && data[initial]>v) draft.put(initial,v);
    }),select("Group",range(count,1),group,v=>{group=v;render();}));
  }
  options.replaceChildren();
  if (advanced && m===plus) {
    const start=m.at(group,0);
    options.append(button("Copy group",()=>{
      copiedGroup=data.slice(start,start+4*STRIDE);
      render();
      report("Group "+(group+1)+" copied.");
    }),button("Paste group",()=>edit(()=>draft.paste(start,copiedGroup)),!copiedGroup),
      select("Start group",range(count,1),Math.min(data[initial],count-1),v=>edit(()=>draft.put(initial,v))),
      hint("A+B previous · C+D next · Check navigation on your revision."));
  } else if (m===plus && mode<2) {
    options.append(hint("A+B previous · C+D next · Sequential groups of four. Use Advanced Custom for individual actions."));
  }
  options.hidden=!options.childElementCount;
}

function editSysEx(s,b) {
  const p=draft.model.payload(s,b),data=draft.bytes;
  const current=data[slot(s,b,0)] && data[slot(s,b,0)+2]===4;
  const value=current ? hex(data.slice(p+1,p+1+data[p])) : "";
  const text=prompt(draft.model===original ? "MIDI or SysEx · Up to 127 hex bytes, e.g. E0 00 50 or F0 7D 01 F7." : "SysEx · F0 … F7 · max 127 bytes. Use spaces between hex bytes.",value);
  if (text!==null) edit(()=>draft.sysex(s,b,text));
  else render();
}

function drawBank(s,b,name) {
  const data=draft.bytes, seq=sequence(data,s,b);
  const bank=node("section",{className:"bank"},line(node("h3",{},name)));
  const raw=seq.length && data[seq[0]+2]===4;
  if (!raw && seq.length<16) {
    bank.firstChild.append(button("+ Message",()=>edit(()=>{
      // Keep relative order, including imported banks with gaps.
      const last=seq.at(-1) ?? slot(s,b,0)-5;
      if (last<slot(s,b,15)) draft.put(last+5,1,data[draft.model.channel],1,0,127);
      else {
        const records=seq.map(p=>data.slice(p,p+5));
        for (let i=0;i<16;i++) draft.put(slot(s,b,i),0);
        records.forEach((record,i)=>draft.put(slot(s,b,i),...record));
        draft.put(slot(s,b,records.length),1,data[draft.model.channel],1,0,127);
      }
    })));
    if (!seq.length) bank.firstChild.append(button(draft.model===original ? "+ MIDI / SysEx" : "+ SysEx",()=>editSysEx(s,b)));
  }
  if(!seq.length) {
    let target=0,program=0,cc=0;
    const series=messages=>edit(()=>messages.forEach((row,i)=>draft.put(slot(s,b,i),...row)));
    const channel=data[draft.model.channel];
    bank.append(line(select("Bank",Array.from({length:8},(_,i)=>i),target,n=>target=n),
      select("Preset",Array.from({length:40},(_,i)=>String(i).padStart(2,"0")),program,n=>program=n),
      button("+ Bank Select + PC",()=>series(bankMessages(channel,target,program)))));
    bank.append(line(select("Bank Prev / Next CC",numbers,cc,n=>cc=n),
      button("+ Bank command",()=>series([[1,channel,1,cc,127],[1,channel,1,cc,0]]))),
      hint("Assign the same CC to Bank Prev or Bank Next in COMPUTE. Both commands default to Off."));
  }
  for (const p of seq) {
    const type=data[p+2];
    const row=node("div",{className:"message"});
    const available=seq.length===1 && p===slot(s,b,0) ? [...types] : types.slice(0,4);
    if (draft.model===original && available.length===5) available[4]="MIDI / SysEx";
    row.append(select("Message",available,type,v=>{
      if (v===4) return editSysEx(s,b);
      edit(()=>draft.put(p,1,type===4 ? data[draft.model.channel] : data[p+1],v,
        type===4 ? 0 : data[p+3],type===4 || !type ? 0 : data[p+4]));
    }));
    if (raw) {
      const pos=draft.model.payload(s,b);
      const valid=validSysEx(data.subarray(pos+1,pos+1+data[pos]));
      if (!valid) row.querySelector("option:checked").textContent="Custom MIDI";
      row.append(button(valid || draft.model===original ? "Edit "+data[pos]+" bytes" : "Replace with SysEx",()=>editSysEx(s,b)));
    } else {
      row.append(field("Channel",p+1,channels),field(["Program","CC","Note","Note"][type],p+3));
      if (type) row.append(field(type===1 ? "Value" : "Velocity",p+4));
    }
    row.append(button("Remove",()=>edit(()=>draft.put(p,0))));
    bank.append(row);
  }
  return bank;
}

function drawDetail(mode) {
  const m=draft.model,data=draft.bytes,s=m.at(group,key), panel=$("detail");
  const head=line(title("Switch "+letters[key]));
  panel.replaceChildren(head);
  if (m===original && [0,1,11].includes(mode)) {
    panel.append(hint(["Program Change · 8 banks of four.","Program Change · 32 banks of four."][mode] ||
      "Control Change · 32 banks of four."),hint("Select banks on Chocolate. Use Advanced Custom for individual actions."));
  } else if (mode<2) {
    panel.append(hint((mode ? "Control Change " : "Program Change ")+(group*4+key)+" · Fixed by the selected group."));
  } else if (mode===m.custom) {
    head.append(button("Copy switch",()=>{
      copiedSwitch={custom:[data[m.command+2*key],data[m.latch+2*key]]};
      render();
    }),button("Paste switch",()=>edit(()=>{
      draft.put(m.command+2*key,copiedSwitch.custom[0]);
      draft.put(m.latch+2*key,copiedSwitch.custom[1]);
    }),!copiedSwitch?.custom));
    panel.append(fields(field("Command",m.command+2*key,custom),field("Behavior",m.latch+2*key,["Momentary","Toggle"])));
  } else if (mode===m.advanced) {
    head.append(button("Copy switch",()=>{
      copiedSwitch=draft.copySwitch(s);
      render();
      report("Switch "+letters[key]+" copied.");
    }),button("Paste switch",()=>edit(()=>draft.pasteSwitch(s,copiedSwitch)),!copiedSwitch?.block));
    const action=assigned(data,s);
    panel.append(fields(select("COMPUTE action",["Manual",...actions.map(a=>a.name)],actions.indexOf(action)+1,
      i=>{if(i) edit(()=>draft.assign(s,actions[i-1]));}),
      field("Behavior",s,behavior())));
    banks[data[s]].forEach((label,b)=>panel.append(drawBank(s,b,label)));
    panel.append(hint("New actions use MIDI Channel. Existing messages keep their individual channels."));
  } else panel.append(hint("This mode is preserved. Choose a MIDI mode to edit footswitches."));
}

function drawExpression() {
  const m=draft.model,data=draft.bytes,p=m.exprBase+5*endpoint;
  const panel=$("expression");
  const controls=fields(field("Interface",m.trs,["Expression","TRS MIDI"]));
  if (m===plus) controls.append(field("Polarity",polarity,["Normal","Reversed"]));
  panel.replaceChildren(title("Expression / TRS"),controls);
  if (data[m.trs]) return;
  if (m===plus || data[0]===m.custom) panel.append(field("Pedal command",m.exp,expressionCommands));
  if (m===original && data[0]!==m.advanced) return;
  panel.append(fields(select("Endpoint",range(16,1).map((n,i)=>n+(data[m.exprBase+5*i] ? " · On" : "")),endpoint,i=>{endpoint=i;render();}),
      select("Assignment",["Off","On"],data[p],v=>edit(()=>{
        if (v) draft.put(p,1,data[draft.model.channel],m===original ? cc.expression : data[m.exp]&127,0,127);
        else draft.put(p,0);
      }))));
  if (data[p]) panel.append(fields(field("Channel",p+1,channels),field(m===original ? "CC" : "Data",p+2)),
    fields(field("From",p+3),field("To",p+4)));
  panel.append(hint("COMPUTE uses CC11, 0–127. Assign its target in each preset, like FX Foot 1 and 2 (CC18/19)."));
}

function render() {
  $("workspace").disabled=busy;
  $("connect").textContent=port ? "Disconnect" : "Connect";
  $("state").textContent=identity || "Offline";
  $("state").classList.toggle("ok",!!baseline);
  const m=draft.model;
  $("model").hidden=!!identity;
  $("model").value=m.id;
  $("hint").textContent=identity ? "M-VAVE "+(identity.startsWith("FootCtrl_") ? "Chocolate · Experimental" : "Chocolate Plus")+" · USB" :
    m===plus ? "USB mode U" : "USB MIDI";
  $("all-template").hidden=m!==plus;
  $("fcp").hidden=m!==plus;
  $("file").accept=m===plus ? ".json,.fcp" : ".json";
  try { showBackups(); } catch { $("backup").hidden=$("latest").hidden=true; }
  $("read").disabled=!baseline;
  $("write").disabled=!baseline || conflict || draft.id!==identity;
  $("fcp").disabled=!draft.full;
  const mode=draft.bytes[0];
  drawControls(mode);
  drawSwitches(mode);
  drawDetail(mode);
  drawExpression();
}

for (const name of [...Object.keys(templates),"All"]) {
  const btn=button(name,()=>edit(()=>{
    if (name==="All" || draft.bytes[0]!==draft.model.advanced) group=0;
    draft.template(name,group);
  }));
  if (name==="All") btn.id="all-template";
  $("templates").append(btn);
}
$("model").onchange=()=>{
  if (port || (pending && !confirm("Replace this draft with a new offline example?"))) return render();
  const next=new Draft(null,$("model").value);
  next.template("Scenes",0);
  previous=null;
  adopt(next,false);
  report("Offline example · Scenes. Choose a template or edit a switch to prepare a draft.");
  render();
};

function download(name,contents) {
  const href=URL.createObjectURL(new Blob([contents]));
  node("a",{href,download:name}).click();
  setTimeout(()=>URL.revokeObjectURL(href),3000);
}
function backup(bytes) {
  if (backedUp) return;
  const json=new Draft(bytes,identity).save(), key=backupKey();
  // Retain a recoverable copy even if the browser blocks auto-download.
  try {
    if (!stored("")) localStorage.setItem(key,json);
    localStorage.setItem(key+".latest",json);
    if (localStorage.getItem(key+".latest")!==json || !stored("")) throw Error();
  } catch { throw Error("Cannot store original backup. Allow site storage before writing."); }
  showBackups();
  download(filename()+"-original-"+Date.now()+".json",json);
  backedUp=true;
}
function stored(suffix) {
  return localStorage.getItem(backupKey()+suffix) ||
    (draft.id===ID ? localStorage.getItem("compute.chocolate.original"+suffix) : null);
}
function showBackups() {
  const first=stored(""), latest=stored(".latest");
  $("backup").hidden=!first;
  $("latest").hidden=!latest || latest===first;
}

$("latest").onclick=()=>download(filename()+"-latest.json",stored(".latest"));
$("backup").onclick=()=>download(filename()+"-original.json",stored(""));
$("save").onclick=()=>download(filename()+".json",draft.save());
$("fcp").onclick=()=>download("Chocolate-Plus.fcp",draft.bytes);
$("load").onclick=()=>$("file").click();
$("file").onchange=()=>run(async()=>{
  const file=$("file").files[0];
  $("file").value="";
  if (!file) return;
  if (file.size>150000) throw Error("Settings file is too large.");
  const imported=loadSettings(new Uint8Array(await file.arrayBuffer()),/\.fcp$/i.test(file.name));
  if (identity && !compatible(imported)) throw Error("File belongs to a different controller or revision.");
  adopt(baseline ? overlay(imported) : imported,true);
  previous=null;
  report("Loaded "+file.name+" · Review the MIDI settings before writing.");
});

function compatible(source) {
  return source.id===identity || (!source.full && source.model===models.get(identity));
}
function overlay(source) {
  const next=new Draft(source.merge(baseline),identity);
  next.mask=source.mask.slice();
  return next;
}
function adopt(next,dirty) {
  if (draft.id!==next.id) copiedGroup=copiedSwitch=null;
  draft=next;
  conflict=false;
  pending=dirty;
  key=endpoint=0;
  group=draft.model===plus && draft.bytes[0]===3 ? draft.bytes[initial] : 0;
}
async function run(operation,hardware=false) {
  if (busy) return;
  busy=true;
  $("workspace").disabled=true;
  try { await operation(); }
  catch (error) {
    if (hardware) await disconnect();
    report(error.message+(hardware ? " Reconnect and read the device." : ""),true);
  } finally {busy=false;render();}
}
async function disconnect() {
  const old=port;
  if (baseline && !conflict) previous=baseline;
  port=baseline=null;
  identity="";
  backedUp=false;
  $("ports").hidden=true;
  await old?.close();
}
async function connect(input,output) {
  $("ports").hidden=true;
  report("Identifying device…");
  port=await openUSB(input,output,()=>{
    disconnect();
    report("USB disconnected. Your draft is still available.",true);
    render();
  });
  identity=await identify(port);
  if (!models.has(identity)) {
    const unknown=identity;
    await disconnect();
    report("Unverified revision · "+unknown+". No configuration access.",true);
    return;
  }
  report("Reading configuration…");
  baseline=await readDevice(port,identity);
  if (pending && !compatible(draft)) {
    if (!confirm("This draft belongs to another model or revision. Replace it with settings from "+identity+"?")) {
      baseline=null;
      await disconnect();
      return report("Disconnected. Save the draft before switching controllers.",true);
    }
    adopt(new Draft(baseline,identity),false);
    report("Read from Device · Incompatible draft discarded. No changes written.");
    return;
  }
  if (pending) {
    if (previous && previous.some((v,i)=>baseline[i]!==v)) {
      // A stale byte edit may have a different meaning after another writer.
      conflict=true;
      report("Device changed since disconnect. Save this draft, then Read from Device or load a file.",true);
      return;
    }
    const selected=group;
    adopt(overlay(draft),true);
    group=selected;
    report("Offline edits applied to the device snapshot. Review before writing.");
  } else {
    adopt(new Draft(baseline,identity),false);
    report("Read from Device · "+input.name+" · No changes.");
  }
}

$("connect").onclick=()=>run(async()=>{
  if (port) {
    await disconnect();
    report("Disconnected. You can continue editing offline.");
    return;
  }
  const {inputs,outputs,pair}=await ports();
  if (pair) return connect(...pair);
  let input=inputs[0],output=outputs[0];
  const labels=list=>list.map((p,i)=>(i+1)+" · "+p.name);
  $("ports").replaceChildren(select("USB input",labels(inputs),0,i=>input=inputs[i]),
    select("USB output",labels(outputs),0,i=>output=outputs[i]),
    button("Identify",()=>run(()=>connect(input,output),true)));
  $("ports").hidden=false;
  report("Select the Chocolate USB ports, often USB-Midi or SINCO.");
},true);
$("read").onclick=()=>run(async()=>{
  if (pending && !confirm("Replace this draft with the current device settings?")) return;
  report("Reading configuration…");
  baseline=await readDevice(port,identity);
  adopt(new Draft(baseline,identity),false);
  report("Read from Device · Complete configuration loaded.");
},true);
$("write").onclick=()=>run(async()=>{
  const {modes}=draft.model;
  let target,ranges;
  try {
    target=draft.merge(baseline);
    ranges=plan(baseline,target);
  } catch (error) { return report(error.message,true); }
  if (!ranges.length) return report("No changes to write.");
  const count=target.reduce((n,v,i)=>n+(v!==baseline[i]),0);
  if (!confirm("Write "+count+" changed bytes to "+identity+"?\n"+modes[baseline[0]]+" → "+modes[target[0]]+
      "\nKeep USB connected until verification finishes.")) return;
  report("Checking the original, writing and verifying…");
  baseline=await writeDevice(port,baseline,target,backup,identity);
  const nextGroup=group;
  adopt(new Draft(baseline,identity),false);
  group=nextGroup;
  report("Write verified · All "+baseline.length.toLocaleString("en-US")+" bytes match.");
},true);
render();
