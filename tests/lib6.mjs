// SPDX-License-Identifier: GPL-3.0-only
import {makeLLB,parseLLB} from "../web/preset-banks.js";
import {packNamBank} from "../web/nam.js";
import {sha256hex} from "../web/pxpkg.js";
import {checkPreset as validateRow,presetFile} from "../web/lib6.js";
import {planUpgrade} from "../web/storage.js";
import assert from "node:assert/strict";
import {readFileSync as read,writeFileSync as write,existsSync} from "node:fs";
import {execFileSync} from "node:child_process";
import {readLibrary,encodeLibrary,convertLibrary,pages6} from "../web/lib6.js";
if(existsSync("build/host/recall6.nor")) {
  const state=readLibrary(Uint8Array.from(read("build/host/recall6.nor")),"LIB6");
  assert.deepEqual(state.banks.map(b=>b.selected),[30,36]);
  assert.equal(state.active,1);
  assert.equal(state.banks[0].positions[30][424],2);
}
const word=(a,i)=>new DataView(a.buffer,a.byteOffset).getUint32(i,true);
function basic(directory) {
  const files=new Map();
  const modules=JSON.parse(read(directory+"manifest.json")).modules;
  for(const {file:path} of modules) {
    const file=Uint8Array.from(read(directory+path)), entry=new Uint8Array(20);
    entry.set(file.slice(12,20));
    entry.set(file.slice(-4),12);
    entry[16]=file.length&255;entry[17]=file.length>>8;
    files.set("0/"+word(file,12),{file,entry,i:files.size});
  }
  return files;
}
const files=basic("web/basic/");
const p=new Uint8Array(736);p[427]=80;p[435]=120;
const cab=p.slice();
cab.set([0x31,0x42,0x41,0x43,7],32);
cab.set([5,65,80,52],52);
const portable=await makeLLB("IR slots",[cab,...Array(38).fill(null),cab]);
assert.deepEqual((await parseLLB(portable)).irSlots,[7]);
assert.deepEqual(portable.bank.dependencies,[0x43414231]);
portable.bank.irSlots=[2];
portable.sha256=await sha256hex(new TextEncoder().encode(JSON.stringify(portable.bank)));
await assert.rejects(parseLLB(portable),/IR slot/);
const pair=process.argv.slice(2).map(path=>{
  const data=read(path);
  const preset=new Uint8Array(736); preset.set(data.subarray(8,-4));return preset;
});
const positions=Array.from({length:40},(_,i)=>{
  const preset=(pair[i%2]??p).slice();preset[424]=i%4;
  preset[432]=(preset[432]&15)|((i%4)<<4)|((i%2)<<7);preset[434]=(preset[434]&7)|((i%8)<<3)|((i%3)<<6);
  preset[53]=65+i%26;return preset;
});
const initial=new Uint8Array(1<<20).fill(255);
for(const s of [0,1,2,3,154,163,165,186,187,188,189,190,223,230,238,239,253,254,255]) initial[s*4096+47]=s;
const source={files,active:1,banks:[{uid:1,index:0,name:"DEFAULT",positions,selected:35}],
  work:{origin:35,dirty:1,preset:positions[6]}};
function migration(entries) {
  return planUpgrade({format:3,layout:"LIB6",activeBank:0,banks:source.banks,files:[
    ...[...entries.values()].map(({file})=>({kind:"fx",id:word(file,12),bytes:file})),
    ...positions.map((p,i)=>({kind:"preset",version:5,id:i+1,bytes:presetFile(p)}))
  ]},true);
}
// The current 49-module Basic Pack uses 79 packed resource pages.
const preview=migration(files);
assert.equal(preview.required,93);
for (let i=0;i<40;i++) assert.equal(preview.banks[0].positions[i][432],positions[i][432]);
const old=encodeLibrary(initial,source,"LIB5").target;
const {target,free}=convertLibrary(old,"LIB5");
assert.equal(free,60);
const current=readLibrary(target,"LIB6");
assert.equal(current.banks[0].selected,35);
assert.deepEqual(current.banks[0].positions,positions);
assert.deepEqual(current.work.preset,positions[6]);
assert.equal(current.files.size,49);
assert.equal(current.owners.filter(n=>n>0 && n<=144).length,50);
assert.equal(current.owners.filter(n=>n===255).length,29);
const sizes=[...current.files.values()].map(({file})=>file.length);
assert.equal(sizes.reduce((n,size)=>n+Math.ceil(size/16)*16,0),291120);
for(const s of [0,1,2,3,154,163,165,186,187,188,189,190,223,230,238,239,253,254,255])
  assert.deepEqual(initial.subarray(s*4096,s*4096+4096),target.subarray(s*4096,s*4096+4096));
