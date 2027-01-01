// SPDX-License-Identifier: GPL-3.0-only
import {readLibrary} from "./lib6.js";
import {saveTransition,saveManifest,recoverTransition,verifyTransition} from "./transition.js?v=factory-015";
import {UPGRADE,Updater} from "./pxota.js?v=identity-1";
import {loadBuild,defaultVersion,archivedBuildCount,recoveryVersions} from "./catalog.js?v=dist-38c345069e5d";
import {revisionPaths,currentService,serviceRole,allRevisions,newNOR,checkNativeBackup,up6,down6,stock6,lib6Writers,transitionPlan,lib6Factory,lib5Factory,lib5Writer,lib5ModernWriter,lib5Stock,lib5ModernStock,directScratch,legacy7,modern7,layoutDiagnostics,layoutFactories,factory7,previousFactory,previousModern,previousLegacy,directOriginal,layoutPlan,layoutFactory,layoutModern,layoutLegacy,layoutServices,nativeFactory,nativeStart,modernStock,modernWriter,migrationServices,factoryServices,writerID,familyID,readerID,stockWriterID,migrationSource,factoryStage,migrationPlan,migrationStarted,unifiedID,factoryID,rollbackID,stockID,loaderID,usbID,previousUSB,previousBackup,backupID,checkStage,readSnapshot,backupPlan,targetFor,officialImage,serviceImage,stockPlan} from "./stock-plan.js?v=factory-015";
import {factoryBank,editorURL,fetchEditor} from "./stock-assets.js?v=native-5";
import {verifyFactorySounds} from "./stock-sounds.js?v=editor-081";
import {sha256hex} from "./pxpkg.js";
import {verifiedArchive,backupDevice,deviceArchive} from "./recovery.js?v=editor-081";
import {storageRequest,editorState} from "./llfx.js?v=editor-081";
import {checkDirectory,audioBlocked,selectedLink,operationRoute,capabilities,handoff} from "./stock-midi.js?v=factory-015";
import {LibraryError} from "./unified.js?v=editor-081";
import {stockVersion,readFirmwareInfo} from "./firmware-info.js?v=editor-081";
import {validPrefs} from "./storage.js?v=dist-38c345069e5d";


const wait=ms=>new Promise(resolve=>setTimeout(resolve,ms));
const check=(ok,message)=>{ if (!ok) throw Error(message); };
const same=(a,b)=>a.length===b.length && a.every((v,i)=>v===b[i]);

async function approve(progress,message) {
  progress(null,message);
  // Browsers can suppress a native confirmation in a background tab.
  while (document.hidden)
    await new Promise(resolve=>document.addEventListener("visibilitychange",resolve,{once:true}));
  return confirm(message);
}

const modernIDs=["BlackBox_977","ota-OpenPocket_907",up6[1],down6[1],stock6[1],"BlackBox_975","BlackBox_023","BlackBox_022",modernStock,modernWriter,lib5ModernStock,lib5ModernWriter,"ota-OpenPocket_905"];
export const factorySource=id=>[lib6Factory,lib5Factory].includes(serviceRole(id?.text)) || stockVersion(id)!==null;
export const modernHint=id=>modernIDs.includes(serviceRole(id?.text));
const stockService=id=>/^BlackBox_97[67]$/.test(id.text) ? stock6[+modernHint(id)] : modernHint(id)?lib5ModernStock:id.text==="BlackBox_974"?lib5Stock:readerID;

async function source(file,version) {
  const profile=targetFor(version);
  if (file) {
    check(file.size===profile.size,"Choose the original V"+version+" FWSC ("+profile.size+" bytes).");
    return officialImage(new Uint8Array(await file.arrayBuffer()),version);
  }
  return downloadFirmware(profile.url,version);
}

async function downloadFirmware(url,version) {
  const profile=targetFor(version);
  const response=await fetch(url,{credentials:"omit",referrerPolicy:"no-referrer",
    signal:AbortSignal.timeout(20000)});
  const size=response.headers.get("content-length");
  check(response.ok && (!size || Number(size)===profile.size),"V"+version+" download failed.");
  const bytes=new Uint8Array(profile.size);
  let offset=0;
  for await (const chunk of response.body) {
    check(offset+chunk.length<=bytes.length,"Invalid stock download.");
    bytes.set(chunk,offset);
    offset+=chunk.length;
  }
  check(offset===bytes.length,"Incomplete stock download.");
  return officialImage(bytes,version);
}

// Keep each verified result independently. A failed ZIP must not discard
// a verified firmware, and a manual V20 file must never shadow V23.
export function originals($) {
  const cache=new Map(), failures=new Set();
  const show=version=>{
    const fw=failures.has("fw"+version), am=failures.has("am4");
    $("stock-fw-field").hidden=!fw;
    $("stock-am4-field").hidden=!am;
    $("stock-local").hidden=!fw && !am;
    $("stock-local").open=fw || am;
  };
  async function prepare(progress,version) {
    progress(1,"Downloading firmware and factory sounds…");
    const load=async(key,input,name,read)=>{
      if (cache.has(key)) return cache.get(key);
      const files=failures.has(key) ? Array.from($(input).files || []) : [];
      try {
        const value=await read(files);
        cache.set(key,value);
        failures.delete(key);
        return value;
      } catch (error) {
        failures.add(key);
        throw Error(name+(files.length ? " — "+error.message : " — automatic download failed or file did not verify."));
      }
    };
    const results=await Promise.allSettled([
      load("fw"+version,"stock-fw","V"+version+" BlackBox.fwsc",files=>source(files[0],version)),
      load("am4","stock-am4","M-EFCS.zip or both original AM4 files",async files=>factoryBank(files.length ? files : [await fetchEditor()]))
    ]);
    show(version);
    const failed=results.filter(r=>r.status==="rejected");
    if (failed.length) throw Error(failed.map(r=>r.reason.message).join(" ")+" Select the missing files above and retry.");
    return {image:results[0].value,bank:results[1].value};
  }
  return {prepare,show};
}


let backupFolder;
export async function chooseBackupFolder(resume=false,writable=false) {
  if (resume) {
    check(window.showDirectoryPicker,"Use desktop Chrome or Edge to open the backup folder.");
    return window.showDirectoryPicker({mode:writable ? "readwrite" : "read",id:"compute-backups"});
  }
  const options={mode:"readwrite"};
  if (backupFolder && (!backupFolder.queryPermission ||
      await backupFolder.queryPermission(options)==="granted")) return backupFolder;
  check(window.showDirectoryPicker,"Use desktop Chrome or Edge to save and verify the backup.");
  backupFolder=await window.showDirectoryPicker({...options,id:"compute-backups"});
  return backupFolder;
}

const serviceCache=new Map();
export async function fetchService(service) {
  if (!serviceCache.has(service)) serviceCache.set(service,downloadService(service).catch(error=>{
    serviceCache.delete(service);
    throw error;
  }));
  return serviceCache.get(service);
}

export const servicePaths={
    ...revisionPaths,
    [up6[0]]:"up6-v4.bin",
    [up6[1]]:"up6-modern.bin",
    [down6[0]]:"down6-v4.bin",
    [down6[1]]:"down6-modern.bin",
    [stock6[0]]:"stock6-v4.bin",
    [stock6[1]]:"stock6-modern.bin",
    [layoutFactory]:"layout-factory-v9.bin",[factory7]:"layout-factory-v7.bin",[layoutModern]:"layout-modern-v8.bin",[layoutLegacy]:"layout-v8.bin",
    [modern7]:"layout-modern-v7.bin",[legacy7]:"layout-v7.bin",
    [previousFactory]:"layout-factory.bin",[previousModern]:"layout-modern.bin",[previousLegacy]:"layout.bin",
    [lib5Factory]:"factory-lib5-modern.bin",[lib5Writer]:"unified-lib5-v4.bin",[lib5ModernWriter]:"unified-lib5-modern.bin",
    [lib5Stock]:"rollback-lib5-v4.bin",[lib5ModernStock]:"rollback-lib5-modern.bin",
    [nativeFactory]:"factory-v5.bin",[modernWriter]:"unified-v5.bin",[modernStock]:"rollback-v5.bin",
    [writerID]:"unified-v4.bin",[familyID]:"factory-v4.bin",[readerID]:"usb-v4.bin",
    [stockWriterID]:"rollback-v4.bin",[unifiedID]:"unified-v3.bin",[factoryID]:"factory-v3.bin",[rollbackID]:"rollback-v3.bin",[backupID]:"backup-usb-v2.bin",[previousBackup]:"backup-usb.bin",
    [usbID]:"stock-usb-v2.bin",[previousUSB]:"stock-usb-020.bin",[loaderID]:"stock-020.bin"};
