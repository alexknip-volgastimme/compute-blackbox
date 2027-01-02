// SPDX-License-Identifier: GPL-3.0-only
// Run with make lib6-writers. Real pinned packages and both C writers,
// synthetic physical identity, private library and Web MIDI transport.
import assert from "node:assert/strict";
import {execFileSync as run} from "node:child_process";
import {existsSync,readFileSync,writeFileSync} from "node:fs";
import {loadBuild,defaultVersion} from "../web/catalog.js";
import {encodeLibrary,readLibrary,expandPreset,pages6} from "../web/lib6.js";
import {deviceArchive,verifiedArchive} from "../web/recovery.js";
import {sha256hex,ufwEntries,crc16} from "../web/pxpkg.js";
import {crc32} from "../web/stock-assets.js";
import {packNamBank} from "../web/nam.js";
import {backupPlan,readSnapshot,transitionPlan,down6,currentService,checkNativeBackup} from "../web/stock-plan.js";
import {fetchService} from "../web/stock.js";
import {verifyTransition,recoverTransition} from "../web/transition.js";
import {makeBackup} from "../web/storage.js";
import {pack7,unpack7,UPGRADE,HS_QUERY,Updater,TIMING} from "../web/pxota.js?v=ota-1";

const read=path=>new Uint8Array(readFileSync(path));
globalThis.fetch=async path=>new Response(readFileSync("web/"+path));
const archive=async bytes=>deviceArchive({bytes,jedec:0x856014,sha256:await sha256hex(bytes)});
const ascii=s=>new TextEncoder().encode(s);
const view=b=>new DataView(b.buffer,b.byteOffset,b.byteLength);
const get=(b,i)=>view(b).getUint32(i,true);
const put=(b,i,n)=>view(b).setUint32(i,n,true);
const seal=b=>put(b,b.length-4,crc32(b.subarray(0,-4)));
const root="web/modules/pedal-effects-v1/";
const platform=read(root+"PLATFORM-v1.llfx"), id=0xdead0123;
const privateFx=platform.slice();
put(privateFx,12,id);put(privateFx,16,777);privateFx[6]=6;seal(privateFx);
const ir=read(root+"ir/Atlanta.llir");ir[6]=28;seal(ir);
const micro=new Uint8Array(68);
micro.set(ascii("MPU1"));put(micro,4,1);put(micro,8,id);micro.set(ascii("Personal"),24);seal(micro);
const nam=packNamBank(read(root+"NAM-DUAL.llfx"),[{name:"Custom",weights:Array(1871).fill(0)}]);
function objects(fx=privateFx) {
  const files=new Map();
  for (const [file,kind] of [[platform,0],[fx,0],[ir,1],[micro,2],[nam,0]]) {
    const entry=new Uint8Array(20);
    const key=kind===1 ? 1+file[6] : kind===2 ? 1 : get(file,12);
    put(entry,0,key);put(entry,4,kind ? 1 : get(file,16));entry[11]=kind<<6;
    entry.set(file.slice(-4),12);view(entry).setUint16(16,file.length,true);
    files.set(kind+"/"+key,{entry,file,i:files.size*2});
  }
  return files;
}
function bank(index) {
  const positions=Array.from({length:40},(_,i)=>{
    const p=new Uint8Array(736);
    p.set([1,30,0,2]);put(p,32,id);put(p,56,0xcafe1234); // missing dependency
    p.set([8,65+i%26,89,52],52);p[444]=i+1;
    p.set([1,0,2,0,3,0,1,0],416);p[424]=i%4;p[427]=80;
    p[432]=0xb0;p[435]=120;p[700]=index;p[732]=1;
    return p;
  });
  if (index===3) positions[39][424]=0;
  return {name:index?"My bank "+index:"DEFAULT",uid:index+1,index,selected:index===3?39:35-index,positions};
}
const banks=[bank(0),bank(3),bank(7)];
const logical={banks,active:4,files:objects(),work:{preset:banks[1].positions[32].slice(),origin:32,dirty:1}};
logical.work.preset[444]=99;
function application(raw,pkg) {
  const app=ufwEntries(pkg.image).find(e=>e.type===0), start=pkg.profile==="Modern"?0x6000:0x4000;
  raw.set(pkg.image.subarray(app.off+start,app.off+app.len),start);
  return raw;
}
function fixture(modern) {
  const raw=new Uint8Array(run("python3",["-c",
    'import sys;sys.path.insert(0,"tests");from rom_recovery import fixture;sys.stdout.buffer.write(fixture('+(modern?"0x41740":"0x43740")+'))'],{maxBuffer:2<<20}));
  const mac=Uint8Array.of(10,11,12,13,14,15);
  raw.set([crc16(mac)&255,102,96,0,...mac],0xbe000);
  raw.fill(42,0xff000);
  put(raw,0x9a000,0x43540001);
  raw.set(ascii("Bluetooth journal"),0x9a004);
  raw.set([77,73,68,49,1,7,8,9,10,11,12,13,3,0,0,0,1,0,0,0],0x9af00);
  seal(raw.subarray(0x9af00,0x9af18));
  raw.set([...ascii("MEQ1"),0,6,12,48,7,5,4,3,45,6,10,8,7,10,4,2],0x9afd8);
  seal(raw.subarray(0x9afd8,0x9aff0));
  return raw;
}
function checkData(raw,plan) {
  const live=readLibrary(plan.target,"LIB6");
  assert.equal(live.active,4);
  assert.deepEqual(plan.missing,["0xcafe1234"]);
  assert.deepEqual(live.work.preset,expandPreset(logical.work.preset));
  assert.equal(live.work.dirty,1);assert.equal(live.work.origin,32);
  for (const [i,b] of banks.entries()) {
    const after=live.banks[i];
    for (const k of ["uid","index","name","selected"]) assert.equal(after[k],b[k]);
    assert.deepEqual(after.positions,b.positions.map(expandPreset));
  }
  for (const [key,o] of logical.files) {
    assert.equal(live.files.get(key).i,o.i);
    assert.deepEqual(live.files.get(key).file,o.file);
  }
  const prefs=raw.slice(0x9a000,0x9b000);
  prefs.set([...ascii("MEQ2"),6,12,18,48,7,11,10,9,45,6,16,14,13,10,4,2],0xfd8);
  seal(prefs.subarray(0xfd8,0xff0));
  assert.deepEqual(plan.target.slice(0x9a000,0x9b000),prefs);
  for (const s of [163,165,186,187,188,189,190,223,230,238,239,253,254,255])
    assert.deepEqual(plan.target.slice(s*4096,s*4096+4096),raw.slice(s*4096,s*4096+4096));
  verifyTransition(plan.target,plan,"LIB6");
}
function writer(modern,raw,ufw,plan,target) {
  const dir="build/lib6-test/", exe=dir+(modern?"downmodern":"downv4");
  const files=[raw,ufw,plan.transfer,target].map((data,i)=>{
    const path=dir+"upgrade-"+i;writeFileSync(path,data);return path;
  });
  const cut=dir+"upgrade-cut";
  run(exe,files,{env:{...process.env,UNIFIED_CUT:cut},stdio:"inherit"});
  return read(cut);
}
let pedal;
for (const modern of [false,true]) {
  const target=await loadBuild(defaultVersion,modern);
  const service=currentService(down6[+modern]), ufw=await fetchService(service);
  const initial=fixture(modern);
  for (const [version,previous=0] of [["0.8.6-lib6"],["0.8.7-switching"],["0.8.8"],["0.8.9"],["0.8.9",1],["0.8.9",2]]) {
    const source=await loadBuild(version,modern,previous);
    const raw=application(encodeLibrary(initial,logical,"LIB6").target,source);
    const bytes=await archive(raw);
    const unavailable=()=>assert.fail("Recovery requested the source firmware");
    assert.equal(await checkNativeBackup(bytes,unavailable),version);
    if (version==="0.8.9" && !previous) {
      const changed=raw.slice();
      changed[0x53fff]^=1; // Preserve the published identity and reseal the archive.
      await assert.rejects(checkNativeBackup(await archive(changed),unavailable),/verified recovery package/);
    }
    const plan=await transitionPlan(bytes,bytes,ufw,target);
    assert.equal(plan.source.build,source.build);
    assert.deepEqual([...plan.transfer.slice(0x100018,0x10001c)],[3,6,6,modern?6:4]);
    checkData(raw,plan);
    assert.deepEqual(await verifiedArchive(bytes),raw);
    if (version==="0.8.9") {
      const after=await archive(plan.target);
      const rollback=await backupPlan(await readSnapshot(bytes,"",[]),after,ufw);
      if (!process.env.PLAN_ONLY) {
        const interrupted=writer(modern,raw,ufw,plan,plan.target);
        if (!previous) {
          if (!modern) pedal={source,raw,ufw,plan,target,service,interrupted,bytes};
          const base="build/lib6-test/"+target.profile;
          for (const [name,data] of Object.entries({raw,interrupted,transfer:plan.transfer,target:plan.target}))
            writeFileSync(base+"."+name,data);
          if (existsSync("build/host/lib6-store")) run("build/host/lib6-store",[base+".target"],{stdio:"inherit"});
        }
        const cut=await archive(interrupted);
        const retry=await transitionPlan(bytes,cut,ufw,target,undefined,true);
        assert(retry.resume);assert.deepEqual(retry.transfer,plan.transfer);
        writer(modern,plan.target,ufw,rollback,raw);
      }
    }
    console.log("PASS",target.profile,source.build,"→",target.build,"all banks, files, work and settings");
  }
}

