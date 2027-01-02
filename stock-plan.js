// SPDX-License-Identifier: GPL-3.0-only
import {crc16,enc,logicalImage,productOf,sha256hex,ufwEntries} from "./pxpkg.js";
import {firmwareVersion} from "./firmware-version.js?v=1";
import {verifiedArchive} from "./recovery.js?v=editor-081";
import {crc32} from "./stock-assets.js?v=native-5";

import {checkVm,expandLibrary,readDirectory,LibraryError} from "./unified.js?v=editor-081";
import {readLibrary,convertLibrary,encodeLibrary,checkMigrationResources,upgradePanel,factoryLibrary} from "./lib6.js";
export const up6=["ota-COMPUTE-Up6_001","ota-COMPUTE-Up6_002"];
export const down6=["ota-COMPUTE-Down6_001","ota-COMPUTE-Down6_002"];
export const stock6=["ota-COMPUTE-Stock6_001","ota-COMPUTE-Stock6_002"];
export const unifiedID="ota-COMPUTE-Backup_003", factoryID="ota-COMPUTE-From20_003",
  rollbackID="ota-COMPUTE-V20_003";
export const writerID="ota-COMPUTE-Backup_004", familyID="ota-COMPUTE-Factory_004",
  stockWriterID="ota-COMPUTE-V20_004", readerID="ota-COMPUTE-USB_004";
export const nativeFactory="ota-COMPUTE-Factory_005", modernWriter="ota-COMPUTE-Backup_005",
  modernStock="ota-COMPUTE-V23_005";
export const lib6Factory="ota-COMPUTE-Factory_014";
export const lib5Factory="ota-COMPUTE-Factory_010", lib5Writer="ota-COMPUTE-Backup_006",
  lib5ModernWriter="ota-COMPUTE-Backup_007", lib5Stock="ota-COMPUTE-V20_006", lib5ModernStock="ota-COMPUTE-V23_006";
export const previousLegacy="ota-COMPUTE-Legacy_006", previousModern="ota-COMPUTE-Modern_006",
  previousFactory="ota-COMPUTE-Factory_006";
export const legacy7="ota-COMPUTE-Legacy_007", modern7="ota-COMPUTE-Modern_007";
export const layoutLegacy="ota-COMPUTE-Legacy_008", layoutModern="ota-COMPUTE-Modern_008",
  layoutFactory="ota-COMPUTE-Factory_009";
export const factory7="ota-COMPUTE-Factory_007";
// Retain the exact old identities, bytes and SHA pins for interrupted sessions.
// New operations use the current revision of the same protocol and layout.
const revisions=[
  ["Factory_014","Factory_015","7782c9025afbbe979c403369aff0fa79d6e0a837f2e1b95b354bf7fef678c822"],
  ["Factory_014","Factory_014","f68babd8c4f060202aa3a53817fb2c114eef871f99f1441dd2a295c3342e3272"],
  ["USB_004","USB_005","33998a1f01ee2b155f579b49361a9d479b02ff524c376ad91b7707a8ec91c50e"],
  ["Factory_010","Factory_011","83a0c52594f600c3a96399ffda02c1a9c39d1da3aef38543131505cec1c2c6b2"],
  ["Factory_005","Factory_013","c23aab871dc013f68c1f9dbdd7984d5838e72714558e1844af9e7ec783d02cba"],
  ["Factory_009","Factory_012","74b6bc00241a8b3a50f07af146b157b47b58fcf7ed2bded9f0d56f4eae8ee29a"],
  ["Legacy_008","Legacy_009","5008fa78ac64d756e7953073d6efcfba38d65620928c5b2ab875d2d0fa423b6f"],
  ["Modern_008","Modern_009","43921f8c6b77e00d8320dff6adb18654b24cacb3f18bcf63bd12313ba146c633"],
  ["Up6_001","Up6_003","4faf8846642ff35a54803333577324d72a738421b8defa533931e45d4713da50"],
  ["Up6_002","Up6_004","800ec899a2124059a9db30dcd044e42ef6578a857ced2e5907c0f0d9096652c3"],
  ["Down6_001","Down6_003","0a5a9cba732e9c3ffe4e6543d27e6184312c153b4d7fca30406f63b2d80d0e52"],
  ["Down6_002","Down6_004","28a77e4dfa8212c9c6d355691cdec478524141224375c5a3bc89bb08cdd5fd36"],
  ["Stock6_001","Stock6_003","edcc96dfb1fffd5f7cb1466b5c866f51158cb4e824d6cdadb896409d6b948db1"],
  ["Stock6_002","Stock6_004","f1b11aa2fa536d922097dc6b8f3284f2c837d504d72e166e7d4edfb0d2aaf6a4"],
  ["Backup_006","Backup_008","377c69b8214a6987c9ae545a280b54ae7833c13d5dd28aef35c36506725e7c42"],
  ["Backup_007","Backup_009","9e75d6099b486194853042159bc82eaf74c3a9e5d8fad65218d1c969fbf95e06"],
  ["Backup_004","Backup_010","9265a11f38b8afdd69cebceda1fa67cd446a83c9b1c0418acfd084fc062eaaa4"],
  ["Backup_005","Backup_011","9345f08a5182f799193322bf6c0bde28411502f0ef4c33d8d894bbc7ed5fc7a6"],
  ["V20_006","V20_007","877d51c11ecf17dbf7e3b02f5ec3c6930bff844fcf6f0d0f429cc1902c683d9b"],
  ["V23_006","V23_007","62a724b600b725924ebaca5c4675855a8f41088acdc961903bbeb4ef66dd7eb8"],
  ["V20_004","V20_008","b26a51f79a57e9865b1bfbe9235af172084917f879641c6b276b82ae69ee6af6"],
  ["V23_005","V23_008","cb07f7c41d96b65353e1c7c3050baf4d0b050f4bb6799ea05bf9e7ac6abdeeaf"],
].map(([old,id,hash])=>({role:"ota-COMPUTE-"+old,id:"ota-COMPUTE-"+id,hash,
  file:id.toLowerCase().replace("_","-")+".bin"}));
export const revisionPaths=Object.fromEntries(revisions.map(r=>[r.id,r.file]));
export const currentService=role=>revisions.find(r=>r.role===role)?.id ?? role;
export const serviceRole=id=>revisions.find(r=>r.id===id)?.role ?? id;
export const allRevisions=ids=>[...new Set([...ids,...revisions.filter(r=>ids.includes(r.role)).map(r=>r.id)])];
export const lib6Writers=allRevisions([...up6,...down6]);
export const factoryServices=allRevisions([factoryID,familyID,nativeFactory,lib5Factory,lib6Factory]);
const backupWriters=allRevisions([...lib6Writers,unifiedID,writerID,modernWriter,lib5Writer,lib5ModernWriter]);
export const migrationServices=[...backupWriters,...factoryServices];
export const layoutFactories=allRevisions([layoutFactory,factory7,previousFactory]);
export const layoutServices=allRevisions([layoutLegacy,layoutModern,...layoutFactories,legacy7,modern7,previousLegacy,previousModern]);
const serviceHashes={
  ...Object.fromEntries(revisions.map(r=>[r.id,r.hash])),
  [up6[0]]:"fdfd4d921d870f2e5d2b80b214c06876d9a6b420b01c2a9b0d71c0bdb49be217",
  [up6[1]]:"af12d9ab6e4122b2db4ab028cddf852cb7d87cafa21281adcdce5addb3486357",
  [down6[0]]:"1b3e93898305f30b21ab1a8d33e4929c631fd8acbf0c35273980011ca88262f7",
  [down6[1]]:"aaccb6ae55c3949cd241805d69f13e296c253d3eb9b2fd1100c5b7cc25cbdfd2",
  [stock6[0]]:"65275c2ccbd97d2a4ce81d462bc440e10d15247eb9ee1af03ef13611211d49ef",
  [stock6[1]]:"9eb9e995b365c39794dfa29f4447bca35064abdd449b46ed52a8a1df14c49193",
  [lib5Writer]:"d510537aa226716b2cc82713a0f41e238bf967fe1b88580453c61deca60311df",
  [lib5ModernWriter]:"870c7eced7377c4def5ada50256e8ea4876e59b90ed643877dd12ffbe6853371",
  [lib5Factory]:"90b79dbcfff189516445cc82fd1491836d8f059362b790985175b4068cca6375",
  [lib5Stock]:"08e5f3dec676c3ac92beaca170450a8e1e7375b3909de52a904adbfe28472a17",
  [lib5ModernStock]:"59b0ed842c63c13d6bf6076e170e816206d530439850ce47ffa4a1d826127f9b",
  [layoutModern]:"995f47b60a1fa3e09f14dba1689e237d91d656a62c0e8ec0c7cba98558d6dd87",
  [layoutLegacy]:"a48b746b606ecaea33824bcd4ae6acd2bd5042fc43da6a4b00e48cac21b723e1",
  [legacy7]:"0bbbbb051d50a53f572be80aca091ed14fe89380279902c44f78f24bb9a21521",
  [modern7]:"cfca3b74e5e675b911ec8d98172f829cd9254a1db63f6e146189b92cfc9d7d0f",
  [layoutFactory]:"e58ced986e44335e399279e2483ed0078842d0937af6d3e62b0c0b6391b31b59",
  [factory7]:"e5dfc18531a55657bffa48687afc928e4dc6176a51ff8646393f82ceb0f9f4d3",
  [previousLegacy]:"c1a0cb2318e5839665da094eceb7278315b8573d1ed69bee87db00f513a470ad",
  [previousModern]:"2ddc8e716b8ff24d10ecaacff24e523437054f8207fafd9473c76fafbcb9b25e",
  [previousFactory]:"93910f701e15f9d540c907eb571669c3de16267ca010fa7720052e3aa57ae0ac",
  [nativeFactory]:"0a1ce14d9ec36ca2ca9ec160e7fd6d02137a8775330dec92a5bcb106f4b4dff4",
  [modernWriter]:"f990fe4ccbbb1550b37ce323bc703bec19f712c8b751f3f6c9b5d468a2208a31",
  [modernStock]:"f4fa19593ea973d14b45448da02920581a35e3988dc3eb4193bbb16f0f2a50a1",
  [familyID]:"34145d0f2f0d9febfff7f8c8d7481e427e563cef9e23d9e6d74a71bbd6f1d8d7",
  [writerID]:"bade88bb2512a2d9a61e7bf191435e25ee1c8accdca18c8c15b2b530c58f7ec1",
  [stockWriterID]:"567103a4273160770fbda0da75b150b5316ddc4cb886c6f14627e1e512c4baba",
  [readerID]:"1ebd13e7a069191e48a06b8bdc4ee622b0df15a819663cce8e3f9e2c5e51d5aa",
  [factoryID]:"31690c83dafb077cc56f5acadfb9e521b2d679f2df5e871f041aa91f3ab19292",
  [unifiedID]:"b0cf6a125aa0502d90cfb43676e58495504e99ff13508f8447ee674c171d0243",
  [rollbackID]:"c4d12ac862bb938b6b5175ffd5e77d4bc6b112f4b34319d10d3e550e53ffcfb9"
};
export const stockID="BlackBox_020", loaderID="ota-COMPUTE-Stock_020";
export const firmwareURL="https://web.archive.org/web/20260714131521id_/https://yms-file-store.oss-cn-hongkong.aliyuncs.com/software/firmware/BlackBox.fwsc";
const firmwareSHA="c0fef191b860d3b20f77fc492a24986eef2d12df44bb5e38355684820e26cb08";
export const previousBackup="ota-COMPUTE-Backup_001", backupID="ota-COMPUTE-Backup_002";
const backupSHA="2526234e411cbf4a6626f5d749401af8a01891bb4af714facb55d811cc05df98";
const previousBackupSHA="52bd1809efeee50f96ee94c7db8045aa1f14a7b8b8106b8c22c4684d5463f3c3";
export const previousUSB="ota-COMPUTE-USB_020", usbID="ota-COMPUTE-V20_002";
export const targets=Object.freeze({
  20:Object.freeze({product:stockID,start:0x4000,vm:0xa5000,size:700436,imageSHA:"a992ac21458b07d3b9591e1f23298326cc8fc03133358cb748aa80bfbbef1aa5",url:firmwareURL,sha:firmwareSHA}),
  23:Object.freeze({product:"BlackBox_023",start:0x6000,vm:0x9f000,
    url:"https://yms-file-store.oss-cn-hongkong.aliyuncs.com/software/firmware/BlackBox.fwsc",
    sha:"67b087c9bd2aae98f09d63d70a6ab7fbe54826c4389b0dc874a4f183ab84415c",
    size:676884,imageSHA:"74f299008af90d0dcbf8fc7ab0d9054120ea413e07bedc898e21cf0dcc4e0dfd"})
});
export function targetFor(version) {
  const target=targets[version];
  if (![targets[20],targets[23]].includes(target)) throw Error("Unsupported stock target.");
  return target;
}
const usbSHA="6b4b868c412acef49eebc06af6ac8cddfa0999e8937265ff519f1af3468ef099";
const previousSHA="65ad45e7c423030df45442b7aac551652aef9af852d2e050cea124f7fa3f5dca";
const serviceSHA="4fd38946eed7b81b3d2ca266bfb52ba3983a671fee042c9551b6544cb5aaac89";
const decoder=new TextDecoder(), ascii=s=>new TextEncoder().encode(s);
const view=b=>new DataView(b.buffer,b.byteOffset,b.byteLength);
const u16=(b,i)=>view(b).getUint16(i,true), u32=(b,i)=>view(b).getUint32(i,true);
const put16=(b,i,x)=>view(b).setUint16(i,x,true), put32=(b,i,x)=>view(b).setUint32(i,x,true);
const equal=(a,b)=>a.length===b.length && a.every((v,i)=>v===b[i]);
const blank=b=>b.every(x=>x===255);
function require(ok,msg) { if (!ok) throw Error(msg); }

