// SPDX-License-Identifier: GPL-3.0-only
// Exercise the deployed catalog and the browser's connect/install boundary offline.
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { loadBuild, installerChoices, defaultVersion } from "../web/catalog.js";
import { NEW_LAYOUT, matchingLoader, Updater, pack7, unpack7 } from "../web/pxota.js?v=unified-3";

const root = new URL("../web/", import.meta.url);
globalThis.fetch = async path => new Response(await readFile(new URL(path, root)));
for (const version of ["m6-store-02", "m6-store-01", "m5-dma16-01", "m5-dma32-01", "m5-dma64-01", "m5-kentaur-01", "m4-route-02", "m4-chain-01", "m3-core-04", "m3-core-03", "m3-core-02", "m3-core-01", "0.1.0", "0.2.0", "0.2.1", "0.2.2"]) {
  const build = await loadBuild(version);
  assert.equal(build.product, version === "m6-store-02" ? "BlackBox_972" : version === "m6-store-01" ? "BlackBox_971" : "BlackBox_970");
  assert.ok(build.label.includes(version));
}
assert.equal((await loadBuild("m9-ble-isolate-01")).label, "COMPUTE 0.2.2 m9-ble-isolate-01");
const unified = "m12-unified-03";
const defaultBuild = "m12-dma-live-04";
assert.equal(defaultVersion, installerChoices()[0].version);
assert.equal(defaultVersion, defaultBuild);
assert.deepEqual(installerChoices().map(build => build.version), [defaultBuild, unified]);
assert.equal((await loadBuild(defaultBuild)).product, "BlackBox_972");
const stableM12 = await loadBuild(defaultBuild);
assert.equal(stableM12.product, "BlackBox_972");
assert.equal(stableM12.displayLabel, "COMPUTE 0.2.2 "+defaultBuild);
assert.equal(stableM12.label, "COMPUTE 0.2.2 "+defaultBuild);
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
const pageElements=source=>new Map([...source.matchAll(/ id="([^"]+)"/g)].map(([,id]) => [id, {style:{},replaceChildren(...items) {this.options=items;}}]));
let elements=pageElements(html);
const el = id => { assert.ok(elements.has(id), id); return elements.get(id); };
globalThis.document = { getElementById: el, addEventListener() {} };
globalThis.window = { location: { search: "" }, addEventListener() {}, setInterval() {} };
globalThis.location = window.location;
const picker = el("firmware-version");
picker.options = [];
for (const id of ["firmware-m12", "firmware-earlier"])
  el(id).append = option => {option.group=id;picker.options.push(option);};
globalThis.Option = class { constructor(text, value) { this.text = text; this.value = value; this.style = {}; } };
let requested, identified, installs = 0;
const input = { id: "in", name: "USB-Midi", open() {} };
const output = { id: "out", name: input.name, open() {} };
const access = {inputs: new Map([[input.id, input]]), outputs: new Map([[output.id, output]])};
const frames = [];
let capabilities = 143;
let rejectCommit = false, installed = false;
const recorded = [0x24,1,0,0, 2,0,0,0, 1,0,0,0, 0, ...new TextEncoder().encode("KENTAUR"), ...Array(13).fill(0)];
output.send = frame => {
  let reply;
  if (frame.length === 10 && frame[7] === 0x40) {
    reply = new Array(34).fill(0);
    reply.splice(1, 2, 0x59, 0x11);
    reply.splice(6, identified.id.text.length, ...new TextEncoder().encode(identified.id.text));
  } else {
    const d = unpack7(frame.slice(1, -1));
    assert.deepEqual(d.slice(0, 3), [0, 0x59, 0x48]);
    frames.push(d);
    const body = [...d.slice(6,13), Number(rejectCommit && d[6] === 3)];
    if (d[6] === 9) body.push(16,capabilities,0,capabilities===143 ? 1 : 0);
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
  ["Start", "Verify", "Loader", "Write", "Restart", "Done"]);
assert.equal(picker.value, defaultBuild);
assert.equal(elements.has("select-latest"), false);
const sequenceBuild = "m12-sequence-editor-01";
assert.equal((await loadBuild(sequenceBuild)).product,"BlackBox_972");
assert.deepEqual(picker.options.map(option => option.value), [defaultBuild, unified]);
assert.equal(el("basic-modules").disabled,false);
el("basic-modules").checked=true;
await el("firmware-version").onchange();
assert.equal(el("basic-modules").checked,true);
el("basic-modules").checked=false;
assert.equal(el("pkgver").textContent, (await loadBuild(defaultBuild)).displayLabel);
assert.deepEqual(picker.options.filter(option=>option.group==="firmware-m12").map(option=>option.value),
  [defaultBuild, unified]);
assert.equal(el("firmware-earlier").hidden, true);
picker.value="m9-budget-01";
await picker.onchange();
assert.equal(el("pkgver").textContent, "Package verification failed");
assert.match(el("msg").textContent, /not available/);
assert.equal(el("install").disabled, true);
picker.value=defaultBuild;
await picker.onchange();
assert.equal(el("pkgver").textContent, (await loadBuild(defaultBuild)).displayLabel);
picker.value=unified;
await picker.onchange();
const experimental=await loadBuild(unified);
assert.equal(experimental.layout,"LIB4");
assert.equal(experimental.firmware,"COMPUTE");
assert.equal(experimental.product,"BlackBox_974");
assert.equal(el("pkgver").textContent,experimental.displayLabel);
picker.value=defaultBuild;
await picker.onchange();
assert.equal(picker.value, defaultBuild);
assert.equal(el("pkgver").textContent, stableM12.displayLabel);
assert.equal(el("install").disabled, true);
assert.equal(requested, undefined);
for (const version of [22, 21, 970]) {
  identified = {id: {text: "BlackBox_" + version, model: "BlackBox", version}, name: input.name, inputId: input.id, outputId: output.id};
  await el("connect").onclick();
  assert.deepEqual(requested, {sysex: true});
  assert.equal(el("d-fw").textContent, identified.id.text);
  assert.equal(el("install").disabled, NEW_LAYOUT(identified.id));
  assert.equal(frames.length,0);
}
assert.equal((await loadBuild("m8-cab-01")).product, "BlackBox_972");
assert.equal((await loadBuild("m8-ui-02")).product, "BlackBox_972");
assert.doesNotMatch(html.match(/<input[^>]+id="basic-modules"[^>]*>/)[0],/checked/);
identified={id:{text:"BlackBox_972",model:"BlackBox",version:972},name:input.name,inputId:input.id,outputId:output.id};
await el("connect").onclick();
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
assert.equal(frames.length,0);
assert.equal(el("storage-status").textContent,"Cancelled.");
globalThis.confirm = () => false;
await el("install").onclick();
assert.equal(installs, 0);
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
identified={...rebooted,id:{text:"ota-OpenPocket_902",model:"ota-OpenPocket"}};
await el("connect").onclick();
Updater.prototype.resume=async()=>true;
await el("resume").onclick();
await new Promise(resolve=>setTimeout(resolve,10));
assert.equal(telemetry.length,2);
assert.notEqual(telemetry[0].id,telemetry[1].id);
assert.equal(telemetry[1].version,defaultBuild);
// V20 is prepared with the verified M5 package before the selected M12.
const writes=[];
Updater.prototype.installOn=async(dev,image,product)=>{
  writes.push(product);
  identified={...rebooted,id:{text:product,model:"BlackBox",version:Number(product.split("_")[1])}};
};
identified={...rebooted,id:{text:"BlackBox_020",model:"BlackBox",version:20}};
await el("connect").onclick();
assert.equal(el("install").disabled,false);
await el("install").onclick();
assert.deepEqual(writes,["BlackBox_970","BlackBox_972"]);
assert.match(el("msg").textContent,/Installed/);
// An interrupted preparation resumes its own package, then writes M12.
writes.length=0;
identified={...rebooted,id:{text:"ota-OpenPocket_900",model:"ota-OpenPocket",version:900}};
await el("connect").onclick();
Updater.prototype.resume=async(image,product)=>{
  writes.push("resume "+product);
  identified={...rebooted,id:{text:product,model:"BlackBox",version:970}};
  return true;
};
assert.equal(el("resume").disabled,false);
await el("resume").onclick();
assert.deepEqual(writes,["resume BlackBox_970","BlackBox_972"]);
Updater.prototype.find=originalFind;
access.onstatechange({port:{state:"disconnected"}});
assert.equal(el("install").disabled, true);
for (const name of ["ota-OpenPocket_900", "ota-OpenPocket_901", "ota-OpenPocket_902", "ota-foreign_999"]) {
  identified = {id: {text: name, model: name.split("_")[0]}, name: "Update"};
  await el("connect").onclick();
  assert.equal(el("resume").disabled, !(matchingLoader(identified.id, "BlackBox_972") || name === "ota-OpenPocket_900"));

}
identified={...rebooted,id:{text:"BlackBox_974",model:"BlackBox",version:974}};
await el("connect").onclick();
assert.equal(el("install").disabled,true);
picker.value=unified;
await picker.onchange();
for (const version of [20,23,972,973,974]) {
  identified={...rebooted,id:{text:"BlackBox_"+String(version).padStart(3,"0"),model:"BlackBox",version}};
  await el("connect").onclick();
  assert.equal(el("install").disabled,version===23);
  assert(el("m6-bridge").hidden);
}
for (const name of ["ota-COMPUTE-From20_003","ota-COMPUTE-Backup_003","ota-OpenPocket_904","ota-OpenPocket_902"]) {
  identified={...rebooted,id:{text:name,model:name.split("_")[0]}};
  await el("connect").onclick();
  assert.equal(el("resume").disabled,name==="ota-OpenPocket_902");
}
for (const [query, expected] of [
  ["?version="+defaultBuild, defaultBuild], ["?version="+unified, unified],
  ["?version=m12-flash-headroom-01", defaultBuild], ["?version=m12-adaptive-recovery-01", defaultBuild], ["?version=m9-budget-01", defaultBuild],
  ["?version=m3-gate-01", defaultBuild], ["?version=0.2.2", defaultBuild],
  ["?version=unknown", defaultBuild]
]) {
  picker.options = [];
  window.location.search = query;
  const url = new URL(entry, root);
  url.searchParams.set("scenario", expected + query);
  await (await import(url)).ready;
  assert.equal(picker.value, expected);
  assert.deepEqual(picker.options.map(option => option.value), [defaultBuild, unified]);
  assert.equal(el("pkgver").textContent, (await loadBuild(expected)).displayLabel);
}
assert(!elements.has("live-controls"));
assert.match(html,/href="editor.html"/);
const editorHtml=await readFile(new URL("editor.html",root),"utf8");
assert.match(editorHtml,/href="index.html"/);
elements=pageElements(editorHtml);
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
assert.match(el("effect-status").textContent,/My build.llfx installed/);
assert.equal(list.options[0].text,"KENTAUR · v2");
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
console.log("PASS separate installer and editor, protected firmware updates and local LLFX management");
