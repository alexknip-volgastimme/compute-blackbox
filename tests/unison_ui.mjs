// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { describeModule } from "../web/llfx-description.js";
const image = readFileSync("build/modules/pedal-effects/unison.llfx");
const mod = describeModule(image);
assert.equal(mod.name, "UNISON");
assert.equal(mod.category, "MOD");
assert.equal(mod.id, 0x554e4953);
assert.equal(mod.version, 2);
assert.deepEqual(mod.params.map(p => [p.name,p.min,p.max,p.value,p.step,p.order,p.hidden]), [
    ["DETUNE",0,100,12,1,0,false],
    ["VOICES",1,9,4,1,1,false],
    ["WIDTH",0,100,100,1,2,false],
    ["MIX",0,100,50,1,3,false],
    ["LEVEL",0,24,12,1,4,false],
]);
assert.deepEqual(mod.params.map(p => p.stable.offset), [0,8,24,40,48]);
assert.deepEqual(mod.params[4].choices, Array.from({length:25}, (_,i) =>
    (i > 12 ? "+" : "") + (i-12) + " dB"));
assert.equal(mod.layout.sections.length,0);
assert.deepEqual(mod.layout.fields,Array(5).fill({group:0,widget:4}));
const cat = JSON.parse(readFileSync("web/modules/catalog.json"));
const row = cat.modules.filter(m => Number(m.id) === mod.id);
assert.equal(row.length, 1);
assert.equal(row[0].name, mod.name);
assert.equal(row[0].version, mod.version);
assert.equal(row[0].file, "pedal-effects-v1/UNISON.llfx");
assert.deepEqual(image, readFileSync("web/modules/" + row[0].file));
const archive = JSON.parse(readFileSync("archive/llfx/legacy/catalog.json"));
assert(!archive.modules.some(m => Number(m.id) === mod.id || m.name === mod.name));
console.log("UNISON editor and catalog checks OK");
