// SPDX-License-Identifier: GPL-3.0-only
import {crc16, enc, sha256hex, productOf, logicalImage, ufwEntries} from "./pxpkg.js?v=recovery-01";
import {dumpNor} from "./llfx.js?v=nor-dump-01";

const size = 1 << 20;
const magic = new TextEncoder().encode("CNOR0001");
const text = new TextDecoder();
const profiles = new Map([
  ["BlackBox_021", "1dc7bc50db2b8ac3468509a8c43eb871fead262ebe7727e28e4df882fad5bb87"]
]);

function check(condition, message) {
  if (!condition) throw new Error(message);
}

function layout(raw) {
  check(raw.length === size, "Expected a full 1 MiB dump.");
  const decode=(at,n)=>enc(new Uint8Array(raw.subarray(at,at+n)));
  const header=(at,name)=>{
    const bytes=decode(at,32);
    check(crc16(bytes.subarray(2))===u16(bytes,0) &&
      (!name || text.decode(bytes.subarray(16,17+name.length))===name+"\0"),"Invalid boot descriptor.");
    return [u32(bytes,4),u32(bytes,8),u16(bytes,2)];
  };
  header(0);
  const [start,n,bootCrc]=header(32,"uboot.boot");
  const [cfg,length,cfgCrc]=header(64,"isd_config.ini");
  const [appAt]=header(96,"app_dir_head");
  const [mac,span]=header(128,"key_mac");
  check(appAt===0x4000 && start===160 && n>=96 && start+n<=cfg &&
    length>=34 && cfg+length<=appAt && mac===0xff000 && span===4096,"Unsupported boot layout.");
  const spl=decode(start,16), body=decode(start+16,n-16);
  check(u16(spl,0)===1 && u16(spl,2)===body.length && u32(spl,4)===0x1c02000 &&
    u32(spl,8)===16 && crc16(spl.subarray(0,14))===u16(spl,14) &&
    crc16(body)===u16(spl,12) && crc16(body,crc16(spl))===bootCrc,"SPL integrity check failed.");
  const key = raw.subarray(cfg,cfg+32);
  let sum = key.subarray(0,16).reduce((a,b)=>a+b,0) & 255;
  if (sum >= 224) sum = 170;
  else if (sum <= 16) sum = 85;
  let seed = 0;
  for (let i=0; i<16; i++) if ((key[16+i] ^ key[15-i]) < sum) seed |= 1 << i;
  check(seed===0x980f && crc16(key)===u16(raw,cfg+32) && crc16(raw.subarray(cfg,cfg+length))===cfgCrc,
    "Invalid chip configuration.");
  const app = new Uint8Array(raw.subarray(0x4000,0xa3000));
  for (let i=0; i<app.length; i+=32) enc(app.subarray(i,i+32),seed ^ (i>>2));
  const dir = new DataView(app.buffer);
  const end = dir.getUint32(8,true);
  if (end < 64 || end > app.length || crc16(app.subarray(32,end)) !== dir.getUint16(2,true))
    return {kind:"unknown", info:"Unknown or interrupted firmware. Use a known good backup for recovery."};
  const contents = text.decode(app.subarray(0,end));
  if (!contents.includes("OP-PRODUCT:")) return {kind:"stock", info:"Possible stock firmware. Verify with official FWSC."};
  const build = contents.match(/m\d+-[a-z0-9-]+-\d+\0/)?.[0].slice(0,-1);
  const slot = dir.getUint32(40,true);
  const legacy = /OP-PRODUCT:BlackBox_97[012]\0/.test(contents) && contents.includes("COMPUTE ") &&
    [0x3a740,0x3b740,0x9d740].includes(slot);
  if (legacy) {
    const descriptor=(at,name)=>dir.getUint16(at,true)===crc16(app.subarray(at+2,at+32)) &&
      text.decode(app.subarray(at+16,at+17+name.length))===name+"\0";
    const u32=at=>dir.getUint32(at,true);
    check(descriptor(0,"app_area_head") && u32(4)===0x02000120 &&
          descriptor(32,"app.bin") && u32(36)===0x120 &&
          crc16(app.subarray(0x120,0x120+slot))===dir.getUint16(34,true) &&
          descriptor(64,"cfg_tool.bin") && u32(68)===0x120+slot && u32(72)>0 &&
          u32(68)+u32(72)===end && crc16(app.subarray(u32(68),end))===dir.getUint16(66,true),
          "Invalid application or configuration tool.");
    for (const [at,name,start,length] of [[96,"VM",0xa3000,0x1b000],[128,"PRCT",0,0xa3000],
        [160,"BTIF",0xbe000,4096],[192,"USR",0xbf000,0x40000]]) {
      check(descriptor(at,name) && u32(at+4)===start && u32(at+8)===length,"Unsupported partition map.");
    }
    const limit = slot === 0x9d740 ? app.length : 0x3c000;
    check(end+64 <= limit, "Invalid configuration offset.");
    const n = dir.getUint32(end+8,true);
    check(n>64 && end+n<=limit && descriptor(end,"cfg") && u32(end+4)===32 &&
          descriptor(end+32,"eq_cfg_hw.bin") && u32(end+36)===64 && u32(end+40)===n-64 &&
          crc16(app.subarray(end+64,end+n))===dir.getUint16(end+34,true) &&
          dir.getUint16(end,true)===crc16(app.subarray(end+2,end+32)) &&
          dir.getUint16(end+2,true)===crc16(app.subarray(end+32,end+n)),
          "Damaged nested configuration.");
  }
  return {modern:legacy && slot!==0x9d740 && contents.includes("OP-PRODUCT:BlackBox_972\0"), kind:legacy ? "legacy" : "unknown", info:"Custom firmware · "+(build || "unknown build")+" · "+(legacy ? "legacy-1" : "unknown layout")+
    ". Factory sounds may be incomplete."};
}

