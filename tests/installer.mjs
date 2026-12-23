// SPDX-License-Identifier: GPL-3.0-only
// Exercise the deployed catalog and the browser's connect/install boundary offline.
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { once } from "node:events";
import { readFile, readdir } from "node:fs/promises";
import { loadBuild, installerChoices, defaultVersion } from "../web/catalog.js";
import { Link, Updater, TIMING, UPGRADE, pack7, unpack7 } from "../web/pxota.js?v=identity-1";
import { pinnedUpdater } from "../web/stock-midi.js?v=background-ota-1";
import { crc16, ufwEntries } from "../web/pxpkg.js?v=lib5-1";
import { crc32 } from "../web/stock-assets.js?v=native-5";
import { expandLibrary, readDirectory } from "../web/unified.js?v=lib5-1";
import { lib5Writer } from "../web/stock-plan.js?v=lib5-1";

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
const memory="0.7.7-memory";
const candidate="0.7.15-ble", timing="0.7.14-ble", early="0.7.13-ble", controller="0.7.12-ble", events="0.7.11-ble", discovery="0.7.10-ble";
const defaultBuild=defaultVersion, previousBuild="0.4.5";
const hardwareDspBuild="0.5.0-alpha.hwdsp.1", rollbackVersion="0.5.0-blefix";
const previousPublic="0.5.2-dma3";
assert.equal(defaultBuild,"0.7.9");
await assert.rejects(loadBuild("0.7.8"),/Unknown COMPUTE build/);
assert.equal((await loadBuild("0.7.6")).layout,"LIB5");
assert.equal((await loadBuild("0.6.1-parallel")).layout,"LIB5");
assert(!(await readdir(new URL("firmware/",root))).includes("0.6.0-parallel"));
for (const modern of [false,true]) await assert.rejects(loadBuild("0.6.0-parallel",modern),/Unknown COMPUTE build/);
assert.deepEqual(installerChoices().map(build=>build.version),[defaultBuild,candidate,timing,early,controller,events,discovery,memory,previousPublic]);
const memoryPair=await Promise.all([loadBuild(memory),loadBuild(memory,true)]);
assert.deepEqual(memoryPair.map(build=>build.profile),["Legacy","Modern"]);
assert.equal(memoryPair[0].build,memoryPair[1].build);
const experimentalPair=await Promise.all([loadBuild(candidate),loadBuild(candidate,true)]);
assert.deepEqual(experimentalPair.map(build=>build.profile),["Legacy","Modern"]);
assert.equal(experimentalPair[0].build,experimentalPair[1].build);
assert.equal((await loadBuild("m12-dma-live-04")).product, "BlackBox_972");
const current = await loadBuild(defaultBuild);
assert.equal(current.product,"BlackBox_974");
assert.equal(current.layout,"LIB5");
assert.equal((await loadBuild(rollbackVersion)).layout,"LIB4");
assert.equal((await loadBuild(rollbackVersion,true)).product,"BlackBox_975");
assert.equal(current.firmware,"COMPUTE");
assert.equal(current.label,"COMPUTE "+defaultBuild);
const modern=await loadBuild(defaultBuild,true);
assert.equal(modern.label,current.label);
assert.equal(modern.product,"BlackBox_975");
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
globalThis.fetch = original;

const html = await readFile(new URL("index.html", root), "utf8");
const pageElements=source=>new Map([...source.matchAll(/ id="([^"]+)"/g)].map(([,id]) => [id, {style:{},files:[],querySelector(){return {};},replaceChildren(...items) {this.options=items;}}]));
let elements=pageElements(html);
const el = id => { assert.ok(elements.has(id), id); return elements.get(id); };
globalThis.document = { getElementById: el, addEventListener() {} };
globalThis.window = { location: { search: "" }, addEventListener() {}, setInterval() {} };
globalThis.location = window.location;
el("basic-modules").checked = /\bchecked\b/.test(html.match(/<input[^>]+id="basic-modules"[^>]*>/)[0]);
const picker=el("firmware-version");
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
    if (d[6] === 4) installed = true;
    if (d[6] === 6) installed = false;
    if (d[6] === 5 && installed) body.push(...recorded);
    reply = [0, 0x59, 0x49, body.length, 0, 0, ...body, ~body.reduce((a, b) => a + b, 0) & 255];
  }
  input.onmidimessage({data: [0xf0, ...pack7(reply), 0xf7]});
};
Object.defineProperty(navigator, "requestMIDIAccess", {value: async args => { requested = args; return access; }});
Updater.prototype.identify = async () => identified;
Updater.prototype.installOn = async () => { installs++; };
const [, entry] = html.match(/<script type="module" src="([^"]+)"/);
await (await import(new URL(entry, root))).ready;
assert.deepEqual([...el("steps").innerHTML.matchAll(/>([^<]+)<\/span>/g)].map(([, label]) => label),
  ["Connecting", "Verifying", "Preparing", "Installing", "Restarting", "Completed"]);
