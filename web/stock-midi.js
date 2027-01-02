// SPDX-License-Identifier: GPL-3.0-only
// Probe responding input/output pairs regardless of labels. Writes recheck
// the pinned pair and the full, checksummed identity via selectedLink.
import {Updater,HS_QUERY,Link,identityFromText,unpack7,NEW_LAYOUT} from "./pxota.js?v=ota-1";
import {storageRequest,presetBank} from "./llfx.js?v=editor-081";
import {stockVersion} from "./firmware-info.js?v=editor-081";
import {serviceRole,stock6,lib5Stock,lib5ModernStock,layoutServices,migrationServices,modernStock,stockWriterID,readerID,rollbackID,stockID,usbID,previousUSB,previousBackup,backupID,loaderID} from "./stock-plan.js?v=ota-1";

const connected=ports=>[...ports.values()].filter(p=>p.state==="connected");
const ascii=bytes=>String.fromCharCode(...bytes);
const check=(ok,message)=>{ if (!ok) throw Error(message); };
const wait=ms=>new Promise(resolve=>setTimeout(resolve,ms));

export function stockIdentity(pkt) {
  if (pkt[0]!==240 || pkt.at(-1)!==247 || pkt.length!==41) return;
  const d=unpack7(pkt.slice(1,-1));
  if (d.length!==34 || d[0] || d[1]!==89 || d[2]!==17 || d[3]!==27 || d[4] || d[5] ||
      (d.slice(6).reduce((a,b)=>a+b,0)&255)!==255) return;
  const text=ascii(d.slice(6,33)).split("\0")[0];
  if (!/^[ -~]+$/.test(text)) return;
  return identityFromText(text) || {text,model:"",version:null};
}

async function probe(input,output,timeout=1000,tries=2) {
  if (input?.state!=="connected" || output?.state!=="connected") return null;
  const ports=[input,output].filter(p=>p.connection!=="open");
  if (ports.length) {
    let timer;
    try {
      const opened=await Promise.race([Promise.all(ports.map(p=>p.open())),
        new Promise(resolve=>{ timer=setTimeout(()=>resolve(null),timeout); })]);
      if (!opened) return null;
    } finally { clearTimeout(timer); }
  }
  const link=new Link(input,output);
  try {
    for (let i=0;i<tries;i++) {
      if (!link.send(HS_QUERY)) break;
      const end=Date.now()+timeout;
      while (Date.now()<end) {
        const pkt=await link.read(end-Date.now());
        if (!pkt) break;
        const id=stockIdentity(pkt);
        if (id && !link.lost) return {link,id};
      }
    }
  } catch (e) { link.close(); throw e; }
  link.close();
  return null;
}

// Manual and automatic selection share this exact path. Never try a different
// pair when the pinned one disappears, even if it reports an identical ID.
export async function selectedLink({input,output,id}) {
  const dev=await probe(input,output);
  if (dev?.id.text===id.text) return dev.link;
  dev?.link.close();
  throw Error("The selected pedal changed. Reconnect its MIDI ports.");
}

async function opRead(link,cmd,...args) {
  const h=[240,125,79,80,cmd];
  link.drain();
  check(link.send([...h,...args,247]),"Disconnected MIDI output.");
  const end=Date.now()+1000;
  while (Date.now()<end) {
    const packet=await link.read(end-Date.now());
    if (!packet) break;
    if (packet.at(-1)===247 && h.every((b,i)=>packet[i]===b)) return packet.slice(5,-1);
  }
  throw Error("No compatible editor or NOR read protocol. Flash was not changed.");
}

// OP INFO and SLOT_GET follow steponme82/ettorebox-site pxedit.js.
// Protocol 9 adds a two-byte tempo, 12 adds the catalogue checksum.
async function opInfo(link,id) {
  const b=await opRead(link,1);
  const a=b.indexOf(0,1), end=b.indexOf(0,a+1);
  // Pocket X speaks the same editor protocol. The device's own board
  // family, independent of the USB label and numeric release, must agree.
  check(b[0]>=1 && b[0]<=15 && a>1 && a<=16 && end===b.length-(b[0]>=12 ? 8 : 5) && ascii(b.slice(a+1,end))===id.text &&
    id.model==="BlackBox" && b.slice(end+1,end+5).join()==="12,5,52,13","Unconfirmed Black Box editor layout.");
  return b;
}

