// SPDX-License-Identifier: GPL-3.0-only
// Exercise the deployed catalog and the browser's connect/install boundary offline.
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { once } from "node:events";
import { readFile, readdir } from "node:fs/promises";
import { loadBuild, defaultVersion, previousVersion, installerChoices, installerVersion, installerChannel, recoveryVersions } from "../web/catalog.js";
import { Link, Updater, TIMING, UPGRADE, pack7, unpack7 } from "../web/pxota.js?v=ota-1";
import { pinnedUpdater } from "../web/stock-midi.js?v=background-ota-1";
import { crc16, ufwEntries } from "../web/pxpkg.js?v=lib5-1";
import { crc32 } from "../web/stock-assets.js?v=native-5";
import {readLibrary} from "../web/lib6.js";
import {lib6Factory,currentService} from "../web/stock-plan.js?v=ota-1";

const root = new URL("../web/", import.meta.url);
// A background tab can defer short JavaScript timers while MIDI still arrives.
{
  const input={state:"connected"};
  const output={state:"connected",send(frame) {
    replies.push(unpack7(frame.slice(1,-1)).slice(14,-1));
    if (replies.length<requests.length) queueMicrotask(()=>request(...requests[replies.length]));
  }};
  const link=new Link(input,output);
  const updater=pinnedUpdater(new Updater({inputs:new Map(),outputs:new Map()}),{input,output});
  const requests=[[0,2],[2,2],[0xf0000000,8]], replies=[];
  function request(addr,len) {
    const body=[0,89,48,8,0,0,0,addr&255,addr>>>8&255,addr>>>16&255,addr>>>24,len,0,0];
    body.push(~body.slice(6).reduce((sum,byte)=>sum+byte,0)&255);
    input.onmidimessage({data:[240,...pack7(body),247]});
  }
  const setTimeout=globalThis.setTimeout;
  globalThis.setTimeout=(callback,ms,...args)=>setTimeout(callback,Math.max(ms,1000),...args);
  try {
    queueMicrotask(()=>request(...requests[0]));
    const result=await Promise.race([
      updater.serve(link,Uint8Array.of(10,20,30,40),0xf0000000,TIMING.step2Idle),
      new Promise(resolve=>setImmediate(resolve)),
    ]);
    assert.deepEqual(result,{served:2,finished:true},"OTA blocks must be sent without waiting for a background timer");
    assert.deepEqual(replies,[[10,20],[30,40],[...new TextEncoder().encode("success"),0]]);
  } finally {
    globalThis.setTimeout=setTimeout;
    link.close();
  }
}

