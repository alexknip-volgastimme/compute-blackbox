// SPDX-License-Identifier: GPL-3.0-only
// Run standalone, or pass a lib6_factory guest directory with a staged NOR.
import assert from "node:assert/strict";
import {mkdirSync,mkdtempSync,readFileSync,readdirSync} from "node:fs";
import {main,loadPackage,factoryBuild} from "../tools/flash.mjs";
import {loadBuild,defaultVersion,previousVersion} from "../web/catalog.js";
import {Updater,pack7,unpack7,HS_QUERY,UPGRADE} from "../web/pxota.js";
import {crc32} from "../web/stock-assets.js";
import {deviceArchive} from "../web/recovery.js";
import {sha256hex} from "../web/pxpkg.js";
import {currentService,lib6Factory,serviceImage,migrationPlan,nativeStart,revisionPaths} from "../web/stock-plan.js";

const read=p=>new Uint8Array(readFileSync(p));
globalThis.fetch=async p=>new Response(read("web/"+p));
const ascii=s=>[...new TextEncoder().encode(s)];
const manifest=v=>"web/firmware/"+v+"/manifest.json";
mkdirSync("build",{recursive:true});
const folder=mkdtempSync("build/cli-");
const clean=["--clean-install","--backup-dir",folder];
let id,info,raw,chip;
const service=currentService(lib6Factory);
const input={id:"in",state:"connected",name:"USB-Midi",open(){}};
const output={id:"out",state:"connected",name:"USB-Midi",open(){},send(frame) {
  function reply(op,body) {
    input.onmidimessage({data:[240,...pack7([0,89,op,body.length&255,body.length>>8,0,...body,
      ~body.reduce((sum,v)=>sum+v,0)&255]),247]});
  }
  if (raw && frame.join()===UPGRADE.join()) return;
  if (frame.join()===HS_QUERY.join()) return reply(17,ascii(id.padEnd(27,"\0")));
  const h=unpack7(frame.slice(1,-1)).slice(6,13),page=h[5]+256*h[6];
  let payload;
  if (h[0]===9) payload=page ? ascii(info) : id.startsWith("BlackBox_0") ? [0] : id===service ? [16,0,0,0,0,0,64] : [16,255,1,255,255,255,255];
  else if (raw && h[0]===61) {
    if (page===65535) payload=[20,chip>>8&255,chip>>16,0,0,0,16,0,4];
    else if (page===65534) payload=[];
    else if (page>=2048) {
      const start=(page-2048)*4096;
      const crc=crc32(raw.subarray(start,start+4096));
      payload=[crc&255,crc>>>8&255,crc>>>16&255,crc>>>24];
    } else payload=raw.subarray(page*512,page*512+512);
  } else assert.fail("Unexpected write or command "+h[0]);
  reply(73,[...h,0,...payload]);
}};
const access={inputs:new Map([[input.id,input]]),outputs:new Map([[output.id,output]])};
async function run(args,code=0) {
  const log=[];
  const result=await main(args,{access,timing:{afterUpgrade:0,afterStep1:0,afterWrite:0,poll:1},say:s=>log.push(s)});
  assert.equal(result,code,log.join("\n"));
  return log.join("\n");
}
function boot(pkg) {
  id=pkg.product;
  info=["COMPUTE",pkg.version,pkg.profile,pkg.layout,pkg.llfxAbi,pkg.build].join("|");
}
for (const version of [defaultVersion,previousVersion,"0.8.8","0.8.3-fix"]) {
  const args={manifest:manifest(version)};
  const factory=await factoryBuild(args);
  for (const modern of [false,true]) {
    const browser=await loadBuild(version,modern),pkg=factory.packageFor(modern);
    assert.deepEqual(pkg.image,browser.image);
    for (const k of ["version","build","llfxAbi","profile","layout","sha256"]) assert.equal(pkg[k],browser[k]);
    assert.equal(pkg.protocolId,browser.product);
    if (pkg.layout==="LIB6") assert.equal(pkg.appStart,modern?0x6000:0x4000);
    const explicit=await factoryBuild(args,await loadPackage(args.manifest,{file:pkg.path}));
    assert.throws(()=>explicit.packageFor(!modern),/physical/);
    const flags=["--dry-run","--manifest",args.manifest];
    boot(pkg);
    for (const extra of [[],["--rescue"]])
      assert((await run([...flags,...extra])).includes(pkg.product));
    await run([...flags,"--package",factory.packageFor(!modern).path],2);
    await run([...flags,...clean]);
    id=modern?"BlackBox_023":"BlackBox_020";
    await run([...flags,...clean]);
    await run(flags,2);
  }
}
// Even if WinMM reuses the same route, never switch profiles on retry.
const {Updater: Pinned}=await import("../web/pxota.js?v=identity-1");
const original=Pinned.prototype.installOn;
boot(await loadBuild(defaultVersion,false));
let attempts=0;
try {
  Pinned.prototype.installOn=async ({link})=>{
    attempts++;
    link.close();
    boot(await loadBuild(defaultVersion,true));
    throw Object.assign(Error("test disconnect"),{code:"lost"});
  };
  assert.match(await run(["--confirm-flash","--rescue","--timeout","3"],2),/identity changed/);
  assert.equal(attempts,1);
} finally { Pinned.prototype.installOn=original; }
assert.deepEqual(readdirSync(folder),[]);
console.log("PASS CLI profiles, manifest identity, dry runs, clean, rescue and explicit mismatch");

if (process.argv[2]) {
  const dir=process.argv[2];
  raw=read(dir+"/factory-stage");
  chip=parseInt(process.argv[3]??"eb6014",16);
  const modern=nativeStart(raw)===0x6000;
  const target=await loadBuild(defaultVersion,modern);
  const ufw=await serviceImage(read("web/"+revisionPaths[service]),service);
  const source=await deviceArchive({bytes:raw,jedec:chip,sha256:await sha256hex(raw)});
  const plan=await migrationPlan(source,source,ufw,target,true);
  // Misleading factory version and identical USB names across both reboots.
  id=modern?"BlackBox_020":"BlackBox_023";
  Updater.prototype.serve=async (_,bytes)=>{
    assert.deepEqual(bytes,ufw);
    id=service;
    return {finished:true};
  };
  let writes=0;
  Updater.prototype.write=async (_,transfer)=>{
    assert.deepEqual(transfer,plan.transfer);
    if (!writes++) {
      const pin=transfer.slice(0x100420,0x100440);
      raw.set(pin,0xbcd00);
      raw.set(pin.map(v=>255-v),0xbcd20);
      raw.fill(255,0xb2000,0xb7000);
      if (dir.includes("--issue56")) {
        const cut=read(dir+"/interrupted");
        assert.deepEqual(raw.subarray(0xb2000),cut.subarray(0xb2000));
        raw=cut;
      }
      return {finished:false};
    }
    raw=plan.target;
    if (dir.includes("--issue56")) assert.deepEqual(raw,read(dir+"/resumed"));
    boot(target);
    return {finished:true};
  };
  const args=["--confirm-flash",...clean];
  await run(args,1);
  assert.equal(writes,1);
  assert.deepEqual(read(folder+"/"+readdirSync(folder)[0]),source);
  await run(args);
  assert.equal(writes,2);
  console.log("PASS CLI staged install, backup, Resume and post-readback",target.profile);
}