assert.equal(elements.has("select-latest"), false);
assert.equal(picker.value,defaultBuild);
assert.equal(el("version-options").hidden,false);
assert.match(picker.options[0].text,/Recommended/);
assert.match(picker.options[1].text,/Experimental/);
assert.match(picker.options[2].text,/Experimental/);
assert.match(picker.options[3].text,/Experimental/);
assert.match(picker.options[4].text,/Experimental/);
assert.match(picker.options[5].text,/Experimental/);
assert.match(picker.options[6].text,/Experimental/);
assert.match(picker.options[7].text,/Experimental/);
assert.match(picker.options[8].text,/Previous/);
assert.equal(picker.options.length,9);
picker.value=previousPublic;
const stale=picker.onchange();
assert(el("install").disabled);
picker.value=defaultBuild;
await Promise.all([stale,picker.onchange()]);
assert.equal(el("pkgver").textContent,"COMPUTE "+defaultBuild);
const sequenceBuild = "m12-sequence-editor-01";
assert.equal((await loadBuild(sequenceBuild)).product,"BlackBox_972");
assert.equal(el("basic-modules").disabled,false);
assert.equal(el("basic-modules").checked,true);
assert.match(html, /id="install-progress" hidden/);
assert.equal(el("action-full").disabled,true);
assert.equal(el("action-backup").disabled,true);
assert.equal(el("action-stock").disabled,true);
assert.equal(el("stock-go").hidden,true);
el("clean-install").checked=true;
el("clean-install").onchange();
assert.equal(el("install").textContent,"Clean Install");
assert.equal(el("basic-modules").checked,true);
el("clean-install").checked=false;
el("clean-install").onchange();
assert.equal(el("install").textContent,"Install COMPUTE");

