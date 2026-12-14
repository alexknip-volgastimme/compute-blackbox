// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {checkModule} from "../web/module-library.js";

const probe=await readFile(new URL("../build/host/fixtures/raw-input.llfx",import.meta.url));
assert.deepEqual(checkModule(probe),{id:0x54495257,version:1});
assert.throws(()=>checkModule(probe,...Array(14).fill(true),false),/RAW INPUT support/);
const voice=await readFile(new URL("../web/modules/pedal-effects-v1/sc-02maschine.llfx",import.meta.url));
assert.doesNotThrow(()=>checkModule(voice,...Array(14).fill(true),false));
console.log("PASS browser RAW INPUT capability check and existing input_peak module");
