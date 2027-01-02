import {presetColorFlag} from "./preset-colors.js";
import {firmwareVersion} from "./firmware-version.js?v=1";
import {checkMix,validateRoute,supported} from "./split-merge.js?v=editor-081";
import {crc32 as norCRC} from "./stock-assets.js?v=native-5";
import {moduleInstalled} from "./telemetry.js?v=installation-statistics-02";
import {minimumDmaDeclared,requiresMenuUI,requiresPanelUI,requiresWidgetHints,requiresGraph,requiresGraphLabels,requiresReferences,realFft2048Declared,splitFft256Declared,asyncDuckDeclared} from "./module-library.js?v=ui-081";
import {decodeModuleUI} from "./module-ui.js?v=ui-081";
// SPDX-License-Identifier: GPL-3.0-only
import { pack7, unpack7 } from "./pxota.js?v=identity-1";

const errors = ["OK", "invalid LLFX format", "unsupported ABI or audio profile",
  "resource or entry bounds", "file CRC mismatch", "unexpected transaction or offset", "Audio configuration rejected",
  "effect storage is full", "effect storage I/O error", "damaged installed effect",
  "No contiguous effect state RAM", "No contiguous executable RAM", "no free effect instances",
  "slot already occupied", "Remove parallel before moving the last branch slot outside", "module missing or replaced",
  "could not stop audio for loading", "Module installed. Active route rejected it. Reinstall to retry, or load a compatible preset.",
  "On the pedal, open Bluetooth → Settings → Editor writes and press to allow.",
  "This operation requires USB.", "Another library transfer is in progress. Try again when it finishes.",
  "Module instance limit reached.", "AUX audio port occupied.",
  "Audio recovery incomplete. Wait for pedal audio before retrying.",
  "LLFX installed. Audio recovery failed. Check pedal audio before continuing.",
  "LLFX installed. The active chain rejected the new version. Check resources and reload the preset."];

async function pedalError(link, header, code) {
  let message=errors[code] || "Unknown pedal error";
  if (code===6 && header[0]===61) {
    message=header[5]===254 ? "Could not resume pedal audio." : "NOR dump unavailable. Close USB Audio streams and finish any library transfer before retrying.";
  } else if (header[0]===65) {
    message=({5:"Install the Hardware DSP experimental firmware to run this report.",
      6:"A DSP engine timed out earlier. Power-cycle the pedal before trying again.",
      10:"Hardware DSP needs a contiguous block of free effect-state SRAM. Try a lighter preset.",
      16:"Hardware DSP is busy or audio is unavailable. Close USB Audio streams for Isolated mode and finish any library transfer."})[code] || message;
  } else if (code===6 && header[0]!==35) {
    try {
      const detail=await exchange(link,[35,...header.slice(1,5),7,0],[],1);
      if (detail.length) message=new TextDecoder().decode(detail);
    } catch { /* Older firmware returns only the status code. */ }
  }
  const error=new Error(message);
  error.pedalStatus=code;
  return error;
}

async function exchange(link, header, data, attempts=3) {
  if (link.exchange) {
    const reply=await link.exchange(header,data,[4,6,7,11,14,38,42,50,67,68].includes(header[0]) ? 20000 : 2500);
    if (reply[0]===7 && [4,11].includes(header[0]))
      throw new Error("Pedal storage is full. Remove an unused module or impulse and try again.");
    if (reply[0]) throw await pedalError(link,header,reply[0]);
    return reply.slice(1);
  }
  const body = [...header, ...data];
  const check = ~body.reduce((a, b) => a + b, 0) & 255;
  const frame = [0xf0, ...pack7([0, 0x59, 0x48, body.length & 255, body.length >> 8, 0, ...body, check]), 0xf7];
  for (let attempt = 0; attempt < attempts; ++attempt) {
    if (!link.send(frame)) throw new Error("MIDI send failed");
    const deadline = Date.now() + ([4,11,34,38,47,50,51,52,56,57,67,68].includes(header[0]) ? 20000 : ([6,7].includes(header[0]) || (header[0]===42 && header[5]===1)) ? 5000 : 1200);
    while (Date.now() < deadline) {
      const reply = await link.read(deadline - Date.now());
      if (!reply) break;
      if (reply[0] !== 0xf0 || reply.at(-1) !== 0xf7) continue;
      const d = unpack7(reply.slice(1, -1));
      if (d.length < 15 || d.length !== 7+d[3]+256*d[4] || d[0] || d[1] !== 0x59 || d[2] !== 0x49 || (![5,9,12,13,32,33,35,36,37,39,40,41,42,43,44,45,50,54,55,58,59,61,65,66,67].includes(header[0]) && d[3] !== 8) || (d[4] && !(header[0]===61 && d[4]===2 && d[3]===8)) || d[5] ||
          !header.every((v, i) => v === d[6+i]) || (d.slice(6).reduce((a,b) => a+b, 0) & 255) !== 255) continue;
      if (d[13]===7 && [4,11].includes(header[0]))
        throw new Error("Pedal storage is full. Remove an unused module or impulse and try again.");
      if (d[13]) throw await pedalError(link,header,d[13]);
      return Uint8Array.from(d.slice(14, -1));
    }
  }
  throw new Error("No LLFX acknowledgement. Check the firmware build ID and USB-MIDI connection.");
}

function transaction() {
  const token = crypto.getRandomValues(new Uint8Array(4));
  if (!token.some(Boolean)) token[0] = 1;
  return (op, n) => [op, ...token, n & 255, n >> 8];
}

export async function hardwareDspDiagnostic(link,test,isolated,progress) {
  const header=transaction();
  const request=(page,data=[])=>exchange(link,header(65,page),data);
  const words=(bytes,count,signedFrom=count)=>{
    if (bytes.length!==4*count) throw new Error("Incomplete Hardware DSP reply");
    const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
    return Array.from({length:count},(_,i)=>i>=signedFrom && i<12 ? view.getInt32(4*i,true) : view.getUint32(4*i,true));
  };
  await request(0,[test,Number(isolated)]);
  let finished=false;
  try {
    const deadline=Date.now()+5000;
    let status;
    do {
      status=words(await request(1),11);
      if (status[0]!==1 || status[1]<2 || status[1]>4 || status[2]>90)
        throw new Error("Unsupported Hardware DSP report");
      progress?.(status[2]);
      if (status[1]===4) { finished=true; break; }
      await new Promise(resolve=>setTimeout(resolve,35));
    } while (Date.now()<deadline);
    if (!finished) throw new Error("Hardware DSP report timed out");
    const baseline=words(await request(2),12), load=words(await request(3),12), rows=[];
    for (let i=0;i<status[2];++i) rows.push(words(await request(16+i),14,8));
    return {test,isolated,status,baseline,load,rows};
  } finally {
    try { await exchange(link,header(65,4),[],1); } catch { /* Pedal has a bounded run lease. */ }
  }
}