async function downloadService(service) {
  check(servicePaths[service],"Unknown USB service.");
  const response=await fetch("./"+servicePaths[service],{cache:"no-store",signal:AbortSignal.timeout(20000)});
  check(response.ok,"Could not load "+servicePaths[service]+". Reconnect to the network and retry.");
  return serviceImage(new Uint8Array(await response.arrayBuffer()),service);
}

async function save(handle,bytes) {
  const stream=await handle.createWritable();
  try { await stream.write(bytes); await stream.close(); }
  catch (e) { await stream.abort().catch(()=>{}); throw e; }
  const readback=new Uint8Array(await (await handle.getFile()).arrayBuffer());
  check(same(bytes,readback),"Backup file did not verify. Restore cancelled.");
  return readback;
}

const errors=["","Device or layout mismatch","Invalid service","Read failed","Device data changed",
  "Firmware or sound bank checksum mismatch","Staging area mismatch","Temporary service verification failed",
  "Transfer interrupted or corrupted","Sector verification failed","Final readback failed","Temporary service cleanup failed",
  "Boot verification failed. Do not disconnect power"];

async function capture(device,progress,previous) {
  const link=await selectedLink(device);
  try {
    // backupDevice checks the live NOR capability before opening a session.
    return (await backupDevice(link,(_,size,pass,n,passes=2)=>progress((pass+n/size)/passes),previous)).bytes;
  } finally { link.close(); }
}

// A live direct snapshot is checked against the RAM service after handoff.
// The only permitted difference is the exact, separately verified OTA image.
async function revalidate(service,previous,ufw,progress) {
  const live=await capture(service,progress,previous);
  const now=(await verifiedArchive(live)).slice();
  checkStage(now,ufw);
  const original=await verifiedArchive(previous);
  check(await directScratch(original),"Unrecognized primary OTA data.");
  now.set(original.subarray(0xe0000,0xe5000),0xe0000);
  check(same(now,original),"Pedal data changed during staging. Reconnect and retry.");
  return live;
}

// The compatible app first pulls both header blocks, checks the loader,
// then rereads it before erasing its own reserved scratch. No flash.bin.
export function stageGuard(size,factory=false) {
  const requests=(factory?[0,512,1024]:[0,512,1024,1024]).map(addr=>[addr,512]);
  for (let i=1056;i<size;i+=512) requests.push([i,Math.min(512,size-i)]);
  requests.push([0xe0000000,8]);
  let step=0;
  return ({addr,len,fl})=>{
    const matches=pair=>pair && pair[0]===addr && pair[1]===len;
    if (!fl && matches(requests[step])) ++step;
    else check(!fl && matches(requests[step-1]),"Unexpected OTA staging sequence. Reconnect and check the pedal.");
  };
}

async function startService(updater,device,ufw,progress,state,id=usbID,checkSource) {
  const next=handoff(updater,device);
  const link=await selectedLink(device);
  try {
    // Factory firmware can be silent on the storage protocol. selectedLink
    // has just verified the pinned pair and checksummed product again.
    if (!["factory","verify"].includes(device.route))
      check(await capabilities(link,device.id,device.storageOnly,true)===device.route,"Firmware capabilities changed. Reconnect.");
    if(checkSource) await checkSource(link);
    state.starting=true;
    state.findService=()=>next(id,3000);
    check(link.send(UPGRADE),"USB disconnected.");
    await wait(updater.t.afterUpgrade);
    const first=await updater.serve(link,ufw,0xe0000000,updater.t.step1Idle,
      n=>progress(14+Math.min(12,12*n/Math.ceil(ufw.length/512)),"Preparing device…"),stageGuard(ufw.length,factoryServices.includes(id) || layoutFactories.includes(id)));
    check(first.finished,"Service interrupted. Reconnect and retry the operation.");
  } finally { link.close(); }
  await wait(updater.t.afterStep1);
  state.service=await next(id,updater.t.loaderWait);
  state.starting=false;
  return state.service;
}

async function leave(device) {
  const link=await selectedLink(device);
  try {
    check(["usb","writer"].includes(await capabilities(link,device.id)),"Temporary service unavailable.");
    await storageRequest(link,62,0x5354);
    await wait(1000);
  } finally { link.close(); }
}

async function verify(device,progress) {
  const version=modernHint(device.id)?23:20;
  await verifyFactorySounds({find:async match=>match(device.id) && {link:await selectedLink(device)}},
    p=>progress(90+10*p,"Reading back 20 amps, 20 cabinets and 80 presets…"),targetFor(version).product);
  progress(100,"Completed. Black Box V"+version+" answered. All 120 factory sounds match M-EFCS. Check the audio on the pedal.");
}

async function restore({selected,updater,file,original,backup,progress,version,state,snapshot,captured}) {
  const profile=targetFor(version);
  const {route}=selected;
  const resume=route==="resume" || route==="usb";
  const direct=route==="nor", factory=["verify","factory"].includes(route);
  if (direct && !captured) captured=await capture(selected,p=>progress(2+11*p,"Creating backup…"));
  const native=captured ? (nativeStart(await verifiedArchive(captured))===0x6000 ? 23 : 20) :
    modernHint(selected.id) ? 23 : 20;
  const switching=resume ? layoutServices.includes(selected.id.text) : factory || version!==native;
  check(!switching || !/^BlackBox_97[67]$/.test(selected.id.text),"Restore the factory version for this native profile.");
  check(resume || direct || (switching && factory) || ["editor","store","legacy"].includes(route),"Unsupported device or layout.");
  const {image,bank}=original || {};
  progress(14,"Preparing device…");
  const serviceID=resume ? selected.id.text : currentService(!switching ? stockService(selected.id) :
    factory ? layoutFactory : native===23 ? layoutModern : layoutLegacy);
  state.switching=switching;
  const ufw=await state.stockService(serviceID);
  let confirmed=false;
  const changesBoot=resume || factory || version!==native;
  let service=selected, archive,transfer;
  const plan=async staged=>{
    if (!switching) return stockPlan(archive,image,bank,ufw,version,staged);
    await state.report(archive,version,"Operation source",
      layoutFactories.includes(serviceID) ? ufw : null);
    return layoutPlan(archive,ufw,{image,bank,version,snapshot,sourceProduct:factory ? selected.id.text : null});
  };
  const confirmStock=async()=>{
    const name=snapshot ? snapshot.product+" from your backup" : "Black Box V"+version;
    const backupNotice=direct ? "The backup has been saved and verified. " :
      resume ? "The installer will check the backup and transaction before writing. " :
      "The pedal will restart into an update service to create and verify a staged backup before the firmware is written. ";
    const risk=changesBoot ? "This operation may replace the bootloader. If power or USB is interrupted, the pedal may fail to start. " :
      "Keep USB connected until the pedal restarts. ";
    const changes=snapshot ? "This replaces firmware and restores user data from the selected backup. " :
      "This replaces firmware, sounds, presets and user settings. ";
    const message="Restore "+name+"? "+backupNotice+changes+risk+"Continue?";
    return approve(progress,message);
  };
  const approveStock=async()=>{
    const digest=await sha256hex(transfer);
    if (resume && state.approval.digest===digest) return true;
    if (!confirmed && !await confirmStock()) return false;
    state.approval.digest=digest;
    return true;
  };
  if (resume && (backup || route==="resume" || (switching && !layoutFactories.includes(serviceID)))) {
    check(backup?.size===0x10002c,"Select the .compute-device file saved at the start of this restore.");
    archive=new Uint8Array(await backup.arrayBuffer());
  } else if (direct) {
    archive=switching ? await saveFull(file,captured,true) : await save(await file("compute-device"),captured);
    progress(13,"Verifying compatibility…");
    transfer=await plan(false);
    check(switching ? await directScratch(await verifiedArchive(archive)) :
      (await verifiedArchive(archive)).subarray(0xe0000,0xe5000).every(b=>b===255),
      "OTA scratch area is occupied. Keep the backup and check for a pending update.");
    if (!await approveStock()) return false;
    service=await startService(updater,selected,ufw,progress,state,serviceID);
    if (switching) state.remember({archive,version,serviceID,action:snapshot ? "backup" : "stock"});
    else await revalidate(service,archive,ufw,p=>progress(27+16*p,"Verifying backup…"));
  } else {
    if (!resume) {
      if (!await confirmStock()) return false;
      confirmed=true;
      service=await startService(updater,selected,ufw,progress,state,serviceID);
    }
    const staged=await capture(service,p=>progress(27+10*p,"Creating backup…"));
    if (resume && layoutFactories.includes(serviceID)) {
      const raw=await verifiedArchive(staged);
      if (migrationStarted(raw,true)) {
        state.writing=true;
        throw Error("Choose the staged backup from the interrupted restore.");
      }
      factoryStage(raw,ufw);
    }
    archive=await saveFull(file,staged,false);
  }
  if (!transfer) {
    const continuing=resume && !!backup;
    progress(37,"Verifying compatibility…");
    transfer=await plan(!continuing);
    if (switching && !layoutFactories.includes(serviceID) && await directScratch(await verifiedArchive(archive)))
      await directOriginal(archive);
    if (switching && !continuing)
      state.remember({archive,version,serviceID,action:snapshot ? "backup" : "stock"});
    if (!await approveStock()) return false;
    if (!continuing && serviceRole(serviceID)===readerID)
      await revalidateStaged(service,archive,progress);
  }
  const next=handoff(updater,service);
  const link=await selectedLink(service);
  try {
    check(await capabilities(link,service.id)===(route==="resume"?"resume":"usb"),"Service changed.");
    state.writing=true;
    const result=await updater.write({link,id:service.id},transfer,(_,n)=>progress(45+Math.min(43,n*43/3604),
      n<1820 ? "Verifying device and files…" : switching ? "Installing firmware…" : "Restoring firmware and factory sounds…"));
    if (result.refused && result.refused<=6 && !resume) state.writing=false;
    check(result.finished,(errors[result.refused] || "Transfer stopped")+".");
    state.finished=true;
  } finally { link.close(); }
  progress(89,"Restarting…");
  await wait(updater.t.afterWrite);
  state.approval.digest=null;
  state.remember(null);
  if (snapshot) {
    await next(snapshot.product,updater.t.backWait);
    progress(100,"Completed. The restored firmware answered. Check your presets and audio.");
  } else await verify(await next(profile.product,updater.t.backWait),progress);
}