function descriptor(bytes,offset,name) {
  const d=bytes.subarray(offset,offset+32);
  require(d.length===32 && crc16(d.subarray(2))===u16(d,0) &&
    decoder.decode(d.subarray(16)).split("\0")[0]===name,"Invalid JLFS "+name+".");
  return [u32(d,4),u32(d,8),u16(d,2)];
}

export function nativeStart(raw) {
  const [start]=descriptor(enc(raw.slice(96,128)),0,"app_dir_head");
  require(start===0x4000 || start===0x6000,"Unsupported native application address.");
  return start;
}

function partitions(app,base,external=false) {
  for (const [i,name,start,size] of [[96,"VM",base,0xbe000-base],[128,"PRCT",0,base],
      [160,"BTIF",0xbe000,4096],[192,"USR",0xbf000,0x40000]]) {
    if (external && name==="USR" && blank(app.subarray(i,i+32))) {
      const end=u32(app,8);
      if (decoder.decode(app.subarray(end+16,end+28))==="EXT_RESERVED") {
        const [offset,length]=descriptor(app,end,"EXT_RESERVED");
        require(offset===32 && length>=64 && length%32===0,"Invalid external partition directory.");
        for (let at=end+32;at<end+length;at+=32) {
          if (decoder.decode(app.subarray(at+16,at+20))!=="USR\0") continue;
          const [a,n]=descriptor(app,at,"USR");
          require(a===start && n===size,"Unexpected external USR partition.");
          return;
        }
        throw Error("Missing external USR partition.");
      }
      const code=decoder.decode(app.subarray(0x120,0x120+u32(app,40)));
      require(code.includes("EXT_RESERVED/pd40j") && code.includes("EXT_RESERVED/usr"),
        "Cannot locate the factory user bank.");
      continue;
    }
    const [a,n]=descriptor(app,i,name);
    require(a===start && n===size,"Unexpected "+name+" partition.");
  }
}

function application(raw,limit,vm,external=false) {
  const app=raw.slice(nativeStart(raw),limit);
  for (let i=0;i<app.length;i+=32) enc(app.subarray(i,i+32),0x980f^(i>>2));
  const [entry,end,sum]=descriptor(app,0,"app_area_head");
  const [offset,size,crc]=descriptor(app,32,"app.bin");
  require(entry===0x2000120 && offset===0x120 && size>0 && offset+size<=end && end<=app.length &&
    crc16(app.subarray(32,end))===sum && crc16(app.subarray(offset,offset+size))===crc,
    "Invalid application or chip key.");
  const nested=external && decoder.decode(app.subarray(end+16,end+28))==="EXT_RESERVED" ? "EXT_RESERVED" : "cfg";
  const [rel,n,cfg]=descriptor(app,end,nested);
  require(rel===32 && n>=64 && end+n<=app.length &&
    crc16(app.subarray(end+32,end+n))===cfg,"Invalid nested configuration.");
  partitions(app,vm,external);
  return app;
}

export async function officialImage(bytes,version=20) {
  const profile=targetFor(version);
  const id=productOf(bytes);
  require(id===profile.product,"Choose the official V"+version+" package for this SPL.");
  require(bytes.length===profile.size && await sha256hex(bytes)===profile.sha,"Unknown or damaged V"+version+" FWSC.");
  const logical=logicalImage(bytes), entries=ufwEntries(logical);
  const flash=entries?.filter(e=>e.type===0);
  require(equal(enc(logical.slice(0,64)).subarray(16,22),ascii("AC791N")) &&
    flash?.length===1 && flash[0].name==="flash.bin" && flash[0].crcOk &&
    flash[0].off===1024 && flash[0].len===profile.vm &&
    entries.some(e=>e.name==="ota.bin" && e.type===100 && e.crcOk),"Invalid Black Box UFW.");
  const image=logical.slice(1024,1024+profile.vm);
  require(await sha256hex(image)===profile.imageSHA && nativeStart(image)===profile.start,"Invalid stock image.");
  application(image,profile.vm,profile.vm,profile===targets[23]);
  return image;
}

function journal(raw,base,limit=4096) {
  const vm=raw.subarray(base,base+limit), records=new Map();
  require(u32(vm,0)===0x55aaaa55,"Missing radio calibration at 0x"+base.toString(16)+". V20 could reinitialize Bluetooth.");
  let i=4;
  for (;i+4<=vm.length && u32(vm,i)!==0xffffffff;) {
    const bits=u32(vm,i)>>>8, n=bits>>>12;
    const value=vm.subarray(i+4,i+4+n);
    require(n && value.length===n && (crc16(value)&255)===vm[i],"Invalid RF record.");
    records.set(bits&4095,value);
    i+=4+n;
  }
  return {records,length:i};
}

function journalLength(raw) {
  const {length}=journal(raw,0xbd000);
  require(blank(raw.subarray(0xbd000+length,0xbe000)),"Non-erased data after VM journal.");
  return length;
}

function calibration(raw,base,limit) {
  const {records}=journal(raw,base,limit);
  for (const [key,n] of [[106,2],[107,7],[108,20],[187,68]])
    require(records.get(key)?.length===n,"Incomplete RF calibration.");
  const trims=records.get(187);
  require(crc16(trims.subarray(0,64))===u16(trims,64),"RF checksum failed.");
  return records;
}

function checkRadio(raw,factoryVM,limit) {
  let reference=factoryVM && calibration(raw,factoryVM,limit);
  for (const a of [0xbd000,0xa3000,0xa4000,0xa5000]) {
    if (u32(raw,a)!==0x55aaaa55) continue;
    const records=calibration(raw,a);
    if (reference) require([106,107,108,187].every(key=>equal(reference.get(key),records.get(key))),
      "Conflicting radio calibration records.");
    else reference=records;
  }
  require(reference,"Missing radio calibration.");
}

function checkBTIF(raw) {
  const mac=raw.subarray(0xbe004,0xbe00a);
  require(u32(raw,0xbe000)>>>8===0x6066 && (crc16(mac)&255)===raw[0xbe000] &&
    new Set(mac).size>1,"Invalid BTIF identity.");
}

function settings(raw) {
  const log=raw.subarray(0xfd000,0xfe000);
  if (blank(log)) return; // V20 initializes an empty log on its first boot.
  require(equal(log.subarray(0,5),ascii("save\0")),"Unrecognized V20 settings sector.");
  let i=5;
  while (i+5<=log.length && !log[i]) {
    require(log[i+1]<80 && log[i+2]<80 && log[i+3]<=100 && ((log[i+4]+10)&255)<=20,
      "Out-of-range V20 settings.");
    i+=5;
  }
  require(i>=10 && blank(log.subarray(i)),"Invalid V20 settings log.");
}

function pendingAt(raw,p) {
  return u16(raw,p+6)===0x5441 && u16(raw,p)===crc16(raw.subarray(p+2,p+80));
}

function noRequests(raw) {
  for (let p=0x1f00;p<0xff000;p+=4096)
    require(!pendingAt(raw,p),
      "Pending or ambiguous update at 0x"+p.toString(16)+".");
}