// Raw bytes never leave the USB link and browser memory.
export async function dumpNor(link, progress, previous) {
  if (link.exchange) throw Error("NOR dump requires USB MIDI.");
  const header=transaction(), request=async i=>{
    try { return await exchange(link,header(61,i),[]); }
    catch (error) {
      error.operation=i===65535 ? "NOR_OPEN" : i===65534 ? "NOR_CLOSE" : "NOR_READ "+i;
      throw error;
    }
  };
  let capture;
  try {
    const info=await request(65535);
    const fast=info.length===9 && info[8]===4;
    if (!fast && info.length!==8) throw Error("Invalid NOR identity reply.");
    const view=new DataView(info.buffer,info.byteOffset,8);
    const jedec=view.getUint32(0,true), size=view.getUint32(4,true);
    if ((jedec&255)!==20 || size!==0x100000) throw Error("Unsupported NOR capacity.");
    const first=new Uint8Array(size);
    if (fast) {
      // The RAM service has exclusive access. Independently reread Flash for
      // CRCs, including every reused sector. Never trust a stale cached page.
      if (previous && (previous.jedec!==jedec || previous.bytes.length!==size))
        throw Error("NOR identity changed. Reconnect the original pedal.");
      const checksum=async sector=>{
        const reply=await request(2048+sector);
        if (reply.length!==4) throw Error("Incomplete NOR checksum.");
        return new DataView(reply.buffer,reply.byteOffset).getUint32(0,true);
      };
      for (let sector=0;sector<256;sector++) {
        const offset=sector*4096, block=first.subarray(offset,offset+4096);
        if (previous) block.set(previous.bytes.subarray(offset,offset+4096));
        if (!previous || norCRC(block)!==await checksum(sector)) {
          for (let i=0;i<8;i++) {
            const data=await request(sector*8+i);
            if (data.length!==512) throw Error("Incomplete NOR block.");
            block.set(data,i*512);
          }
          if (norCRC(block)!==await checksum(sector))
            throw Error("NOR checksum mismatch at 0x"+offset.toString(16)+". Reconnect and retry.");
        }
        progress(jedec,size,0,offset+4096,1);
      }
    } else {
      for (let pass=0; pass<2; ++pass) {
        progress(jedec,size,pass,0);
        for (let offset=0; offset<size; offset+=128) {
          const data=await request((pass*size+offset)/128);
          if (data.length!==128) throw Error("Incomplete NOR page.");
          if (pass && data.some((v,i)=>v!==first[offset+i]))
            throw Error("NOR verification failed at page 0x"+offset.toString(16));
          if (!pass) first.set(data,offset);
          if ((offset+128)%4096===0) progress(jedec,size,pass,offset+128);
        }
      }
    }
    const sha256=Array.from(new Uint8Array(await crypto.subtle.digest("SHA-256",first)),
      v=>v.toString(16).padStart(2,"0")).join("");
    capture={bytes:first,sha256,jedec};
    return capture;
  } finally {
    try {
      if (link.lost) throw Error("USB MIDI disconnected.");
      await request(65534);
    } catch (error) {
      // Preserve the first failure on incomplete reads. A close failure
      // after both passes must not discard the only verified snapshot.
      if (capture) throw Object.assign(error,{operation:"NOR_CLOSE",capture});
    }
  }
}

export async function effectCapabilities(link,strict=false) {
  try {
    const data = await exchange(link, transaction()(9, 0), []);
    if (data[0] >= 3 && data[0] <= 16) {
      const wirelessLibrary=!!(data[6]&4);
      if (link.exchange) link.wirelessLibrary=wirelessLibrary;
      return {firmwareInfoAvailable:!!(data[6]&128),norDump:!link.exchange && !!(data[6]&64),wirelessLibrary,retainedBypassState:!!(data[6]&32),masterRange:!!(data[6]&16),sharedTables:!!(data[6]&8),sequenceUI:!!(data[6]&2),editorEvents:!!(data[6]&1),audioHeadroom:!!(data[5]&128),moduleUI:!!(data[5]&64),rawSplit:!!(data[5]&32), incremental:!!(data[5]&16), auxAudio:!!(data[5]&8), globalMidi:!!(data[5]&4), replaceInstalled:!!(data[5]&2), presetMidi: !!(data[5]&1), managedVoice: !!(data[4]&128), midiIO: !!(data[4]&64), workingPreset: !!(data[4]&32), snapshot32: !!(data[4]&16), rawInput: !!(data[4]&8), metadata: !!(data[4]&4), microPresets: !!(data[4]&2), longTapMute: !!(data[4]&1), slots: data[0], wet: !!(data[1] & 1), split: !!(data[1] & 2), irRemove: !!(data[1] & 16), presetColors: !!(data[1] & 32), copilot: !!(data[1] & 64), overclock: !!(data[3] & 2), tails: !!(data[3] & 1), classicPitch: !!(data[3] & 128), namDual: !!(data[3] & 64), sequence: !!(data[3] & 32), attackRetrig: !!(data[3] & 16), nativeClock: !!(data[3] & 8), pitchUnits: !!(data[3] & 4), levels: !!(data[1] & 128), extended: !!(data[1] & 4), hostControls: !!(data[1] & 8), editor: data[2] === 1};
    }
  } catch(error) { if (strict || link.exchange) throw error; /* Installer can still upgrade older USB peers. */ }
  if (strict) throw Error("Invalid COMPUTE editor capabilities.");
  return {slots: 2, wet: false, split: false}; // Earlier BlackBox_972 firmware has two slots.
}

async function transfer(link, file, slot, parallel, commit, snapshots=[], payload=[], {progress,signal,acceptPending}={}) {
  if (file.length < 68 || file.length > 65534 || !Number.isInteger(slot) || slot < 1 || slot > 16) throw new Error("Invalid file size or slot");
  const header = transaction();
  if (parallel && slot>2) await requireSplitMerge(link);
  const chunk=link.uploadChunk || 256;
  try {
    signal?.throwIfAborted();
    progress?.(0,file.length);
    await exchange(link,header(1,file.length),[slot-1,Number(parallel)]);
    for (let pos=0;pos<file.length;pos+=chunk) {
      signal?.throwIfAborted();
      const end=Math.min(pos+chunk,file.length);
      await exchange(link,header(2,pos),file.subarray(pos,end));
      progress?.(end,file.length);
    }
    signal?.throwIfAborted();
    if (!snapshots.length) {
      try { return await exchange(link,header(commit,file.length),payload); }
      catch (error) {
        if (commit===4 && acceptPending && error.pedalStatus===17) return {pending:true};
        throw error;
      }
    }
  } catch (error) {
    if (link.wirelessLibrary && !link.lost) {
      try {await exchange(link,header(60,0),[]);} catch { /* The lease also expires on timeout. */ }
    }
    throw error;
  }
  // Sixteen LLP3 instance records fit inside a single SysEx frame.
  for (let i=0;i<snapshots.length;i+=16)
    await exchange(link,header(commit,i),snapshots.slice(i,i+16).flatMap(slot=>[...slot]));

}

// Read only for modules needing this extension. Older firmware may
// reject the optional page. Fail before opening a transfer in that case.
export async function executionCapabilities(link,strict=false) {
  let flags=0;
  try {
    const page=await storageRequest(link,9,2,[],1);
    if (page.length===2 && page[0]===1) flags=page[1];
  } catch (error) {
    // Older firmware can reject this optional page. A lost or interrupted
    // request must not be cached as an absent capability.
    if (strict && ![1,2,3,5,19].includes(error.pedalStatus)) throw error;
  }
  return {spl2:!!(flags&1),minimumDma:!!(flags&2),menuUI:!!(flags&4),panelUI:!!(flags&8),
    realFft2048:!!(flags&16),asyncDuck:!!(flags&32),splitFft256:!!(flags&64),namModels:!!(flags&128)};
}

async function require15(link,widgets=false,abi16=false,graphFiles=null) {
  if (link.demo) return;
  const {readFirmwareInfo}=await import("./firmware-info.js?v=editor-081");
  const info=await readFirmwareInfo(link);
  const [major,minor,patch]=firmwareVersion(info?.version) ?? [0,0,0];
  if (graphFiles && !major && (minor<9 || (minor===9 && patch<6)))
    throw Error("Update COMPUTE to 0.9.6 or later for GRAPH.");
  if (graphFiles && info?.build==="f6224d7764ba" && graphFiles.some(requiresGraphLabels))
    throw Error("Update COMPUTE to the latest 0.9.6 build for alternate GRAPH labels.");
  if (widgets && !major && (minor<8 || (minor===8 && patch<9)))
    throw Error("Update COMPUTE to 0.8.9 or later for LLFX widget hints.");
  if (abi16 && info?.abi!=="1.6") throw Error("Update COMPUTE to 0.9.0 for LLFX ABI 1.6.");
  if (!["1.5","1.6"].includes(info?.abi)) throw Error("This file requires COMPUTE 0.8.8 with LLFX ABI 1.5.");
}