// The legacy-layout stock writer lacks the V3 source CRC table.
async function revalidateStaged(service,archive,progress) {
  const live=await capture(service,p=>progress(37+7*p,"Comparing sector checksums…"),archive);
  check(same(live,archive),"Pedal data changed. Reconnect and retry.");
}

async function returnToApp(updater,service,original) {
  const next=handoff(updater,service);
  await leave(service);
  if (original) await next(original.id.text,updater.t.backWait);
}

async function saveFull(file,archive,direct) {
  const prefix=direct ? "" : "staged.";
  const handle=await file(prefix+"compute-device");
  const saved=await save(handle,archive);
  const raw=await verifiedArchive(saved);
  const bin=await file(prefix+"bin");
  await save(bin,raw);
  const sum=await sha256hex(raw);
  await save(await file(prefix+"bin.sha256"),new TextEncoder().encode(sum+"  "+bin.name+"\n"));
  return saved;
}

// Starting a reader is a separate, opt-in operation. Existing services can
// already answer NOR_READ, including during an interrupted write: leave those
// sessions alone. A factory-style identity alone cannot establish scratch.
export async function recoveryReader(updater,selected,progress,onCapture) {
  check(selected.route==="app","Use Save device backup to read a running service.");
  const source=await selectedLink(selected);
  let info;
  try { info=await readFirmwareInfo(source); } finally { source.close(); }
  const refusal="Cannot verify the installed OTA staging contract. Use Save device backup or USB ROM backup.";
  check(info && ["LIB4","LIB5","LIB6"].includes(info.layout),refusal);
  // Only service installation needs a qualified OTA implementation. A direct
  // capture or offline preset export never consults the firmware catalog.
  let qualified=false;
  for(let revision=0;revision<=archivedBuildCount(info.version);revision++) {
    const pkg=await loadBuild(info.version,info.profile==="Modern",revision);
    if(pkg.product===selected.id.text && pkg.profile===info.profile && pkg.layout===info.layout &&
       pkg.build===info.build && pkg.llfxAbi===info.abi) { qualified=true; break; }
  }
  check(qualified,refusal);
  const id=currentService(stockService(selected.id)), reader=await fetchService(id);
  const state={};
  if (!await approve(progress,"Start the temporary USB reader? Save any unsaved preset edits first. The pedal will restart and replace its OTA scratch with the service. The backup will contain that service. Keep USB and power connected.")) return false;
  const service=await startService(updater,{...selected,route:"store",storageOnly:true},reader,progress,state,id,async link=>{
    const current=await readFirmwareInfo(link);
    check(current && ["profile","layout","abi","version","build"].every(k=>current[k]===info[k]),refusal);
    await checkDirectory(link,[info.layout==="LIB6" ? 148 : 144]);
  });
  const link=await selectedLink(service);
  let result;
  try {
    result=await backupDevice(link,(_,size,pass,done,passes=2)=>
      progress(28+68*(pass+done/size)/passes,"Reading staged NOR…"));
  } finally { link.close(); }
  onCapture(result);
  // A verified capture stays available even if the staged bytes or reboot
  // cannot be confirmed. Never clear scratch for an unrecognized service.
  checkStage(await verifiedArchive(result.bytes),reader);
  await returnToApp(updater,service,selected);
  return true;
}

async function fullBackup({selected,updater,file,progress,state}) {
  const direct=selected.route==="nor", connected=selected.route==="usb";
  const factory=["verify","factory"].includes(selected.route);
  check(direct || connected || factory || ["store","editor","legacy"].includes(selected.route),"No supported NOR read protocol.");
  let service=selected,reader;
  if (!direct) {
    const serviceID=connected ? selected.id.text : currentService(factory ? nativeFactory : stockService(selected.id));
    reader=await fetchService(serviceID);
    if (!connected) {
      service=await startService(updater,selected,reader,progress,state,serviceID);
    }
  }
  const start=direct ? 1 : 28;
  let archive;
  try { archive=await capture(service,p=>progress(start+(90-start)*p,"Reading and verifying the 1 MiB snapshot…")); }
  catch (error) {
    if (!direct || !error.backup) throw error;
    await saveFull(file,error.backup,true);
    throw Error("Full backup saved and verified. "+operationError(error)+" Reconnect the pedal before continuing.");
  }
  const raw=await verifiedArchive(archive);
  if (!direct) {
    if (factory) factoryStage(raw,reader); else checkStage(raw,reader);
    // A reconnected reader could be in the middle of a stock installation.
    if (connected) await readSnapshot(archive,"",[reader]);
  }
  progress(92,"Saving and reading back the archive, BIN and SHA-256…");
  await saveFull(file,archive,direct);
  if (!direct) {
    progress(97,"Returning to the installed firmware…");
    await returnToApp(updater,service,connected ? null : selected);
    state.service=null;
    state.returned=true;
  }
  progress(100,direct ? "Full backup verified. Saved .compute-device, BIN and SHA-256. Flash was unchanged." :
    "Staged backup verified. It includes the temporary service and any journal relocation.");
}