// Source admission stays separate from the stock destination. A future
// layout must supply its own checks before it can enter this transaction.
async function sourceNOR(archive,image,ufw,profile,stagedCapture) {
  const raw=await verifiedArchive(archive);
  const [start]=descriptor(enc(raw.slice(96,128)),0,"app_dir_head");
  require(start===profile.start,"Incompatible app start 0x"+start.toString(16)+". Changing the SPL is blocked.");
  const modern=start===0x6000;
  if (modern) {
    require(backupHead(raw)===0xbd000 && geometry(u32(archive,8)),"Missing Modern calibration or unsupported NOR.");
    require(blank(raw.subarray(0xa3000,0xa4000)) && blank(raw.subarray(0xa5000,0xa6000)) &&
      blank(raw.subarray(0xba000,0xbd000)),"Unrecognized reserved Modern VM data.");
  } else if (!equal(raw.subarray(0,start),image.subarray(0,start))) {
    const serviceSHA256=await sha256hex(ufw.subarray(1024));
    require(await sha256hex(raw.subarray(0,start))==="dd49e3c322bd57c5aab62d70e7d6512344b0c39fa56253c5ec04f6984229e452" &&
      revisions.some(r=>r.hash===serviceSHA256),"SPL or configuration differs from known V20-compatible stock.");
  }
  // V20 app.bin ends at A4280, nested cfg extends through A4F77.
  // Older boards can instead have their only live VM here. Copy it
  // locally before the first tail erase. Never guess at an unknown log.
  const sector=a=>raw.subarray(a,a+4096);
  const serviceHash=await serviceForChip(ufw,u32(archive,8));
  const layout=libraryLayout(raw), unified=!!layout;
  if (modern) require(unified && [stock6[1],modernStock,lib5ModernStock].some(id=>serviceHash===serviceHashes[id]),"Use the Modern stock service.");
  else require(unified===[stock6[0],rollbackID,stockWriterID,lib5Stock].some(id=>serviceHash===serviceHashes[id]),"Wrong service for this source layout.");
  if (layout==="LIB6") require(serviceHash===serviceHashes[stock6[+modern]],"Use native LIB6 recovery.");
  if (layout==="LIB5") require(serviceHash===serviceHashes[modern ? lib5ModernStock : lib5Stock],"Use the LIB5 stock service.");
  const extended=unified || serviceHash===usbSHA || serviceHash===serviceHashes[readerID];
  let vm=0;
  for (const a of [0xa3000,0xa4000]) {
    const block=sector(a);
    if (unified && a===0xa4000) continue;
    if (equal(block,image.subarray(a,a+4096))) continue;
    require(extended,"Return to current firmware and start Restore Stock again with the new service.");
    if (blank(block) || block.every(x=>x===0)) continue;
    require(!vm && u32(raw,a)===0x55aaaa55,"Unrecognized data in the V20 application area. No sectors replaced.");
    vm=a;
  }
  compatibleApp(raw);
  // A capture from the USB service includes its own entire 20 KiB window.
  // Exempt only a byte-exact match, never a generic pending request.
  let clean=raw;
  if (stagedCapture || pendingAt(raw,0xe4f00) || equal(raw.subarray(0xe0010,0xe001b),ascii("LOADER.BIN\0"))) {
    const staged=relocated(ufw,0xe0000,0x5000);
    require(equal(staged,raw.subarray(0xe0000,0xe5000)),"Different or damaged staged service.");
    clean=raw.slice();
    clean.fill(255,0xe0000,0xe5000);
  }
  // The official OTA moves V20's own VM to the last sector before BTIF.
  // Never synthesize records. A nonempty VM must be valid in its own right.
  checkRadio(raw);
  require(blank(sector(0xbd000)) || u32(raw,0xbd000)===0x55aaaa55,"Unrecognized saved radio data.");
  if (!blank(sector(0xa5000))) {
    require(u32(raw,0xa5000)===0x55aaaa55,"Unrecognized V20 radio data.");
    require(!vm || equal(sector(vm),sector(0xa5000)),"Conflicting radio calibration records.");
    vm=0;
  } else if (!vm) {
    require(u32(raw,0xbd000)===0x55aaaa55,"Missing saved radio data.");
    vm=0xbd000;
  }
  const mac=raw.subarray(0xbe004,0xbe00a);
  require(u32(raw,0xbe000)>>>8===0x6066 && (crc16(mac)&255)===raw[0xbe000] &&
    new Set(mac).size>1,"Invalid BTIF Bluetooth address. V20 could replace it.");
  if (!modern) settings(raw);
  for (const a of [0xe7000,0xe8000]) require(u32(raw,a)!==0x55aaaa55,"Alternate RF layout.");
  if (!unified) require(blank(raw.subarray(0xb5000,0xb9000)),"No empty space for the temporary update service.");
  require(decoder.decode(raw.subarray(0xbc000,0xbc004))!=="P4JR","Pending factory sound upload.");
  noRequests(clean);
  return {raw:clean,vm,unified};
}

// The regular COMPUTE OTA entry accepts a single type-100 file. No flash.bin,
// no vendor updater, and no new entry in the ordinary Install/Resume catalog.
export async function serviceImage(bytes,service=loaderID) {
  const hashes={...serviceHashes,[backupID]:backupSHA,[previousBackup]:previousBackupSHA,[usbID]:usbSHA,
    [previousUSB]:previousSHA,[loaderID]:serviceSHA};
  require(bytes.length<=0x3000 && await sha256hex(bytes)===hashes[service] &&
    u32(bytes,8)+32===bytes.length && u32(bytes,40)===0x1c0a800 &&
    crc16(bytes.subarray(2,32))===u16(bytes,0) && crc16(bytes.subarray(32))===u16(bytes,2),
    "Recovery service checksum failed.");
  const ufw=new Uint8Array(1024+bytes.length);
  const entry=ufw.subarray(64,144), h=ufw.subarray(0,64);
  put16(entry,0,100); put16(entry,4,crc16(bytes)); put32(entry,8,1024);
  put32(entry,12,bytes.length); put32(entry,16,(bytes.length+31)&~31);
  entry.set(ascii("ota.bin"),64); enc(entry);
  put16(h,2,crc16(entry)); put32(h,4,ufw.length); put16(h,8,1);
  put16(h,10,4); put16(h,12,512); h.set(ascii("AC791N"),16);
  put16(h,0,crc16(h.subarray(2))); enc(h);
  ufw.set(bytes,1024);
  require(ufwEntries(ufw)?.[0].crcOk,"Invalid service UFW.");
  return ufw;
}

function relocated(ufw,base=0xb5000,size=0x4000) {
  const stage=new Uint8Array(size).fill(255);
  stage.set(ufw.subarray(1024));
  stage.fill(0,0,32); put16(stage,2,65535); put32(stage,4,base);
  put32(stage,8,ufw.length-1024); stage.set([65,255,255,255],12);
  stage.set(ascii("LOADER.BIN"),16); put16(stage,0,crc16(stage.subarray(2,32)));
  const r=stage.subarray(size-256,size-256+112);
  r.fill(0); put16(r,2,0x5a0d); put16(r,4,0x5a01); put16(r,6,0x5441);
  r.set(ascii("ota-FM-1_015"),8); put32(r,72,base);
  put16(r,0,crc16(r.subarray(2,80)));
  require(u16(r,0),"Invalid service record.");
  return stage;
}

export async function stockPlan(archive,image,bank,ufw,version=20,stagedCapture=false) {
  const profile=targetFor(version);
  require(image.length===profile.vm && await sha256hex(image)===profile.imageSHA,"Invalid target image.");
  const {raw,vm,unified}=await sourceNOR(archive,image,ufw,profile,stagedCapture);
  require(bank.length===253130 && crc32(bank)===0x178e91dc,"Incomplete factory sounds.");
  const target=raw.slice();
  target.set(image.subarray(profile.start,profile.vm),profile.start);
  if (profile===targets[23]) {
    target.fill(255,profile.vm,0xa3000);
    target.fill(255,0xa4000,0xa5000);
  }
  target.set(bank,0xbf000);
  if (unified) target.fill(255,0xa6000,0xba000);
  if (vm) target.set(raw.subarray(vm,vm+4096),profile.vm);
  noRequests(target);
  const stage=relocated(ufw);
  const transfer=new Uint8Array(0x100000+1056+stage.length+(unified?1024:0));
  if (unified) {
    const pin=await digestOf(raw);
    stage.set(pin,0x3d00);
    stage.set(pin.map(x=>255-x),0x3d20);
    sectorTable(transfer.subarray(-1024),raw);
  }
  // Never send RF, BTIF, key_mac or private backup sectors on the wire.
  transfer.set(target.subarray(profile.start,profile.vm),profile.start);
  transfer.set(target.subarray(0xbf000,0xfd000),0xbf000);
  const meta=transfer.subarray(0x100000,0x100000+1056);
  if (unified) meta[21]=4;
  meta[20]=[0,0xbd000,0xa3000,0xa4000].indexOf(vm);
  for (const a of [0xa3000,0xa4000])
    put32(meta,24+(a-0xa3000)/1024,crc32(raw.subarray(a,a+4096)));
  meta.set(ascii(profile===targets[23]?"CSTK0023":"CSTK0020")); put32(meta,8,u32(archive,8));
  for (let i=0;i<256;i++) put32(meta,32+i*4,crc32(target.subarray(i*4096,(i+1)*4096)));
  put32(meta,12,crc32(meta.subarray(32))); put32(meta,16,crc32(stage));
  transfer.set(stage,0x100000+1056);
  return transfer;
}

function compatibleApp(raw,app=application(raw,0xa3000,0xa3000)) {
  const instructions=app.subarray(0x120,0x120+u32(app,40));
  // PI32V2 staging code loads the absolute address E4F00 to inspect,
  // publish and read back the record. Check aligned instructions in app.bin
  // only. A compatible directory and an arbitrary product tag are insufficient.
  let recordLoads=0;
  for (let i=0;i+6<=instructions.length;i+=2)
    if (instructions[i]===0xc0 && instructions[i+1]===0xff && u32(instructions,i+2)===0xe4f00) ++recordLoads;
  require(recordLoads>=3,"Cannot confirm the E4F00 OTA record location.");
  const code=decoder.decode(instructions);
  require(["ota-FM-1_015","FELUCCA-LOADER-1","LOADER.BIN"].every(s=>code.includes(s)),
    "Cannot confirm the temporary OTA staging protocol.");
  return code;
}

// Full-device restore has a separate writer. It cannot change the SPL,
// VM, BTIF, key_mac, stock settings or the running OTA service.
function backupHead(raw,factoryVM) {
  const head=enc(raw.slice(0,32));
  const top=(i,name)=>descriptor(enc(raw.slice(i,i+32)),0,name);
  const [a,n,crc]=top(32,"uboot.boot"), [cfg,len,check]=top(64,"isd_config.ini");
  const [start]=top(96,"app_dir_head"), [key,span]=top(128,"key_mac");
  require(crc16(head.subarray(2))===u16(head,0) && [0x4000,0x6000].includes(start) && a===160 &&
    n>=96 && a+n<=cfg && len>=34 && cfg+len<=start && key===0xff000 && span===4096,
    "Unsupported boot layout. No SPL changes are allowed.");
  const hdr=enc(raw.slice(a,a+16)), payload=enc(raw.slice(a+16,a+n));
  const config=raw.subarray(cfg,cfg+len);
  require(u16(hdr,0)===1 && u16(hdr,2)===n-16 && u32(hdr,4)===0x1c02000 && u32(hdr,8)===16 &&
    crc16(hdr.subarray(0,14))===u16(hdr,14) && crc16(payload)===u16(hdr,12) &&
    crc16(payload,crc16(hdr))===crc && crc16(config)===check &&
    crc16(config.subarray(0,32))===u16(config,32),"Invalid SPL or configuration CRC.");
  require(blank(raw.subarray(0xbd000,0xbe000)) || u32(raw,0xbd000)===0x55aaaa55,
    "Unrecognized saved RF journal at 0xBD000.");
  const vm=blank(raw.subarray(0xbd000,0xbe000)) ?
    factoryVM || [0xa3000,0xa4000,0xa5000].find(a=>u32(raw,a)===0x55aaaa55) : 0xbd000;
  require(vm,"No saved radio calibration found.");
  checkRadio(raw,factoryVM);
  require(u32(raw,vm)===0x55aaaa55,"Invalid saved radio data.");
  checkBTIF(raw);
  for (const a of [0xe7000,0xe8000])
    require(u32(raw,a)!==0x55aaaa55,"Alternate RF layout.");
  require(decoder.decode(raw.subarray(0xbc000,0xbc004))!=="P4JR","Pending factory upload.");
  return vm;
}

const OTA=0xe0000, END=0xe5000, TAG=0xe3d00;
export function checkStage(raw,ufw,allowTag=false) {
  const area=raw.slice(OTA,END);
  if (allowTag) area.fill(255,TAG-OTA,TAG-OTA+64);
  require(equal(area,relocated(ufw,OTA,END-OTA)),"Unexpected or damaged temporary service.");
}