async function requireExecution(link,files) {
  const widgets=files.some(requiresWidgetHints);
  const graph=files.some(requiresGraph);
  if (graph || widgets || files.some(file=>file[6]>=5)) await require15(link,widgets,files.some(file=>file[6]===6),graph ? files : null);
  const spl2=files.some(file=>file[35]===3);
  const minimumDma=files.some(minimumDmaDeclared);
  const menuUI=files.some(requiresMenuUI);
  const fft=files.some(realFft2048Declared);
  const splitFft=files.some(splitFft256Declared);
  const duck=files.some(asyncDuckDeclared);
  const namEq=files.some(file=>file[33]===7);
  if (!spl2 && !minimumDma && !menuUI && !fft && !splitFft && !duck && !namEq) return;
  const capabilities=await executionCapabilities(link);
  if (files.some(requiresReferences)) {
    let page;
    try { page=await storageRequest(link,9,3,[],1); }
    catch (error) {
      if (![1,2,3,5,19].includes(error.pedalStatus)) throw error;
    }
    if (page?.length!==2 || page[0]!==1 || !(page[1]&1))
      throw Error("Update COMPUTE to 0.8.1 or later for LLFX UI 3.");
  }
  if (namEq && !capabilities.namModels) throw Error("Update COMPUTE for NAM Post EQ.");
  if (fft && !capabilities.realFft2048) throw Error("Module requires firmware with hardware real FFT2048 support.");
  if (splitFft && !capabilities.splitFft256) throw Error("Module requires firmware with SPL1 real FFT256 support.");
  if (duck && !capabilities.asyncDuck) throw Error("Module requires firmware with async DUCK support.");
  if (!capabilities.panelUI && files.some(requiresPanelUI))
    throw Error("Update COMPUTE to 0.4.6 or later for inline groups and pedal settings.");
  if (menuUI && !capabilities.menuUI) throw Error("Update COMPUTE to 0.4.5 or later for LLFX UI 2.");
  if (spl2 && !capabilities.spl2) throw Error("Module requires firmware with SPL2 support.");
  if (minimumDma && !capabilities.minimumDma) throw Error("Module requires firmware with LLFX minimum DMA support.");
}

export async function upload(link, file, slot = 1, parallel = false, persistent = false, options) {
  await requireExecution(link,[file]);
  const result = await transfer(link, file, slot, parallel, persistent ? 4 : 3, [], [], options);
  if (persistent) moduleInstalled(file, options?.installed);
  return result;
}

function impulseChecksum(file) {
  let crc=0xffffffff;
  for (const byte of file.subarray(0,-4)) {
    crc^=byte;
    for (let bit=0;bit<8;++bit) crc=(crc>>>1)^((crc&1) ? 0xedb88320 : 0);
  }
  return ~crc>>>0;
}

// Operation 11 installs a library resource at the stable slot in its LIR1
// header. BEGIN's effect-slot and topology bytes are zero for this operation.
export function checkImpulse(file) {
  if (file.length < 172 || file.length > 65534) throw new Error("Invalid LIR1 size");
  const view = new DataView(file.buffer, file.byteOffset, file.byteLength);
  const taps = view.getUint32(16, true);
  const small = Math.floor((Math.min(taps, 512) - 1) / 32);
  const large = Math.max(0, Math.ceil((taps - 512) / 128));
  if (view.getUint32(0) !== 0x4c495231 || view.getUint16(4, true) !== 1 ||
      view.getUint32(8, true) !== file.length ||
      view.getUint32(12, true) !== 48000 || taps < 1 || taps > 8192 ||
      file.length !== 172 + small * 132 + large * 516)
    throw new Error("Invalid LIR1 header or partition lengths");
  const originalSlot=view.getUint16(6,true);
  const name=file.subarray(20,40), end=name.indexOf(0);
  if (end<1 || !name.subarray(0,end).every(x=>x>=32 && x<=126)) throw new Error("Invalid LIR1 name");
  for (let off=40;off<168;off+=4)
    if ((view.getUint32(off,true)&0x7fffffff)>0x41800000) throw new Error("Invalid LIR1 tap");
  for (let i=0,off=168;i<small+large;++i) {
    if (view.getUint32(off,true)>0x41800000) throw new Error("Invalid LIR1 scale");
    off+=i<small ? 132 : 516;
  }
  if (impulseChecksum(file)!==view.getUint32(file.length-4,true)) throw new Error("LIR1 CRC mismatch");
  return originalSlot;
}
export async function uploadImpulse(link, file, options) {
  const originalSlot=checkImpulse(file);
  const slot=options?.destinationSlot ?? originalSlot;
  if (originalSlot>=8 || !Number.isInteger(slot) || slot<0 || slot>=8)
    throw new Error("CAB IR supports slots 0–7.");
  if (slot!==originalSlot) {
    file=new Uint8Array(file);
    const header=new DataView(file.buffer);
    header.setUint16(6,slot,true);
    header.setUint32(file.length-4,impulseChecksum(file),true);
  }
  if (!(await effectCapabilities(link)).split) throw new Error("Pedal requires LLFX ABI 1.3 with LIR1 support");
  return transfer(link, file, 1, false, 11, [], [], options);
}

export function uploadSerial(link, files) {
  const size = files.reduce((sum, f) => sum + f.length, 0);
  if (!files.length || files.length > 16 || size > 65534) throw new Error("Chain exceeds transfer limits");
  const bundle = new Uint8Array(size);
  let offset = 0;
  for (const file of files) { bundle.set(file, offset); offset += file.length; }
  const send=()=>transfer(link,bundle,1,false,8);
  return requireExecution(link,files).then(send);
}

export function clearSlot(link, slot) {
  return exchange(link, transaction()(10, slot-1), []);
}

export async function installedEffects(link, paged = true, op = 5) {
  const entries = [];
  const header = transaction();
  do {
    const bytes = await exchange(link, header(op, entries.length), []);
    if (bytes.length % 33 || bytes.length > 132) throw new Error("Invalid pedal catalog");
    const view = new DataView(bytes.buffer);
    for (let i = 0; i < bytes.length; i += 33) {
      const [name, category=""] = new TextDecoder().decode(bytes.subarray(i+13, i+33)).split("\0");
      entries.push({id: view.getUint32(i, true), version: view.getUint32(i+4, true),
        generation: view.getUint32(i+8, true), name: name.toUpperCase(), category, damaged: bytes[i+12]===1, incompatible: bytes[i+12]===2});
    }
    if (!paged || bytes.length < 132) return entries;
  } while (entries.length <= 144);
  throw new Error("Invalid pedal catalog size");
}

export async function bluetoothDiagnostic(link, scope="full") {
  try {
    return await readDiagnostic(link,scope);
  } catch (error) {
    if (!error.historyExpired) throw error;
    // A burst of changes retired an unread row. Repeat once with a fresh
    // token and snapshot, including the saved rise and current graph.
    return readDiagnostic(link,scope);
  }
}