async function restoreBackup({selected,updater,file,progress,image,checksum,state,backup}) {
  const layoutResume=layoutServices.includes(selected.id.text);
  const direct=selected.route==="nor", connected=selected.route==="writer";
  check(direct || connected || (layoutResume || ["verify","factory"].includes(selected.route)) || ["store","editor","legacy"].includes(selected.route),"No compatible restore service.");
  check(image && [0x100000,0x10002c].includes(image.size),"Choose a 1 MiB BIN or .compute-device file from this pedal.");
  progress(1,"Checking the backup, layout and USB service checksums…");
  let hash="";
  if (image.size===0x100000) {
    check(checksum?.size<=512,"Choose the original .sha256 file for this BIN.");
    hash=(await checksum.text()).trim().split(/\s+/)[0];
  }
  check(!factoryServices.includes(selected.id.text),"Resume Unified via Install firmware.");
  const ids=allRevisions([...lib6Writers,...stock6,backupID,previousBackup,usbID,previousUSB,unifiedID,rollbackID,writerID,stockWriterID,readerID,modernWriter,modernStock,lib5Writer,lib5ModernWriter,lib5Stock,lib5ModernStock]);
  const services=await Promise.all(ids.map(fetchService));
  const snapshot=await readSnapshot(new Uint8Array(await image.arrayBuffer()),hash,services);
  const version=nativeStart(snapshot.raw)===0x6000 ? 23 : 20;
  const factory=["verify","factory"].includes(selected.route);
  let current;
  if (direct) current=await capture(selected,p=>progress(2+11*p,"Creating backup…"));
  const native=current ? (nativeStart(await verifiedArchive(current))===0x6000 ? 23 : 20) :
    modernHint(selected.id) ? 23 : 20;
  if (layoutResume || factory || (!connected && version!==native)) {
    check(snapshot.layout!=="LIB6","Restore on the same native LIB6 profile.");
    check(snapshot.layout!=="LIB5","Clean Install the native LIB5 firmware before restoring this backup.");
    check(snapshot.jedec && snapshot.expanded && !snapshot.staged,"Select a direct COMPUTE LIB4 .compute-device archive.");
    return restore({selected,updater,file,progress,state,backup,version,snapshot,captured:current});
  }
  const id=connected ? selected.id.text : currentService(snapshot.layout==="LIB6" ? down6[+(version===23)] : nativeStart(snapshot.raw)===0x6000 ?
    (snapshot.layout==="LIB5" ? lib5ModernWriter : modernWriter) : (snapshot.layout==="LIB5" ? lib5Writer : writerID));
  const writer=services[ids.indexOf(id)];
  let service=selected, before, plan;
  if (!connected) {
    if (direct) {
      before=await save(await file("compute-device"),current);
      plan=await backupPlan(snapshot,before,writer);
    }
    service=await startService(updater,selected,writer,progress,state,id);
  }
  if (before) {
    await revalidate(service,before,writer,p=>progress(27+16*p,"Comparing sector checksums…"));
  } else {
    const safety=connected && backup ? new Uint8Array(await backup.arrayBuffer()) : null;
    const live=await capture(service,p=>progress(27+16*p,"Verifying the device snapshot…"),safety);
    plan=await backupPlan(snapshot,live,writer,true,safety);
    if (!plan.resume && safety) check(false,"Write has not started. Clear the safety copy selection.");
    if (!plan.resume) await save(await file("staged.compute-device"),live);
  }
  const {transfer,resume}=plan;
  const requests=transfer[0x100018] ? 3798 : 3462;
  state.writing=resume;
  if (!resume && !await approve(progress,"Restore "+image.name+"? This replaces firmware, modules, presets and user settings.")) return false;
  const next=handoff(updater,service);
  const link=await selectedLink(service);
  try {
    check(await capabilities(link,service.id)==="writer","Restore service changed.");
    state.writing=true;
    const result=await updater.write({link,id:service.id},transfer,(_,n)=>
      progress(45+Math.min(50,n*50/requests),n<requests/2?"Verifying all sectors…":"Writing and checking sectors…"));
    if (result.refused && result.refused<=6 && !resume) state.writing=false;
    check(result.finished,"Restore interrupted.");
    state.finished=true;
  } finally { link.close(); }
  progress(96,"Sectors verified. Waiting for the restored application…");
  await wait(updater.t.afterWrite);
  await next(snapshot.product,updater.t.backWait);
  progress(100,"Restore verified. The pedal answered after restart. Check your presets and audio.");
}