export async function readSnapshot(bytes,hash,services) {
  let raw,jedec;
  if (bytes.length===0x100000) {
    require(/^[0-9a-f]{64}$/i.test(hash) && await sha256hex(bytes)===hash.toLowerCase(),
      "Raw BIN requires its original SHA-256.");
    raw=bytes;
  } else {
    raw=await verifiedArchive(bytes);
    jedec=u32(bytes,8);
  }
  const vm=backupHead(raw);
  require(![0,65535].includes(u16(raw,nativeStart(raw))),"Unsupported app publication checksum.");
  const code=compatibleApp(raw);
  const product=code.match(/OP-PRODUCT:([ -~]{1,27})\0/)?.[1];
  require(product && !/^ota-/i.test(product),"Cannot verify this application's restart identity.");
  const occupied=!blank(raw.subarray(OTA,END));
  const staged=occupied && !await retiredLoader(raw,OTA,END);
  if (occupied) {
    require(!staged || services.some(ufw=>equal(raw.subarray(OTA,END),relocated(ufw,OTA,END-OTA))),
      "The backup contains unrecognized OTA data. Refusing to install it.");
    raw=raw.slice();
    raw.fill(255,OTA,END);
  }
  noRequests(raw);
  const layout=libraryLayout(raw);
  if (layout==="LIB6") readLibrary(raw,layout);
  return {raw,jedec,product:layout==="LIB6" ? (nativeStart(raw)===0x6000 ? "BlackBox_977":"BlackBox_976") : product,staged,vm,expanded:!!layout,layout};
}

// Only the app bytes below 0x48000 enter this comparison. The SPL,
// configuration and archive are checked separately by readSnapshot.
// Existing LIB5 installations need no historical FWSC download.
const lib5Apps=[
  ["0.8.3-fix","ba62b5931cda5554e09d0b3bc4d934220d3a321a11267eea7456765429f49f65","673286d7f753752c077cf4b7da06e735a8872aa318f3817db2617ecb690283f2"],
  ["0.8.4-dma","8b7ed76595bde4d631fcf3c8417c9cf714a5d7699a2dfa09148b0546455017e1","182e1557d3364e4df7e4015a4590694972994daae8abc3f6ea7333c3383d3737"],
  ["0.8.5-lib6-proxy","cceec153d57d1f5c544733cb006aaa7656ecd1de5b8c4709fd7abb44d6c9c313","2471ee11f95f54989b9cbb8cd3f0bb5653c9889035acf626a755a63b3a66c763"],
];

// SHA-256 of flash.bin from the physical JLFS start to 0x54000, including
// padding. ABI 1.4/1.5 upgrades must work without the old release server.
// Version, build, Legacy (0x4000), Modern (0x6000).
const oldLib6Apps=[
  ["0.8.6-lib6","007054af9318",
    "c2aacdf5e15ed29e4a539c9a48d1eea60423a1e30c2f449d5c3c01c9f2f2e413",
    "0d9d4fda01f403d032c185212e32587f9b55d7f6c9edecbfcfa166685ef136c2"],
  ["0.8.7-switching","d3ae06b6b235",
    "22fa38b9c3f5b43c18fd559f5abeae2213c500017065510c8a7ef6d797e41f8f",
    "3e4102116ee479a9dda2990be8bcf85d3205ca275b84627837117be75630a500"],
  ["0.8.8","e8e465483ed3",
    "daba25cfa796994d3a8d9c731b08f4d7f5847c399326069aaa670950ad49196f",
    "a23744319f72a5396ab4b99236cdbae85b11cb65f3d9049b67989cc93e4ad2a6"],
  ["0.8.8","b1816411fa4a",
    "1c0e8da9a81e3d1d5d9f3fa53752fbff9347afa4a13f56032306a15026182181",
    "899727cd720ca1341e73be3e7a0be5ae63b85fb1b81c089c8871a3a72f8f1fa5"],
  ["0.8.9","120b31202a92",
    "8ed387e592a90ae9938076ff5cccb528a493f38ba7b36655a9afbae3948bcf48",
    "8b901ca19d864f680ddd67048dba5e49453983750638bfaa5af76d75e66b8563"],
  ["0.8.9","d6abd858b1d0",
    "57d12d80c307b3308879b66e9b1ac595032acaa3c0b1cd60ffe2abd428710dc7",
    "90e01f490b318c9b028af7ad0c3b2f660640f0f9fa0b208d0eca496dfd6c2d92"],
  ["0.8.9","4af861b4c835",
    "cf21c41abcae7c79b647afadaf0a5c34b25b293f100519b8991b9cdec87c1df5",
    "7a4920389225be75f8f8426ef34ee2f9196e0d7871991f9f72db34a11140e993"],
];

// The installer must not start a layout change with a capture that the
// independent emergency tool would refuse. Compare the whole native app,
// including its unused bytes. A product string alone is not sufficient.
export async function checkNativeBackup(bytes,loadBuild) {
  const {raw,layout,staged,jedec}=await readSnapshot(bytes,"",[]);
  require(geometry(jedec),"Unsupported recovery NOR.");
  require(!staged && ["LIB5","LIB6"].includes(layout) && equal(bytes.subarray(12,-32),raw),
    "A direct, idle LIB5 or LIB6 capture is required.");
  if(layout==="LIB5") readLibrary(raw,layout);
  const start=nativeStart(raw),end=layout==="LIB6"?0x54000:0x48000;
  if (layout==="LIB5") {
    const hash=await sha256hex(raw.subarray(start,end));
    const known=lib5Apps.find(row=>row[start===0x4000?1:2]===hash);
    require(known,"Unknown source firmware. No changes were made.");
    return known[0];
  }
  const {version,build}=lib6Identity(raw);
  const known=oldLib6Apps.find(row=>row[0]===version && row[1]===build);
  if (known) {
    require(await sha256hex(raw.subarray(start,end))===known[start===0x4000?2:3],
      "The running application does not match a verified recovery package. No changes were made.");
    return version;
  }
  // The catalog verifies the manifest and package. Never trust a version
  // string alone or require a new allow-list entry for every development build.
  if (firmwareVersion(version)) {
    const pkg=await loadBuild(version,start===0x6000);
    const {image}=pkg;
    const app=ufwEntries(image).find(e=>e.type===0 && e.name==="flash.bin");
    if(pkg.version===version && pkg.build===build && pkg.profile===(start===0x6000?"Modern":"Legacy") &&
        app?.crcOk && app.len===end && equal(raw.subarray(start,end),image.subarray(app.off+start,app.off+end)))
      return version;
  }
  // Archived builds. These hashes cover the physical application range.
  // The SPL and the archive itself still pass the checks above.
  const previous093=start===0x4000 ?
    "a34fd8aceeb58dc21dbfe3da30142c7a7dc4703399bcad0743b09527882aaec4" :
    "f27dd40296cc392e5bfd8d01acccd9936581537f0336c6b23579c6edb0e81a57";
  if (version==="0.9.3" && await sha256hex(raw.subarray(start,end))===previous093) return version;
  throw Error("The running application does not match a verified recovery package. No changes were made.");
}

export async function backupPlan(snapshot,current,ufw,active=false,safety=null) {
  const hash=await serviceForChip(ufw,u32(current,8));
  if (backupWriters.some(id=>hash===serviceHashes[id]))
    return unifiedPlan(snapshot,current,ufw,active,safety);
  require(nativeStart(snapshot.raw)===0x4000,"Modern snapshots need the native writer.");
  require(!snapshot.expanded,"Unified requires the LIB4 backup service.");
  const {raw,jedec}=snapshot;
  const live=await verifiedArchive(current);
  const chip=u32(current,8);
  require(!jedec || chip===jedec,"NOR chip differs from this backup.");
  for (const [a,b] of [[0,0x4000],[0xa3000,0xbf000],[0xfd000,0x100000]])
    require(equal(raw.subarray(a,b),live.subarray(a,b)),"Device identity or protected data differs. Choose a backup from this pedal.");
  const digest=new Uint8Array(await crypto.subtle.digest("SHA-256",raw));
  const tag=live.subarray(TAG,TAG+64);
  if (active) checkStage(live,ufw,true);
  for (const a of [0xe7000,0xe8000])
    require(u32(live,a)!==0x55aaaa55,"Alternate RF layout.");
  for (let a=0x1f00;a<0xff000;a+=4096)
    require((active && a===0xe4f00) || !pendingAt(live,a),"Unexpected pending update on this pedal.");
  const resume=active && !blank(tag);
  if (resume) {
    require(digest.every((v,i)=>(tag[i]&v)===v && (tag[i+32]|v)===255),
      "Resume requires the same target backup.");
  } else {
    backupHead(live);
    compatibleApp(live);
    const fresh=live.slice();
    if (active) fresh.fill(255,OTA,END);
    require(blank(fresh.subarray(OTA,END)),"OTA scratch is occupied.");
    noRequests(fresh);
  }
  const transfer=new Uint8Array(0x100000+1056+32);
  for (const [a,b] of [[0x4000,0xa3000],[0xbf000,OTA],[END,0xfd000]])
    transfer.set(raw.subarray(a,b),a);
  const meta=transfer.subarray(0x100000);
  meta.set(ascii("CBKP0001")); put32(meta,8,chip); put32(meta,20,snapshot.vm);
  const stage=relocated(ufw,OTA,END-OTA);
  for (let a=0;a<0x100000;a+=4096) {
    const sector=a>=OTA && a<END ? stage.subarray(a-OTA,a-OTA+4096) : raw.subarray(a,a+4096);
    put32(meta,32+a/1024,crc32(sector));
  }
  put32(meta,12,crc32(meta.subarray(32,1056)));
  put32(meta,16,crc32(digest));
  meta.set(digest,1056);
  return {transfer,resume};
}

// Bind the physical profile independently of the USB product string.
const digestOf=async b=>new Uint8Array(await crypto.subtle.digest("SHA-256",b));
function sectorTable(out,raw) {
  for (let a=0;a<0x100000;a+=4096) put32(out,a/1024,crc32(raw.subarray(a,a+4096)));
}
export const newNOR=chip=>chip===0xeb6014 || chip===0xb36014;
const geometry=chip=>newNOR(chip) || [0x856014,0xef4014,0xc84014,0xc22014].includes(chip);

// Classify by verified binary, never the USB string alone. An old service
// cannot write a newly admitted chip even if its layout protocol matches.
async function serviceForChip(ufw,chip) {
  const sha=await sha256hex(ufw.subarray(1024));
  const revision=revisions.find(r=>r.hash===sha);
  require(geometry(chip),"Unsupported NOR 0x"+chip.toString(16).toUpperCase()+". Keep the original firmware.");
  require(!newNOR(chip) || revision,"Incompatible RAM service for this NOR. Restart with the current installer.");
  return revision ? serviceHashes[revision.role] : sha;
}
function applicationLibrary(code,slot,modern) {
  if (slot===(modern ? 0x4d740 : 0x4f740) && code.includes(modern ? "UFS8":"UFS7") &&
      ["1.4","1.5","1.6"].some(abi=>code.includes((modern ? "|Modern|" : "|Legacy|")+"LIB6|"+abi+"|"))) return "LIB6";
  if (slot!==(modern ? 0x41740 : 0x43740)) return null;
  if (code.includes(modern ? "UFS6" : "UFS5")) return "LIB5";
  if (code.includes(modern ? "UFS4" : "UFS3")) return "LIB4";
  return null;
}