// Reproduce the old per-object export failures, including the cached
// incompatibility flag that 0.8.9 reports as FX_DAMAGED on the next read.
for (const [status,name] of [[6,"FX_MODE"],[2,"FX_ABI"],[9,"FX_DAMAGED"]]) {
  const entry=new Uint8Array(33);
  entry.set(platform.slice(12,20));entry[8]=1;entry[12]=status===9 ? 2 : 0;
  entry.set(ascii("PLATFORM"),13);
  const responses={43:[0,0,0,0,1,0,0,0,144,...ascii("0.8.9"),0],
    32:[1,0,0,0,40,0,0,0,0,0,255,0],5:entry,12:[],35:ascii("Audio mode rejected")};
  const link={exchange:async ([op])=>op===44 ? Uint8Array.of(status) : Uint8Array.of(0,...responses[op])};
  await assert.rejects(makeBackup(link,()=>{}),new RegExp("STORAGE_READ PLATFORM .*"+name));
}
console.log("PASS legacy STORAGE_READ reports operation, resource and original error code");

async function failures({source,raw,ufw,target,plan,bytes,interrupted}) {
  const preview=async data=>{
    const snapshot=await archive(data);
    return transitionPlan(snapshot,snapshot,ufw,target);
  };
  const make=items=>application(encodeLibrary(raw,items,"LIB6").target,source);
  const damaged=raw.slice();
  damaged[pages6[plan.logical.owners.indexOf(3)]*4096+128]^=1;
  await assert.rejects(preview(damaged),/PLATFORM.*dead0123.*777.*CRC32/i);
  const newer=privateFx.slice();newer[6]=7;seal(newer);
  await assert.rejects(preview(make({...logical,files:objects(newer)})),/PLATFORM.*dead0123.*777.*ABI 1.7/i);
  const latency=privateFx.slice();
  const payload=Math.ceil((68+24*latency[32]+get(latency,64))/16)*16;
  latency.set(ascii("LLFX-LATENCY-R0\x01"),payload);latency.fill(0,30,32);seal(latency);
  await assert.rejects(preview(make({...logical,files:objects(latency)})),/dynamic latency/);
  const badMicro=objects(), record=micro.slice();
  put(record,8,0);seal(record);badMicro.get("2/1").file=record;
  badMicro.get("2/1").entry.set(record.slice(-4),12);
  await assert.rejects(preview(make({...logical,files:badMicro})),/Micro Preset/);
  const files=new Map();
  for (let i=0;i<60;i++) {
    const file=platform.slice(),entry=objects().get("0/"+get(platform,12)).entry;
    put(file,12,id+i);seal(file);put(entry,0,id+i);entry.set(file.slice(-4),12);
    files.set("0/"+(id+i),{entry,file,i});
  }
  const full=n=>make({...logical,files,banks:Array.from({length:n},(_,i)=>bank(i))});
  const packed=await preview(full(5));
  assert.equal(packed.logical.files.size,60);
  assert(packed.free<12);
  await assert.rejects(preview(full(8)),/Cannot place all objects.*pages/);
  await assert.rejects(transitionPlan(bytes,bytes,ufw,await loadBuild(defaultVersion,true)),/profile/);
  await assert.rejects(transitionPlan(bytes,bytes,ufw,{...target,build:source.build}),/identity/);
  const swapped=interrupted.slice();swapped[0xff020]^=1;
  await assert.rejects(transitionPlan(bytes,await archive(swapped),ufw,target,undefined,true),/identity|protected/i);
  for (const pos of [0x9a000,0x9afdc,0xbe004,0x54000,0x12000]) {
    const bad=plan.target.slice();bad[pos]^=1;
    assert.throws(()=>verifyTransition(bad,plan,"LIB6"));
  }
  console.log("PASS full library, insufficient space, identity, checksums, target compatibility and readback");
}