export async function deviceArchive({bytes, jedec, sha256}) {
  check(bytes.length === size && (jedec & 255) === 20 && await sha256hex(bytes) === sha256,
    "NOR size or SHA-256 mismatch.");
  const data = new Uint8Array(size+44);
  data.set(magic);
  new DataView(data.buffer).setUint32(8,jedec,true);
  data.set(bytes,12);
  data.set(new Uint8Array(await crypto.subtle.digest("SHA-256",data.subarray(0,-32))),size+12);
  return data;
}

export async function inspectDevice(data, originalHash) {
  if (data.length === size) {
    check(originalHash && await sha256hex(data) === originalHash.trim().toLowerCase(),
      "Original capture SHA-256 required for a raw BIN.");
    return layout(data);
  }
  check(data.length === size+44 && magic.every((v,i)=>v===data[i]) && data[8]===20,
    "Select a .compute-device backup or full raw BIN.");
  const hash = new Uint8Array(await crypto.subtle.digest("SHA-256",data.subarray(0,-32)));
  check(hash.every((v,i)=>v===data[size+12+i]), "Damaged device backup.");
  return layout(data.subarray(12,-32));
}

export async function inspectFactory(bytes) {
  const tag = productOf(bytes);
  check(profiles.has(tag), "Unqualified firmware. A verified BlackBox V21 package is required.");
  check(await sha256hex(bytes) === profiles.get(tag), "Official FWSC checksum mismatch.");
  const entries = ufwEntries(logicalImage(bytes));
  check(entries?.some(e=>e.name==="flash.bin" && e.type===0 && e.crcOk), "Invalid factory image.");
  return tag;
}

export async function backupDevice(link, progress) {
  const capture = await dumpNor(link, progress);
  const bytes = await deviceArchive(capture);
  // Always allow saving a complete, verified capture, even for a damaged image.
  let info;
  try { info = layout(capture.bytes).info; }
  catch (error) { info = error.message+" For diagnosis only."; }
  return {bytes, info, hash:capture.sha256};
}