function libraryLayout(raw) {
  const app=application(raw,0xa3000,0xa3000);
  const modern=nativeStart(raw)===0x6000;
  const layout=applicationLibrary(decoder.decode(app),u32(app,40),modern);
  if (modern) require(layout,"Unknown Modern library layout.");
  if (layout) {
    checkVm(raw,true);
    if (layout==="LIB6") readLibrary(raw,layout);
    else require(readDirectory(raw,true,true,layout==="LIB5").state==="valid","Missing "+layout+" directory.");
  }
  return layout;
}
async function legacyVM(raw) {
  // A4 may also be the intact tail of V20 left behind by a legacy install.
  const tail=raw.subarray(0xa4000,0xa5000);
  require(blank(tail) || tail.every(b=>b===0) || await sha256hex(tail)==="df642bd688c80181281c959552f742f4c993327b56690c5d9aa5cfb9809d4393",
    "Unrecognized legacy VM at A4000.");
  require(blank(raw.subarray(0xa6000,0xba000)),"Unrecognized legacy VM records.");
}

// A stock restart request is 80 checksummed bytes and a 32-byte filename.
// The length is the occupied part of the relocated journal, not a constant.
function factoryRecord(raw,r,base,retired=false,vm=0xbd000,length=journalLength(raw)) {
  const id=decoder.decode(raw.subarray(r+8,r+24));
  if (!/^ota-BlackBox_0(?!00)[0-9]{2}$/.test(id)) return false;
  const expected=new Uint8Array(112);
  expected.set([13,90,1,90,65,84],2);
  expected.set(ascii(id),8);
  put32(expected,40,vm);
  put32(expected,44,length);
  put32(expected,72,base);
  expected.set(ascii("ota.bin"),88);
  if (!retired) put16(expected,0,crc16(expected.subarray(2,80)));
  return equal(raw.subarray(r,r+112),expected) && blank(raw.subarray(r+112,r+256));
}

// The vendor OTA loader occupies five sectors before the three-sector
// Factory stage replaces its tail. V20 also leaves a previous first sector
// at B7000 on devices updated twice (#27). Never skip an arbitrary gap.
const stockLoaders=[
  // Size, SHA-256 after the relocated header, SHA-256 of the second sector.
  [19969,"32c2186875342fe1c89c537a6429590ca92b9b3151c1e5e6db4a54e4a72be957","53d670ce90e2d651913b2417f8c10ea611db6277c5700873502e6818fe3652f8"],
  [19958,"f1f757c0885ff8777e1df761d71fe9cbd47c0ce32eab8e5ee73829e5f88ee8c0","9d0671fed8f8fc233971737128c79243dd0f6da41cadd6d5377b5f7863b98524"]
];
async function stockRemainder(raw,previous=false) {
  const prefix=async a=>{
    const row=stockLoaders.find(([size])=>loaderSize(raw,a)===size);
    require(row && u16(raw,a+2)===65535 && equal(raw.subarray(a+27,a+32),ascii("SHA-2")) &&
      await sha256hex(raw.subarray(a+32,a+4096))===row[1],"Unknown factory OTA header or payload at "+address(a)+".");
    return row;
  };
  if (previous) {
    const row=await prefix(0xb2000);
    require(row===stockLoaders[0] &&
      await sha256hex(raw.subarray(0xb2020,0xb2000+row[0]))==="a19bb1bee72c12af9db218fd713b903273ad9d4ae868d1300d8041d6235dc134" &&
      blank(raw.subarray(0xb2000+row[0],0xb7000)),"Unknown or damaged factory OTA at 0xB2000.");
    const {length}=journal(raw,0xb7000,0xf00);
    checkRadio(raw,0xb7000,0xf00);
    require(length<=0xf00 && blank(raw.subarray(0xb7000+length,0xb7f00)) &&
      equal(raw.subarray(0xb7f08,0xb7f18),ascii("ota-BlackBox_020")) &&
      u16(raw,0xb7f00) && factoryRecord(raw,0xb7f00,0xb2000,false,0xb7000,length),
      "Unknown factory OTA journal or restart record at 0xB7000.");
  } else if (!blank(raw.subarray(0xb7000,0xb8000))) await prefix(0xb7000);
  const loader=await prefix(0xb8000);
  require((!previous || loader===stockLoaders[0]) && await sha256hex(raw.subarray(0xb9000,0xba000))===loader[2],"Unknown factory OTA continuation at 0xB9000.");
}

export function factoryStage(raw,ufw,product) {
  // The factory header has uninitialised padding after LOADER.BIN.
  // Validate the header CRC, exact compressed loader and stock restart request.
  const a=0xba000, r=0xbcf00, n=ufw.length-1024;
  require(n>8192 && n<=0x2d00 && loaderSize(raw,a)===n && u16(raw,a+2)===65535 &&
    equal(raw.subarray(a+32,a+n),ufw.subarray(1056)) &&
    blank(raw.subarray(a+n,0xbcd00)) && blank(raw.subarray(0xbcd40,r)) &&
    u16(raw,r) && factoryRecord(raw,r,a) &&
    (!product || equal(raw.subarray(r+8,r+25),ascii("ota-"+product+"\0"))),"Unverified stock staging or VM location.");
}

export function migrationStarted(raw,factory) {
  const tag=factory ? 0xbcd00 : TAG;
  return !blank(raw.subarray(tag,tag+64));
}

// A compatible SPL must boot the staged service, pass backupHead's full
// header, payload and config CRCs, and map JLFS at the native address with this chip key.
export async function migrationSource(archive,ufw,factory) {
  const raw=await verifiedArchive(archive);
  const hash=await serviceForChip(ufw,u32(archive,8));
  const service=(factory ? factoryServices : backupWriters).find(id=>serviceHashes[id]===hash);
  require(service && (u32(archive,8)===0x856014 ||
    ([...lib6Writers,writerID,familyID,nativeFactory,modernWriter,lib5Writer,lib5ModernWriter,lib5Factory,lib6Factory].includes(service) && geometry(u32(archive,8)))),"Unsupported NOR geometry or migration service.");
  const start=nativeStart(raw), modern=start===0x6000;
  require(factory ? !modern || [nativeFactory,lib5Factory,lib6Factory].includes(service) : modern===[up6[1],down6[1],modernWriter,lib5ModernWriter].includes(service),"Wrong native USB service.");
  return inspectSource(raw,ufw,factory,modern,start);
}

async function inspectSource(raw,ufw,factory,modern,start,allowRetired=false) {
  const vm=backupHead(raw);
  require(vm!==0xa4000,"Calibration occupies a library sector.");
  const clean=raw.slice();
  let layout;
  if (factory) {
    factoryStage(raw,ufw);
    const [base]=descriptor(enc(raw.slice(start+96,start+128),0x980f^24),0,"VM");
    require(base>=0x9f000 && base<=0xa5000 && !(base%4096),"Unsupported factory VM location.");
    if (modern) require(base===0x9f000 && blank(raw.subarray(0xa3000,0xa4000)) &&
      blank(raw.subarray(0xa5000,0xa6000)),"Unsupported Modern VM placement.");
    application(raw,base,base,true);
    require(!migrationStarted(raw,true) && vm===0xbd000,"Factory OTA did not save the journal at BD000.");
    const ordinary=a=>{
      const page=raw.subarray(a,a+4096);
      return blank(page) || (a!==0xa4000 && equal(page,raw.subarray(0xbd000,0xbe000)));
    };
    const previous=!ordinary(0xb2000);
    if (previous) {
      require(await sha256hex(ufw.subarray(1024))===serviceHashes[currentService(lib6Factory)],
        "Incompatible RAM service for residual factory OTA. Return to stock and restart installation.");
      await stockRemainder(raw,true);
    }
    const limit=previous ? 0xb2000 : 0xb7000;
    for (let a=base;a<limit;a+=4096)
      require(ordinary(a),"Unknown VM data at "+address(a)+". Keep the original firmware.");
    if (!previous && ![0xb7000,0xb8000,0xb9000].every(ordinary)) await stockRemainder(raw);
    clean.fill(255,limit,0xbd000);
    layout="factory";
  } else {
    if (!blank(raw.subarray(OTA,END)) && !(allowRetired && await retiredLoader(raw,OTA,END))) checkStage(raw,ufw);
    const app=application(raw,0xa3000,0xa3000);
    const code=compatibleApp(raw,app), slot=u32(app,40);
    layout=applicationLibrary(code,slot,modern);
    if (modern) require(layout,"Unknown Modern application layout.");
    if (!layout && slot===0x43740) layout="LIB3";
    else if (!layout && [0x3a740,0x3b740].includes(slot)) layout="LIB2";
    else if (!layout && slot===0x7a740 && code.includes("COMPUTE ")) {
      layout="pairs";
      // 971 uses only 80000..8FFFF. Lower pages contain old app code,
      // not a LIB2 directory. Preserve the paired payloads for store_import.
      clean.fill(255,0x40000,0x80000);
      clean.fill(255,0x90000,0xa3000);
    }
    layout??="custom";
    if (layout==="LIB4" || layout==="LIB5" || layout==="LIB6") checkVm(raw,true);
    else await legacyVM(raw);
  }
  if (!factory) {
    const source=raw.slice();
    source.fill(255,OTA,END);
    noRequests(source);
  } else noRequests(clean);
  clean.fill(255,OTA,END);
  return {clean,layout,vm,raw};
}

export function lib6Identity(raw) {
  const profile=nativeStart(raw)===0x6000 ? "Modern" : "Legacy";
  const app=application(raw,0x54000,0xa3000);
  const identities=decoder.decode(app.subarray(0x120,0x120+u32(app,40)))
    .matchAll(/COMPUTE\|([^|\0]+)\|(Legacy|Modern)\|LIB6\|(1\.[456])\|([a-f0-9]{12,40})\0/g);
  const match=[...identities].find(m=>m[2]===profile);
  require(match,"Missing native application identity.");
  return {version:match[1],profile,layout:"LIB6",abi:match[3],build:match[4]};
}