export function stockUI($,run) {
  $("stock-am4-link").href=editorURL;
  $("stock-card").hidden=false;
  // The hidden selector remains the existing operation state machine.
  // Normal actions are direct buttons; only a file-based restore or an
  // interrupted transaction needs a second, context-specific control.
  let chosen=false, currentRoute;
  const verifyButton=$("stock-verify");
  verifyButton.onclick=()=>run(async ({selected,lock})=>{
    try {
      await lock(()=>verify(selected,(_,message)=>{$("stock-message").textContent=message;}));
    } catch (error) { $("stock-message").textContent=error.message; }
  });
  const actionButtons={
    full:$("action-full"), backup:$("action-backup"), stock:$("action-stock")
  };
  for (const [action,button] of Object.entries(actionButtons)) {
    button.onclick=()=>{
      if (button.disabled) return;
      chosen=true;
      const choices=$("device-action");
      choices.value=action;
      choices.onchange();
      if (action==="backup" || (action==="stock" && currentRoute==="usb")) return;
      if (!$("stock-go").disabled) return $("stock-go").onclick();
    };
  }
  $("stock-leave").onclick=()=>run(async ({selected,lock})=>{
    try {
      check(["usb","writer"].includes(selected.route),"Connect the temporary USB service.");
      await lock(()=>leave(selected));
      $("stock-message").textContent="Service cancelled. Reconnect to check the original firmware.";
    } catch { $("stock-message").textContent="Cannot confirm cancellation. Reconnect and resume with the original backup."; }
  });
  const {prepare,show}=originals($), approval={};
  let previousID, previousVersion, failedService, interrupted;
  const initial=$("layout-original");
  const serviceFile=$("stock-service"), serviceField=$("stock-service-field");
  const stockServiceFile=async id=>{
    try {
      if (failedService===id && serviceFile.files[0]) {
        const file=serviceFile.files[0];
        check(file.size<=0x3000,"Unexpected service size.");
        const verified=await serviceImage(new Uint8Array(await file.arrayBuffer()),id);
        serviceCache.set(id,Promise.resolve(verified));
      }
      const result=await fetchService(id);
      failedService=null;
      serviceField.hidden=true;
      return result;
    } catch {
      failedService=id;
      serviceField.hidden=false;
      const link=$("stock-service-link");
      link.href="./"+servicePaths[id];
      link.textContent="Download "+servicePaths[id];
      throw Error("Could not verify "+servicePaths[id]+". Select the original service file above and retry.");
    }
  };
  const target=$("stock-version");
  const diagnostics=$("layout-diagnostics") || {};
  let sequence=0;
  const report=async(bytes,version,label,factoryService)=>{
    const run=++sequence;
    const message=await layoutDiagnostics(bytes,version,false,factoryService);
    if (run===sequence) diagnostics.textContent=label+"\n"+message;
  };
  initial.onchange=async()=>{
    const run=++sequence, file=initial.files?.[0];
    diagnostics.textContent="";
    if (!file) return;
    try {
      check(file.size===0x10002c,"Select a direct .compute-device archive.");
      const message=await layoutDiagnostics(new Uint8Array(await file.arrayBuffer()),
        target.disabled ? null : Number(target.value),true);
      if (run===sequence) diagnostics.textContent="Saved backup · local check only\n"+message;
    } catch (e) {
      if (run===sequence) diagnostics.textContent="Stopped: "+e.message;
    }
  };
  target.onchange=()=>{
    initial.onchange();
    $("device-action").value="stock";
    chosen=true;
    $("device-action").onchange();
  };

  $("stock-go").onclick=()=>run(async context=>{
    const {lock}=context;
    let {selected}=context, {route}=selected;
    const action=$("device-action").value;
    const stock=action==="stock";
    const started=performance.now();
    const {access,log,t}=context.updater;
    const updater=new Updater(access,log,{...t,perRequest:0});
    const connected=route==="usb" || route==="writer";
    const state={service:connected ? selected : null,writing:route==="resume",approval,report,remember:value=>{ interrupted=value; },stockService:stockServiceFile};
    let percent=0,stage="Preparing";
    const progress=(value,message)=>{
      if (value!==null) {
        stage=message;
        percent=Math.max(percent,Math.min(100,value));
      }
      $("stock-progress").hidden=!percent;
      $("stock-bar").style.width=percent.toFixed(1)+"%";
      $("stock-progress").setAttribute("aria-valuenow",percent.toFixed(1));
      $("stock-message").textContent=message+(value===100 ? " · "+((performance.now()-started)/1000).toFixed(1)+" s" : "");
    };
    const stop=async()=>{
      if (state.writing || state.finished || state.returned) return;
      if (state.starting && !state.service) state.service=await state.findService().catch(()=>null);
      if (!state.service) return;
      progress(null,"Returning to the installed firmware…");
      try {
        await returnToApp(updater,state.service,connected ? null : selected);
        state.returned=true;
      } catch { state.returnFailed=true; }
    };
    const outcome=()=>{
      if (state.switching && state.writing && !state.finished)
        return "Writing may have started. Keep power connected. Resume with the same files only if the service responds. Without MIDI, stop and use the recovery guide.";
      if (state.finished) return stock ?
        "Reconnect and run Verify Stock. Startup and sounds are not confirmed." :
        "Sectors verified. Reconnect and check the restored version.";
      if (state.writing) return "Reconnect and "+(stock ?
        "select the original .compute-device file to resume." : "resume Restore Backup with the same target file.");
      if (state.returned) return connected ? "Return requested. Check the pedal after restart." :
        "The original firmware restarted. Keep your backup.";
      if (state.starting || state.returnFailed || state.service) return "Reconnect and choose Return to current firmware. If writing already started, resume with the original file.";
      return "No firmware was written.";
    };
    try {
      const native=modernHint(selected.id)?23:20;
      const version=Number(target.value);
      const layoutResume=layoutServices.includes(selected.id.text);
      state.switching=layoutResume || (stock && native!==version);
      if (action!=="full") {
        ++sequence;
        diagnostics.textContent="";
      }
      if (stock) targetFor(version);
      progress(1,"Checking the selected pedal…");
      if (route==="app" || route==="verify") {
        route=await lock(()=>operationRoute(selected));
        check(route!=="layout","Unrecognized factory protocol. No changes were made.");
        selected={...selected,route};
      }
      const saved=interrupted?.serviceID===selected.id.text ? interrupted : null;
      const backup=(layoutResume || stock && (route==="usb" || route==="resume") || route==="writer" && [...lib6Writers,unifiedID,writerID,modernWriter,lib5Writer,lib5ModernWriter].includes(serviceRole(selected.id.text))) ? $("stock-backup").files[0] || (saved && new Blob([saved.archive])) : null;
      if (layoutResume) {
        state.writing=!!backup || !layoutFactories.includes(selected.id.text);
        check(!state.writing || backup?.size===0x10002c,"Select the original safety copy to resume.");
      }
      const image=$("image-file").files[0], checksum=$("raw-sha").files[0];
      if (action==="backup") {
        check(image && [0x100000,0x10002c].includes(image.size),"Choose a backup from this pedal.");
        check(image.size!==0x100000 || checksum?.size<=512,"Choose the original .sha256 file for this BIN.");
      }

      let file;
      if (route!=="resume" && !backup) {
        check(window.showDirectoryPicker,"Use desktop Chrome or Edge to save and verify the backup.");
        progress(1,"Select a folder to save your device backup.");
        // Earlier async checks can outlive Chrome's transient user activation.
        if (!backupFolder && navigator.userActivation && !navigator.userActivation.isActive) {
          progress(null,"Click again to select a folder for the backup.");
          return;
        }
        const folder=await chooseBackupFolder();
        const base="BlackBox-"+Date.now()+"-"+crypto.randomUUID().slice(0,8);
        file=extension=>folder.getFileHandle(base+"."+extension,{create:true});
      }
      const original=stock ? await prepare(progress,version) : null;
      const options={selected,updater,file,progress,state};
      const ok=await lock(async()=>{
        try {
          const execute=()=>action==="full" ? fullBackup(options) :
            action==="backup" ? restoreBackup({...options,image,checksum,backup}) :
            restore({...options,version,original,backup});
          let done;
          try { done=await execute(); }
          catch (error) {
            // Even NOR_CLOSE may fail to restart the live DMA. Allow the
            // separate, confirmed storage path only before staging begins.
            if (route!=="nor" || state.starting || state.service || state.writing ||
                !audioBlocked(error)) throw error;
            options.selected={...selected,route:"store",storageOnly:true};
            done=await execute();
          }
          if (done===false) await stop();
          return done;
        } catch (error) {
          await stop();
          throw error;
        }
      });
      if (ok===false) progress(null,"Cancelled before continuing. "+outcome());
    } catch (error) {
      const reason=error.name==="AbortError" ? "Selection cancelled." : error.message;
      {
        ++sequence;
        if (!diagnostics.textContent?.includes(reason))
          diagnostics.textContent=(diagnostics.textContent || "")+"\nStopped: "+reason;
      }
      const technical=/0x[0-9a-f]{4,}|JEDEC|BTIF|RF |key_mac|CRC32|CNOR|BD000/i.test(reason);
      progress(null,stage.replace(/[….]$/,"")+" — "+(technical ?
        "Compatibility check failed. See Advanced for details." : reason)+" "+outcome());
    }
  });
  return (device,busy)=>{
    const route=device?.route, writer=route==="writer";
    currentRoute=route;
    initial.disabled=busy;
    const choices=$("device-action");
    const layoutResume=layoutServices.includes(device?.id.text);
    const selectable=layoutResume || ["app","verify"].includes(route);
    const native=modernHint(device?.id)?23:20;
    if (device && device.id.text!==previousID) {
      previousID=device.id.text;
      const saved=interrupted?.serviceID===device.id.text ? interrupted : null;
      target.value=String(layoutResume ? saved?.version || previousVersion || 20 : native);
      if (saved) choices.value=saved.action;
    }
    const version=selectable ? Number(target.value) : native;
    if (device && previousVersion!==version) {
      $("stock-fw").value="";
      serviceFile.value="";
      failedService=null;
      serviceField.hidden=true;
      previousVersion=version;
    }
    $("stock-version-field").hidden=!selectable;
    target.disabled=busy || !selectable;
    serviceFile.disabled=busy;
    if (writer) choices.value="backup";
    if (layoutResume && choices.value==="full") choices.value="stock";
    if (route==="resume" || (route==="usb" && !layoutResume && choices.value==="backup")) choices.value="stock";
    verifyButton.hidden=route!=="verify";
    verifyButton.disabled=busy;
    choices.disabled=busy || writer || route==="resume";
    const noBackup=(route==="usb" && !layoutResume);
    choices.querySelector('[value="backup"]').disabled=noBackup;
    const stock=choices.value==="stock", full=choices.value==="full";
    const resume=stock && (route==="usb" || route==="resume");
    const available=!!route;
    const recovery=writer || route==="resume";
    const contextual=available && (chosen || recovery || route==="usb");
    $("operation-actions").hidden=recovery;
    for (const [action,button] of Object.entries(actionButtons)) {
      button.disabled=busy || !available || recovery ||
        (action==="backup" && noBackup) || (layoutResume && action==="full");
      if (action==="backup") button.setAttribute?.("aria-pressed",String(contextual && choices.value===action));
    }

    const link=$("stock-fw-link");
    link.href=targetFor(version).url;
    link.textContent="Download V"+version+" firmware";
    $("stock-fw").ariaLabel="Original V"+version+" FWSC";
    const hint=({
      app:"Compatibility is checked before any changes are made.",
      verify:full ? "The pedal restarts briefly to create its backup." : "",
      usb:layoutResume?"If a restore was interrupted, use its backup and the same target. Keep power connected.":full?"This staged backup includes 20 KiB of temporary service data. The pedal will restart.":"If writing started, select the original .compute-device file. Otherwise leave it empty to back up the pedal or return to its current firmware.",
      writer:"Select the same target backup to continue. Return to firmware is possible only before writing starts.",
      resume:"Select the original backup to resume."
    })[route];
    actionButtons.stock.textContent=route==="usb" ? "Continue restore" : "Restore Stock";
    $("stock-compatibility").hidden=!hint || (route==="app" || (route==="verify" && !chosen));
    $("stock-compatibility").textContent=hint || "";
    $("stock-step").hidden=!(resume || writer);
    $("stock-step").textContent=resume || writer ? "Continue update" : "";
    $("stock-target").hidden=!contextual || !stock || resume;
    $("stock-target").textContent="Restores V"+version+" and all 120 factory sounds.";
    $("stock-go").disabled=busy || !available;
    $("stock-go").hidden=!(recovery || (contextual && (!stock && !full || resume)));
    const continuing=interrupted?.serviceID===device?.id.text && !!interrupted;
    $("stock-go").textContent=full ? "Full Backup" : !stock ? (writer ? "Resume restore" : "Restore selected backup") :
      resume ? (layoutResume && !continuing ? "Continue restore" : "Resume restore") : "Restore Stock";
    const needsSafety=layoutResume || writer && [...lib6Writers,unifiedID,writerID,modernWriter,lib5Writer,lib5ModernWriter].includes(serviceRole(device.id.text));
    const factoryMigration=writer && factoryServices.includes(device.id.text);
    $("stock-files").hidden=(!stock && !needsSafety) || !contextual;
    show(version);
    if (!stock || !contextual) $("stock-local").hidden=true;
    if (factoryMigration) {
      $("stock-go").disabled=true;
      $("stock-compatibility").hidden=false;
      $("stock-compatibility").textContent=serviceRole(device.id.text)===lib6Factory ?
        "Click Resume update and select the original backup folder." : "Continue in the original installer tab. If you have a backup folder from the interrupted operation, use Resume from backup.";
    }
    $("image-files").hidden=stock || full || !contextual;
    const showHash=()=>{ $("raw-check").hidden=$("image-file").files[0]?.size!==0x100000; };
    $("image-file").onchange=()=>{ $("raw-sha").value=""; showHash(); };
    showHash();
    $("stock-resume").hidden=continuing || (!resume && !needsSafety);
    $("stock-leave").hidden=!writer && route!=="usb";
    $("stock-next").hidden=!contextual || resume || writer || stock || full;
    $("stock-next").textContent="Select a folder to save your device backup when prompted.";
    if (!busy) $("stock-progress").hidden=true;
    for (const name of ["image-file","raw-sha","stock-fw","stock-am4","stock-backup","stock-in","stock-out","stock-pair","stock-leave"]) $(name).disabled=busy;
  };
}