// Browser-only temporary services. Staging is separate from application install.
import {UPGRADE} from "./pxota.js?v=web-recovery-1";
import {effectCapabilities} from "./llfx.js?v=nor-dump-01";
const packages = {
  CAPTURE:["ota-Capture_901","44f5ea6c744d30dd4270aedd94ee915fd60cf0a046908f77bd14ff5f153e766b"],
  RESTORE:["ota-Restore_901","84d3e839aa8eb622e93c6da7378c301a05b9ee751b8daa3316e6063d45ae06b3"]
};
export const isCapture=id=>id?.text===packages.CAPTURE[0];
export const isRestore=id=>id?.text===packages.RESTORE[0];
const wait=ms=>new Promise(resolve=>setTimeout(resolve,ms));
const u32=(bytes,offset)=>new DataView(bytes.buffer,bytes.byteOffset).getUint32(offset,true);
const u16=(bytes,offset)=>new DataView(bytes.buffer,bytes.byteOffset).getUint16(offset,true);
const equal=(a,b)=>a.length===b.length && a.every((v,i)=>v===b[i]);

async function service(updater,session,selected,mode) {
  const [id,hash]=packages[mode];
  if (selected.id.text===id) return session.selectedLink(selected);
  check(selected.id.text==="BlackBox_972","Requires COMPUTE 972.");
  const response=await fetch("./recovery/"+mode+".ufw",{cache:"no-store"});
  const data=new Uint8Array(await response.arrayBuffer());
  check(response.ok && await sha256hex(data)===hash,"Missing or damaged recovery service.");
  const link=await session.selectedLink(selected);
  try {
    check(link.send(UPGRADE),"USB disconnected");
    await wait(updater.t.afterUpgrade);
    const stage=await updater.serve(link,data,0xe0000000,updater.t.step1Idle);
    check(stage.finished,"Service staging interrupted. Reconnect and check device status.");
  } finally { link.close(); }
  await wait(updater.t.afterStep1);
  const dev=await updater.waitFor(x=>x.text===id,updater.t.loaderWait);
  check(dev,"Service not found. Reconnect and repeat in Recovery.");
  return dev.link;
}

export async function captureDevice(updater,session,selected,progress,allowStage) {
  if (!isCapture(selected.id)) {
    check(selected.id.text==="BlackBox_972","Connect COMPUTE 972 via USB MIDI.");
    const link=await session.selectedLink(selected);
    try {
      const caps=await effectCapabilities(link);
      if (caps.norDump) return await backupDevice(link,progress);
      check(caps.moduleUI && caps.editor && caps.slots===16,"Cannot confirm M12. Check connection and firmware.");
    } finally { link.close(); }
    check(allowStage(),"Cancelled.");
  }
  const link=await service(updater,session,selected,"CAPTURE");
  let result;
  try { result=await backupDevice(link,progress); }
  finally { link.close(); }
  result.staged=true;
  return result;
}

function crc32(bytes) {
  let c=-1;
  for (const b of bytes) {
    c^=b;
    for (let j=0;j<8;j++) c=(c>>>1)^((c&1)?0xedb88320:0);
  }
  return ~c>>>0;
}

function verifyProfile(raw) {
  const rf=raw.subarray(0xbd000,0xbe000);
  check(u32(rf,0)===0x55aaaa55 && new Set(raw.subarray(0xbe000,0xbe00a)).size>1,"Missing RF or BTIF.");
  const entries=new Map();
  for(let p=4;p<=4092 && u32(rf,p)!==0xffffffff;) {
    const n=u32(rf,p)>>>20, value=rf.subarray(p+4,p+4+n);
    check(n && value.length===n && (crc16(value)&255)===rf[p],"Invalid RF record.");
    entries.set((u32(rf,p)>>>8)&4095,value);
    p+=4+n;
  }
  for(const [id,n] of [[106,2],[107,7],[108,20],[187,68]])
    check(entries.get(id)?.length===n,"Incomplete RF calibration.");
  check(crc16(entries.get(187).subarray(0,64))===u16(entries.get(187),64),"Bad RF calibration.");
  check([0xe7000,0xe8000].every(p=>u32(raw,p)!==0x55aaaa55),"Alternate RF map.");
  check(raw.subarray(0xe0000,0xe5000).every(v=>v===255),"OTA staging is occupied. No web restore.");
  for(let p=0xa3f00;p<0xff000;p+=4096)
    check(!(u16(raw,p+6)===0x5441 && u16(raw,p) && crc16(raw.subarray(p+2,p+80))===u16(raw,p)),"Pending update in dump.");
}