export async function opBackup(link,id,progress) {
  const info=await opInfo(link,id);
  const slots=[];
  for (let i=0;i<104;i++) {
    const slot=i%52, b=await opRead(link,13,slot);
    check(b.length===(info[0]>=9 ? 114 : 112) && b[0]===slot && b[1]<=1 &&
      b.slice(16,28).every(n=>n<=1) && b.slice(100,112).sort((a,b)=>a-b).every((n,j)=>n===j),"Invalid editor preset.");
    if (i<52) slots.push(b);
    else check(slots[slot].join()===b.join(),"Pedal presets changed during backup.");
    progress((i+1)/104);
  }
  return new TextEncoder().encode(JSON.stringify({protocol:"OP",info,slots}));
}

export const audioBlocked=error=>[6,16].includes(error.pedalStatus);

// Storage INFO on older builds stops and restarts the live graph. When
// that fails, require two independent read-only RAM directory responses.
export async function checkDirectory(link,capacities=[62,78,114,144]) {
  const page=await storageRequest(link,5,0,[1]);
  check(page.length>=7 && page.length<=118 && (page.length-7)%37===0 &&
    capacities.includes(page[4]) && page[5]<=page[4] && page[6]<page[4],"Unrecognized storage directory.");
  await presetBank(link);
}

export async function capabilities(link,id,storageOnly=false,discovering=false) {
  if (id.text===loaderID) return "resume";
  if ([...stock6,...layoutServices,...migrationServices,modernStock,lib5ModernStock,lib5Stock,stockWriterID,readerID,rollbackID].includes(serviceRole(id.text)) || id.text===usbID || id.text===previousUSB || id.text===previousBackup || id.text===backupID) {
    check((await storageRequest(link,9)).join()==="16,0,0,0,0,0,64","Unconfirmed USB service.");
    return migrationServices.includes(id.text) || id.text===backupID || id.text===previousBackup ? "writer" : "usb";
  }
  // A third-party app can report a factory-like version. Direct read
  // lets us check the physical layout before even staging a service.
  let caps;
  try { caps=await storageRequest(link,9,0,[],discovering ? 1 : 3); }
  catch { /* Older applications may speak only OP or factory MIDI. */ }
  const valid=caps && caps[0]>=3 && caps[0]<=16 && caps.length<=7;
  if (!storageOnly && valid && (caps[6]&64)) return "nor";
  if ([stockID,"BlackBox_023"].includes(id.text)) return "verify";
  if (!valid && stockVersion(id)!==null) return "factory";
  if (NEW_LAYOUT(id)) return "layout";
  if (!valid && id.model==="BlackBox" && [970,971].includes(id.version)) return "legacy";
  if (!caps) {
    await opInfo(link,id);
    return "editor";
  }
  check(valid,"Invalid capabilities.");
  check(id.model==="BlackBox","Device family unconfirmed. Full NOR read required.");
  if (caps[2]!==1) return "legacy";
  // INFO can stop/restart audio. Discovery only needs the capability flags.
  if (discovering) return "store";
  try {
    const info=await storageRequest(link,43);
    check(info.length>=11 && [78,114,144].includes(info[8]),"Unrecognized storage capabilities.");
  } catch (error) {
    if (!audioBlocked(error)) throw error;
    await checkDirectory(link);
  }
  return "store";
}

function describe(input,output,id) {
  return {input,output,id,inputId:input.id,outputId:output.id,name:input.name || "Unnamed MIDI input"};
}

export async function identifyStock($,updater,manual) {
  const {access}=updater;
  const ins=connected(access.inputs), outs=connected(access.outputs);
  const picker=$("stock-ports");
  picker.hidden=true;
  picker.open=false;
  function showPorts() {
    picker.hidden=false;
    picker.open=true;
  }
  for (const [select,ports] of [[$("stock-in"),ins],[$("stock-out"),outs]]) {
    const previous=select.value;
    select.replaceChildren(...ports.map((p,i)=>new Option((i+1)+" · "+(p.name||"Unnamed MIDI port"),p.id)));
    if (ports.some(p=>p.id===previous)) select.value=previous;
  }
  // Connect ends on the same reply as the regular installer. Route hints
  // only configure the UI. They never authorize a read or a write.
  function select(input,output,id) {
    const route=id.text===loaderID ? "resume" : [stockID,"BlackBox_023"].includes(id.text) ? "verify" :
      [...migrationServices,backupID,previousBackup].includes(id.text) ? "writer" :
      [...stock6,...layoutServices,modernStock,lib5ModernStock,lib5Stock,stockWriterID,readerID,rollbackID,usbID,previousUSB].includes(serviceRole(id.text)) ? "usb" : "app";
    return {...describe(input,output,id),route,auto:!manual || !!manual.auto};
  }
  if (manual) {
    const input=access.inputs.get(manual.inputId),output=access.outputs.get(manual.outputId);
    const dev=await probe(input,output).catch(()=>null);
    if (dev) {
      dev.link.close();
      return select(input,output,dev.id);
    }
  } else {
    const routes=await discover(access);
    if (routes.length===1) {
      const {input,output,id}=routes[0];
      return select(input,output,id);
    }
  }
  showPorts();
  return null;
}