function operationError(error) {
  const code=({2:"FX_ABI",6:"FX_MODE",9:"FX_DAMAGED",16:"FX_AUDIO_BUSY"})[error.pedalStatus];
  const status=error.pedalStatus && (code || "Device status")+" ("+error.pedalStatus+")";
  return [error.operation,status,error.message].filter(Boolean).join(" · ");
}

// Neither the working sound nor pending edits can be inferred from Flash.
// Check RAM without STORAGE_INFO or a per-object read, including just before
// handing control to the service (the folder/confirmation can take minutes).
async function checkWorkingSound(selected,previous) {
  const link=await selectedLink(selected);
  try {
    const info=await readFirmwareInfo(link,undefined,true);
    check(info && ["layout","profile","abi","version","build"].every(k=>info[k]===selected.firmwareInfo[k]),
      "Source firmware changed. Reconnect and retry.");
    const state=await editorState(link,true,true,true,true);
    check(state.sceneCc!==undefined,"Cannot confirm unsaved edits. Save your preset and reconnect.");
    if (state.active>=254) {
      // ED_STATE omits sound_changed() for TEMP and empty slots. BANK_LIST
      // exposes it even when the pedal booted with an empty bank.
      const bank=await storageRequest(link,67,0,[0,0],1);
      state.dirty=bank[12]!==0 || state.ids.some(Boolean);
    }
    check(!state.dirty,"Save your edited or temporary preset on the pedal, then retry the update.");
    check(!previous || ["rev","active","scene","bank","library"].every(k=>state[k]===previous[k]),
      "Working preset changed during backup. Save your preset and retry.");
    return state;
  } finally { link.close(); }
}

async function prepareUpgrade(updater,selected,build,folder,progress,ufw,id,confirm,log) {
  const info=selected.firmwareInfo, state={};
  const base="COMPUTE-"+Date.now()+"-"+crypto.randomUUID().slice(0,8);
  const file=ext=>folder.getFileHandle(base+"."+ext,{create:true});
  let service,source,live,verified=false,operation="source identity";
  const stage=(pct,label,op)=>{ operation=op; log(label+" "+op); progress(pct,label); };
  const start=async()=>{
    operation="ED_STATE before staging";
    await checkWorkingSound(selected,sound);
    operation="Stage "+id;
    service=await startService(updater,{...selected,route},ufw,progress,state,id);
  };
  let sound,route;
  try {
    log("Source "+info?.version+" · Build "+info?.build+" · ABI "+info?.abi+" · "+info?.profile);
    check(info?.layout==="LIB6" && ["1.4","1.5"].includes(info.abi) &&
      info.profile===build.profile && selected.id.text===build.product,"Reconnect to confirm the installed ABI and hardware profile.");
    route=await operationRoute(selected);
    check(["nor","store"].includes(route),"Cannot confirm the source USB protocol.");
    stage(1,"Backing up device…","ED_STATE");
    sound=await checkWorkingSound(selected);
    log("Active preset "+sound.active+" · DMA "+sound.dma);
    if (route==="nor") {
      operation="Full Backup";
      try { source=await capture(selected,p=>progress(1+10*p,"Backing up device…")); }
      catch (error) {
        log(operationError(error));
        if (error.backup) {
          stage(12,"Verifying backup…","Full Backup readback");
          source=await saveFull(file,error.backup,true);
          verified=true;
          if (!audioBlocked(error)) {
            operation="Full Backup";
            throw error;
          }
          check(await confirm(progress,operationError(error)+" Full backup saved and verified. Keep USB connected. Recheck the pedal against this backup and continue?"),
            "Update cancelled. Keep your verified backup.");
        } else if (error.operation!=="NOR_OPEN" || !audioBlocked(error)) throw error;
      }
    }
    if (!source) {
      check(await confirm(progress,"Direct NOR backup unavailable. Start the temporary USB backup service? It uses OTA scratch only. Firmware and user data will stay unchanged until you approve the update."),
        "Backup cancelled.");
      await start();
      stage(26,"Backing up device…","RAM service NOR read");
      live=await capture(service,p=>progress(26+6*p,"Backing up device…"));
      stage(32,"Verifying backup…","Staged Full Backup readback");
      checkStage(await verifiedArchive(live),ufw);
      await saveFull(file,live,false);
      // Keep the exact staged dump as well as a bootable recovery copy.
      // readSnapshot removes only the verified OTA service in E0000..E4FFF.
      const {raw,jedec}=await readSnapshot(live,"",[ufw]);
      source=await deviceArchive({bytes:raw,jedec,sha256:await sha256hex(raw)});
    }
    stage(service?33:12,"Verifying backup…","Full Backup readback");
    if (!verified) source=await saveFull(file,source,true);
    verified=true;
    log("Verified backup "+base+".compute-device · SHA-256 "+await sha256hex(source));
    operation="Native recovery check";
    await checkNativeBackup(source,loadBuild);
    stage(service?34:13,"Checking compatibility…","LIB6 and LLFX");
    const preview=await transitionPlan(source,source,ufw,build,undefined,false,
      ()=>stage(service?35:14,"Checking available space…","LLP6 placement"));
    check(preview.source && Object.keys(preview.source).every(k=>preview.source[k]===info[k]),
      "Backup does not match the connected source firmware.");
    // Recall Last journals scene changes separately from the dirty flag.
    // USB audio can defer that write even when ED_STATE is stable.
    if (preview.recall && sound.active<40) {
      const {banks,active,work}=preview.logical, bank=banks.find(b=>b.uid===active);
      const prefs=new DataView(preview.target.buffer).getUint32(0x9a000,true);
      const working=validPrefs(prefs) && prefs!==0xffffffff && (prefs&1024) && work;
      const saved=working ? work.preset : bank.positions[bank.selected];
      check(saved && (working ? work.origin : bank.selected)===sound.active && (saved[424]&3)===sound.scene,
        "Current preset or scene is still in RAM. Save it on the pedal and retry.");
    }
    log(preview.logical.files.size+" resources · "+preview.logical.banks.length+" banks · "+preview.free+" free pages");
    if (preview.missing.length) log("Preserved preset references to absent modules: "+preview.missing.join(", "));
    operation="Migration manifest readback";
    await saveManifest(folder,base,source,preview,build,save);
    check(await confirm(progress,"Update to COMPUTE "+build.version+"? Full backup verified. All "+preview.logical.banks.length+
      " banks and "+preview.logical.files.size+" resources will be kept. Keep USB connected and save this folder for Resume."),
      "Update cancelled.");
    if (!service) await start();
    stage(36,"Verifying backup…","Compare staged NOR with verified source");
    live=await capture(service,p=>progress(36+3*p,"Verifying backup…"),source);
    const plan=await transitionPlan(source,live,ufw,build,undefined,true);
    check(!plan.resume && same(plan.transfer,preview.transfer),"Unexpected pending transaction. Reconnect and use Resume.");
    return {service,plan};
  } catch (error) {
    const next=service || state.starting ? "Reconnect. Before writing, choose Return to current firmware and retry." :
      "No firmware written. Reconnect and retry Install COMPUTE.";
    throw Error(operation+" · "+operationError(error)+" Verified backup: "+(verified ? "yes" : "no")+". "+next);
  }
}