async function readDiagnostic(link,scope) {
  const header = transaction();
  const fields = ["mode", "error", "stage", "rfGroup", "operation", "address", "vmBase", "trimMask", "expected", "observed",
                  "vcoSteps", "vcoFound", "vcoBand", "comparator", "samples", "pllTarget",
                  "baseTarget", "endTarget", "endWritten", "pllFinal", "baseFinal", "endFinal",
                  "guardHead", "guardTail", "bands0", "bands1", "t34Final", ...Array.from({length:7}, (_, i) => "probe"+i)];
  const bytes=await exchange(link,header(58,1),[]);
  if (bytes.length !== 4 * fields.length) throw new Error("Invalid Bluetooth diagnostic length");
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const report=Object.fromEntries(fields.map((field, i) => [field, view.getUint32(4 * i, true)]));
  if (report.samples & 1024) {
    // Same page length as 0.7.5. The old fixed-divider search is retired.
    report.rf={status:report.bands0&255,neutral:!!(report.bands0&256),us:report.bands1,
      filter:report.vcoFound,lo:report.vcoBand,rx:report.comparator,
      filterUs:report.probe0,loUs:report.probe1,iqUs:report.probe2,rxUs:report.probe3,
      reads:report.probe4,dc:report.probe5,iq:report.probe6};
  }
  if (report.samples & 32) {
    const id=await exchange(link,header(58,25),[]);
    report.buildId=new TextDecoder().decode(id);
  }
  if ((report.samples & 65536) && (scope==="full" || scope==="dma")) {
    const page=await exchange(link,header(58,35),[]);
    if (page.length!==136) throw new Error("Incomplete Adaptive DMA diagnostic");
    report.adaptive=page;
    if (report.samples&131072) {
      report.history=[];
      let previous=0;
      for (let id=36;id<=43;++id) {
        let entry;
        try {
          entry=await exchange(link,header(58,id),[]);
        } catch (error) {
          if (error.pedalStatus!==5) throw error;
          throw Object.assign(new Error("DMA history changed during read. Retry Copy Diagnostics."),{historyExpired:true});
        }
        if (entry.length!==124) throw new Error("Incomplete DMA history");
        const serial=new DataView(entry.buffer,entry.byteOffset,entry.byteLength).getUint32(0,true);
        if (!serial && !previous) continue;
        if (previous && serial!==((previous+1)>>>0)) throw new Error("Inconsistent DMA history");
        report.history.push(entry);
        previous=serial;
      }
    }
  }
  if ((report.samples & 64) && scope!=="cpu") {
    const bytes=await exchange(link,header(58,26),[]);
    if (bytes.length!==32) throw new Error("Incomplete scale return diagnostic");
    const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
    const fields=["reason","boot","pc","stage","slot","expected","entry","leaving"];
    report.scale=Object.fromEntries(fields.map((key,i)=>[key,view.getUint32(i*4,true)]));
  }
  if ((report.samples & 128) && scope!=="cpu") {
    const bytes=await exchange(link,header(58,27),[]);
    const fields=["boot","reason","rx","tx","count","offset","room","window","completed","inSlice",
                  "c0User","c0Irq","c1User","c1Irq"];
    if (bytes.length!==4*fields.length) throw new Error("Incomplete audio DMA diagnostic");
    const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
    report.dma=Object.fromEntries(fields.map((key,i)=>[key,view.getUint32(i*4,true)]));
  }
  if ((report.samples & 512) && scope!=="cpu") {
    const bytes=await exchange(link,header(58,29),[]);
    if (bytes.length!==32) throw new Error("Incomplete Bluetooth security diagnostic");
    const fields="session op handle deferred auth admitted drained pairing failed encrypted newBond reused missing subscribed restored reason".split(" ");
    report.links=[0,16].map(offset=>Object.fromEntries(fields.map((key,i)=>[key,bytes[offset+i]])));
  }
  if ((report.samples & 256) && scope!=="cpu") {
    const bytes=await exchange(link,header(58,28),[]);
    const fields="wall audio timer ownMax vector state lateRx lateTx repeatRx repeatTx unpaired expired address active slice reclaimed service irq transition last frames phase interrupted".split(" ");
    if (bytes.length!==4*fields.length) throw new Error("Incomplete IRQ timing and DMA fault counters");
    const v=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
    report.timing=Object.fromEntries(fields.map((key,i)=>[key,v.getUint32(i*4,true)]));
  }
  if ((report.samples & 4096) && scope!=="cpu") {
    const bytes=await exchange(link,header(58,31),[]);
    if (bytes.length!==102) throw new Error("Incomplete Bluetooth discovery diagnostic");
    const word=i=>bytes[i] | bytes[i+1]<<8;
    const [session,next,mtu,origin,llRx,llTx,txOctets,rxOctets]=bytes;
    const [rejected,lost,handed,acked,stage,reason]=bytes.subarray(16);
    const requests=[];
    for (let k=0;k<8;k++) {
      const i=22+10*((next+k)&7);
      const [op,size,reply,length,error,flags]=bytes.subarray(i+4);
      if (size) requests.push({first:word(i),last:word(i+2),op,size,reply,length,error,flags});
    }
    report.discovery={session,mtu,origin,llRx,llTx,txOctets,rxOctets,interval:word(8),cid:word(10),
      have:word(12),need:word(14),rejected,lost,handed,acked,stage,reason,requests};
  }
  if ((report.samples & 8192) && scope!=="cpu") {
    const bytes=await exchange(link,header(58,32),[]);
    if (bytes.length!==28) throw new Error("Incomplete Bluetooth procedure diagnostic");
    const fields="session origin reason rx tx local remote queued handed acked eventTx att".split(" ");
    report.procedures=[0,14].map(i=>({
      elapsed10:bytes[i] | bytes[i+1]<<8,
      ...Object.fromEntries(fields.map((key,j)=>[key,bytes[i+2+j]]))
    }));
  }
  if ((report.samples & 16384) && scope!=="cpu") {
    const bytes=await exchange(link,header(58,33),[]);
    if (bytes.length!==28) throw new Error("Incomplete Bluetooth controller diagnostic");
    const counts="events rxSeen evtOnly irq45 calls busy blocked toggles repeats errors".split(" ");
    const fields="first last len0 len1 rxHeader rxStatus stopped session".split(" ");
    report.controller={
      ...Object.fromEntries(counts.map((key,i)=>[key,bytes[i*2] | bytes[i*2+1]<<8])),
      ...Object.fromEntries(fields.map((key,i)=>[key,bytes[20+i]]))
    };
  }
  if ((report.samples & 32768) && scope!=="cpu") {
    const bytes=await exchange(link,header(58,34),[]);
    if (bytes.length!==8) throw new Error("Incomplete Bluetooth receive timing diagnostic");
    const word=i=>bytes[i] | bytes[i+1]<<8;
    report.rxWindow={interval:word(0),timeout:word(2),us:word(4),sca:bytes[6],session:bytes[7]};
  }
  if ((report.samples & 2048) && scope!=="cpu") {
    const bytes=await exchange(link,header(58,30),[]);
    const fields="from to stage status requested largest recovery retryStatus frames amp master target gain tuner rx tx pairs sampled input output resume".split(" ");
    if (bytes.length!==4*fields.length) throw new Error("Incomplete preset recall diagnostics");
    const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
    const signed=["from","to","target","gain","resume"];
    report.recall=Object.fromEntries(fields.map((key,i)=>[key,
      signed.includes(key) ? view.getInt32(i*4,true) : view.getUint32(i*4,true)]));
  }
  if (report.samples & 4) {
    const run=await exchange(link,header(58,2),[]);
    const names=["zeroEnd","advStarts","advEvents","eventIrq","rxIrq","connEvents","guardSamples",
      "liveHead","liveMiddle","liveTail","radioFault","calibration","calProbes","coarseBank","calRows",
      "divider","calBank","lutWords","calUs","lutSource"];
    if (run.length!==names.length*4+48) throw new Error("Invalid Bluetooth runtime diagnostic length");
    const values=new DataView(run.buffer,run.byteOffset,run.byteLength);
    names.forEach((name,i)=>{report[name]=values.getUint32(i*4,true);});
    if (report.calRows>47) throw new Error("Invalid VCO row count");
    report.thresholds=Array.from(run.subarray(names.length*4,names.length*4+report.calRows));
  }
  if (report.samples & 8) {
    const trace="bank divider comparator reject irq state connected ready connIrq maxTicks pending groupPending stop goodGuards substep";
    const cpu="online retirement barred request complete rejected faults faultCpu dbg emu pc sp phase frames original fatal fatalPc fatalSp fatalDbg fatalEmu p33 soc watchdog";
    const pages=[
      ["trace",trace],["cpu",cpu],
      ["crash","valid reason owned stage group op address samples starts adv eventIrq rxIrq events guards head middle tail fault lut rows probes zeroEnd expected observed pll base end written pllTarget baseTarget endTarget t34 vmBase vmMask"],
      ["priorTrace",trace],["priorCpu",cpu],
      ["rollback","valid ownership bootHead bootMiddle bootTail afterOwnership afterHead afterMiddle afterTail"]
    ];
    for (const [i,[name,layout]] of pages.entries()) {
      const fields=layout.split(" ");
      const data=await exchange(link,header(58,i+3),[]);
      if (data.length!==fields.length*4) throw new Error("Incomplete "+name+" diagnostic page");
      const view=new DataView(data.buffer,data.byteOffset,data.byteLength);
      report[name]=Object.fromEntries(fields.map((field,k)=>[field,view.getUint32(k*4,true)]));
    }
  }
  if ((report.samples & 16) && scope==="full") {
    async function words(page,count) {
      const bytes=await exchange(link,header(58,page),[]);
      if (bytes.length!==4*count) throw new Error("Incomplete exception context page "+page);
      const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
      return Array.from({length:count},(_,i)=>view.getUint32(4*i,true));
    }
    const [overflow0,overflow1,...slots]=await words(9,8);
    report.bspCrash=await words(24,33);
    report.exceptions=[];
    report.overflow=[overflow0,overflow1];
    for (const [slot,order] of slots.entries()) {
      if (!order) continue;
      const page=10+2*slot;
      const raw=[...await words(page,32),...await words(page+1,13)];
      if (raw[0]!==order || raw[1]>3) throw new Error("Inconsistent frozen exception context");
      let peer;
      if (slot%3===0) {
        const sample=await words(22+Math.floor(slot/3),29);
        if (sample[0]===order) peer=sample.slice(1);
      }
      report.exceptions.push({peer,core:Math.floor(slot/3), order, stage:raw[1], boot:raw[2], ticks:raw[3],
        vector:raw[4],dbg:raw[5],emu:raw[6],frame:raw.slice(7,33),etm:raw.slice(33,37),bus:raw.slice(37)});
    }
    report.exceptions.sort((a,b)=>a.order-b.order);
  }
  return report;
}

