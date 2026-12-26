// SPDX-License-Identifier: GPL-3.0-only
// One ordinary OTA per profile on a synthetic 1 MiB NOR, using the real host loader.
import {expandLibrary,readDirectory} from "../web/unified.js";
import {readFileSync as read, writeFileSync as write, mkdirSync} from "node:fs";
import {execFileSync,spawn} from "node:child_process";
import {once} from "node:events";
import assert from "node:assert/strict";
import {loadBuild,defaultVersion} from "../web/catalog.js";
import {ufwEntries,verifyPackage} from "../web/pxpkg.js";
import {pack7,unpack7,HS_QUERY} from "../web/pxota.js";
import {main} from "../tools/flash.mjs";

async function run(command,args,options) {
  const proc=spawn(command,args,options);
  assert.equal((await once(proc,"exit"))[0],0,command);
}

function part(image,type) {
  const entry=ufwEntries(image).find(e=>e.type===type);
  assert(entry.crcOk);
  return image.slice(entry.off,entry.off+entry.len);
}

async function dryRun(pkg,source=pkg) {
  const input={id:"in",state:"connected",name:"In A",open(){}};
  const output={id:"out",state:"connected",name:"Out B",open(){},send(frame) {
    let body;
    if (frame.join()===HS_QUERY.join()) {
      const id=[...new TextEncoder().encode(source.product.padEnd(27,"\0"))];
      body=[0,89,17,27,0,0,...id,~id.reduce((a,b)=>a+b,0)&255];
    } else {
      const request=unpack7(frame.slice(1,-1));
      assert.equal(request[6],9);
      const data=request[11] ? [...new TextEncoder().encode(`COMPUTE|${source.version}|${source.profile}|${source.layout}|1.4|${source.build}`)] :
        [16,255,1,255,255,255,255];
      const payload=[...request.slice(6,13),0,...data];
      body=[0,89,73,payload.length,0,0,...payload,~payload.reduce((a,b)=>a+b,0)&255];
    }
    input.onmidimessage({data:[240,...pack7(body),247]});
  }};
  const access={inputs:{values:()=>[input].values()},outputs:{values:()=>[output].values()}};
  for (const flags of [[],["--rescue"]]) {
    const log=[];
    assert.equal(await main(["--dry-run","--manifest","web/firmware/"+pkg.version+"/manifest.json",...flags],{access,say:line=>log.push(line)}),0,log.join("\n"));
    assert(log.at(-1).includes(pkg.product));
  }
}

mkdirSync("build/host",{recursive:true});
globalThis.fetch=async p=>new Response(read("web/"+p));
// Exercise both catalog copies, occupied pages, four scenes and unrelated
// user bytes on all six directed transitions of the current LIB5 trio.
const trio=new Set(["0.8.3-fix","0.8.4-dma","0.8.5-lib6-proxy"]);
const occupied=execFileSync("python3",["-c",`
import sys
sys.path.insert(0,"tools/compumulator")
from fixture import prepare, unified_fixture
p="web/modules/pedal-effects-v1/"
fixture=prepare([p+"KENTAUR.llfx"],16,scenes=[1,0,1,1],
                ir=p+"ir/Atlanta.llir",library_modules=[p+"NAM-DUAL.llfx"])
sys.stdout.buffer.write(unified_fixture(fixture,expanded=True,packed=True))
`]);
const compiled=new Set();
const candidate="0.5.2-dma2";
const rollback="0.5.0-blefix";
const parallel="0.6.1-parallel", ui="0.6.2-ui", dma3="0.5.2-dma3";
const withdrawn=path=>execFileSync("git",["show","45bb369d2051f8689d8cbf7c3d82074fe29f1ee1:web/firmware/0.7.8/"+path]);
for (const [base,target,prior] of [[defaultVersion,"0.7.7-memory"],["0.7.7-memory",defaultVersion],
  [defaultVersion,"0.8.2-dma"],["0.8.2-dma",defaultVersion],
  ["0.8.1",defaultVersion],
  ["0.8.3",defaultVersion,"0e41d0cb1efb"],
  ["0.8.5-lib6-proxy",defaultVersion],[defaultVersion,"0.8.5-lib6-proxy"],
  ["0.8.5-lib6-proxy","0.8.4-dma"],["0.8.4-dma","0.8.5-lib6-proxy"],
  ["0.8.4-dma",defaultVersion],[defaultVersion,"0.8.4-dma"],
  ["0.8.3",defaultVersion],[defaultVersion,"0.8.3"],
  [defaultVersion,"0.7.10-ble"],["0.7.10-ble",defaultVersion],
  ["0.8.0-alpha",defaultVersion],[defaultVersion,"0.8.0-alpha"],
  ["0.7.9",defaultVersion],[defaultVersion,"0.7.9"],
  [defaultVersion,"0.7.15-ble"],["0.7.15-ble",defaultVersion],
  [defaultVersion,"0.7.14-ble"],["0.7.14-ble",defaultVersion],
  ["0.7.13-ble","0.7.14-ble"],["0.7.14-ble","0.7.13-ble"],
  [defaultVersion,"0.7.13-ble"],["0.7.13-ble",defaultVersion],
  ["0.7.12-ble","0.7.13-ble"],["0.7.13-ble","0.7.12-ble"],
  [defaultVersion,"0.7.12-ble"],["0.7.12-ble",defaultVersion],
  ["0.7.11-ble","0.7.12-ble"],["0.7.12-ble","0.7.11-ble"],
  [defaultVersion,"0.7.11-ble"],["0.7.11-ble",defaultVersion],
  ["0.7.10-ble","0.7.11-ble"],["0.7.11-ble","0.7.10-ble"],
  ["0.7.8",defaultVersion],
  [defaultVersion,"0.7.6"],["0.7.6",defaultVersion],
  [defaultVersion,"0.7.6-ble"],["0.7.6-ble",defaultVersion],
  ["0.7.5",defaultVersion],[defaultVersion,"0.7.5"],
  ["0.7.5",defaultVersion,"2c60504e28b6"],["0.5.1-sram",parallel],[parallel,candidate],[candidate,parallel],
  ["0.5.2-dma",parallel],[parallel,"0.5.2-dma"],[defaultVersion,parallel],[parallel,defaultVersion],
  [defaultVersion,ui],[ui,defaultVersion],[parallel,ui],[ui,parallel],[ui,ui,"3e770e183227"],
  ["0.6.3-ui",defaultVersion],["0.7.0-midi",defaultVersion],["0.7.1-usbdma",defaultVersion],["0.7.2",defaultVersion],["0.7.3",defaultVersion],["0.7.4",defaultVersion],["0.7.3","0.7.3","86c8d6fe264a"],[dma3,defaultVersion],[defaultVersion,dma3]])