// Resume reconstructs the plan from the verified source used before writing.
async function installTransition(updater,selected,build,folder,progress,serviceFor,confirm,log,allowArchived) {
  check(folder,"Select a folder for the required device and library backup.");
  const connected=lib6Writers.includes(selected.id.text);
  const modern=modernHint(selected.id);
  const upgrade=!connected && /^BlackBox_97[67]$/.test(selected.id.text) && build.layout==="LIB6";
  const role=connected ? serviceRole(selected.id.text) : (upgrade || build.layout==="LIB5"?down6:up6)[+modern];
  const id=connected ? selected.id.text : currentService(role);
  check(serviceRole(id)===role,"Choose the same target version and profile to resume.");
  log("Target "+build.version+" · Build "+build.build+" · ABI "+build.llfxAbi+" · "+build.profile+" · "+id);
  const ufw=await serviceFor(id), state={};
  let service=selected,plan;
  if (upgrade) {
    ({service,plan}=await prepareUpgrade(updater,selected,build,folder,progress,ufw,id,confirm,log));
  } else if(!connected) {
    check(await operationRoute(selected)==="nor","Direct NOR backup is required. Reconnect in USB MIDI mode.");
    const source=await capture(selected,p=>progress(12*p,"Backing up and checking the pedal…"));
    progress(12,"Verifying the backup and available space…");
    await checkNativeBackup(source,loadBuild);
    const {layout,clean}=await migrationSource(source,ufw,false);
    const {banks,active}=readLibrary(clean,layout);
    let chosen=active;
    if(banks.length>1) {
      check(typeof prompt==="function","Choose the bank to keep in the browser installer. No firmware written.");
      const answer=prompt("LIB5 can hold one bank. All banks will also be saved as .llb files. Choose a bank number.\n"+
        banks.map((b,i)=>(i+1)+" · "+b.name+(active===b.uid?" (active)":"")).join("\n"),
        String(1+banks.findIndex(b=>b.uid===active)));
      check(answer && /^[1-8]$/.test(answer) && banks[Number(answer)-1],"Bank selection cancelled.");
      chosen=banks[Number(answer)-1].uid;
    }
    const base="COMPUTE-"+Date.now()+"-"+crypto.randomUUID().slice(0,8);
    plan=await transitionPlan(source,source,ufw,build,chosen);
    await saveTransition(folder,base,source,plan,build,save);
    check(await confirm(progress,"Update to COMPUTE "+build.version+"? Device backup, library and "+
      banks.length+" bank file(s) verified. "+(banks.length>1 ? "Only "+banks.find(b=>b.uid===chosen).name+
      " will remain on the pedal. " : "")+"Use a charged battery and a stable USB connection. Keep the backup folder for Resume. Continue?"),"Migration cancelled.");
    service=await startService(updater,{...selected,route:"nor"},ufw,progress,state,id);
    const staged=await capture(service,p=>progress(27+12*p,"Comparing the device with its backup…"),source);
    plan=await transitionPlan(source,staged,ufw,build,chosen,true);
  } else {
    const live=await capture(service,p=>progress(26*p,"Reading the pending transaction…"));
    ({plan,build}=await recoverTransition(folder,live,ufw,build,
      async (version,sha256)=>{
        check(allowArchived,"Resume requires the explicitly selected package.");
        const current=await loadBuild(version,modern);
        if (current.sha256===sha256) return current;
        for (let i=1;i<=archivedBuildCount(version);++i) {
          const candidate=await loadBuild(version,modern,i);
          if (candidate.sha256===sha256) return candidate;
        }
        return current;
      }));
    log("Verified backup for Resume · "+build.version+" · Build "+build.build);
    check(await confirm(progress,"Resume installation of COMPUTE "+build.version+"? Keep USB connected."),"Resume cancelled.");
  }
  const next=handoff(updater,service),link=await selectedLink(service);
  try {
    check(await capabilities(link,service.id)==="writer","Migration service changed.");
    progress(40,"Updating COMPUTE…");
    const result=await updater.write({link,id:service.id},plan.transfer,(_,n)=>
      progress(40+Math.min(51,n*51/3798),n<2400?"Updating COMPUTE…":"Restoring user data…"));
    check(result.finished,result.refused ? "RAM writer "+result.refused+" · "+(errors[result.refused] || "Transfer refused") : "Migration interrupted.");
  } catch(error) {
    throw Error("RAM writer · "+operationError(error)+" Reconnect and resume using the original verified backup folder.");
  } finally { link.close(); }
  progress(92,"Verifying installation…");
  await wait(updater.t.afterWrite);
  try {
    const back=await next(build.product,updater.t.backWait);
    const warning=await verifyInstallation(back,build,plan,p=>progress(96+3*p,"Verifying installation…"));
    log("Verified firmware, banks, working preset, library and settings.");
    return {...back,build,clean:false,warning};
  } catch (error) {
    throw Error("Installation written. Verification failed · "+operationError(error)+
      " Keep the verified backup. Reconnect. Use Resume if the writer is still running."+
      (plan.source ? " Otherwise use Advanced → Verify upgrade with the original .compute-device file." : ""));
  }
}

async function verifyInstallation(back,build,plan,progress) {
  const confirmed=await selectedLink(back);
  try {
    const info=await readFirmwareInfo(confirmed,undefined,true);
    check(info?.layout===build.layout && info.profile===build.profile && info.build===build.build &&
      info.version===build.version && info.abi===build.llfxAbi,
      "The pedal did not confirm the requested firmware.");
  } finally { confirmed.close(); }
  let warning;
  const final=await capture(back,progress).catch(error=>{
    if (!error.backup) throw error;
    warning=operationError(error)+" · Data verified. Restart the pedal and check audio.";
    return error.backup;
  });
  check(same(final.subarray(8,12),plan.transfer.subarray(0x100008,0x10000c)),"Different NOR.");
  verifyTransition(await verifiedArchive(final),plan,build.layout);
  return warning;
}

// A disconnect after the writer rebooted cannot be resumed in the app.
// Recreate the expected image from its verified source without staging OTA.
export async function verifyUpgrade(selected,build,file,progress) {
  check(file.size===0x10002c && selected.id.text===build.product,"Select the original .compute-device file.");
  const bytes=new Uint8Array(await file.arrayBuffer());
  await checkNativeBackup(bytes,loadBuild);
  const ufw=await fetchService(currentService(down6[+modernHint(selected.id)]));
  const plan=await transitionPlan(bytes,bytes,ufw,build);
  check(plan.source,"Select the pre-upgrade LIB6 backup.");
  try { return await verifyInstallation(selected,build,plan,progress); }
  catch (error) { throw Error(operationError(error)); }
}