el("basic-modules").checked=true;
assert.equal(el("basic-modules").checked,true);
el("basic-modules").checked=false;
assert.equal(el("basic-modules").checked,false);
assert.equal(el("pkgver").textContent, (await loadBuild(defaultBuild)).displayLabel);
assert.equal(el("install").disabled, true);
assert.equal(requested, undefined);
for (const version of [16, 19, 20, 21, 22, 23, 970]) {
  identified = {id: {text: "BlackBox_" + String(version).padStart(3,"0"), model: "BlackBox", version}, name: input.name, inputId: input.id, outputId: output.id};
  await el("connect").onclick();
  assert.deepEqual(requested, {sysex: true});
  assert.equal(el("d-fw").textContent,version===970 ? "COMPUTE · Version unknown" : "Stock V"+version);
  assert.equal(el("install").disabled, false);
  assert.equal(frames.length,0);
}
assert.equal((await loadBuild("m8-cab-01")).product, "BlackBox_972");
assert.equal((await loadBuild("m8-ui-02")).product, "BlackBox_972");
assert.match(html.match(/<input[^>]+id="basic-modules"[^>]*>/)[0],/\bchecked\b/);
identified={id:{text:"BlackBox_974",model:"BlackBox",version:974},name:input.name,inputId:input.id,outputId:output.id};
await el("connect").onclick();
assert.equal(el("d-fw").textContent,"COMPUTE · Version unknown");
identity="COMPUTE|0.4.0-rc.1|Legacy|LIB4|1.4|feed1234beef";
await el("connect").onclick();
assert.equal(el("d-fw").textContent,"COMPUTE 0.4.0-rc.1");
assert(!elements.has("firmware-details") && !elements.has("rollback-link"));
assert.equal(el("pkgver").textContent,"COMPUTE "+defaultBuild);
assert.equal(el("clean-install").checked,true);
assert.equal(el("clean-install").disabled,true);
assert.equal(el("mode-label").hidden,true);
// Clean LIB4 → LIB5 with a USB loss after the transaction is bound.
{
  const lib4=await loadBuild(rollbackVersion);
  const app=ufwEntries(lib4.image).find(entry=>entry.type===0);
  const fixture=spawn("python3",["-c", "import sys; sys.path.insert(0,'tests'); from rom_recovery import fixture; sys.stdout.buffer.write(fixture())"]);
  const exited=once(fixture,"exit");
  const chunks=[];
  for await (const chunk of fixture.stdout) chunks.push(chunk);
  assert.equal((await exited)[0],0);
  const raw=Buffer.concat(chunks);
  raw.set(lib4.image.subarray(app.off+0x4000,app.off+app.len),0x4000);
  raw.set(expandLibrary(raw,false,true));
  const bytes=new DataView(raw.buffer);
  const put16=(offset,value)=>bytes.setUint16(offset,value,true);
  const put32=(offset,value)=>bytes.setUint32(offset,value,true);
  const ascii=new TextEncoder();
  const mac=[1,2,3,4,5,6];
  raw.set([crc16(mac)&255,102,96,0,...mac],0xbe000);

  const send=output.send, serve=Updater.prototype.serve, write=Updater.prototype.write;
  const timing={...TIMING};
  TIMING.afterUpgrade=TIMING.afterStep1=TIMING.afterWrite=0;
  window.showDirectoryPicker=()=>{ throw Error("Unexpected folder request"); };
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
    assert.match(message,/^Clean Install deletes/);
    confirms++;
    return true;
  };
  output.send=frame=>{
    if (frame.join()===UPGRADE.join()) return;
    if (frame.length===10 && frame[7]===0x40) return send(frame);
    const data=unpack7(frame.slice(1,-1)), h=data.slice(6,13), page=h[5]+256*h[6];
    let payload;
    if (h[0]===9 && h[5]===0) payload=identified.id.text===lib5Writer ? [16,0,0,0,0,0,64] : [16,255,1,255,255,255,255];
    else if (restarted && h[0]===9 && h[5]===2) payload=[1,255];
    else if (restarted && h[0]===43) payload=[0,0,0,0,1,0,0,0,144,...ascii.encode(current.version+" "+current.build),0];
    else if (restarted && h[0]===5) payload=data[13]===2 ? [1,0,0,0,144,144,0] : [];
    else if (restarted && h[0]===12) payload=[];
    else if (restarted && h[0]===32) payload=[1,0,0,0,40,0,0,0,0,0,255,0];
    else if (restarted && [1,2,4,48].includes(h[0])) {
      if (h[0]===4) {
        assert.match(el("steps").innerHTML,/class="on">Installing Basic Pack…/);
        assert.doesNotMatch(el("steps").innerHTML,/Completed/);
        assert.equal(el("msg").textContent,"Please wait. Do not disconnect USB. · "+(moduleWrites+1)+"/"+expectedModules+" · "+kit[moduleWrites].name);
        assert.ok(parseFloat(el("bar").style.width)<100);
        moduleWrites++;
      }
      payload=[];
    }
    else if (h[0]===61 && page===65535) payload=[20,96,133,0,0,0,16,0,4];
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
    const stage=0xe0000, request=0xe4f00;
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
    raw.set(ascii.encode("ota-FM-1_015"),request+8);
    put32(request+72,stage);
    put16(request,crc16(raw.subarray(request+2,request+80)));
    identified.id={text:lib5Writer,model:"ota-COMPUTE-Backup"};
    return {finished:true};
  };
  Updater.prototype.write=async (_,transfer)=>{
    assert.equal(readDirectory(transfer,true,true,true).files.size,0);
    if (!attempt) {
      attempt=transfer;
      const pin=transfer.subarray(0x100420,0x100440);
      raw.set(pin,0xe3d00);
      raw.set(pin.map(value=>255-value),0xe3d20);
      return {finished:false};
    }
    assert.deepEqual(transfer,attempt);
    restarted=true;
    identified.id={text:current.product,model:"BlackBox",version:974};
    identity=`COMPUTE|${current.version}|Legacy|LIB5|1.4|${current.build}`;
    return {finished:true};
  };
  try {
    el("basic-modules").checked=true;
    const installing=el("install").onclick();
    const showTab=await Promise.race([hiddenApproval,installing]);
    assert.equal(typeof showTab,"function","Clean Install must wait for confirmation when hidden");
    assert.equal(confirms,0);
    assert.equal(attempt,undefined);
    document.hidden=false;
    showTab();
    await installing;
    assert.match(el("msg").textContent,/Keep this tab open, reconnect and use Resume/);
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
identity="COMPUTE|0.5.1-sram|Legacy|LIB5|1.4|feed1234beef";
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
assert.deepEqual(frames.map(f=>[f[6],f[11]]),[[9,0],[9,1]]); // reconnect only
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
globalThis.localStorage={getItem:()=>null};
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
Updater.prototype.installOn=async()=>{throw Error("write failed");};
await el("install").onclick();
await new Promise(resolve=>setTimeout(resolve,10));
assert.deepEqual(telemetry,[]);
Updater.prototype.installOn=async()=>{
  installs++;
  identified={...rebooted,id:{...rebooted.id,text:"BlackBox_971"}};
};
el("basic-modules").checked=true;
await el("install").onclick();
await new Promise(resolve=>setTimeout(resolve,10));
assert.match(el("msg").textContent,/Firmware installed. Basic module replacement stopped/);
assert.equal(telemetry.length,1);
assert.deepEqual({...telemetry[0],id:null},{id:null,type:"firmware_install",version:defaultBuild,module:null});
el("basic-modules").checked=false;
identified={...rebooted,id:{text:"ota-OpenPocket_904",model:"ota-OpenPocket"}};
await el("connect").onclick();
Updater.prototype.resume=async()=>true;
await el("resume").onclick();
await new Promise(resolve=>setTimeout(resolve,10));
assert.equal(telemetry.length,2);
assert.notEqual(telemetry[0].id,telemetry[1].id);
assert.equal(telemetry[1].version,defaultBuild);
Updater.prototype.find=originalFind;
access.onstatechange({port:{state:"disconnected"}});
assert.equal(el("install").disabled, true);
for (const version of [20,21,22,23,555,972,973,974,975]) {
  identified={...rebooted,id:{text:"BlackBox_"+String(version).padStart(3,"0"),model:"BlackBox",version}};
  await el("connect").onclick();
  assert.equal(el("install").disabled,false);
  assert.equal(el("pkgver").textContent,"COMPUTE "+defaultBuild);
  assert(el("log").textContent.split("SHA-256 ").at(-1).startsWith(([22,23,975].includes(version)?modern:current).sha256));
  assert(!elements.has("m6-bridge"));
}
for (const isModern of [true,false]) {
  const pkg=await loadBuild(previousPublic,isModern);
  assert.equal(pkg.layout,"LIB5");
  assert.equal(pkg.product,isModern ? modern.product : current.product);
  picker.value=previousPublic;
  await picker.onchange();
  identified={...rebooted,id:{text:pkg.product,model:"BlackBox",version:isModern ? 975 : 974}};
  await el("connect").onclick();
  assert.equal(picker.value,previousPublic);
  assert(el("log").textContent.split("SHA-256 ").at(-1).startsWith(pkg.sha256));
  assert.equal(el("install").disabled,false);
  assert.equal(el("clean-install").checked,false);
  assert.equal(el("basic-modules").checked,false);
  picker.value=defaultBuild;
  await picker.onchange();
  assert(el("log").textContent.split("SHA-256 ").at(-1).startsWith((isModern?modern:current).sha256));
  assert.equal(el("clean-install").checked,false);
}
for (const name of ["ota-OpenPocket_905","ota-COMPUTE-Factory_005","ota-COMPUTE-Backup_005","ota-COMPUTE-Factory_004","ota-COMPUTE-Backup_004","ota-COMPUTE-From20_003","ota-COMPUTE-Backup_003","ota-OpenPocket_904","ota-OpenPocket_902","ota-OpenPocket_901","ota-OpenPocket_900","ota-foreign_999"]) {
  identified={...rebooted,id:{text:name,model:name.split("_")[0]}};
  await el("connect").onclick();
  assert.equal(el("resume").disabled,!["ota-OpenPocket_905","ota-COMPUTE-Factory_005","ota-COMPUTE-Backup_005","ota-COMPUTE-Factory_004","ota-COMPUTE-Backup_004","ota-COMPUTE-From20_003","ota-COMPUTE-Backup_003","ota-OpenPocket_904"].includes(name));
}
// Each import URL initializes the installer once.
for (const [query, expected] of new Map([
  ["", defaultBuild], ["?version="+defaultBuild, defaultBuild], ["?version=0.6.0-parallel", defaultBuild], ["?version=0.6.1-parallel", defaultBuild], ["?version=0.6.2-ui", defaultBuild], ["?version=0.5.2-dma2", defaultBuild], ["?version=0.5.2-dma", defaultBuild], ["?version="+previousPublic, previousPublic], ["?version="+previousBuild, defaultBuild],
  ["?version="+memory,memory], ["?version="+candidate,candidate], ["?version="+timing,timing], ["?version="+early,early], ["?version="+controller,controller], ["?version="+events,events], ["?version="+discovery,discovery], ["?version=0.7.6-ble",defaultBuild], ["?version=0.7.5",defaultBuild],
  ["?version="+rollbackVersion,defaultBuild],
  ["?version=0.5.1-sram",defaultBuild],
  ["?version=m12-dma-live-04", defaultBuild],
  ["?version=m12-flash-headroom-01", defaultBuild], ["?version=m12-adaptive-recovery-01", defaultBuild], ["?version=m9-budget-01", defaultBuild],
  ["?version=m3-gate-01", defaultBuild], ["?version=0.2.2", defaultBuild],
  ["?version=unknown", defaultBuild],
  ["?version="+hardwareDspBuild,defaultBuild]
])) {
  window.location.search = query;
  const url = new URL(entry, root);
  url.searchParams.set("scenario", expected + query);
  await (await import(url)).ready;
  assert.equal(el("pkgver").textContent, (await loadBuild(expected)).displayLabel);
}
window.location.search="?version=0.7.8";
await (await import(new URL(entry+"&scenario=withdrawn",root))).ready;
assert.match(el("pkgver").textContent,/0\.7\.8 was replaced by 0\.7\.9/);
assert(!el("retired-firmware").hidden && el("install").disabled && el("resume").disabled);
// An explicit recovery link cannot start a fresh install.
window.location.search="?recovery=advanced&restore=experimental&version=m12-dma-live-04";
await (await import(new URL(entry+"&scenario=legacy",root))).ready;
assert.equal(el("pkgver").textContent,"Resume interrupted update");
assert(el("version-options").hidden && picker.disabled);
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
el("library-online").children=[];
assert(!elements.has("firmware-version"));
const slots = el("effect-slot");
slots.options = [{}, {}];
slots.replaceChildren = (...items) => { slots.options = items; };
const list = el("effect-list");
list.replaceChildren = () => { list.options = []; list.value = ""; };
list.add = option => { if (!list.options.length) list.value = option.value; list.options.push(option); };
el("effect-slot").value = "1";
el("effect-route").value = "serial";
el("effect-file").files = [];
identified={id:{text:"BlackBox_970",model:"BlackBox",version:970},name:input.name,inputId:input.id,outputId:output.id};
await import(new URL(editorHtml.match(/<script type="module" src="([^"]+)"/)[1],root));
await el("connect").onclick();
const bytes=new Uint8Array(await readFile(new URL("modules/pedal-effects-v1/KENTAUR.llfx",root)));
assert.equal(el("persist-effect").disabled,true);
assert(el("live-fsw").options.slice(2).every(o=>o.disabled && o.hidden));
assert(!elements.has("load-effect"));
assert(!elements.has("load-chain"));
identified.id={text:"BlackBox_971",model:"BlackBox",version:971};
await el("connect").onclick(); // Disconnect the previous pedal.
await el("connect").onclick();
assert.equal(list.options[0].text,"No installed effects");
el("effect-file").files=[new File([bytes],"My build.llfx")];
el("effect-file").onchange();
assert.equal(el("persist-effect").disabled,false);
await el("persist-effect").onclick();
assert.match(el("effect-status").textContent,/0.4.5 or later/);
assert(!installed);
const oldBytes=await readFile(new URL("firmware/m12-universal-01/quick-loader/KENTAUR.llfx",root));
el("effect-file").files=[new File([oldBytes],"My build.llfx")];
el("effect-file").onchange();
await el("persist-effect").onclick();
assert.match(el("effect-status").textContent,/My build.llfx installed/);
assert.equal(list.options[0].text,"KENTAUR · v6");
await el("remove-effect").onclick();
assert.equal(list.options[0].text,"No installed effects");
identified.id={text:"BlackBox_972",model:"BlackBox",version:972};
await el("connect").onclick();
await el("connect").onclick();
assert.equal(slots.options.length,16);
el("effect-slot").value="3";
slots.onchange();
assert.equal(el("effect-route").value,"serial");
assert.equal(el("effect-route").disabled,true);
assert.equal(el("pedal-version").textContent,"COMPUTE · Version unknown");
await el("connect").onclick();
identified.id={text:"BlackBox_975",model:"BlackBox",version:975};
identity="COMPUTE|0.4.0-rc.1|Modern|LIB4|1.4|cabba9e12345";
await el("connect").onclick();
assert.equal(el("pedal-version").textContent,"COMPUTE 0.4.0-rc.1");
assert.equal(el("firmware-details").textContent,[
  "Product: COMPUTE","Version: 0.4.0-rc.1","Profile: Modern","Flash layout: LIB4",
  "LLFX ABI: 1.4","Build: cabba9e12345","Protocol ID: BlackBox_975"].join("\n"));
await el("connect").onclick();
assert.equal(el("pedal-version").textContent,"");
console.log("PASS separate installer and editor, protected firmware updates and local LLFX management");