for (const modern of [false,true]) {
  const current=await loadBuild(target,modern);
  let previous;
  if (base==="0.7.8") {
    const manifest=JSON.parse(withdrawn("manifest.json"));
    const entry=manifest.packages.find(item=>item.profile===current.profile);
    previous=await verifyPackage(new Uint8Array(withdrawn(entry.file)),entry);
  } else if (prior) {
    const dir="web/firmware/"+base+"/";
    const earlier=JSON.parse(read(dir+"manifest-"+prior+".json"));
    const entry=earlier.packages.find(item=>item.profile===current.profile);
    previous=await verifyPackage(new Uint8Array(read(dir+entry.file)),entry);
    assert.notEqual(earlier.build,current.build);
  } else previous=await loadBuild(base,modern);
  const lib4=await loadBuild(rollback,modern);
  const other=await loadBuild(target,!modern);
  await dryRun(current,trio.has(base) && trio.has(target) ? previous : current);
  const path="build/host/"+current.profile;
  const start=modern?0x6000:0x4000;
  assert.equal(previous.layout,current.layout);
  assert.notDeepEqual(part(lib4.image,100),part(current.image,100));
  const nor=new Uint8Array(0x100000).fill(255);
  nor.set(part(previous.image,0));
  nor.set(expandLibrary(nor,false,true,current.layout==="LIB5"));
  nor.fill(0x57,0x48000,0x9a000);
  if (trio.has(base) && trio.has(target)) {
    assert.deepEqual(part(previous.image,100),part(current.image,100));
    nor.set(occupied,0x48000);
    // Non-erased markers even in otherwise unused upper sectors.
    for (const [lo,hi] of [[0x9a,0xbf],[0xe5,0x100]]) {
      for (let i=lo;i<hi;i++) if (nor[i*4096]===255) nor.fill(i^0x75,i*4096,i*4096+128);
    }
    assert.equal(readDirectory(nor,true,true,true).files.size,3);
  }
  write(path+".nor",nor);
  write(path+".up",current.image);
  write(path+".wrong",other.image);
  // The host model depends only on the hardware profile. Each invocation
  // still starts with a fresh process, NOR, source and destination package.
  if (!compiled.has(path)) {
    await run("cc",["-O2","-std=c11","-DCOMPUTE_M6=1","-DCOMPUTE_UNIFIED=1","-DCOMPUTE_MODERN="+Number(modern),"tests/stock.c","-o",path],{stdio:"inherit"});
    compiled.add(path);
  }
  const params={stdio:"inherit",env:{...process.env,STOCK_FOCUSED:"1"}};
  await run(path,[path+".nor",path+".wrong"],params);
  if (current.layout==="LIB5") {
    write(path+".old",lib4.image);
    await run(path,[path+".nor",path+".old"],params);
    const old=expandLibrary(nor,false,true);
    write(path+".old-nor",old);
    await run(path,[path+".old-nor",path+".up","bridge",path+".out"],
      {stdio:"inherit",env:{...params.env,STOCK_REJECT_LIB:"1"}});
  }
  await run(path,[path+".nor",path+".up","bridge",path+".out"],params);
  const output=new Uint8Array(read(path+".out"));
  assert.deepEqual(output.slice(start,0x48000),part(current.image,0).slice(start));
  assert.deepEqual(output.slice(0,start),nor.slice(0,start));
  assert.deepEqual(output.slice(0x48000,0xe0000),nor.slice(0x48000,0xe0000));
  assert.deepEqual(output.slice(0xe5000),nor.slice(0xe5000));
  console.log("PASS",current.profile,base,"→",target,"CLI, OTA, previous loader, boot and library");
}