export async function installUnified(updater,selected,build,folder,progress,reset=false,log=()=>{},
  {serviceFor=fetchService,buildFor=loadBuild,confirmClean=approve,cleanSessions,resumeFromBackup=false,allowArchived=true,confirmPartial=confirmClean}={}) {
  const direct6=build.layout==="LIB6" && factorySource(selected.id);
  if (direct6) {
    check(folder,"Select a writable folder for your backup.");
  } else if (lib6Writers.includes(selected.id.text) || build.layout==="LIB6" || /^BlackBox_97[67]$/.test(selected.id.text)) {
    check(!reset && ["LIB5","LIB6"].includes(build.layout),"Use the native LIB5 or LIB6 migration with a backup.");
    return installTransition(updater,selected,build,folder,progress,serviceFor,confirmClean,log,allowArchived);
  }
  const connected=migrationServices.includes(selected.id.text);
  const route=connected ? "writer" : await operationRoute(selected);
  const factory=factoryServices.includes(selected.id.text) || ["verify","factory"].includes(route);
  if (direct6) check(factory,"Expected original firmware. Reconnect and verify the pedal.");
  const packed=build.layout==="LIB5";
  if (packed) reset=true;
  const writerFor=modern=>packed || selected.firmwareInfo?.layout==="LIB5" ?
    (modern ? lib5ModernWriter : lib5Writer) : (modern ? modernWriter : writerID);
  let id=connected ? selected.id.text : currentService(factory ? (direct6 ? lib6Factory : packed ? lib5Factory : nativeFactory) : writerFor(modernHint(selected.id)));
  let ufw;
  const state={service:connected ? selected : null};
  const base="COMPUTE-"+Date.now()+"-"+crypto.randomUUID().slice(0,8);
  const file=ext=>folder.getFileHandle(base+"."+ext,{create:true});
  const direct=route==="nor";
  const saveCopy=folder && !resumeFromBackup;
  let safety,pending,writing=false,started=false,clean=false,finished=false;
  try {
    if (!connected) {
      check(factory || direct || ["store","legacy","editor"].includes(route),
        "No compatible OTA protocol. The installed firmware is unchanged.");
      selected={...selected,route};
      if (direct) {
        let snapshot;
        try {
          snapshot=await capture(selected,p=>progress(13*p,"Verifying the device…"));
        } catch (error) {
          if (!audioBlocked(error)) throw error;
          selected={...selected,route:"store",storageOnly:true};
        }
        if (snapshot) {
          safety=saveCopy ? await save(await file("compute-device"),snapshot) : snapshot;
          id=currentService(writerFor(nativeStart(await verifiedArchive(safety))===0x6000));
          ufw=await serviceFor(id);
          await migrationSource(safety,ufw,false);
        }
      }
    }
    ufw??=await serviceFor(id);
    if (!connected) await startService(updater,selected,ufw,progress,state,id);
    const service=state.service;
    const copies=[];
    if (connected && folder) {
      for await (const [name,handle] of folder.entries()) {
        if (handle.kind==="file" && name.endsWith(".compute-device")) {
          const saved=await handle.getFile();
          if (saved.size===0x10002c) copies.push(saved);
        }
      }
      copies.sort((a,b)=>b.lastModified-a.lastModified);
    }
    let previous=safety;
    if (!factory && copies.length) {
      const bytes=new Uint8Array(await copies[0].arrayBuffer());
      try { await verifiedArchive(bytes); previous=bytes; } catch { /* skip damaged copy */ }
    }
    const live=await capture(service,p=>progress(27+12*p,previous ?
      "Comparing sector checksums…" : "Reading and verifying the device…"),previous);
    const raw=await verifiedArchive(live);
    started=migrationStarted(raw,factory);
    // The verified physical head selects the package, including on Resume.
    const modern=nativeStart(raw)===0x6000;
    if (direct6 && serviceRole(id)===lib6Factory && id!==currentService(lib6Factory))
      check(started,"Older Factory service. Return to the original firmware and restart installation.");
    // 014 predates the package SHA in the backup filename. A torn pin
    // must not select an arbitrary archived target from compatible bits.
    const partial014=id===lib6Factory && started &&
      !raw.subarray(0xbcd00,0xbcd20).every((v,i)=>(v^raw[0xbcd20+i])===255);
    const oldFactory=direct6 && serviceRole(id)===lib5Factory;
    if (oldFactory) {
      // Only a transaction already pinned by the old installer may finish
      // its interrupted write. An unbound service must return to stock.
      check(started,"Return to the original firmware and start installation again.");
      // Match the exact archived target against the device pin below.
    } else if (build.packageFor) build=await build.packageFor(modern);
    else if (modern!==["BlackBox_975","BlackBox_977"].includes(build.product))
      build=await buildFor(build.selection ?? build.version ?? defaultVersion, modern);
    log(id+" · NOR 0x"+new DataView(live.buffer,live.byteOffset).getUint32(8,true).toString(16).toUpperCase()+
      " · Native app at "+(modern?"0x6000":"0x4000"));
    let plan;
    if (started) {
      check(connected,"Unexpected active migration. Reconnect and use Resume.");
      for (const session of cleanSessions || []) {
        if (session.id!==id || session.sha256!==build.sha256) continue;
        try {
          plan=await migrationPlan(session.source,live,ufw,build,factory,true);
          pending=session;
          clean=true;
          break;
        } catch { /* The transaction pin can belong to a different pedal. */ }
      }
      for (const saved of copies) {
        if (plan) break;
        const bytes=new Uint8Array(await saved.arrayBuffer());
        if (oldFactory) {
          for (const version of ["0.8.5-lib6-proxy","0.8.4-dma","0.8.3-fix"]) {
            const candidate=await buildFor(version,modern);
            try {
              plan=await migrationPlan(bytes,live,ufw,candidate,true);
              build=candidate;
              clean=true;
              break;
            } catch { /* Only the pinned destination can resume. */ }
          }
          continue;
        }
        // A transaction started before an update can still be pinned to
        // an archived package. migrationPlan verifies that pin.
        const search=allowArchived && !partial014;
        for (const version of new Set(search ? [build.version,...recoveryVersions] : [build.version])) {
          for (let previous=0;previous<=(search ? archivedBuildCount(version) : 0);++previous) {
            const candidate=previous || version!==build.version ? await buildFor(version,modern,previous) : build;
            for (const resetOnResume of factory ? [true] : [false,true]) {
              try {
                const receipt=saved.name?.match(/\.([a-f0-9]{64})\.staged\.compute-device$/)?.[1];
                plan=await migrationPlan(bytes,live,ufw,candidate,factory,resetOnResume,receipt);
                build=candidate;
                clean=factory || resetOnResume;
                break;
              } catch { /* Different device, operation or folder. */ }
            }
            if (plan) break;
          }
          if (plan) break;
        }
        if (plan) break;
      }
      check(plan,factory ? (copies.length ?
        "Incompatible transaction, backup or target. Keep the original file name and choose the matching backup folder." :
        "Choose the original backup folder for this pedal.") :
        "Use Resume in the original installer tab, or Resume from backup if you saved the original files.");
      if (partial014)
        check(await confirmPartial(progress,"The original Factory_014 transaction pin is incomplete. Confirm the original target COMPUTE "+
          build.version+" ("+build.build+", "+build.profile+") before continuing."),"Resume cancelled.");
    } else {
      if (!safety) safety=previous && same(previous,live) ? previous :
        saveCopy ? await save(await file((direct6 ? build.sha256+"." : "")+"staged.compute-device"),live) : live;
      const prefs=new DataView(raw.buffer,raw.byteOffset).getUint32(0x9a000,true);
      if (!factory && !validPrefs(prefs)) log("Invalid panel settings. Using firmware defaults.");
      let reason="";
      try { plan=await migrationPlan(safety,live,ufw,build,factory,reset); }
      catch (error) {
        if (reset || factory || !(error instanceof LibraryError)) throw error;
        reason=error.message+" ";
        log("Library "+error.state+" — "+error.message);
        reset=true;
        plan=await migrationPlan(safety,live,ufw,build,false,true);
      }
      clean=reset || factory;
      if (factory && newNOR(new DataView(live.buffer,live.byteOffset).getUint32(8,true)))
        reason+="This memory chip has only been tested in simulation. "+(saveCopy ? "Keep the backup for recovery. " : "Save a Full Backup before installing. ");
      const warning=direct6 ?
        "Install COMPUTE "+build.version+"? This will erase factory sounds and settings. Your backup has been verified. Keep USB and power connected until installation finishes." :
        (saveCopy ? "Backup verified. " : "")+"Clean Install deletes all user modules, presets, sounds and panel settings. Continue?";
      if (clean && !await confirmClean(progress,reason+warning)) throw Error("Installation cancelled.");
    }
    const next=handoff(updater,service);
    const link=await selectedLink(service);
    try {
      check(await capabilities(link,service.id)==="writer","Migration service changed.");
      writing=true;
      if (!started && clean && !saveCopy && cleanSessions) {
        pending={id,sha256:build.sha256,source:safety};
        cleanSessions.add(pending);
      }
      const total=(serviceRole(id)===lib6Factory ? 3814 : factory ? 3878 : 3798)-(modern ? 32 : 0);
      const result=await updater.write({link,id:service.id},plan.transfer,(_,n)=>
        progress(40+Math.min(54,n*54/total),n<=total/2?"Verifying the device…":"Installing firmware…"));
      if (result.refused && result.refused<=6 && !started) {
        writing=false;
        cleanSessions?.delete(pending);
      }
      check(result.finished,(errors[result.refused] || "Migration interrupted")+".");
      finished=true;
    } finally { link.close(); }
    progress(96,"Waiting for the pedal…");
    await wait(updater.t.afterWrite);
    const back=await next(build.product,updater.t.backWait);
    if (["LIB5","LIB6"].includes(build.layout)) {
      const confirmed=await selectedLink(back);
      try {
        const info=await readFirmwareInfo(confirmed,undefined,true);
        check(info?.layout===build.layout && info.profile===build.profile &&
          (!build.build || info.build===build.build) && (!build.version || info.version===build.version),
          "The restarted pedal did not confirm the requested firmware.");
      } finally { confirmed.close(); }
    }
    if (serviceRole(id)===lib6Factory) {
      const final=await capture(back,p=>progress(96+3*p,"Verifying installation…"),live);
      verifyTransition(await verifiedArchive(final),plan,"LIB6");
    }
    cleanSessions?.delete(pending);
    return {...back,build,clean};
  } catch (error) {
    if (finished) throw Error("Firmware written. Reconnect and verify the pedal before continuing. "+error.message);
    if (writing || started) throw Error(error.message+(folder ? " Reconnect and resume with the same folder." :
      " Keep this tab open, reconnect and use Resume."));
    if (!state.service && state.starting) state.service=await state.findService().catch(()=>null);
    if (!state.service && !state.starting) throw Error(error.message+" No firmware was written.");
    try {
      if (!state.service) throw error;
      await returnToApp(updater,state.service,connected ? null : selected);
    } catch { throw Error(error.message+" Reconnect and choose Return to current firmware or Resume if writing started."); }
    throw Error(error.message+(connected ? " Return requested. Check the pedal." : " Original firmware restarted."));
  }
}