export async function splitStats(link) {
  const b=await exchange(link,transaction()(13,0),[]);
  if (b.length!==36) throw new Error("Invalid CAB stats");
  const v=new DataView(b.buffer,b.byteOffset,b.byteLength);
  return Array.from({length:9},(_,i)=>v.getUint32(i*4,true));
}

export async function dmaMinimumStats(link) {
  const b=await storageRequest(link,13,1);
  if (b.length!==6) throw Error("Invalid LLFX DMA diagnostics");
  return {frames:b[0],minimum:b[1],moduleId:new DataView(b.buffer,b.byteOffset,b.byteLength).getUint32(2,true)};
}

function entryKey(entry) {
  const bytes = new Uint8Array(8);
  const view = new DataView(bytes.buffer);
  view.setUint32(0, entry.id, true);
  view.setUint32(4, entry.generation, true);
  return bytes;
}

export async function removeImpulse(link, entry) {
  await exchange(link, transaction()(14, 0), entryKey(entry));
}

export async function removeEffect(link, entry) {
  await exchange(link, transaction()(6, 0), entryKey(entry));
}

export async function activateEffect(link, entry, slot = 1, parallel = false) {
  if (parallel && slot>2) await requireSplitMerge(link);
  await exchange(link, transaction()(7, 0), [...entryKey(entry), slot-1, Number(parallel)]);
}

// LLP1 transport helpers and backup IDs retain their one-based API.
export async function presetBank(link) {
  const bytes = await exchange(link, transaction()(32, 0), []);
  const capacity = bytes[4], groups = Math.ceil(capacity / 8);
  if (capacity !== 40 || bytes.length !== 7+groups) throw new Error("Invalid LLP directory");
  const occupied = [];
  for (let i = 0; i < capacity; ++i)
    if (bytes[5+(i >> 3)] & (1 << (i % 8))) occupied.push(i+1);
  const active = bytes[5+groups];
  return {generation: new DataView(bytes.buffer).getUint32(0, true), capacity, occupied,
    active: active === 255 ? null : active+1, scene: bytes[6+groups]};
}

function presetBase(slot, generation) {
  if (!Number.isInteger(slot) || slot < 1 || slot > 40 ||
      !Number.isInteger(generation) || generation < 0 || generation > 0xffffffff)
    throw new Error("Invalid LLP slot or generation");
  const bytes = new Uint8Array(4);
  new DataView(bytes.buffer).setUint32(0, generation, true);
  return bytes;
}

export async function readPreset(link, slot, generation, op=33, extendedColors=false) {
  const base = presetBase(slot, generation);
  let file;
  for (let offset = 0; !file || offset < file.length; offset += 128) {
    const bytes = await exchange(link, transaction()(op, slot-1), [...base, offset & 255, offset >> 8, ...(extendedColors ? [1] : [])]);
    if (!file) {
      const size=bytes.length>=8 && new DataView(bytes.buffer,bytes.byteOffset).getUint32(4,true);
      if (![448,456,584,712,748,1260].includes(size)) throw new Error("Invalid LLP size");
      file=new Uint8Array(size);
    }
    if (bytes.length !== Math.min(128, file.length-offset)) throw new Error("Incomplete LLP file");
    file.set(bytes, offset);
  }
  return file;
}

async function requireRoute(link,file) {
  if (file[432]&12) {
    if (!(file[433]&1) || ![748,1260].includes(file.length)) throw Error("Invalid Split/Merge preset.");
    validateRoute(file[434]>>3,file[438]>>3,file[439]>>3,50);
    checkMix(file[432]>>2&3,[(file[433]>>1)|(file[432]&32)<<2,...file.subarray(-7,-4)],file[432]>>4&1);
    return require15(link);
  }
  if (!(file[433]>1)) return;
  if (!(file[433]&1)) throw Error("Invalid Split/Merge mode.");
  validateRoute(file[434]>>3,file[438]>>3,file[439]>>3,(file[433]>>1)-1);
  await requireSplitMerge(link);
}

async function requireSplitMerge(link) {
  if (link.demo) return;
  const {readFirmwareInfo}=await import("./firmware-info.js?v=editor-081");
  if (!supported({firmwareInfo:await readFirmwareInfo(link)}))
    throw Error("Split/Merge presets require firmware with parallel routing.");
}

// Revision 1 of capability page 3. Older pedals can reject the optional page.
export async function editorExtensions(link) {
  try {
    const page=await storageRequest(link,9,3,[],1);
    return page.length===2 && page[0]===1 ? page[1] : 0;
  } catch (error) {
    if (![1,2,3,5,19].includes(error.pedalStatus)) throw error;
    return 0;
  }
}