// Only a file read back from disk and matched to this session can gate migration.
export async function requireMigrationBackup(archive,current) {
  check(equal(archive,current),"Select the safety copy just downloaded.");
  check(archive.length===size+44 && (await inspectDevice(archive)).modern,"Missing verified M12 backup.");
  verifyProfile(archive.subarray(12,-32));
}

export async function restorePlan(archive,safety,originalHash) {
  check((await inspectDevice(archive,originalHash)).modern && safety.length===size+44 &&
    (await inspectDevice(safety)).modern,"Web restore requires a legacy COMPUTE 972 snapshot.");
  const id=u32(safety,8);
  check(archive.length===size || u32(archive,8)===id,"NOR identity mismatch.");
  const target=archive.length===size ? archive : archive.subarray(12,-32);
  const before=safety.subarray(12,-32);
  verifyProfile(target);
  verifyProfile(before);
  for(const [a,b] of [[0,0x4000],[0xbd000,0xbf000],[0xff000,size]])
    check(equal(target.subarray(a,b),before.subarray(a,b)),"Backup belongs to a different device.");
  const image=new Uint8Array(size+4096), view=new DataView(image.buffer);
  image.set(new TextEncoder().encode("CNORUSB1"));
  view.setUint32(8,id,true);
  image.set(new Uint8Array(await crypto.subtle.digest("SHA-256",target)),12);
  const changes=[];
  for(let i=0;i<256;i++) {
    const pos=i*4096, source=before.subarray(pos,pos+4096);
    const allowed=(i>=4 && i<0xa3)||(i>=0xbf && i<0xe0)||(i>=0xe5 && i<0xfd);
    const block=allowed ? target.subarray(pos,pos+4096) : source;
    if (allowed) image.set(block,pos+4096);
    if (!equal(source,block)) changes.push(pos);
    view.setUint32(64+4*i,crc32(block),true);
    view.setUint32(1088+4*i,crc32(source),true);
  }
  view.setUint32(44,crc32(image.subarray(64,1088)),true);
  view.setUint32(4092,crc32(image.subarray(0,4092)),true);
  return {image,changes};
}

export async function restoreDevice(updater,session,selected,plan,progress) {
  const link=await service(updater,session,selected,"RESTORE");
  try {
    const result=await updater.write({link},plan.image,(_,n)=>progress(n));
    const reasons=["","Device layout","Transfer interrupted","Invalid plan","NOR read","Different recovery in progress",
      "Protected data mismatch","Device changed since backup","Sector checksum or transport","Wrong application",
      "Checkpoint","Erase","Program","Readback","Final verification","OTA cleanup"];
    check(result.finished,"Recovery stopped. "+(reasons[result.refused]||"USB disconnected")+
      ". Reconnect. In Restore service select the same backup and safety copy.");
  } finally { link.close(); }
  await updater.comeBack("BlackBox_972",()=>{});
}

export async function factoryReady(fwsc,archive,files) {
  const name=await inspectFactory(fwsc);
  check((await inspectDevice(archive)).modern,"Select a current COMPUTE device backup.");
  const raw=archive.subarray(12,-32);
  verifyProfile(raw);
  const image=logicalImage(fwsc), entry=ufwEntries(image).find(e=>e.name==="flash.bin");
  check(entry.len===0x9f000 && equal(raw.subarray(0,0x4000),image.subarray(entry.off,entry.off+0x4000)),
        "Factory boot profile differs. Stop.");
  for (const [file,n,sha] of [
    ["blackbox_am4_ampCab.bin",245760,"7e77ce724e53b8880415b5f3c40e60b5760a49ea110012931beeab6b93e7ec0d"],
    ["blackbox_am4_preset.bin",7370,"a76c5a3b710b38ee0d3859977987ebb29d50dee3e10527ef73c09accc9194467"]]) {
    const matches=files.filter(f=>f.name===file);
    check(matches.length===1 && matches[0].size===n && await sha256hex(await matches[0].arrayBuffer())===sha,
      "Missing or incompatible M-EFCS file "+file);
  }
  return name+" · boot profile and AM4 bank verified. Preparation only. No factory firmware written.";
}