// Exercise the public installer entry point. The real C writer above
// supplies the pending transaction, including its partially written NOR.
async function install({source,raw,ufw,plan,target,service,interrupted,bytes}) {
  const html=readFileSync("web/index.html","utf8");
  const elements=new Map([...html.matchAll(/ id="([^"]+)"/g)].map(([,id])=>[id,{
    textContent:"",style:{},files:[],querySelector(){return {};},replaceChildren(){},append(){}
  }]));
  const el=id=>elements.get(id);
  const folder=new Map();
  let fault,live,build,stages,writes,opens;
  folder.getFileHandle=async(name,{create}={})=>{
    if (folder.has(name)) return folder.get(name);
    assert(create);
    let blob;
    const handle={kind:"file",name,getFile:async()=>blob,createWritable:async()=>({
      write(data){blob=new Blob([fault==="disk" ? data.slice(1) : data]);},close(){}
    })};
    folder.set(name,handle);return handle;
  };
  globalThis.document={getElementById:el,addEventListener(){}};
  globalThis.window={location:{search:""},addEventListener(){},showDirectoryPicker:async()=>folder};
  globalThis.location=window.location;
  globalThis.Option=class {};
  globalThis.confirm=()=>true;
  const input={id:"in",state:"connected",name:"USB-Midi",connection:"open",open(){}};
  const unexpected=[];
  const output={...input,id:"out",send(frame) {
    const send=(head,body)=>input.onmidimessage({data:[240,...pack7([...head,...body,
      ~body.reduce((sum,n)=>sum+n,0)&255]),247]});
    if (frame===UPGRADE) return;
    if (frame===HS_QUERY)
      return send([0,89,17,27,0,0],ascii((build?.product||service).padEnd(27,"\0")));
    const header=unpack7(frame.slice(1,-1)).slice(6,13);
    const op=header[0],page=header[5]+256*header[6];
    function reply(data=[],status=0) {
      const body=[...header,status,...data];
      send([0,89,73,body.length&255,body.length>>8,0],body);
    }
    if (op===9) return reply(!build ? [16,0,0,0,0,0,64] : page===0 ? [16,255,1,255,255,255,255] :
      ascii(["COMPUTE",build.version,build.profile,"LIB6",build.llfxAbi,build.build].join("|")));
    if (op===35 && page===4) {
      const state=new Uint8Array(132);state[25]=8;state[16]=39;state[131]=fault==="dirty"?128:0;
      state[17]=fault==="scene"?2:0;put(state,53,id);
      return reply(state);
    }
    if (op!==61) {unexpected.push(op);return reply([],1);}
    if (page===65535) {
      opens++;
      if (build===source && fault==="audio") return reply([],6);
      return reply([20,96,133,0,0,0,16,0,...(build?[]:[4])]);
    }
    if (page===65534) {
      if (build===source && fault==="lostClose") throw Error("USB disconnected");
      return reply([],build && fault==="close" ? 6 : 0);
    }
    if (build) {
      if ((fault==="lost" || build===target && fault==="reboot") && page===455) throw Error("USB disconnected");
      const at=(page%8192)*128;
      return reply(live.subarray(at,at+128));
    }
    if (page<2048) return reply(live.subarray(page*512,page*512+512));
    const sum=new Uint8Array(4),at=(page-2048)*4096;
    put(sum,0,crc32(live.subarray(at,at+4096)));reply(sum);
  }};
  const access={inputs:new Map([[input.id,input]]),outputs:new Map([[output.id,output]])};
  Object.defineProperty(navigator,"requestMIDIAccess",{value:async()=>access});
  Object.assign(TIMING,{afterUpgrade:0,afterStep1:0,afterWrite:0,backWait:50,loaderWait:50});
  Updater.prototype.serve=async function(link,image) {
    assert.deepEqual(image,ufw);++stages;
    live=raw.slice();live.set(interrupted.subarray(0xe0000,0xe5000),0xe0000);
    live.fill(255,0xe3d00,0xe3d40);
    build=null;return {finished:true};
  };
  Updater.prototype.write=async function(dev,data,progress) {
    assert.deepEqual(data,plan.transfer);++writes;
    progress(0,2700);
    if (fault==="cut") {
      live=interrupted;return {finished:false,lost:true};
    }
    build=target;live=plan.target.slice();return {finished:true};
  };
  await (await import("../web/installer.js")).ready;
  const msg=()=>el("msg").textContent, logs=()=>el("log").textContent;
  async function attempt(reason) {
    folder.clear();build=source;live=raw;fault=reason;stages=writes=opens=0;
    el("log").textContent="";
    await el("connect").onclick();
    assert(!el("install").disabled,msg());
    await el("install").onclick();
    assert.deepEqual(unexpected,[]);
  }
  for (const [reason,expected] of [["dirty",/Save your edited/],["scene",/scene is still in RAM/],
    ["lost",/NOR_READ 455/],["disk",/did not verify/],["lostClose",/NOR_CLOSE.*Verified backup: yes/]]) {
    await attempt(reason);
    assert.match(msg(),expected);
    assert.equal(stages+writes,0);
    if (reason==="dirty") assert.equal(opens,0);
  }
  await attempt("close");
  assert.match(msg(),/Completed.*NOR_CLOSE.*FX_MODE/);
  assert.match(logs(),/0xcafe1234/);
  for (const stage of ["Backing up device","Verifying backup","Checking compatibility","Checking available space",
    "Updating COMPUTE","Restoring user data","Verifying installation"]) assert(logs().includes(stage),stage);
  const original=async()=>{
    const handle=[...folder.values()].find(h=>h.name.endsWith(".compute-device") && !h.name.includes(".staged."));
    return new Uint8Array(await (await handle.getFile()).arrayBuffer());
  };
  assert.deepEqual(await original(),bytes);assert.equal(writes,1);
  await attempt("reboot");
  assert.match(msg(),/Installation written.*NOR_READ 455.*Verify upgrade/);
  assert(!el("verify-upgrade").hidden);
  fault="";
  const verify=async data=>el("upgrade-file").onchange({target:{files:[new Blob([data])]}});
  await verify(bytes);
  assert.match(el("storage-status").textContent,/Verified firmware/);
  const wrong=raw.slice();wrong[0xff020]^=1;
  await verify(await archive(wrong));
  assert.match(el("storage-status").textContent,/Operation stopped/);
  assert.equal(writes,1);assert.equal(stages,1);
  await attempt("audio");
  assert.match(msg(),/Completed/);
  assert.match(logs(),/NOR_OPEN.*FX_MODE/);
  assert([...folder.keys()].some(n=>n.endsWith(".staged.compute-device")));
  assert.deepEqual(await original(),bytes);assert.equal(writes,1);
  await attempt("cut");
  assert.match(msg(),/Migration interrupted/);
  assert(!el("resume").disabled);
  await assert.rejects(recoverTransition(new Map(),await archive(live),ufw,target),/original verified/);
  fault="";
  await el("resume").onclick();
  assert.match(msg(),/Completed/);
  assert.equal(stages,1);assert.equal(writes,2);
  assert.deepEqual(await original(),bytes);assert.deepEqual(unexpected,[]);
  console.log("PASS Install and Resume, USB loss, DMA8, RAM edits, disk readback, NOR_OPEN/CLOSE, no STORAGE_INFO or STORAGE_READ");
}
if (pedal) {
  await failures(pedal);
  const fetchFile=globalThis.fetch,requests=[];
  globalThis.fetch=async path=>{
    if (!path.includes("/firmware/0.8.9/")) return fetchFile(path);
    requests.push(path);
    return new Response(null,{status:503});
  };
  await install(pedal);
  assert.deepEqual(requests,[],"Install and Resume must not fetch the old release");
}