export const presetColorExtension=64;
export const presetColorsSupported=async link=>!!(await editorExtensions(link)&presetColorExtension);
export const smartGateSupported=async link=>!!(await editorExtensions(link)&2);

export async function withMaintenanceMute(link,supported,action) {
  if (!supported) return action(()=>{});
  const header=transaction();
  const request=end=>exchange(link,header(69,end),[],1);
  let completed=false;
  try {
    await request(0);
    const started=Date.now();
    let touched=started;
    const checkpoint=()=>{
      const now=Date.now();
      // Stop after a suspended tab or an unresponsive request. The pedal
      // may already have expired this lease and returned to audible output.
      if (now-touched>=3500 || now-started>=599000) throw Error("Maintenance mute timed out. Retry the operation.");
      touched=now;
    };
    const result=await action(checkpoint);
    completed=true;
    return result;
  } finally {
    // Also end after a lost BEGIN acknowledgement. On disconnect the
    // pedal releases the lease independently of this message.
    try { await request(1); }
    catch(error) { if (completed) throw error; }
  }
}

async function nativePreset(link,file) {
  if (!link.demo && (file[437]>25 || (file[438]&7)>4 || (file[439]&7)>4) &&
      !await smartGateSupported(link))
    throw Error("Extended Smart Gate settings require newer firmware. Use Export for older gate.");
  const {readFirmwareInfo}=await import("./firmware-info.js?v=editor-081");
  const wide=link.demo || (await readFirmwareInfo(link))?.abi==="1.6";
  if (!wide && file.length===1260) throw Error("LLP6 requires COMPUTE 0.9.0.");
  const extended=!!(file[440]&presetColorFlag);
  if (wide || extended) {
    const {upgradeLLP,olderPalettePreset}=await import("./lib6.js");
    const validated=upgradeLLP(file);
    if (wide) file=validated;
    if (extended && !link.demo && !await presetColorsSupported(link)) file=olderPalettePreset(file);
  }
  return file;
}
export async function writePreset(link, slot, generation, file) {
  await requireRoute(link,file);
  file=await nativePreset(link,file);
  const base = presetBase(slot, generation);
  if ([712,748,1260].includes(file.length)) {
    await requireSnapshot32(link);
    await transfer(link,file,1,false,52,[],[slot-1,...base]);
    return;
  }
  if (![448,456,584].includes(file.length)) throw new Error("Invalid LLP file size");
  await exchange(link, transaction()(34, slot-1), [...base, ...file]);
}

export async function requireSnapshot32(link) {
  if (!(await effectCapabilities(link)).snapshot32) throw Error("Firmware requires 32-byte LLFX snapshot support.");
}

export async function validatePreset(link,file) {
  await requireRoute(link,file);
  file=await nativePreset(link,file);
  if ([712,748,1260].includes(file.length)) {
    await requireSnapshot32(link);
    return transfer(link,file,1,false,53);
  }
  return storageRequest(link,46,0,file);
}

export const edit = Object.freeze({param:1, enable:2, namModel:28, latencyOverride:29, move:17, midiConfig:27, replace:26, remove:4, add:5, route:6,
  scene:7, name:8, load:9, save:10, create:11, latency:12, gate:13, bpm:14, midiBpm:15, sceneColor:16, presetColor:18, saveAs:19, empty:20, overclock:21, copyCustom:22, longTapMute:23, temp:24, sceneCc:25, globalCc:30, map:31, learn:32, panel:33, usbRoutes:34, gateLearn:35});

export function le32(n) {
  const b = new Uint8Array(4);
  new DataView(b.buffer).setUint32(0,n,true);
  return b;
}
export const presetNumber=slot=>slot>=0 && slot<40 ? String(slot).padStart(2,"0") : "--";
const stringAt = b => new TextDecoder().decode(b).split("\0")[0];

export function subscribeEditorEvents(link,token) {
  return exchange(link,transaction()(59,0),[1,...le32(token)],1);
}

export async function editorEventStats(link) {
  const data=await exchange(link,transaction()(59,1),[],1);
  if (data.length!==12) throw Error("Invalid editor event counters");
  const view=new DataView(data.buffer,data.byteOffset,data.byteLength);
  return [0,4,8].map(i=>view.getUint32(i,true));
}

export function midiPage(version) {
  // Firmware suffixes identify builds of the same MIDI protocol revision.
  const parts=firmwareVersion(version);
  if (!parts) return 0;
  const [major,minor,patch]=parts;
  if (major>0 || minor>=9) return 13;
  if (minor>7) return 11;
  if (minor<7) return 0;
  if (patch>=4) return 11; // Recall Scene and extended Live FSW
  if (patch===3) return 10; // Panel defaults
  return 9; // MIDI settings and Learn since 0.7.0
}
export async function midiState(link,rev,page=9) {
  const b=await exchange(link,transaction()(35,page),le32(rev));
  if (b.length!==(page===13 ? 88 : page===11 ? 86 : page===10 ? 85 : 83) || b[83]>1 || b[84]>(page>=11 ? 3 : 1) || b[85]>1) throw Error("Incomplete MIDI settings");
  const v=new DataView(b.buffer,b.byteOffset,b.byteLength);
  const maps=Array.from({length:8},(_,row)=>{
    const i=11+9*row;
    return b[i] ? {slot:b[i+1],field:b[i]&128 ? 256 : b[i+2],cc:b[i+3],custom:b[i+4],lo:v.getUint16(i+5,true),hi:v.getUint16(i+7,true)} : null;
  });
  return {global:[...b.slice(0,8),...b.slice(86)],learn:b[8],slot:b[9],field:b[10],maps,defaultLive:b[83],liveFsw:b[84],recallScene:b[85]};
}

// Sound Editor always requests the current route and panel state. Backup
// helpers share the decoder but still need older pages before an upgrade.
export function liveState(link,previous,extended=link.demo,version,extendedColors=link.demo) {
  const [major,minor,patch]=firmwareVersion(version)??[];
  const usb=link.demo || major>0 || minor>9 || (minor===9 && patch>=7);
  return editorState(link,true,true,true,true,previous,true,true,extendedColors ? 15 : usb ? 14 : extended ? 12 : true);
}

