// SPDX-License-Identifier: GPL-3.0-only
// One ordinary OTA per profile on a synthetic 1 MiB NOR, using the real host loader.
import {expandLibrary} from "../web/unified.js";
import {readFileSync as read, writeFileSync as write, mkdirSync} from "node:fs";
import {execFileSync as run} from "node:child_process";
import assert from "node:assert/strict";
import {loadBuild,defaultVersion,installerChoices} from "../web/catalog.js";
import {ufwEntries} from "../web/pxpkg.js";
import {pack7,HS_QUERY} from "../web/pxota.js";
import {main} from "../tools/flash.mjs";

function part(image,type) {
  const entry=ufwEntries(image).find(e=>e.type===type);
  assert(entry.crcOk);
  return image.slice(entry.off,entry.off+entry.len);
}

async function dryRun(pkg) {
  const input={id:"in",state:"connected",name:"In A",open(){}};
  const output={id:"out",state:"connected",name:"Out B",open(){},send(frame) {
    assert.deepEqual(frame,HS_QUERY);
    const id=[...new TextEncoder().encode(pkg.product.padEnd(27,"\0"))];
    const checksum=~id.reduce((a,b)=>a+b,0)&255;
    input.onmidimessage({data:[240,...pack7([0,89,17,27,0,0,...id,checksum]),247]});
  }};
  const access={inputs:new Map([[input.id,input]]),outputs:new Map([[output.id,output]])};
  for (const flags of [[],["--rescue"]]) {
    const log=[];
    assert.equal(await main(["--dry-run",...flags],{access,say:line=>log.push(line)}),0,log.join("\n"));
    assert(log.at(-1).includes(pkg.product));
  }
}

mkdirSync("build/host",{recursive:true});
globalThis.fetch=async p=>new Response(read("web/"+p));
const candidate=read("firmware/core/version.h","utf8").match(/#define COMPUTE_VERSION "([^"]+)"/)[1];
const base=candidate===defaultVersion ? installerChoices()[1].version : defaultVersion;
for (const modern of [false,true]) {
  const current=await loadBuild(candidate,modern);
  const previous=await loadBuild(base,modern);
  const other=await loadBuild(candidate,!modern);
  await dryRun(current);
  const path="build/host/"+current.profile;
  const start=modern?0x6000:0x4000;
  assert.deepEqual(part(previous.image,100),part(current.image,100));
  const nor=new Uint8Array(0x100000).fill(255);
  nor.set(part(previous.image,0));
  nor.set(expandLibrary(nor,false,true));
  nor.fill(0x57,0x48000,0x9a000);
  write(path+".nor",nor);
  write(path+".up",current.image);
  write(path+".wrong",other.image);
  run("cc",["-O2","-std=c11","-DCOMPUTE_M6=1","-DCOMPUTE_UNIFIED=1","-DCOMPUTE_MODERN="+Number(modern),"tests/stock.c","-o",path]);
  const params={stdio:"inherit",env:{...process.env,STOCK_FOCUSED:"1"}};
  run(path,[path+".nor",path+".wrong"],params);
  run(path,[path+".nor",path+".up","bridge",path+".out"],params);
  const output=new Uint8Array(read(path+".out"));
  assert.deepEqual(output.slice(start,0x48000),part(current.image,0).slice(start));
  assert.deepEqual(output.slice(0,start),nor.slice(0,start));
  assert.deepEqual(output.slice(0x48000,0xba000),nor.slice(0x48000,0xba000));
  assert.deepEqual(output.slice(0xbf000,0xe0000),nor.slice(0xbf000,0xe0000));
  console.log("PASS",current.profile,"CLI, OTA, previous loader, boot and library");
}