globalThis.fetch = async path => new Response(await readFile(new URL(path, root)));
for (const version of ["m6-store-02", "m6-store-01", "m5-dma16-01", "m5-dma32-01", "m5-dma64-01", "m5-kentaur-01", "m4-route-02", "m4-chain-01", "m3-core-04", "m3-core-03", "m3-core-02", "m3-core-01", "0.1.0", "0.2.0", "0.2.1", "0.2.2"]) {
  const build = await loadBuild(version);
  assert.equal(build.product, version === "m6-store-02" ? "BlackBox_972" : version === "m6-store-01" ? "BlackBox_971" : "BlackBox_970");
  assert.ok(build.label.includes(version));
}
assert.equal((await loadBuild("m9-ble-isolate-01")).label, "COMPUTE 0.2.2 m9-ble-isolate-01");
const archivedTrials=["0.7.15-ble","0.7.14-ble","0.7.13-ble","0.7.12-ble","0.7.11-ble","0.7.10-ble","0.7.7-memory"];
const defaultBuild=defaultVersion, previousBuild="0.4.5";
const hardwareDspBuild="0.5.0-alpha.hwdsp.1", rollbackVersion="0.5.0-blefix";
const previousRelease="0.8.0-alpha", previousPublic="0.5.2-dma3";
const header=await readFile(new URL("../firmware/core/version.h", root),"utf8");
const development=header.match(/#define COMPUTE_VERSION "([^"]+)"/)[1];
// Both the source checkout and the staged release must verify offline.
const releases=await readdir(new URL("firmware/",root));
const published=["0.9.9","0.9.9-alpha","0.9.7","0.9.6"].filter(version=>releases.includes(version));
const rollback="0.9.4";
const devBuild=installerChoices.current;
const persisted=new Map([["compute.installation-statistics","off"]]);
globalThis.localStorage={getItem:k=>persisted.get(k)??null,setItem:(k,v)=>persisted.set(k,v),removeItem:k=>persisted.delete(k)};
assert.equal(installerChoices.previous,defaultBuild);
assert.notEqual(devBuild,defaultBuild);
assert(releases.includes(devBuild));
assert.equal(installerVersion(null),installerChoices.previous);
assert.equal(installerVersion(devBuild),devBuild);
assert.deepEqual([defaultBuild,previousVersion],published.slice(0,2));
assert.equal(installerVersion(development),releases.includes(development) ? development : defaultBuild);
for (const version of [defaultBuild,previousVersion,"0.9.6",rollback]) {
  assert.equal(installerVersion(version),version);
  assert(recoveryVersions.includes(version));
}
assert(!recoveryVersions.includes("0.9.5"));
for (const modern of [false,true,null]) for (const previous of [0,1])
  await assert.rejects(loadBuild("0.9.5",modern,previous),/Withdrawn/);
for(const modern of [false,true]) {
  const active=await loadBuild(defaultBuild,modern);
  const second=await loadBuild(previousVersion,modern);
  assert.equal(second.product,active.product);
  assert.equal(second.layout,"LIB6");
  assert.equal(second.llfxAbi,active.llfxAbi);
  const prior=await loadBuild(rollback,modern);
  assert.equal(prior.build,"e15353f4ad16");
  assert.equal((await (await loadBuild(rollback,null)).packageFor(modern)).sha256,prior.sha256);
  assert.equal((await loadBuild("0.9.7",modern)).build,"f58d71c80fea");
  const named=await loadBuild("0.9.6",modern);
  assert.equal(named.build,"3e565ae0a852");
  const original=await loadBuild("0.9.6",modern,1);
  assert.equal(original.build,"f6224d7764ba");
  assert.notEqual(named.sha256,original.sha256);
  await assert.rejects(loadBuild("0.9.6",null,1),/factory release/);
  await assert.rejects(loadBuild("0.9.6",modern,2),/archived build/);
  assert.equal((await (await loadBuild("0.9.6",null)).packageFor(modern)).sha256,named.sha256);
  assert.equal((await loadBuild("0.9.5-fix",modern)).build,"d3de6d7ed4eb");
  assert.equal((await loadBuild("0.9.3",modern)).build,"d73a80a405f0");
  assert.equal((await loadBuild("0.9.3",modern,1)).build,"b7e06875a5f1");
  assert.equal((await loadBuild("0.9.1",modern)).build,"b5342d6d7c21");
  assert.equal((await loadBuild("0.9.0",modern)).build,"fdff3aca66b8");
  assert.equal(active.llfxAbi,"1.6");
  assert.equal(active.profile,modern?"Modern":"Legacy");
  assert.equal(active.product,modern?"BlackBox_977":"BlackBox_976");
  assert.equal((await (await loadBuild(defaultBuild,null)).packageFor(modern)).sha256,active.sha256);
}
await assert.rejects(loadBuild("0.7.8"),/Unknown COMPUTE build/);
assert.equal((await loadBuild("0.7.6")).layout,"LIB5");
assert.equal((await loadBuild("0.6.1-parallel")).layout,"LIB5");
assert(!(await readdir(new URL("firmware/",root))).includes("0.6.0-parallel"));
for (const modern of [false,true]) await assert.rejects(loadBuild("0.6.0-parallel",modern),/Unknown COMPUTE build/);
const previous="0.8.6-lib6";
const experimental="0.8.7-switching";
for (const version of [defaultBuild,previous,experimental]) for (const modern of [false,true]) {
  const lib6=await loadBuild(version,modern);
  assert.equal(lib6.layout,"LIB6");
  if (version===experimental) assert.equal(lib6.build,"d3ae06b6b235");
  assert.equal(lib6.profile,modern ? "Modern" : "Legacy");
  assert.equal(lib6.product,modern ? "BlackBox_977" : "BlackBox_976");
}
const memoryPair=await Promise.all([loadBuild("0.7.7-memory"),loadBuild("0.7.7-memory",true)]);
assert.deepEqual(memoryPair.map(build=>build.profile),["Legacy","Modern"]);
assert.equal(memoryPair[0].build,memoryPair[1].build);
assert.equal((await loadBuild("m12-dma-live-04")).product, "BlackBox_972");
const current = await loadBuild(defaultBuild);
{
  const ota=await import("../web/ota-recovery.js");
  const to=await loadBuild(devBuild);
  const app={inputId:"a",outputId:"b",id:{text:to.product},
    firmwareInfo:{...current,abi:current.llfxAbi},ota:{uid:123,state:0,flags:7}};
  const r=ota.begin(app,to);
  const d={inputId:"c",outputId:"d",id:{text:"ota-OpenPocket_906"}};
  const {crc,diagnostic}=ota.loaderData(to);
  assert(diagnostic);
  const link={exchange:async()=>Uint8Array.of(0,1,1,123,0,0,0,crc&255,crc>>8,...new TextEncoder().encode(to.build))};
  await assert.rejects(ota.inspectLoader(link,d,current,r),/exact original/);
  await assert.rejects(ota.inspectLoader(link,d,{...to,sha256:"0".repeat(64)},r),/exact original/);
  await assert.rejects(ota.inspectLoader(link,d,to,{...r,uid:321}),/identity/);
  assert.throws(()=>ota.begin(app,to),/pending/);
  assert(ota.inspectApp(app,to,r).cancel);
  assert(!ota.inspectApp({...app,ota:{state:4,uid:123}},to,r).cancel);
  const late=await ota.inspectLoader(link,d,to,r);
  assert.deepEqual(late.loader,["c","d"]);
  const ambiguous={...link,close(){}};
  const writer={write(){assert.fail("ambiguous device");}};
  ota.guard(writer,to,late,()=>{throw Error("ambiguous");});
  await assert.rejects(writer.write({...d,link:ambiguous},to.image),/ambiguous/);
  assert.deepEqual(ota.pending(),late);
  persisted.delete("compute.ordinary-ota.v1");
}
assert.equal(current.product,"BlackBox_976");
assert.equal(current.layout,"LIB6");
assert.equal((await loadBuild(rollbackVersion)).layout,"LIB4");
assert.equal((await loadBuild(rollbackVersion,true)).product,"BlackBox_975");
assert.equal(current.firmware,"COMPUTE");
assert.equal(current.label,"COMPUTE "+defaultBuild);
const modern=await loadBuild(defaultBuild,true);
assert.equal(modern.label,current.label);
for (const isModern of [false,true]) for (const [i,id] of [[1,"d6abd858b1d0"],[2,"120b31202a92"]]) {
  const archived=await loadBuild("0.8.9",isModern,i);
  assert.equal(archived.build,id);
  assert.equal(archived.version,"0.8.9");
  assert.equal(archived.product,isModern ? modern.product : current.product);
  assert.notEqual(archived.sha256,(isModern ? modern : current).sha256);
}
assert.equal(modern.product,"BlackBox_977");
assert.equal(modern.profile,"Modern");
assert.equal(current.profile,"Legacy");
assert.equal(current.build,modern.build);
assert.match(current.build,/^[a-f0-9]{12,40}$/);
assert.notEqual(current.sha256,modern.sha256);
if (hardwareDspBuild) {
  const legacyDiagnostic=await loadBuild(hardwareDspBuild);
  const modernDiagnostic=await loadBuild(hardwareDspBuild,true);
  assert.equal(legacyDiagnostic.product,"BlackBox_974");
  assert.equal(modernDiagnostic.product,"BlackBox_975");
  assert.equal(legacyDiagnostic.build,modernDiagnostic.build);
  assert.match(modernDiagnostic.displayLabel,/Hardware DSP/);
}
const previousModern=await loadBuild(previousBuild,true);
assert.equal(previousModern.product,"BlackBox_975");
assert.equal(previousModern.selection,previousBuild);
assert.equal((await loadBuild("m9-ble-02")).label, "COMPUTE 0.2.2 m9-ble-02");
assert.equal((await loadBuild("m9-ble-01")).label, "COMPUTE 0.2.2 m9-ble-01");
assert.equal((await loadBuild("m3-gate-01")).label, "COMPUTE 0.2.2 m3-gate-01");
assert.equal((await loadBuild("bench-perf-48000-64")).label, "COMPUTE 0.2.2 bench-perf-48000-64");
await assert.rejects(loadBuild("bench-trace-48000-16"));
const original = globalThis.fetch;
for (const ext of ["json", "fwsc"]) {
  globalThis.fetch = async path => {
    const bytes = new Uint8Array(await (await original(path)).arrayBuffer());
    if (path.endsWith(ext)) bytes[0] ^= 1;
    return new Response(bytes);
  };
  await assert.rejects(loadBuild("m5-kentaur-01"), /SHA-256/);
}
const packages=[];
const trackPackage = globalThis.fetch = async path=>{
  if (String(path).endsWith("workers.dev/event")) return new Response(null,{status:204});
  if (String(path).endsWith(".fwsc")) packages.push(path);
  return original(path);
};

const html = await readFile(new URL("index.html", root), "utf8");
const pageElements=source=>new Map([...source.matchAll(/ id="([^"]+)"/g)].map(([,id]) => [id, {
  style:{},files:[],querySelector(){return {};},
  replaceChildren(...items) {this.options=items;},
  append(item) {this.options.push(item);}
}]));
let elements=pageElements(html);
const el = id => { assert.ok(elements.has(id), id); return elements.get(id); };
globalThis.document = { getElementById: el, addEventListener() {} };
// An old public link opens the current installer.
globalThis.window = { location: { search: "?version=0.8.3-fix" }, addEventListener() {}, setInterval() {} };
globalThis.location = window.location;
el("basic-modules").checked = /\bchecked\b/.test(html.match(/<input[^>]+id="basic-modules"[^>]*>/)[0]);
globalThis.Option = class { constructor(text, value) { this.text = text; this.value = value; this.style = {}; } };
let requested, identified, installs = 0;
const input = { state:"connected",id: "in", name: "USB-Midi", open() {} };
const output = { state:"connected",id: "out", name: input.name, open() {} };
const access = {inputs: new Map([[input.id, input]]), outputs: new Map([[output.id, output]])};
const frames = [];
let capabilities = 143, identity=null;
let rejectCommit = false, installed = false;
const recorded = [0x4e,0x4f,0x4c,0x4b, 6,0,0,0, 1,0,0,0, 0, ...new TextEncoder().encode("KENTAUR"), ...Array(13).fill(0)];
output.send = frame => {
  let reply;
  if (frame.length === 10 && frame[7] === 0x40) {
    reply = new Array(34).fill(0);
    reply.splice(1, 3, 0x59, 0x11, 27);
    reply.splice(6, identified.id.text.length, ...new TextEncoder().encode(identified.id.text));
    reply[33]=~reply.slice(6,33).reduce((a,b)=>a+b,0)&255;
  } else {
    const d = unpack7(frame.slice(1, -1));
    assert.deepEqual(d.slice(0, 3), [0, 0x59, 0x48]);
    frames.push(d);
    const body = [...d.slice(6,13), Number(rejectCommit && d[6] === 3)];
    if (d[6] === 9) {
      if (d[11]===1 && identity) body.push(...new TextEncoder().encode(identity));
      else if (identity) body.push(16,255,0,255,255,255,255);
      else body.push(16,capabilities,0,capabilities===143 ? 1 : 0);
    }
    if (d[6] === 43) body.push(0,0,0,0,1,0,0,0,144,...new TextEncoder().encode(current.version+" "+current.build),0);
    if (d[6] === 4) installed = true;
    if (d[6] === 6) installed = false;
    if (d[6] === 5 && installed) body.push(...recorded);
    reply = [0, 0x59, 0x49, body.length, 0, 0, ...body, ~body.reduce((a, b) => a + b, 0) & 255];
  }
  input.onmidimessage({data: [0xf0, ...pack7(reply), 0xf7]});
};
Object.defineProperty(navigator, "requestMIDIAccess", {value: async args => { requested = args; return access; }});
Updater.prototype.identify = async () => identified;
Updater.prototype.installOn=async({link},image,product,step)=>{
  link.close();
  step("reboot");
  installs++;
  identity=`COMPUTE|${current.version}|Legacy|LIB6|1.6|${current.build}`;
};
const [, entry] = html.match(/<script type="module" src="([^"]+)"/);
await (await import(new URL(entry, root))).ready;
assert.deepEqual([...el("steps").innerHTML.matchAll(/>([^<]+)<\/span>/g)].map(([, label]) => label),
  ["Connecting", "Verifying", "Preparing", "Installing", "Restarting", "Completed"]);