export async function editorState(link,colors=false,overclock=false,longTap=false,presetMidi=false,previous=null,globalMidi=false,conditional=false,splitMerge=false) {
  const known=(link.exchange || conditional) && previous ? [...le32(previous.rev),previous.dma] : [];
  const b = await exchange(link,transaction()(35,splitMerge>=12 ? splitMerge : splitMerge ? 8 : globalMidi ? 5 : presetMidi ? 4 : longTap ? 3 : overclock ? 2 : colors ? 1 : 0),known);
  if (known.length && !b.length) return previous;
  if (b.length !== 117 && b.length !== 120 && b.length !== 128 && b.length !== 129 && b.length !== 130 && b.length !== 131 && b.length !== 132) throw new Error("Invalid live state");
  let route={};
  if (splitMerge) {
    if (b.length!==132 || !(b[18]&128)) throw Error("Update COMPUTE for Split/Merge.");
    if (splitMerge>=12 && (b[18]&16)) route.dmaCache=true;
    Object.assign(route,{pre:b[19]>>3,mid:b[23]>>3,end:b[24]>>3,balance:b[52]});
    if (splitMerge>=14) {
      route.gateListening=!!(b[18]&32);
      route.usbSend=(b[17]>>2)&3;
      route.usbReturn=b[17]>>4;
      if (route.usbSend>2 || route.usbReturn>2) throw Error("Invalid USB routes");
      b[17]&=3;
    }
    if (splitMerge>=12) {
      if (!(b[18]&64)) throw Error("Missing Split/Merge controls.");
      Object.assign(route,{mode:(b[18]>>1)&3,manual:(b[18]>>3)&1,mix:[b[13],b[14],b[15],b[52]],balance:50});
      checkMix(route.mode,route.mix,route.manual);
      b.set(le32(b[12]*3840),12);
    }
    validateRoute(route.pre,route.mid,route.end,route.balance);
    b[18]&=1; b[19]&=7; b[23]&=7; b[24]&=7; b[52]=0;
  }
  const v = new DataView(b.buffer,b.byteOffset,b.byteLength);
  return {...route,rev:v.getUint32(0,true), bank:v.getUint32(4,true), library:v.getUint32(8,true),
    free:v.getUint32(12,true), active:b[16], scene:b[17], parallel:b[18], latency:b[19],
    bpm:b[117], midiClock:globalMidi ? (b[118]>>1)&3 : undefined, midiThru:globalMidi ? (b[118]>>3)&1 : undefined,
    latencyOverride:globalMidi && (b[118]&128) ? (b[118]>>4)&7 : undefined,
    midiBpm:globalMidi ? b[118]&1 : b[118], effectiveBpm:b[119], limit:b[20], gate:[...b.slice(21,25)], dma:b[25], masks:[0,1,2,3].map(i=>v.getUint16(26+2*i,true)),
    sceneCc:b.length===132 ? b[131]&127 : undefined, dirty:b.length===132 && !!(b[131]&128),
    longTapMute:b[130], overclock:b[129], color:b.length>=129 ? b[128] : undefined,
    sceneColors:b.length>=128 ? Array.from({length:4},(_,i)=>v.getUint16(120+2*i,true)) : undefined,
    missing:v.getUint16(34,true), name:stringAt(b.slice(36,53)),
    ids:Array.from({length:16},(_,i)=>v.getUint32(53+4*i,true))};
}

export async function instanceLimits(link,rev) {
  const b=await exchange(link,transaction()(35,6),le32(rev));
  if (b.length!==16) throw Error("Invalid instance limits");
  return b;
}

// Resolve at display time. A cached definition holds both labels.
export function syncChoice(label, synced) {
  const match=/^([0-9.]+)(?: (?=1\/)|ms (?=GRID\/))(.+)$/.exec(label);
  if (!match) return label;
  return synced ? match[2] : (match[1].startsWith(".") ? "0" : "")+match[1]+" ms";
}

export async function editorNamModels(link,revision) {
  const models=[];
  for (;;) {
    const page=await exchange(link,transaction()(66,models.length),le32(revision));
    if (page.length%17 || page.length>7*17 || models.length+page.length/17>80)
      throw Error("Invalid NAM model page");
    const v=new DataView(page.buffer,page.byteOffset,page.byteLength);
    for (let at=0;at<page.length;at+=17) {
      const id=v.getUint32(at,true), index=page[at+4], name=stringAt(page.subarray(at+5,at+17));
      if (!id || index>=7 || !name) throw Error("Invalid installed NAM model");
      models.push({id,index,name});
    }
    if (page.length<7*17) return models;
  }
}

// Read shared binary tables once on a cache miss. Values still use ED_SLOT 3.
export async function editorDefinition(link,slot,rev) {
  let bytes,ir,longIR;
  for(let off=0;!bytes || off<bytes.length;off+=128) {
    const b=await exchange(link,transaction()(36,slot),[...le32(rev),off&255,6,off>>8]);
    if(!off && b.length>=24 && !b[0] && !b[1]) return editorSlot(link,slot,rev,true,true,true,b.slice(2));
    const len=b[0]+256*b[1];
    if(len<68 || b.length!==4+Math.min(128,len-off) || (bytes && len!==bytes.length))
      throw Error("Invalid definition page");
    if(!bytes) {bytes=new Uint8Array(len);ir=b[2]-1;longIR=b[3]-1;}
    bytes.set(b.subarray(4),off);
  }
  const {describeModule}=await import("./llfx-description.js?v=tempo-1");
  const {name,category,features,layout,params}=describeModule(bytes,{ir,longIR});
  return {name:name.toUpperCase(),category,features,layout,ir,longIR,
    params:params.map(({name,min,max,step,initial,order,promoted,unit,choices,editorOnly},i)=>({
      name,min,max,step,initial,order:order===255?undefined:order,promoted,editorOnly,
      choices:choices.length?choices:undefined,nativeSync:unit===6,ms:unit===1,physical:[9,10].includes(unit),
      percent:unit===11,pitch:unit===5,level:unit===2 || unit===3,semitones:layout?.fields[i].widget===3
    }))};
}

export async function editorSlot(link,slot,rev,sequence=false,metadata=false,definition=false,firstPage=null) {
  const params = [];
  let name, category, count, features;
  for (let first=0; first===0 || first<count; first+=4) {
    const b=(!first && firstPage) || await exchange(link,transaction()(36,slot),[...le32(rev),first,...(metadata ? [definition ? 4 : 2] : sequence ? [1] : [])]);
    if (b.length<21 || (first && b[20]!==count)) throw new Error("Invalid LLFX control page");
    count=b[20];
    const stride=metadata ? 24 : 22;
    const base=metadata ? 22 : 21;
    if (metadata) features=b[21];
    if (b.length!==base+stride*Math.min(4,count-first)) throw new Error("Invalid LLFX controls");
    const labels=new TextDecoder().decode(b.slice(0,20)).split("\0");
    [name,category=""]=labels;
    const v=new DataView(b.buffer);
    for (let i=base; i<b.length; i+=stride) {
      const choices=[];
      for (let start=0; start<b[i+21]; start+=8) {
        const page=await exchange(link,transaction()(39,slot),[...le32(rev),params.length,start,...(definition ? [4] : [])]);
        if (page.length!==12*Math.min(8,b[i+21]-start)) throw new Error("Invalid LLFX choices");
        for (let j=0;j<page.length;j+=12) choices.push(stringAt(page.slice(j,j+12)));
      }
      params.push({name:stringAt(b.slice(i,i+12)),
      ...(metadata && b[i+22]!==255 ? {order:b[i+22],promoted:b[i+23]} : {}),
      min:v.getUint16(i+12,true),max:v.getUint16(i+14,true),step:v.getUint16(i+16,true),
      ...((b[i+20]&31)===6 ? {nativeSync:true} : {}),
      value:v.getUint16(i+18,true),ms:(b[i+20]&31)===1,...(b[i+20]&32 ? {hidden:true} : {}),...(b[i+20]&64 ? {readOnly:true} : {}),...(b[i+20]&128 ? {semitones:true} : {}),...([9,10].includes(b[i+20]&31) ? {physical:true} : {}),...((b[i+20]&31)===11 ? {percent:true} : {}),...((b[i+20]&31)===5 ? {pitch:true} : {}),...((b[i+20]&31)===2 || (b[i+20]&31)===3 ? {level:true} : {}),...(choices.length ? {choices} : {})});
    }
  }
  let layout, ir, longIR;
  if (features&24) {
    let bytes;
    for (let page=0;;++page) {
      const b=await exchange(link,transaction()(36,slot),[...le32(rev),page,5]);
      const len=b[2]+256*b[3];
      if (b.length!==4+Math.min(96,len-page*96) || len>8192 || (bytes && len!==bytes.length))
        throw Error("Invalid LLFX UI page");
      ir=b[0]-1; longIR=b[1]-1;
      if (!bytes) bytes=new Uint8Array(len);
      bytes.set(b.subarray(4),page*96);
      if ((page+1)*96>=len) break;
    }
    if (bytes.length) layout=decodeModuleUI(bytes,count);
  }
  return {name:name.toUpperCase(),category,params,features,layout,ir,longIR};
}