// LIB5 and LIB6 have native SPLs and overlapping user ranges. A preview
// computes exactly the same pin and full plan as the staged transaction.
export async function transitionPlan(archive,current,ufw,build,chosen,staged=false,onSpace=()=>{}) {
  const {clean,layout,vm,raw}=await migrationSource(archive,ufw,false);
  const upgrade=layout==="LIB6" && build.layout==="LIB6" && build.llfxAbi==="1.6";
  require(upgrade || layout==="LIB5" && build.layout==="LIB6" || layout==="LIB6" && build.layout==="LIB5",
    "Expected a native LIB5 ↔ LIB6 transition.");
  const start=nativeStart(raw), modern=start===0x6000, six=build.layout==="LIB6";
  // Down6 is the FROM_LIB6 recovery writer. It accepts both 6→5 and
  // 6→6 transfers. Up6 requires a LIB5 source directory.
  const role=(layout==="LIB5" ? up6 : down6)[+modern], sha=await sha256hex(ufw.subarray(1024));
  const service=allRevisions([role]).find(id=>serviceHashes[id]===sha);
  require(service,"Wrong RAM service.");
  const app=ufwEntries(build.image)?.find(e=>e.type===0 && e.name==="flash.bin");
  require(app?.crcOk && app.len===(six?0x54000:0x48000) &&
    build.product==="BlackBox_"+((six?976:974)+Number(modern)),"Wrong target profile.");
  const logical=readLibrary(clean,layout);
  let source,missing,recall;
  if (upgrade) {
    source=lib6Identity(clean);
    require(["1.4","1.5"].includes(source.abi) && logical.dir[3067]===1 &&
      (chosen===undefined || chosen===logical.active),"Expected a narrow LIB6 library and its active bank.");
    missing=checkMigrationResources(logical,build.llfxAbi);
    onSpace();
  }
  const {target,free}=upgrade ? encodeLibrary(clean,logical,"LIB6",logical.active,true) :
    convertLibrary(clean,layout,chosen,build.llfxAbi==="1.6");
  target.set(build.image.subarray(app.off+start,app.off+app.len),start);
  require(libraryLayout(target)===build.layout,"Target layout mismatch.");
  if (upgrade) {
    recall=upgradePanel(target);
    const info=lib6Identity(target);
    require(info.abi===build.llfxAbi && info.profile===build.profile && info.version===build.version &&
      info.build===build.build,"Target firmware identity mismatch.");
  }
  const plan=await unifiedPlan({raw:target,vm,expanded:true,layout:build.layout},current,ufw,staged,archive,false,true);
  return {...plan,target,logical,free,layout,service,source,missing,recall,chosen:chosen??logical.active};
}
export async function migrationPlan(archive,current,ufw,build,factory,reset=false,receipt) {
  const {clean,layout,vm,raw}=await migrationSource(archive,ufw,factory);
  if (factory && build.layout==="LIB6") {
    const start=nativeStart(raw), modern=start===0x6000;
    const app=ufwEntries(build.image)?.find(e=>e.type===0 && e.name==="flash.bin");
    require(app?.crcOk && app.len===0x54000 && build.product===(modern?"BlackBox_977":"BlackBox_976"),
      "Wrong target profile.");
    const target=factoryLibrary(clean,build.llfxAbi==="1.6");
    target.set(build.image.subarray(app.off+start,app.off+app.len),start);
    require(libraryLayout(target)==="LIB6","Invalid destination layout.");
    // The restart record stays live through the last readback. The writer
    // then retires it and erases BA..BC before booting the application.
    const staged=target.slice();
    staged.set(raw.subarray(0xba000,0xbd000),0xba000);
    const plan=await unifiedPlan({raw:staged,vm,expanded:true,layout:"LIB6"},current,ufw,true,archive,true,true);
    // If even the first half tore, a few programmed bits may admit
    // multiple builds. New backups record the intended package digest.
    if (plan.resume) {
      const pin=(await verifiedArchive(current)).subarray(0xbcd00,0xbcd20);
      require(equal(pin,plan.transfer.subarray(0x100420,0x100440)) ||
        await sha256hex(ufw.subarray(1024))===serviceHashes[lib6Factory] ||
        (build.sha256 && receipt===build.sha256),
        "Incomplete transaction pin. Select the original named factory backup.");
    }
    return {...plan,target};
  }
  require(layout!=="LIB6" && build.layout!=="LIB6","Use a verified LIB6 migration.");
  if (!reset && layout==="custom")
    throw new LibraryError("incompatible","This application uses a different preset and module format.");
  const packed=build.layout==="LIB5";
  if (!factory && !reset && (packed || layout==="LIB5"))
    throw new LibraryError("incompatible","Changing the LIB storage generation requires Clean Install.");
  const fresh=factory || reset;
  let target;
  if (!fresh && layout==="LIB4") {
    if (readDirectory(clean,true,true).state!=="valid")
      throw new LibraryError("uninitialized","LIB4 has not been initialized.");
    target=clean;
  } else {
    target=expandLibrary(clean,layout==="LIB3",fresh,packed);
    // Keep the Bluetooth journal alongside the reset panel settings.
    if (fresh && layout.startsWith("LIB")) target.set(raw.subarray(0x9a004,0x9af00),0x9a004);
  }
  const app=ufwEntries(build.image)?.find(e=>e.type===0 && e.name==="flash.bin");
  const start=nativeStart(raw);
  require(["LIB4","LIB5"].includes(build.layout) && build.product===(start===0x6000?"BlackBox_975":"BlackBox_974") && app?.crcOk && app.len===0x48000,
    "Invalid Unified image.");
  target.set(build.image.subarray(app.off+start,app.off+app.len),start);
  require(libraryLayout(target)===build.layout,"Invalid destination layout.");
  if (factory) target.set(raw.subarray(0xba000,0xbd000),0xba000);
  return unifiedPlan({raw:target,vm,expanded:true,layout:build.layout},current,ufw,true,archive,factory,true);
}

async function unifiedPlan(snapshot,current,ufw,active,safety,factory=false,migration=false) {
  const live=await verifiedArchive(current), chip=u32(current,8);
  const {raw,jedec,vm,expanded,layout}=snapshot;
  require(geometry(chip) && (!jedec || chip===jedec),"Different or unsupported NOR.");
  const tag=factory?0xbcd00:TAG;
  const start=nativeStart(live);
  require(start===nativeStart(raw),"Backup and pedal use different native layouts.");
  const hash=await serviceForChip(ufw,chip);
  if (!factory) require((start===0x6000)===[up6[1],down6[1],modernWriter,lib5ModernWriter].some(id=>hash===serviceHashes[id]),
    "Writer and SPL profile differ.");
  if (layout==="LIB5") require([...down6,lib5Writer,lib5ModernWriter,lib5Factory].some(id=>hash===serviceHashes[id]),"Use the LIB5 writer.");
  if (hash===serviceHashes[lib5Factory]) require(layout==="LIB5","Resume with the original LIB5 build.");
  const direct6=hash===serviceHashes[lib6Factory];
  if (direct6) require(factory && migration && layout==="LIB6","Use the factory LIB6 installer.");
  const resume=active && migrationStarted(live,factory);
  require(!resume || safety,"Resume requires the original safety copy.");
  if (active) {
    if (factory) factoryStage(live,ufw);
    else checkStage(live,ufw,true);
  }
  const before=safety ? (await verifiedArchive(safety)).slice() : live.slice();
  if (safety) require(u32(safety,8)===chip,"Different NOR.");
  if (factory && resume) {
    for (const [a,b] of [[0,start],[0xa3000,0xa4000],[0xa5000,0xa6000],[0xba000,tag],[tag+64,0xbf000],[0xfd000,0x100000]])
      require(equal(before.subarray(a,b),live.subarray(a,b)),"Protected factory data changed.");
  }
  if (!factory) {
    if (!blank(before.subarray(OTA,END))) checkStage(before,ufw);
    before.fill(255,OTA,END);
    noRequests(before);
    compatibleApp(before);
  }
  backupHead(before);
  const bridge=lib6Writers.find(id=>hash===serviceHashes[id]);
  const sourceLayout=(!migration && !factory || bridge) ? libraryLayout(before) : null;
  if (bridge) {
    if (!active) require(equal(before,live),"Pedal changed before migration.");
    for (const [a,b] of [[0,start],[0xa3000,0xa4000],[0xa5000,0xa6000],[0xba000,0xbf000],[0xfd000,0x100000]])
      require(equal(before.subarray(a,b),live.subarray(a,b)),"Live device identity differs.");
    require((up6.includes(bridge) ? sourceLayout==="LIB5" && layout==="LIB6" :
      sourceLayout==="LIB6" && ["LIB5","LIB6"].includes(layout)),"RAM service direction mismatch.");
  } else if (!direct6) require(layout!=="LIB6" && sourceLayout!=="LIB6","Use a LIB6 service.");
  if (bridge || direct6) {
    for(const s of [0xdf,0xe6,0xee,0xef])
      require(equal(before.subarray(s*4096,s*4096+4096),live.subarray(s*4096,s*4096+4096)) && equal(before.subarray(s*4096,s*4096+4096),raw.subarray(s*4096,s*4096+4096)),"Protected sector differs.");
  }
  const source=!!sourceLayout;
  if (!migration && (layout==="LIB5" || sourceLayout==="LIB5"))
    require(layout===sourceLayout,"Clean Install COMPUTE before restoring a LIB5 backup from this pedal.");
  if (!source && !expanded) {
    require(hash===serviceHashes[writerID],"Use the legacy restore service.");
    require(equal(before.subarray(0xa3000,0xbf000),raw.subarray(0xa3000,0xbf000)),
      "Protected VM differs. Use a backup from this pedal.");
  }
  if (!migration) {
    if (!source && expanded) await legacyVM(before);
    if (source && !expanded) await legacyVM(raw);
    noRequests(raw);
  }
  for (const [a,b] of [[0,start],[0xa3000,0xa4000],[0xa5000,0xa6000],[0xba000,0xbf000],[0xfd000,0x100000]])
    require(equal(raw.subarray(a,b),before.subarray(a,b)),"Device identity or protected data differs.");
  const target=raw.slice();
  if (!factory) {
    const stage=relocated(ufw,OTA,END-OTA);
    target.set(stage,OTA);
    before.set(stage,OTA);
  }
  if (resume) {
    // The writer completes and verifies both halves before the first erase.
    const pin=live.subarray(tag,tag+64);
    if (!pin.subarray(0,32).every((v,i)=>(v^pin[i+32])===255)) {
      const unbound=live.slice();
      unbound.fill(255,tag,tag+64);
      require(equal(before,unbound),"Device data changed before transaction pin was complete.");
    }
  }
  if (!resume && active) require(equal(live,before),"Device changed since safety copy.");
  const transfer=new Uint8Array(0x100000+1056+32+1024);
  for (const [a,b] of [[start,0xa3000],[0xa4000,0xa5000],[0xa6000,0xba000],[0xbf000,0xfd000]])
    transfer.set(target.subarray(a,b),a);
  if (!factory) transfer.fill(0,OTA,END);
  if (!source && !expanded) transfer.fill(0,0xa3000,0xbf000);
  const meta=transfer.subarray(0x100000);
  meta.set(ascii("CBKP0001")); put32(meta,8,chip); put32(meta,20,vm);
  meta[24]=(source?1:0)|(expanded?2:0);
  if (direct6) {
    meta[25]=6;
    meta[27]=start>>>12;
  }
  if (layout==="LIB5") meta[25]=5;
  if (sourceLayout==="LIB5") meta[26]=5;
  if (bridge) {
    meta[25]=layout==="LIB6" ? 6 : 5;
    meta[26]=sourceLayout==="LIB6" ? 6 : 5;
    meta[27]=start>>>12;
  }
  sectorTable(meta.subarray(32),target);
  sectorTable(meta.subarray(1088),before);
  put32(meta,12,crc32(meta.subarray(32,1056)));
  const digest=await digestOf(new Uint8Array([...await digestOf(before),...await digestOf(target),meta[24],...(bridge || direct6 ? [...meta.subarray(25,28),...await digestOf(ufw)] : [])]));
  if (resume) require(digest.every((v,i)=>(live[tag+i]&v)===v && (live[tag+i+32]|v)===255),
    "Incompatible transaction pin. Resume requires the original files and build.");
  if (resume && direct6 && u32(before,0xb7f48)===0xb2000 && pendingAt(before,0xb7f00)) {
    // The verified backup bound to this pin passed inspectSource. B2..B9
    // are erase-only in ascending order. At most one sector may be torn.
    let untouched=false;
    for (let a=0xb2000;a<0xba000;a+=4096) {
      const now=live.subarray(a,a+4096), old=before.subarray(a,a+4096);
      if (untouched) require(equal(now,old),"Unexpected factory OTA data during Resume.");
      else if (!blank(now)) {
        require(now.every((v,i)=>(v&old[i])===old[i]),"Unexpected programmed bits in factory OTA.");
        untouched=true;
      }
    }
  }
  meta.set(digest,1056);
  put32(meta,16,crc32(digest));
  put32(meta,28,crc32(meta.subarray(0,28)));
  return {transfer,resume};
}