const checkC=(image)=>{
  const logical=readLibrary(image,"LIB6");
  const wide=encodeLibrary(image,logical,"LIB6",logical.active,true);
  if(existsSync("build/host/lib6-store")) {
    write("build/host/lib6.nor",wide.target);
    execFileSync("build/host/lib6-store",["build/host/lib6.nor"],{stdio:"inherit"});
  }
};
// Seven A2-Lite models is the maximum bank accepted by the current loader.
// Use distinct, valid packages and keep the full DEFAULT alongside them.
const template=Uint8Array.from(read("web/modules/pedal-effects-v1/NAM-DUAL.llfx"));
const packed=new Map();
for(let k=0;k<9;++k) {
  const file=packNamBank(template,Array.from({length:7},(_,i)=>({
    name:"Set "+k+" "+i,weights:new Array(1871).fill(0)})));
  const entry=new Uint8Array(20);
  entry.set(file.slice(12,20));
  entry.set(file.slice(-4),12);
  entry[16]=file.length&255;entry[17]=file.length>>8;
  packed.set("0/"+word(file,12),{file,entry,i:k});
  assert.equal(packed.size,k+1);
  if(k===7) {
    const filled=encodeLibrary(initial,{...source,files:packed},"LIB6");
    assert(filled.free>=0 && filled.free<8);
    assert.throws(()=>checkC(filled.target),/11520 bytes/);
    assert.throws(()=>migration(packed),/150 pages, 11520 additional usable bytes/);
    console.log("PASS 8 x 7 NAM, bytes each",file.length,"free pages",filled.free);
  }
}
assert.throws(()=>encodeLibrary(initial,{...source,files:packed},"LIB6"),/bytes/);
checkC(target);
const rollback=convertLibrary(target,"LIB6").target;
const prior=readLibrary(rollback,"LIB5");
assert.deepEqual(prior.banks[0].positions,positions);
assert.deepEqual(prior.work.preset,positions[6]);
assert.equal(prior.banks[0].selected,35);
for(const [k,o] of files) assert.deepEqual(prior.files.get(k).file,o.file);
for(const [off,v] of [[429,255],[425,255],[430,7],[435,2]]) {
  const damaged=positions[1].slice();damaged[off]=v;
  assert.throws(()=>validateRow(damaged));
}
const other={name:"LIVE 2",uid:3,index:4,selected:5,positions:positions.map((p,i)=>i%5===0?p:null)};
const more=encodeLibrary(target,{...current,banks:[...current.banks,other]},"LIB6");
assert.equal(more.free,58);checkC(more.target);
const chosen=readLibrary(convertLibrary(more.target,"LIB6",3).target,"LIB5");
assert.deepEqual(chosen.banks[0].positions,other.positions);assert.equal(chosen.work,null);
assert.equal(chosen.banks[0].selected,5);
const full={...current,banks:Array.from({length:8},(_,i)=>({...source.banks[0],uid:i+1,index:i,name:i?"BANK"+i:"DEFAULT"}))};
const all=encodeLibrary(initial,full,"LIB6");
assert.equal(all.free,4);
assert.throws(()=>checkC(all.target),/Cannot place/);
const upgraded=encodeLibrary(initial,source,"LIB6",1,true);
assert.equal(upgraded.free,54);
console.log("ABI 1.6 Basic Pack + 40 positions:",upgraded.free,"free pages");
checkC(upgraded.target);
const priorPack=basic("web/compat/abi14/");
assert.equal(encodeLibrary(initial,{...source,files:priorPack},"LIB6").free,41);
assert.throws(()=>encodeLibrary(initial,{...full,files:priorPack},"LIB6"),/57600 bytes/);
checkC(encodeLibrary(initial,{...full,files:new Map()},"LIB6").target);
assert.deepEqual([...new Set(pages6)],pages6);
const broken=target.slice();
broken[191*4096]^=1;readLibrary(broken,"LIB6");broken[192*4096]^=1;
assert.throws(()=>readLibrary(broken,"LIB6"));
const damaged=target.slice();damaged[4096*pages6[current.owners.indexOf(254)]+170]^=1;
assert.throws(()=>readLibrary(damaged,"LIB6"));
write("build/host/lib6.nor",target);
console.log("PASS LIB5 ↔ LIB6, 49 Basic, 40 presets, working, protected, sparse, full, selected bank, bad CRC");