export async function editorValues(link,slot,rev,previous,context=[]) {
  const values=[];
  let crc,signature,count;
  for (let first=0; !first || first<count; first+=24) {
    const known=!first && previous ? le32(previous.signature) : [];
    const b=await exchange(link,transaction()(36,slot),[...le32(rev),first,3,...context,...known]);
    if (known.length && !b.length) return previous;
    if (b.length<9) throw Error("Incomplete module values");
    const view=new DataView(b.buffer,b.byteOffset,b.byteLength);
    if (first && (crc!==view.getUint32(0,true) || signature!==view.getUint32(4,true) || count!==b[8])) {
      const error=Error("Module values changed while reading");
      error.pedalStatus=5;
      throw error;
    }
    crc=view.getUint32(0,true);
    signature=view.getUint32(4,true);
    count=b[8];
    if (b.length!==9+5*Math.min(24,count-first)) throw Error("Invalid module value page");
    for (let i=9;i<b.length;i+=5)
      values.push({value:view.getUint16(i,true),max:view.getUint16(i+2,true),hidden:!!(b[i+4]&1),readOnly:!!(b[i+4]&2)});
  }
  return {crc,signature,values};
}

export async function quickEdit(link,rev,op,data) {
  const bytes=await editorEdit(link,rev,op|0x8000,data);
  if (bytes.length!==(op===edit.param ? 9 : 7)) throw Error("Incomplete edit confirmation");
  const v=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  return {rev:v.getUint32(0,true),mask:v.getUint16(4,true),scene:bytes[6]&3,
    dirty:!!(bytes[6]&128),value:bytes.length===9 ? v.getUint16(7,true) : undefined};
}

export async function editorNames(link,rev) {
  const slots=Array(40).fill(null);
  for (let first=0;first<40;) {
    const b=await exchange(link,transaction()(37,256+first),le32(rev));
    if (!b.length || (b.length-1)%18 || b[0]<=first || b[0]>40) throw Error("Invalid preset directory");
    for (let i=1;i<b.length;i+=18) slots[b[i]]=stringAt(b.slice(i+1,i+18));
    first=b[0];
  }
  return slots;
}
export async function editorColors(link,rev,extended=link.demo) {
  const count=extended ? 16 : 8;
  const bytes=await exchange(link,transaction()(37,extended ? 41 : 40),le32(rev));
  if (bytes.length!==2*count+40 || bytes.subarray(2*count).some(i=>i>=count))
    throw new Error("Invalid preset colors");
  const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  const cssColor=rgb=>`rgb(${Math.round((rgb>>11)*255/31)},${Math.round(((rgb>>5)&63)*255/63)},${Math.round((rgb&31)*255/31)})`;
  const palette=Array.from({length:count},(_,i)=>cssColor(view.getUint16(i*2,true)));
  const accents=extended ? [...palette.slice(0,7),cssColor(0xfe00)] : palette;
  return {palette,accents,slots:bytes.slice(2*count)};
}
export function editorEdit(link,rev,op,values) {
  return exchange(link,transaction()(38,op),[...le32(rev),...values]);
}

// Copilot never retries a performance gesture. The next read reconciles a
// lost acknowledgement without replaying it over a later physical switch.
function performanceState(bytes) {
  const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  if (bytes[0]===1 && bytes.length===1) return {mode:"unavailable"};
  if (bytes[0]===2 && bytes.length===5) return {mode:"tuner",
    note:bytes[1]===255 ? null : bytes[1], cents:view.getInt8(2), a4:view.getUint16(3,true)};
  if (bytes[0]!==0 || bytes.length!==40 || (bytes[5]>=40 && bytes[5]!==255 && bytes[5]!==254) || bytes[6]>3)
    throw new Error("Invalid Copilot state");
  const slots=[];
  for (let i=0;i<40;i++) if (bytes[34+(i>>3)] & (1<<(i%8))) slots.push(i);
  return {mode:"play",epoch:view.getUint32(1,true),slot:bytes[5],scene:bytes[6],
    color:view.getUint16(7,true),colors:[9,11,13,15].map(i=>view.getUint16(i,true)),
    name:stringAt(bytes.slice(17,34)),slots,dirty:!!bytes[39]};
}
export async function copilotState(link,previous=null) {
  const known=link.exchange && previous?.signature!==undefined ? le32(previous.signature) : [];
  const bytes=await exchange(link,transaction()(40,1),known,1);
  if (known.length && !bytes.length) return previous;
  const state=performanceState(bytes);
  if (link.exchange) state.signature=bytes.reduce((h,b)=>Math.imul(h^b,16777619)>>>0,2166136261);
  return state;
}
export const performanceAction=Object.freeze({scene:0, load:1, tunerOn:2, tunerOff:3});
export async function copilotAction(link,action,epoch,slot) {
  const args=action<=performanceAction.load ? [...le32(epoch),slot] : [];
  return performanceState(await exchange(link,transaction()(42,action+256),args,1));
}

export function importBankRows(link,bytes,metadata) {
  return transfer(link,bytes,1,false,68,[],metadata);
}
export function storageRequest(link,op,index=0,data=[],attempts=3) {
  return exchange(link,transaction()(op,index),data,attempts);
}
export async function workingPreset(link,meta,extendedColors=false) {
  const key=[...meta.subarray(2),...(extendedColors ? [1] : [])];
  let file=new Uint8Array(712);
  for (let offset=0;offset<file.length;offset+=128) {
    const data=await storageRequest(link,55,offset,key);
    if (!offset && data.length===128) {
      const n=new DataView(data.buffer,data.byteOffset).getUint32(4,true);
      if(![712,748,1260].includes(n)) throw Error("Invalid working preset size.");
      file=new Uint8Array(n);
    }
    if (data.length!==Math.min(128,file.length-offset)) throw Error("Incomplete working preset");
    file.set(data,offset);
  }
  return file;
}

export async function writeWorkingPreset(link,file,origin,dirty) {
  await requireRoute(link,file);
  file=await nativePreset(link,file);
  return transfer(link,file,1,false,56,[],[origin,dirty]);
}

export function validateResource(link,file,ir,snapshots) {
  const validate=()=>transfer(link,file,ir ? 2 : 1,false,48,snapshots);
  return ir ? validate() : requireExecution(link,[file]).then(validate);
}
export function restoreImpulse(link,file) {
  return transfer(link,file,1,false,11);
}

export function resourceReader(link,entry) {
  const header=transaction(), ir=entry.kind==="ir";
  const key=[entry.kind==="micro" ? 2 : Number(ir),...le32(entry.id+Number(ir)),...le32(entry.generation)];
  return offset=>exchange(link,header(44,offset),key);
}

export function microRequest(link,slot,rev,op,index=0,data=[]) {
  return exchange(link,transaction()(50,slot),[...le32(rev),op,index,...data]);
}
export async function microList(link,slot,rev) {
  const rows=[];
  do {
    const b=await microRequest(link,slot,rev,0,rows.length);
    if (!b.length || (b.length-1)%17 || b[0]>100 || (b.length===1 && rows.length!==b[0]))
      throw Error("Invalid Micro Preset list");
    for(let i=1;i<b.length;i+=17) rows.push([stringAt(b.slice(i+1,i+17)),b[i]]);
    if(rows.length===b[0]) return rows;
  } while(rows.length<100);
  throw Error("Invalid Micro Preset count");
}

export async function transferMicroBank(link,file,validate=false) {
  if (new DataView(file.buffer,file.byteOffset,file.byteLength).getUint32(0,true)===0x3255504d)
    await requireSnapshot32(link);
  return transfer(link,file,3,false,validate ? 48 : 51);
}