// A layout switch requires a known *physical* head on both sides. A valid
// descriptor or a matching MIDI version alone cannot authorize replacement.
const heads={
  [0x4000]:"d540d2217091c3eb8948bcdcc7133375256cf2d764cf9d024870255e1554ddcf",
  [0x6000]:"2e502d15b9b68668b6c64602c63a486ebf25a476510b42a2adf627057a5ea5b8"
};
async function knownHead(raw) {
  const start=nativeStart(raw);
  require(await sha256hex(raw.subarray(0,start))===heads[start],"Unknown boot configuration. Keep the original layout.");
  return start;
}

async function knownJournal(raw,a,vm=0xbd000) {
  const page=raw.subarray(a,a+4096);
  if (blank(page) || equal(page,raw.subarray(vm,vm+4096))) return true;
  // The Legacy Unified installer leaves the last V20 app sector at A3.
  return a===0xa3000 && nativeStart(raw)===0x4000 &&
    (page.every(b=>b===0) || await sha256hex(page)==="95639c2b4f1185e0a068ed1d69f184662a2988d6e36dfa1a39badb95a2fac81c");
}

// SHA-256 of OTA bodies after the rewritten 32-byte JLFS header.
// OpenPocket BlackBox 926–942 (gh-pages 4cac98f), COMPUTE FWSC and
// Factory services. The last sector can disappear with the restart
// record. Only accept that exact prefix when the whole sector is erased.
const loaderBodies=[
  [11265,"1bc08e2facfb68e823456cf55d8b45a8dc8653fc52fe31d74b5b45abf99a26a7","c089ad63e9305d720fc3900d042ac2241c0f5035daa99fbc907ab82cca5bb55f"],
  [10881,"c6303d5462f08d10ba966690dadec5728e841c05c6d29d8c4d6019192586e852","7a2573d6e1da0a7f892de1dee9d05f4912bad688893e3d999b4ac0fff5bdaa10"],
  [11484,"a55a5256c905abae995d02ad31f6ac7fcde93f30c6b7f44f2fc60355461a2c99","b7d6a2033a87cbdfb68c6188dea240fded5812b0d154b997173def9a50f8f571"],
  [11253,"d02c3f78bdeeab606b3871e7228a2b3dbc5bf4184184ff4b3f9b6f2cbb138ded","30de38c29db00788a5155c13731b5ac1bc675ecc5f0671516c257e2551fe93ee"],
  [11484,"0856bb0e4225c13c462d49f6881fd374c1a5623120df826ac29c36a52240a0d5","3ead5e9166e0a30e87027a5458615e955c5cbdc68ce6cb028c2296f4af514e43"],
  [11192,"75b3416aeeb46ca7616c9a8886609e9e2a33db64a0403ce9424fe695db20ca93","19423355ddab06e77b255b20d4661ffc3579e5eb3056a0cc26cbe9b6f99a871e"],
  [11020,"597b45fa7993cf641d99d7997a491adf2db8cb8b45787eee09a83b447c8f4071","49b73c8999da38cfc7d774c3b00b4dfc57d7e5f278fd662f7898c369cb21f09e"],
  [11096,"4eb3a04b3100398e9a4ed14dc92175cbb43bda64b398e9c767dddc99908f29e9","dc4d3d5521c7d5c489366241929fe55b4fa13d3cad131ae2d037501c6be6977f"],
  [11222,"a86be86e8758c4100b801abb09aa4cb5fe0c324f18f5a23bb95ca49fde276f35","53242ea19fc1620bb944c0d5839ea432e4f3031cba6161a854d3accb26239205"],
  [11224,"62f6f98740c9e3b62087a628c4a93076f330f2329de6af40142ce1671bbb7e1d","de9740d3add9f528895deebd9146942688f8de7fec4b907bb7ce432cbee91686"],
  [11478,"bf4a539bada9b37a922db00bb5a83bf55210843590a92ce646ede8d174b44ebf","abba17d55ede90b727781fb0b33e81a63592f83be11f4ca71d6107a10b706c44"],
  [7193,"6d9b4364cc675a3a081cb9ab31c6a7f0922c19bc3120ef666c11d45120807cfe","86a90a4a764581b18da4a76ba9e5d5d53cbede9d1373f60fdbff8d79a7721863"],
  [7220,"88df6be6fa9207899b7b972f154b5d824fe1fa7cfd60e33ea73666c15f68a959","f027f452c35bf868f5e08eb930308e784f27ddee0be7f4b58cd49906457f9b32"],
  [7247,"62597623fa441526af6213d716ef55dc47186317b9ea955b7dc99bdccd02c08e","0da9ad8d5a56dafb954cb3546f7e0d2b8810b18b37156ec181bc20cc0c0391b8"],
  [7276,"a4caa365e44e7314fe4a61079ad97b10cffbdb99123455a2a8d4948c26896836","a866a5078047fe3dd06429841641bd330e1a1280224b3bf2e6deeda512f147b8"],
  [7391,"26888db194ee3c348e989a1219d7a10365b364d8467cd861f29f2a944228f53c","3b61ecb984e7eb6b5065f032cd1de19fb7f13473af3135c6c51d2d3075271aee"],
  [7408,"61eeb564222ac58cb5767cbaa8457ce19ae8ee1122899b7e0de81dad5acfc746","999ae23f964471585e80248539e42df209b706f5e87aa90138abac799e817b44"],
  [7408,"a261dd25404419e1f412e6248e33b5ce2159441cddbb70a738ad27f89cfab451","ea6cbe76fe4010ce87abaff9bb854851f1ae4a8f4b3ce3e0c238bac54745c691"],
  [7408,"add14cc6e82b4f86c27db6b6c405d0df5025319554b20f01493bb0950f0d8ec2","c19c5f184a1a858491350697c20b17b15920c9462f3c9f2bf8699ccf54767ba9"],
  [7757,"76b954055e610e403e2929890b19e3375cf6ba29e211b1b485da0e7427438bf8","e9a4a3e4cff1c720d9b2214c0e4c25388fa0c71aadb0f652836dca42880aa709"],
  [7759,"85dd761368e18197f45879859e2dcd385374ed0531dfc634258a996702a3ffcd","7d77468f2eb1676253976a98ac35c133b51165ff5dad2fa62329f4120755ea77"],
];

const address=a=>"0x"+a.toString(16).toUpperCase();
function loaderSize(raw,base) {
  const size=u32(raw,base+8);
  if (u32(raw,base+4)!==base || size<64 ||
      u16(raw,base)!==crc16(raw.subarray(base+2,base+32)) ||
      u32(raw,base+12)!==0xffffff41 ||
      !equal(raw.subarray(base+16,base+27),ascii("LOADER.BIN\0"))) return false;
  return size;
}

async function retiredLoader(raw,base,end) {
  const size=loaderSize(raw,base), record=end-256;
  if (!size || base+size>record) return false;
  const cut=end-4096;
  const prefix=base+size>cut && blank(raw.subarray(cut,end));
  if (!prefix) {
    if (!blank(raw.subarray(base+size,record))) return false;
    if (!blank(raw.subarray(record,end))) {
      // stock_leave invalidates only the CRC16 of the 112-byte record.
      if (base===OTA) {
        const expected=new Uint8Array(112);
        expected.set([13,90,1,90,65,84],2);
        put32(expected,72,base);
        expected.set(ascii("ota-FM-1_015"),8);
        if (!equal(raw.subarray(record,record+112),expected) ||
            !blank(raw.subarray(record+112,end))) return false;
      } else if (!factoryRecord(raw,record,base,true)) return false;
    }
  }
  const hash=await sha256hex(raw.subarray(base+32,prefix ? cut : base+size));
  if (loaderBodies.some(([n,part,full])=>n===size && hash===(prefix ? part : full))) return true;
  if (base!==OTA || prefix) return false;
  // COMPUTE rewrites the outer header. Restore the canonical mkloader
  // envelope in RAM to reuse the installer's existing service SHA pins.
  const image=raw.slice(base,base+size);
  image.fill(0,0,32);
  put16(image,2,crc16(image.subarray(32)));
  put32(image,4,32);
  put32(image,8,size-32);
  image[12]=65;
  image.set(ascii("usb_hid_ota.bin"),16);
  put16(image,0,crc16(image.subarray(2,32)));
  return [...Object.values(serviceHashes),serviceSHA,usbSHA,previousSHA,backupSHA,previousBackupSHA]
    .includes(await sha256hex(image));
}

export async function directScratch(raw) {
  return blank(raw.subarray(OTA,END)) || await retiredLoader(raw,OTA,END);
}

// A later two-sector OTA can replace BB and erase BC, leaving only
// the first page of a previously canceled three-sector Factory service.
const factoryFirstPages=new Set([
  "11265:c54cb8fd9caf554d84b2f4651d06c447c060ea584420e5bc48d46ca64db265c1",
  "10881:3a7fdff78aebb80551dab7a46660a3584c7168af6702c9f997e9e81b55c8fd26",
  "11192:1e630e7053c6cfea6e1e88167b42f9a4fa55fefe6ce3f5341872bca3437bac65",
  "11020:1af9673e065e926f003e475d9e140dee87d3002ed67365d939fa5e232cdeae78",
  "11222:001914b5d135300e8407577304f9d2946cfcf877e1faa149f30104ef83d175ea",
  "11478:8d5dc91be90231fed0a50ec493e8311041e760e8f4aef353974ffbf82fad9483",
  "11224:10376d8b7d4da12acd5c4232c9897b30116d7f23ac1d923c1d5393860e9ac12b",
  "11096:da912eb7e18359825d33d42884233e45800e72db05587400bd940f719fdfbfd5",
  "11484:b03839558aa50c1cc4aa29c56178ab5949fb4271ababef2f6f0fd066f120832a",
  "11253:73bb3a51efc8fba5be0024127e3c622fe4c4bc8ece3f20c6732ed3857e4368df",
  "11484:f9b45a353bbf9708194a41bd41e4b805de869a67fc5021cbe200999204ad8c0e",
]);