assert.equal(elements.has("select-latest"), false);
assert(!elements.has("version-options"));
assert.equal(el("version-control").hidden,false);
assert.equal(el("version-previous").checked,true);
assert.equal(el("version-current").checked,false);
assert.equal(el("version-current").value,devBuild);
assert.equal(el("version-previous").value,defaultBuild);
assert.match(html,/> Current Dev</);
assert.match(html,/> Previous Stable</);
async function choose(channel) {
  const button=el("version-"+channel);
  assert(!button.disabled);
  button.checked=true;
  await button.onchange();
}
assert.equal(el("version-channel").textContent,"Previous Stable");
await choose("current");
assert.equal(el("pkgver").textContent,"COMPUTE "+devBuild);
assert.equal(el("version-channel").textContent,"Current Dev");
await choose("previous");
assert.equal(el("version-channel").textContent,"Previous Stable");
assert.deepEqual(packages,[]);
assert.equal(el("pkgver").textContent,"COMPUTE "+defaultBuild);
const sequenceBuild = "m12-sequence-editor-01";
assert.equal((await loadBuild(sequenceBuild)).product,"BlackBox_972");
assert.equal(el("basic-modules").disabled,true);
assert.equal(el("basic-modules").checked,false);
assert.match(html, /id="install-progress" hidden/);
assert.equal(el("action-full").disabled,true);
assert.equal(el("action-backup").disabled,true);
assert.equal(el("action-stock").disabled,true);
assert.equal(el("stock-go").hidden,true);
assert.equal(el("install").disabled, true);
assert.equal(requested, undefined);
for (const version of [8, 9, 16, 17, 19, 20, 21, 22, 23, 970]) {
  identified = {id: {text: "BlackBox_" + String(version).padStart(3,"0"), model: "BlackBox", version}, name: input.name, inputId: input.id, outputId: output.id};
  await el("connect").onclick();
  assert.deepEqual(requested, {sysex: true});
  assert.equal(el("d-fw").textContent,version===970 ? "COMPUTE · Version unknown" : "Stock V"+version);
  assert.equal(el("install").disabled, version===970);
  assert.equal(el("install").textContent,"Install COMPUTE");
  assert.equal(frames.length,0);
}
assert.equal((await loadBuild("m8-cab-01")).product, "BlackBox_972");
assert.equal((await loadBuild("m8-ui-02")).product, "BlackBox_972");
identified={id:{text:"BlackBox_974",model:"BlackBox",version:974},name:input.name,inputId:input.id,outputId:output.id};
await el("connect").onclick();
assert.equal(el("d-fw").textContent,"COMPUTE · Version unknown");
identity="COMPUTE|0.4.0-rc.1|Legacy|LIB4|1.4|feed1234beef";
await el("connect").onclick();
assert.equal(el("d-fw").textContent,"COMPUTE 0.4.0-rc.1");
assert(!elements.has("firmware-details") && !elements.has("rollback-link"));
assert.equal(el("pkgver").textContent,"COMPUTE "+defaultBuild);
assert.equal(el("clean-install").disabled,true);
assert.equal(el("mode-label").hidden,true);
// Direct stock install with USB loss after the transaction is bound.
// Leave the default installer loaded for the ordinary update checks below.
for (const current of [await loadBuild(rollback),await loadBuild(devBuild),await loadBuild(devBuild,true),
    await loadBuild(defaultBuild,true),await loadBuild(defaultBuild)]) {
  const isModern=current.profile==="Modern", stock=isModern?23:20;
  // Optional replay of the exact images from tests/lib6_factory.mjs.
  const guest56=process.argv[2]==="--issue56" && !isModern && current.version===defaultBuild;
  const guestFile=name=>readFile("build/lib6-factory-legacy-eb6014-"+current.version+"--issue56/"+name);
  window.location.search="?version="+current.version;
  await (await import(new URL(entry+"&factory="+current.file,root))).ready;
  assert.equal(el("version-control").hidden,current.version===rollback);
  assert.equal(el("version-channel").textContent,installerChannel(current.version));
  assert.equal(el("pkgver").textContent,"COMPUTE "+current.version);
  identified.id={text:"BlackBox_0"+stock,model:"BlackBox",version:stock};
  identity=null;
  packages.length=0;
  await el("connect").onclick();
  assert.deepEqual(packages,[]);
  const fixture=spawn("python3",["-c",`
import sys
sys.path.insert(0,"tests")
from rom_recovery import fixture, pxpkg
modern = sys.argv[1] == "Modern"
if modern:
    pxpkg.REGIONS[0]=(0x9f000,0x1f000,*pxpkg.REGIONS[0][2:])
    pxpkg.REGIONS[1]=(0,0x9f000,*pxpkg.REGIONS[1][2:])
sys.stdout.buffer.write(fixture(0x41740 if modern else 0x3b740))
`,current.profile]);
  const exited=once(fixture,"exit");
  const chunks=[];
  for await (const chunk of fixture.stdout) chunks.push(chunk);
  assert.equal((await exited)[0],0);
  const raw=Buffer.concat(chunks);
  const bytes=new DataView(raw.buffer);
  const put16=(offset,value)=>bytes.setUint16(offset,value,true);
  const put32=(offset,value)=>bytes.setUint32(offset,value,true);
  const ascii=new TextEncoder();
  const mac=[1,2,3,4,5,6];
  raw.set([crc16(mac)&255,102,96,0,...mac],0xbe000);

  const send=output.send, serve=Updater.prototype.serve, write=Updater.prototype.write;
  const timing={...TIMING};
  TIMING.afterUpgrade=TIMING.afterStep1=TIMING.afterWrite=0;
  const entries=new Map();
  window.showDirectoryPicker=async({mode})=>{
    assert.equal(mode,"readwrite");
    return folder;
  };
  const folder={
    queryPermission:async()=>"denied", // each factory run has a distinct backup folder
    entries:()=>entries.entries(),
    getFileHandle:async name=>{
      let saved;
      const handle={kind:"file",getFile:async()=>saved,createWritable:async()=>({
        async write(data) {saved=new Blob([data]); saved.lastModified=0;},async close() {}
      })};
      entries.set(name,handle);
      return handle;
    }
  };
  globalThis.requestAnimationFrame=()=>{ throw Error("Firmware installation waited for a frame"); };
  const addEventListener=document.addEventListener;
  document.hidden=true;
  const hiddenApproval=new Promise(resolve=>{
    document.addEventListener=(type,listener,options)=>{
      assert.equal(type,"visibilitychange");
      assert.deepEqual(options,{once:true});
      resolve(listener);
    };
  });
  let confirms=0, attempt, restarted=false, moduleWrites=0;
  const kit=JSON.parse(await readFile(new URL("basic/manifest.json",root),"utf8")).modules;
  const expectedModules=kit.length;
  globalThis.confirm=message=>{
    assert.equal(document.hidden,false);
    assert.match(message,/erase factory sounds and settings/);
    assert.equal(entries.size,1);
    assert.deepEqual(packages,["./firmware/"+current.version+"/"+current.file]);
    confirms++;
    return true;
  };
  output.send=frame=>{
    if (frame.join()===UPGRADE.join()) return;
    if (frame.length===10 && frame[7]===0x40) return send(frame);
    const data=unpack7(frame.slice(1,-1)), h=data.slice(6,13), page=h[5]+256*h[6];
    let payload;
    if (h[0]===9 && h[5]===0) payload=identified.id.text===currentService(lib6Factory) ? [16,0,0,0,0,0,64] : restarted ? [16,255,1,255,255,255,255] : [0];
    else if (restarted && h[0]===9 && h[5]===2) payload=[1,255];
    // QUADRAMASCHINE in the Basic Pack checks the LLFX UI 3 capability page.
    else if (restarted && h[0]===9 && page===3) payload=[1,1];
    else if (restarted && h[0]===43) payload=[0,0,0,0,1,0,0,0,144,...ascii.encode(current.version+" "+current.build),0];
    else if (restarted && h[0]===5) {
      // The trailing checksum of a catalog request can also equal 2.
      const request=data.slice(13,-1);
      payload=request.length===1 && request[0]===2 ? [1,0,0,0,148,147,0] : [];
    }
    else if (restarted && h[0]===12) payload=[];
    else if (restarted && h[0]===32) payload=[1,0,0,0,40,0,0,0,0,0,255,0];
    else if (restarted && [1,2,4,48].includes(h[0])) {
      if (h[0]===4) {
        assert.match(el("steps").innerHTML,/class="on">Installing Basic Pack…/);
        assert.doesNotMatch(el("steps").innerHTML,/Completed/);
        assert.ok(el("msg").textContent.startsWith("Please wait. Do not disconnect USB. · "+(moduleWrites+1)+"/"+expectedModules+" · "));
        assert.ok(parseFloat(el("bar").style.width)>=75);
        assert.ok(parseFloat(el("bar").style.width)<100);
        moduleWrites++;
      }
      payload=[];
    }
    else if (h[0]===61 && page===65535) payload=[20,96,guest56?235:133,0,0,0,16,0,4];
    else if (h[0]===61 && page===65534) payload=[];
    else if (h[0]===61 && page>=2048) {
      const offset=(page-2048)*4096;
      const crc=crc32(raw.subarray(offset,offset+4096));
      payload=[crc&255,(crc>>>8)&255,(crc>>>16)&255,crc>>>24];
    } else if (h[0]===61) payload=raw.subarray(page*512,page*512+512);
    else return send(frame);
    const body=[...h,0,...payload];
    input.onmidimessage({data:[240,...pack7([0,89,73,body.length&255,body.length>>8,0,...body,
      ~body.reduce((sum,value)=>sum+value,0)&255]),247]});
  };
  Updater.prototype.serve=async (_,ufw)=>{
    const stage=0xba000, request=0xbcf00;
    raw.set(ufw.subarray(1024),stage);
    raw.fill(0,stage,stage+32);
    put16(stage+2,65535);
    put32(stage+4,stage);
    put32(stage+8,ufw.length-1024);
    raw.set([65,255,255,255],stage+12);
    raw.set(ascii.encode("LOADER.BIN"),stage+16);
    put16(stage,crc16(raw.subarray(stage+2,stage+32)));
    raw.fill(0,request,request+112);
    put16(request+2,0x5a0d);
    put16(request+4,0x5a01);
    put16(request+6,0x5441);
    raw.set(ascii.encode("ota-BlackBox_0"+stock),request+8);
    put32(request+40,0xbd000);
    put32(request+44,117);
    raw.set(ascii.encode("ota.bin"),request+88);
    put32(request+72,stage);
    put16(request,crc16(raw.subarray(request+2,request+80)));
    if (guest56) raw.set(await guestFile("factory-stage"));
    identified.id={text:currentService(lib6Factory),model:"ota-COMPUTE-Factory"};
    return {finished:true};
  };
  Updater.prototype.write=async (_,transfer)=>{
    const lib=readLibrary(transfer.subarray(0,0x100000),"LIB6");
    assert.equal(lib.files.size,0);
    assert.deepEqual(lib.banks.map(b=>b.name),["DEFAULT"]);
    if (!attempt) {
      attempt=transfer;
      const pin=transfer.subarray(0x100420,0x100440);
      raw.set(pin,0xbcd00);
      raw.set(pin.map(value=>255-value),0xbcd20);
      if (guest56) {
        const cut=await guestFile("interrupted");
        assert.deepEqual(raw.subarray(0xb7000),cut.subarray(0xb7000));
        raw.set(cut);
      }
      // A newer unrelated copy must not determine Resume's NOR geometry.
      const saved=await entries.values().next().value.getFile();
      const foreign=new Uint8Array(await saved.arrayBuffer());
      foreign.set([20,96,guest56?133:235,0],8);
      foreign.set(new Uint8Array(await crypto.subtle.digest("SHA-256",foreign.subarray(0,-32))),foreign.length-32);
      const file=new Blob([foreign]);
      file.lastModified=Date.now();
      entries.set("other.compute-device",{kind:"file",getFile:async()=>file});
      return {finished:false};
    }
    assert.deepEqual(transfer,attempt);
    for (const [a,b] of [[isModern?0x6000:0x4000,0xa3000],[0xa4000,0xa5000],[0xa6000,0xba000],[0xbf000,0xfd000]])
      raw.set(transfer.subarray(a,b),a);
    raw.fill(255,0xba000,0xbd000);
    if (guest56) {
      assert.deepEqual(raw,await guestFile("resumed"));
      console.log("PASS browser #56 Resume matches PI32 NOR after B6");
    }
    restarted=true;
    identified.id={text:current.product,model:"BlackBox",version:976+Number(isModern)};
    identity=`COMPUTE|${current.version}|${current.profile}|LIB6|${current.llfxAbi}|${current.build}`;
    return {finished:true};
  };
  try {
    el("basic-modules").checked=true;
    const installing=el("install").onclick();
    const showTab=await Promise.race([hiddenApproval,installing]);
    assert.equal(typeof showTab,"function",el("msg").textContent);
    assert.equal(confirms,0);
    assert.equal(attempt,undefined);
    document.hidden=false;
    showTab();
    await installing;
    assert.match(el("msg").textContent,/resume with the same folder/);
    assert.ok(attempt);
    assert.equal(el("resume").disabled,false);
    assert.equal(el("basic-modules").checked,true);
    await el("resume").onclick();
    assert.match(el("msg").textContent,/Completed · Package sent/);
    assert.ok(el("msg").textContent.includes(current.version));
    assert.equal(confirms,1);
    assert.equal(moduleWrites,expectedModules);
    assert.equal(el("bar").style.width,"100.0%");
  } finally {
    output.send=send;
    Updater.prototype.serve=serve;
    Updater.prototype.write=write;
    Object.assign(TIMING,timing);
    delete window.showDirectoryPicker;
    document.addEventListener=addEventListener;
    delete document.hidden;
    delete globalThis.requestAnimationFrame;
    delete globalThis.confirm;
  }
}
identity="COMPUTE|0.9.1|Legacy|LIB6|1.6|b5342d6d7c21";
el("basic-modules").checked=true;
await el("connect").onclick();
assert.equal(el("clean-install").checked,false);
assert.equal(el("mode-label").hidden,false);
assert.equal(el("basic-modules").checked,true);
el("basic-modules").checked=false;
assert(frames.every(frame=>[9,61].includes(frame[6])));
frames.length=0;
assert.equal(el("action-full").disabled,false);
assert.equal(el("action-stock").textContent,"Restore Stock");
assert.equal(el("stock-go").hidden,true);
el("action-backup").onclick();
assert.equal(el("device-action").value,"backup");
assert.equal(el("image-files").hidden,false);
assert.equal(el("stock-go").textContent,"Restore selected backup");
assert.equal(el("stock-go").hidden,false);
// Exercise the UI action dispatch independently of any Flash operation.
{
  const {stockUI}=await import("../web/stock.js?v=identity-1");
  const controls=pageElements(html);
  const c=id=>controls.get(id);
  let dispatches=0, route={route:"app",id:{text:"BlackBox_974"}};
  c("device-action").value="stock";
  const update=stockUI(c,()=>{ dispatches++; });
  c("device-action").onchange=()=>update(route,false);
  update(route,false);
  assert.equal(c("stock-go").hidden,true);
  c("action-full").onclick();
  assert.equal(dispatches,1);
  assert.equal(c("device-action").value,"full");
  c("action-backup").onclick();
  assert.equal(dispatches,1);
  assert.equal(c("image-files").hidden,false);
  c("stock-go").onclick();
  assert.equal(dispatches,2);
  c("action-stock").onclick();
  assert.equal(dispatches,3);
  assert.equal(c("device-action").value,"stock");
  route={route:"verify",id:{text:"BlackBox_023"}};
  update(route,false);
  assert.equal(c("action-stock").textContent,"Restore Stock");
  assert.equal(c("action-backup").disabled,false);
  route={route:"writer",id:{text:"ota-COMPUTE-Factory_005"}};
  update(route,false);
  assert.equal(c("operation-actions").hidden,true);
  assert.equal(c("stock-go").disabled,true);
  assert.equal(c("stock-leave").hidden,false);
}
const dialog=el("storage-confirm");
assert.match(html, /id="clear" disabled>Reset COMPUTE data<\/button>/);
dialog.showModal=()=>{
  assert.equal(el("confirm-title").textContent,"Reset COMPUTE data?");
  assert.match(el("confirm-warning").textContent,/delete all installed LLFX modules, presets/);
  assert.equal(el("confirm-apply").textContent,"Reset");
  assert.equal(el("save-first").checked,true);
  assert.equal(el("backup").disabled,true);
  assert.equal(el("install").disabled,true);
  dialog.returnValue="cancel";
  dialog.onclose();
};
await el("clear").onclick();
assert.deepEqual(frames.map(f=>[f[6],f[11]]),[[9,0],[9,1],[9,3]]); // read-only capabilities
assert.equal(el("storage-status").textContent,"Cancelled.");
// An ordinary same-layout update uses one button and no redundant prompt.
globalThis.confirm = () => { throw Error("Unexpected confirmation"); };
await el("install").onclick();
assert.equal(installs, 1);
assert.match(el("msg").textContent,/Completed · Package sent/);
el("basic-modules").checked=true;
el("storage-confirm").showModal=()=>{
  assert.match(el("msg").textContent,/Do not disconnect USB/);
  el("storage-confirm").onclose();
};
await el("install").onclick();
assert.equal(el("msg").textContent,"Firmware installed. Basic Pack installation cancelled.");
el("basic-modules").checked=false;
const telemetry=[];
persisted.delete("compute.installation-statistics");
globalThis.fetch=async (path,options)=>{
  if (String(path).endsWith("workers.dev/event")) {
    telemetry.push(JSON.parse(options.body));
    return new Response(null,{status:204});
  }
  return original(path);
};
const rebooted=identified;
const originalFind=Updater.prototype.find;
Updater.prototype.find=async()=>({id:identified.id,link:{input,output,close(){}}});
globalThis.confirm=()=>true;
Updater.prototype.installOn=async({link},image,product,step)=>{link.close();step("loader");throw Error("write failed");};
await el("install").onclick();
await new Promise(resolve=>setTimeout(resolve,10));
assert.deepEqual(telemetry,[]);
assert(el("install").disabled && !el("cancel-ota").hidden);
const count=installs;
Updater.prototype.installOn=async()=>{installs++;};
await el("install").onclick();
assert.equal(installs,count);
assert.deepEqual(telemetry,[]);
el("basic-modules").checked=false;
identified={...rebooted,id:{text:"ota-OpenPocket_906",model:"ota-OpenPocket"}};
await (await import(new URL(entry+"&scenario=reload",root))).ready;
await el("connect").onclick();
assert(!el("resume").disabled);
Updater.prototype.resume=async function(image,product,step){
  identified=rebooted;
  (await this.waitFor(id=>id.text===product,100)).link.close();
  step("reboot");
  return true;
};
await el("resume").onclick();
await new Promise(resolve=>setTimeout(resolve,10));
assert.equal(telemetry.length,1);
assert.deepEqual({...telemetry[0],id:null},{id:null,type:"firmware_install",version:defaultBuild,module:null});
Updater.prototype.find=originalFind;
access.onstatechange({port:{state:"disconnected"}});
assert.equal(el("install").disabled, true);
for (const version of [20,21,22,23,555,972,973,974,975,976,977]) {
  identified={...rebooted,id:{text:"BlackBox_"+String(version).padStart(3,"0"),model:"BlackBox",version}};
  await el("connect").onclick();
  assert.equal(el("install").disabled,[555,972,973].includes(version));
  assert.equal(el("pkgver").textContent,"COMPUTE "+defaultBuild);
  if (version>=974) assert(el("log").textContent.split("SHA-256 ").at(-1).startsWith(([975,977].includes(version)?modern:current).sha256));
  assert(!elements.has("m6-bridge"));
}
for (const previous of [previousRelease,previousPublic,"0.8.1","0.8.2-dma","0.8.3","0.8.4-dma","0.8.5-lib6-proxy"]) for (const isModern of [true,false]) {
  const pkg=await loadBuild(previous,isModern);
  assert.equal(pkg.layout,"LIB5");
  assert.equal(pkg.product,isModern ? "BlackBox_975" : "BlackBox_974");
  assert.notEqual(pkg.sha256,(isModern ? modern : current).sha256);
}
for (const name of [currentService(lib6Factory),lib6Factory,"ota-OpenPocket_906","ota-OpenPocket_907","ota-OpenPocket_905","ota-COMPUTE-Factory_005","ota-COMPUTE-Backup_005","ota-COMPUTE-Factory_004","ota-COMPUTE-Backup_004","ota-COMPUTE-From20_003","ota-COMPUTE-Backup_003","ota-OpenPocket_904","ota-OpenPocket_902","ota-OpenPocket_901","ota-OpenPocket_900","ota-foreign_999"]) {
  identified={...rebooted,id:{text:name,model:name.split("_")[0]}};
  await el("connect").onclick();
  assert.equal(el("resume").disabled,![currentService(lib6Factory),lib6Factory].includes(name));
}
const fallbackLinks=[
  "0.6.0-parallel","0.6.1-parallel","0.6.2-ui","0.5.2-dma2","0.5.2-dma",previousPublic,
  previousBuild,previousRelease,"0.8.1","0.8.2-dma","0.8.3",...archivedTrials,"0.7.6-ble",
  "0.7.5",rollbackVersion,"0.5.1-sram","m12-dma-live-04","m12-flash-headroom-01",
  "m12-adaptive-recovery-01","m9-budget-01","m3-gate-01","0.2.2","unknown",hardwareDspBuild,
];
// Each import URL initializes the installer once.
for (const version of ["",...fallbackLinks,defaultBuild,"0.9.5","0.9.3","0.9.1","0.9.0","0.8.9","0.8.8",previous,experimental,"0.8.5-lib6-proxy","0.8.4-dma"]) {
  window.location.search=version ? "?version="+version : "";
  const url = new URL(entry, root);
  url.searchParams.set("scenario",version);
  packages.length=0;
  await (await import(url)).ready;
  assert.equal(el("pkgver").textContent,"COMPUTE "+defaultBuild);
  assert.deepEqual(packages,[]);
  assert.equal(el("basic-modules").checked,false);
  assert.equal(el("clean-install").checked,false);
}
for (const query of ["?version=0.7.8","?version=m5-dma16-01",
  "?version=0.9.5&recovery=advanced&restore=experimental&previous=1","?archive=0.9.5&build=0.9.5"]) {
  window.location.search=query;
  await (await import(new URL(entry+"&scenario="+encodeURIComponent(query),root))).ready;
  assert.equal(el("pkgver").textContent,"COMPUTE "+defaultBuild);
  assert.equal(el("version-channel").hidden,false);
  identified={...rebooted,id:{text:"ota-OpenPocket_902",model:"ota-OpenPocket",version:902}};
  await el("connect").onclick();
  assert(el("resume").disabled);
}
globalThis.fetch=trackPackage;
for (const modern of [false,true]) {
  const prior=await loadBuild(rollback,modern), active=await loadBuild(defaultBuild,modern);
  const original=await loadBuild("0.9.6",modern,1), named=await loadBuild("0.9.6",modern);
  const second=await loadBuild(devBuild,modern);
  const local={version:"0.9.8i",profile:active.profile,build:"0123456789ab"};
  const routes=[[active,second],[second,active],[original,active],[prior,active],[active,prior],[local,active]];
  routes.push([named,active],[active,named],[active,await loadBuild(previousVersion,modern)]);
  for (const [from,to] of routes) {
    window.location.search="?version="+to.version;
    await (await import(new URL(entry+"&test="+to.file+"&from="+from.build,root))).ready;
    const info=b=>`COMPUTE|${b.version}|${b.profile}|LIB6|1.6|${b.build}`;
    identity=info(from);
    identified={...rebooted,id:{text:to.product,model:"BlackBox",version:976+Number(modern)}};
    packages.length=0;
    await el("connect").onclick();
    assert.equal(el("clean-install").checked,false);
    assert.equal(el("basic-modules").checked,false);
    assert.equal(el("version-channel").textContent,installerChannel(to.version));
    assert.equal(el("pkgver").textContent,to.label);
    assert.equal(el("install").disabled,false);
    assert.deepEqual(packages,["./firmware/"+to.version+"/"+to.file]);
    assert.equal(el("version-control").hidden,![devBuild,defaultBuild].includes(to.version));
    if (to===second) {
      el("clean-install").checked=true;
      el("clean-install").onchange();
      el("basic-modules").checked=true;
      await choose("previous");
      assert(!el("clean-install").checked && !el("basic-modules").checked);
      assert.equal(packages.at(-1),"./firmware/"+active.version+"/"+active.file);
      const pending=choose("current");
      assert(el("install").disabled && el("version-current").disabled);
      await pending;
      assert.equal(packages.at(-1),"./firmware/"+second.version+"/"+second.file);
      assert(!el("install").disabled);
    }
    Updater.prototype.find=async()=>({id:identified.id,link:{input,output,close(){}}});
    Updater.prototype.installOn=async({link},image,product,step)=>{
      link.close();
      step("reboot");
      assert(el("version-current").disabled && el("version-previous").disabled);
      assert.equal(product,to.product);
      assert.deepEqual(image,to.image);
      identity=info(to);
    };
    await el("install").onclick();
    assert.match(el("msg").textContent,/Completed · Package sent/);
    assert.equal(el("pkgver").textContent,to.label);
    assert.equal(el("d-fw").textContent,to.label);
    Updater.prototype.installOn=async({link},image,product,step)=>{link.close();step("reboot");identity=info(from);};
    await el("install").onclick();
    assert.match(el("msg").textContent,/Could not confirm/);
    assert.equal(el("pkgver").textContent,to.label);
    el("basic-modules").checked=true;
    await el("install").onclick();
    assert(el("install").disabled && !el("cancel-ota").hidden);
    assert.match(el("msg").textContent,/Could not confirm/);
    persisted.clear(); // independent simulated pedal for the next pair
    el("basic-modules").checked=false;
    Updater.prototype.find=originalFind;
  }
}
// An explicit recovery link cannot start a fresh install.
window.location.search="?recovery=advanced&restore=experimental&version=m12-dma-live-04";
await (await import(new URL(entry+"&scenario=legacy",root))).ready;
assert.equal(el("pkgver").textContent,"Resume interrupted update");
assert.equal(el("version-channel").hidden,true);
assert.equal(el("version-control").hidden,true);
assert(el("basic-modules").disabled && !el("basic-modules").checked);
identified={...rebooted,id:{text:"BlackBox_972",model:"BlackBox",version:972}};
await el("connect").onclick();
assert.equal(el("install").disabled,true);
identified={...rebooted,id:{text:"ota-OpenPocket_902",model:"ota-OpenPocket",version:902}};
await el("connect").onclick();
assert.equal(el("resume").disabled,false);
assert(!elements.has("live-controls"));
assert.match(html,/href="editor.html"/);
const editorHtml=await readFile(new URL("editor.html",root),"utf8");
assert.match(editorHtml,/href="index.html"/);
identity=null;
elements=pageElements(editorHtml);
el("live-fsw").options=[0,1,2,3].map(index=>({index}));
el("add-tabs").children=[];
el("module-library").hidden=true;
assert(!elements.has("firmware-version"));
assert(!elements.has("legacy-manager") && !elements.has("legacy-scene-cc"));
identified={id:{text:"BlackBox_970",model:"BlackBox",version:970},name:input.name,inputId:input.id,outputId:output.id};
await import(new URL(editorHtml.match(/<script type="module" src="([^"]+)"/)[1],root));
await el("connect").onclick();
assert.match(el("state").textContent,/0\.8\.0-alpha/);
assert.equal(el("connect").textContent,"Connect");
assert.equal(el("pedal-version").textContent,"");
console.log("PASS current firmware, direct factory install, Resume, Basic Pack, old links, archive integrity, protected updates and editor version floor");
