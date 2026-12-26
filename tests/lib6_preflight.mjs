// SPDX-License-Identifier: GPL-3.0-only
// Run after lib6_transition.mjs. No files are written and no device is opened.
import assert from "node:assert/strict";
import {readFileSync as file} from "node:fs";
import {preflight} from "../tools/lib6_preflight.mjs";
import {sha256hex} from "../web/pxpkg.js";
import {deviceArchive} from "../web/recovery.js";
globalThis.fetch=async path=>new Response(file("web/"+path));
const archive=async(bytes,jedec=0x856014)=>deviceArchive({bytes,jedec,sha256:await sha256hex(bytes)});
for(const profile of ["Legacy","Modern"]) {
  const name=profile==="Legacy"?"v4":"modern";
  const raw=new Uint8Array(file("build/lib6-test/up"+name+"-0"));
  const source=await archive(raw);
  const plan=await preflight(source,source.slice(),profile);
  assert.equal(plan.writes,0);
  assert.equal(plan.source,"0.8.5-lib6-proxy");
  assert(plan.objects>0 && plan.presets>0);
  await assert.rejects(preflight(source,source,name),/profile/);
  const bad=source.slice();bad[0x56000]^=1;
  await assert.rejects(preflight(bad,source,profile),/Damaged/);
  const other=raw.slice();other[0xff008]^=1;
  await assert.rejects(preflight(source,await archive(other),profile),/differ/);
  const wrong=await archive(raw,0x123414);
  await assert.rejects(preflight(wrong,wrong,profile),/NOR/);
  const app=raw.slice();app[0x47fff]^=1;
  const changed=await archive(app);
  await assert.rejects(preflight(changed,changed,profile));
  console.log("PASS offline round trip",profile,plan.targetBuild,plan.objects,plan.presets,plan.freePagesLIB6);
}