export async function restartArea(raw) {
  const pages=[0xba000,0xbb000,0xbc000];
  const occupied=pages.filter(a=>!blank(raw.subarray(a,a+4096)));
  if (!occupied.length) return "empty";
  for (const a of occupied) {
    require(!pendingAt(raw,a+0xf00),"Active OTA request at "+address(a+0xf00)+". Resume the original operation.");
    require(!equal(raw.subarray(a,a+4),ascii("P4JR")),"Pending factory sound upload at "+address(a)+".");
  }
  require(!migrationStarted(raw,true),"Transaction pin or unknown data at 0xBCD00. Keep the original backup.");
  const saved=raw.subarray(0xbd000,0xbe000);
  const remaining=occupied.filter(a=>u32(saved,0)!==0x55aaaa55 || !equal(raw.subarray(a,a+4096),saved));
  if (!remaining.length) {
    calibration(raw,0xbd000);
    return "verified duplicate of RF journal at 0xBD000";
  }
  const base=remaining[0];
  if (base!==0xbc000 && await retiredLoader(raw,base,0xbd000))
    return "retired OTA loader at "+address(base);
  if (base===0xba000 && await retiredLoader(raw,0xbb000,0xbd000) &&
      factoryFirstPages.has(loaderSize(raw,base)+":"+await sha256hex(raw.subarray(base+32,0xbb000))))
    return "retired OTA loaders at 0xBA000 and 0xBB000";
  const rf=remaining.find(a=>u32(raw,a)===0x55aaaa55);
  require(!rf,"Protected RF journal at "+address(rf || base)+" differs from 0xBD000.");
  throw Error("Unknown restart data at "+occupied.map(address).join(", ")+". No automatic erase.");
}

async function checkLayoutJournal(raw,vm,allowMove) {
  require(vm===0xbd000 || (allowMove && [0xa3000,0xa5000].includes(vm)),
    "RF journal at 0x"+vm.toString(16).toUpperCase()+" cannot be moved on this route. Expected 0xBD000.");
  await restartArea(raw);
  for (const a of [0xa3000,0xa5000])
    require(await knownJournal(raw,a,vm),"Unrecognized journal at 0x"+a.toString(16).toUpperCase()+". Keep the original layout.");
}

// Local summary only. Never return record values, identifiers or raw sectors.
export async function layoutDiagnostics(bytes,version,offline=false,factoryService=null) {
  const raw=await verifiedArchive(bytes);
  const label=v=>v===23 ? "Modern (V23)" : "Legacy (V20)";
  let from, factoryVM, reason="";
  try {
    from=await knownHead(raw)===0x6000 ? 23 : 20;
    const profile=targetFor(from);
    if (await sha256hex(raw.subarray(0,profile.vm))===profile.imageSHA &&
        u32(raw,profile.vm)===0x55aaaa55) factoryVM=profile.vm;
  } catch (e) { reason=e.message; }
  const to=version || (from && 43-from);
  const locations=[...new Set([0xbd000,0xa3000,0xa4000,0xa5000,factoryVM])]
    .filter(a=>a && u32(raw,a)===0x55aaaa55).map(a=>"0x"+a.toString(16).toUpperCase());
  const status=fn=>{
    try { fn(); return "valid"; }
    catch (e) { reason ||= e.message; return "failed ("+e.message+")"; }
  };
  const rf=status(()=>checkRadio(raw,factoryVM)), bt=status(()=>checkBTIF(raw));
  let restart;
  try {
    if (factoryService) {
      factoryStage(raw,factoryService);
      restart="verified factory service";
    } else restart=await restartArea(raw);
  } catch (e) { restart=e.message; if (offline) reason ||= e.message; }
  const checks=[];
  if (offline && from && !factoryVM) {
    // Surface independent blockers together, even if BA..BC was rejected.
    const scratch=await directScratch(raw);
    checks.push("Primary OTA: "+(scratch ? (blank(raw.subarray(OTA,END)) ? "empty" : "retired loader") :
      "occupied or unknown (0xE0000–0xE4FFF)"));
    if (!scratch) reason ||= "Unrecognized primary OTA data.";
    if (from!==to) {
      checks.push("Settings: "+status(()=>settings(raw)));
      for (const a of [0xa3000,0xa5000]) {
        const vm=[0xbd000,0xa3000,0xa5000].find(i=>u32(raw,i)===0x55aaaa55);
        if (!await knownJournal(raw,a,vm)) {
          checks.push("Unrecognized journal at "+address(a));
          reason ||= "Check reserved VM sectors.";
        }
      }
    }
  }
  if (offline && !reason) {
    try {
      const {vm}=await directOriginal(bytes);
      if (!factoryVM && from!==to) {
        await inspectSource(raw,null,false,from===23,targetFor(from).start,true);
        await checkLayoutJournal(raw,vm,from===20 && to===23);
      }
    } catch (e) { reason=e.message; }
  }
  return ["Source: "+(from ? label(from) : "unknown"),"Target: "+(to ? label(to) : "unknown"),
    "Restart area: "+restart,...checks,
    "RF journal: "+(locations.join(", ") || "not found"),"RF checksums: "+rf,"BTIF: "+bt,
    "key_mac: "+(blank(raw.subarray(0xff000)) ? "empty" : "present"),
    reason && "Stopped: "+reason].filter(Boolean).join("\n");
}

// A stock OTA has already moved the VM and occupied BA–BC when its
// reader first responds. Keep the pre-OTA archive separate from Resume.
export async function directOriginal(bytes) {
  const raw=await verifiedArchive(bytes), chip=u32(bytes,8);
  const profile=targetFor(await knownHead(raw)===0x6000 ? 23 : 20);
  require(geometry(chip),"Unsupported NOR in Full Backup.");
  await restartArea(raw);
  noRequests(raw);
  let vm;
  if (await sha256hex(raw.subarray(0,profile.vm))===profile.imageSHA) {
    // Modern stock can keep its only VM below the COMPUTE journal slots.
    vm=backupHead(raw,profile.vm);
  } else {
    ({vm}=await readSnapshot(bytes,"",[]));
  }
  return {raw,chip,vm,rf:calibration(raw,vm)};
}

const sameRadio=(a,b)=>[106,107,108,187].every(key=>equal(a.get(key),b.get(key)));

export async function matchOriginal(original,archive) {
  const raw=await verifiedArchive(archive);
  require(original.chip===u32(archive,8),"Full Backup does not match the NOR chip.");
  require(sameRadio(original.rf,calibration(raw,backupHead(raw))),"Full Backup does not match RF calibration.");
  require(equal(original.raw.subarray(0xbe000,0xbf000),raw.subarray(0xbe000,0xbf000)),
    "Full Backup does not match BTIF.");
  require(equal(original.raw.subarray(0xff000),raw.subarray(0xff000)),
    "Full Backup does not match key_mac.");
}

// Reconstruct the same transaction from the original CNOR0001 on Resume.
// The service compares source CRCs before binding the transaction, then
// checks the pin and every protected sector on each retry.
export async function layoutPlan(archive,ufw,{image,bank,version,snapshot,sourceProduct}) {
  const raw=await verifiedArchive(archive), chip=u32(archive,8);
  const from=await knownHead(raw), modern=from===0x6000;
  const hash=await serviceForChip(ufw,chip);
  const factory=layoutFactories.some(id=>hash===serviceHashes[id]);
  if (factory) factoryStage(raw,ufw,sourceProduct);
  const services=modern ? [layoutModern,modern7,previousModern] : [layoutLegacy,legacy7,previousLegacy];
  const prepared=hash===serviceHashes[services[0]];
  require(geometry(chip) && (factory || services.some(id=>hash===serviceHashes[id])),
    "Wrong migration service or NOR geometry.");
  const {vm,layout}=await inspectSource(raw,ufw,factory,modern,from,prepared);
  require(layout!=="LIB5","Choose Restore Stock for this pedal’s native hardware profile.");
  const before=raw.slice(), target=raw.slice();
  const saved=raw.subarray(vm,vm+4096);
  if (!factory) {
    require(prepared || blank(raw.subarray(0xba000,0xbd000)),"Older service requires its original empty restart area.");
    await checkLayoutJournal(raw,vm,!snapshot && [layoutLegacy,legacy7].some(id=>hash===serviceHashes[id]));
    before.set(relocated(ufw,OTA,END-OTA),OTA);
  }
  target.fill(255,0xba000,0xbd000);
  if (snapshot) {
    const own=snapshot.raw;
    require(snapshot.layout!=="LIB5" && snapshot.expanded && !snapshot.staged && snapshot.jedec===chip &&
      libraryLayout(own) && blank(own.subarray(OTA,END)),"Choose the original direct COMPUTE LIB4 archive.");
    // Factory boot can append version-specific VM records. Preserve the
    // current journal locally and compare only authenticated RF records.
    const ownVM=backupHead(own);
    await checkLayoutJournal(own,ownVM,nativeStart(own)===0x4000);
    const originalRF=calibration(own,ownVM), currentRF=calibration(raw,0xbd000);
    require(sameRadio(originalRF,currentRF),
      "Radio calibration differs from this backup.");
    for (const [a,b] of [[0xbe000,0xbf000],[0xff000,0x100000]])
      require(equal(raw.subarray(a,b),own.subarray(a,b)),"Device identity differs from this backup.");
    target.set(own.subarray(0,0xba000));
    for (const a of [0xa3000,0xa5000]) {
      target.fill(255,a,a+4096);
    }
    target.set(own.subarray(0xbf000,0xfd000),0xbf000);
  } else {
    const profile=targetFor(version);
    require(image.length===profile.vm && await sha256hex(image)===profile.imageSHA,"Invalid stock image.");
    require(bank.length===253130 && crc32(bank)===0x178e91dc,"Incomplete factory sounds.");
    settings(raw);
    target.set(image);
    target.fill(255,profile.vm,0xbd000);
    target.set(saved,profile.vm);
    target.set(bank,0xbf000);
  }
  const start=await knownHead(target);
  require(start!==from || hash===serviceHashes[layoutFactory],"Layout unchanged. Use the native restore service.");
  noRequests(target);
  const pinOffset=prepared ? 2092 : 2080;
  const transfer=new Uint8Array(0x100000+pinOffset+32);
  if (snapshot) {
    transfer.set(target.subarray(0,0xa3000));
    transfer.set(target.subarray(0xa4000,0xa5000),0xa4000);
    transfer.set(target.subarray(0xa6000,0xba000),0xa6000);
  } else transfer.set(image);
  transfer.set(target.subarray(0xbf000,0xfd000),0xbf000);
  const meta=transfer.subarray(0x100000);
  meta.set(ascii(prepared ? "CLAY0002" : "CLAY0001"));
  put32(meta,8,chip);
  meta[20]=snapshot ? 1 : 0;
  meta[21]=Number(factory);
  put16(meta,22,start);
  sectorTable(meta.subarray(32),target);
  sectorTable(meta.subarray(1056),before);
  if (!factory) {
    // 008 retains every source CRC and appends the three alternate
    // CRCs. Resume on 006/007 still uses their original wire format.
    const alternate=relocated(ufw,0xba000,0x3000);
    for (let i=0;i<3;i++)
      put32(meta,(prepared ? 2080 : 1056+4*0xba)+4*i,crc32(alternate.subarray(i*4096,(i+1)*4096)));
  }
  const pin=await digestOf(new Uint8Array([...await digestOf(before),...await digestOf(target),meta[20]]));
  meta.set(pin,pinOffset);
  put32(meta,12,crc32(meta.subarray(32,1056)));
  put32(meta,16,crc32(pin));
  put32(meta,24,crc32(meta.subarray(1056,pinOffset)));
  put32(meta,28,crc32(meta.subarray(0,28)));
  return transfer;
}