// Listen on all inputs for one output at a time. Never pair two ports by
// label or count an unrelated controller as a second pedal.
async function discover(access) {
  const routes=[];
  const open=async port=>{
    try {
      return await Promise.race([Promise.resolve(port.open()).then(()=>port),wait(500)]);
    } catch { return null; }
  };
  const [inputs,outputs]=await Promise.all([access.inputs,access.outputs].map(async ports=>
    (await Promise.all(connected(ports).map(open))).filter(Boolean)));
  try {
    for (const output of outputs) {
      const replies=new Map();
      for (const input of inputs) input.onmidimessage=event=>{
        const id=stockIdentity(Array.from(event.data));
        if (id && id.model!=="PocketX") replies.set(input,id);
      };
      try { output.send(HS_QUERY); } catch { continue; }
      await wait(outputs.length===1 ? 300 : 120);
      for (const [input,id] of replies) routes.push(describe(input,output,id));
    }
  } finally { for (const input of inputs) input.onmidimessage=null; }
  return routes;
}

export async function conflictingTarget(access,device) {
  if (!device.auto || (access.inputs.size===1 && access.outputs.size===1)) return null;
  return (await discover(access)).find(other=>other.input!==device.input || other.output!==device.output);
}

export async function uniqueTarget(access,device) {
  return !await conflictingTarget(access,device);
}

export async function operationRoute(device) {
  const link=await selectedLink(device);
  try { return await capabilities(link,device.id,false,true); }
  finally { link.close(); }
}

// A reboot can give the same physical pedal new Web MIDI handles. Exclude
// every other device present before the reset. Ambiguity requires reconnect.
export function handoff(updater,selected) {
  const access=updater.access;
  const exclude=(ports,chosen)=>new Set(connected(ports).filter(p=>p!==chosen).map(p=>p.id));
  const otherIn=exclude(access.inputs,selected.input), otherOut=exclude(access.outputs,selected.output);
  return async (expected,timeout)=>{
    const end=Date.now()+timeout;
    do {
      const ins=connected(access.inputs).filter(p=>!otherIn.has(p.id));
      const outs=connected(access.outputs).filter(p=>!otherOut.has(p.id));
      if (ins.length>1 || outs.length>1) break;
      const dev=await probe(ins[0],outs[0],Math.max(1,Math.min(1000,end-Date.now())),1);
      if (dev) {
        dev.link.close();
        if (typeof expected==="function" ? expected(dev.id) : dev.id.text===expected) return describe(ins[0],outs[0],dev.id);
        if (/^BlackBox_97[67]$/.test(dev.id.text) && dev.id.text===selected.id.text)
          throw Error("The application returned during preparation. Reconnect to check the pending update.");
      }
      await wait(updater.t.poll);
    } while (Date.now()<end);
    throw Error("Cannot confirm "+(typeof expected==="function"?"the restarted pedal":expected)+". Reconnect USB and choose the pedal manually.");
  };
}

// Ordinary OTA also stays on the selected pair. Only a reboot may change
// its handles, and only when a single replacement appears.
export function pinnedUpdater(updater,selected) {
  const follow=handoff(updater,selected);
  // The pedal requests each block when it is ready. Skip the per-block timer
  // so a background tab can answer as soon as its MIDI event is delivered.
  return new class extends Updater {
    async find(filter) {
      if (filter && !filter(selected.id)) return null;
      return {...selected,link:await selectedLink(selected)};
    }
    async waitFor(filter,ms) {
      selected=await follow(filter,ms);
      return this.find(filter);
    }
  }(updater.access,updater.log,{...updater.t,perRequest:0});
}
