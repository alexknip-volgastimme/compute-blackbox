// SPDX-License-Identifier: GPL-3.0-only
// After lib6_transition.mjs. Inputs are official native packages and M-EFCS.
import assert from "node:assert/strict";
import {readFileSync,writeFileSync} from "node:fs";
import {execFileSync} from "node:child_process";
import {deviceArchive} from "../web/recovery.js";
import {sha256hex} from "../web/pxpkg.js";
import {serviceImage,stockPlan,stock6,officialImage} from "../web/stock-plan.js";
import {factoryBank} from "../web/stock-assets.js";
const [v20,v23,zip]=process.argv.slice(2);
const read=name=>new Uint8Array(readFileSync(name));
const bank=await factoryBank([new Blob([read(zip)])]);
const dir="build/lib6-test/";
for (const modern of [0,1]) {
  const name=modern?"modern":"v4",version=modern?23:20,start=modern?0x6000:0x4000;
  const raw=read(dir+"up"+name+"-3"),dst=dir+"stock6-"+name;
  const image=await officialImage(read(modern?v23:v20),version);
  raw.set(image.subarray(0,start));
  if(!modern) raw.set(image.subarray(0xa3000,0xa4000),0xa3000);
  const a=await deviceArchive({bytes:raw,jedec:0x856014,sha256:await sha256hex(raw)});
  const service=await serviceImage(read("web/stock6-"+name+".bin"),stock6[modern]);
  const transfer=await stockPlan(a,image,bank,service,version);
  execFileSync("cc",["-O2","-DCOMPUTE_UNIFIED=1","-DCOMPUTE_M6=1","-DCOMPUTE_STOCK=2",
      "-DCOMPUTE_SERVICE_LIB6=1","-DCOMPUTE_SERVICE_V3=1","-DCOMPUTE_SERVICE_V4=1",
      "-DCOMPUTE_LIB6=1","-DCOMPUTE_DUAL=1","-DFROM_LIB6=1","-DMODEL_PROFILE="+modern,
      "-DCOMPUTE_MODERN="+modern,"tests/stock.c","-o",dst],{stdio:"inherit"});
  const inputs=[raw,service,transfer].map((x,i)=>{const f=dst+"."+i;writeFileSync(f,x);return f;});
  const env=process.env.STOCK_ALL_CUTS?process.env:{...process.env,STOCK_FOCUSED:"1"};
  execFileSync(dst,[...inputs,dst+".result"],{stdio:"inherit",env});
  const out=read(dst+".result");
  assert.deepEqual(out.slice(0,image.length),image);
  assert.deepEqual(out.slice(0xbf000,0xbf000+bank.length),bank);
  for (const [lo,end] of [[0, start],[0xbd000,0xbf000],[0xfd000,0x100000]])
    assert.deepEqual(out.slice(lo,end),raw.slice(lo,end));
  console.log("PASS Restore Stock from LIB6 to",version,"with factory sounds");
}
