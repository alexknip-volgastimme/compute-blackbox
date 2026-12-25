// Compare the checked-out distribution with the catalog, entirely offline.
import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {readFile, readdir} from "node:fs/promises";
import {categoryName, checkModule, moduleMemory, requiresMenuUI, requiresReferences, requiresPanelUI, panelButton,
        realFft2048Declared, splitFft256Declared, asyncDuckDeclared, libraryName} from "../web/module-library.js";

const root = new URL("../web/modules/", import.meta.url);
const {format, modules} = JSON.parse(await readFile(new URL("catalog.json", root)));
assert.equal(format, 1);
assert.ok(modules.length, "empty LLFX catalog");
const files = modules.map(row => row.file);
assert.equal(new Set(files).size, files.length, "duplicate catalog path");
assert.equal(new Set(modules.map(row => row.id)).size, modules.length, "duplicate catalog ID");
const published = (await readdir(root, {recursive: true})).filter(path => path.endsWith(".llfx"));
assert.deepEqual(files.toSorted(), published.sort(), "catalog and distributed LLFX paths differ");

// A short pedal LCD label may differ from the full name in the editor.
const source = new URL("../modules/", import.meta.url);
const labels = new Map();
for (const file of await readdir(source, {recursive: true})) {
  if (!file.endsWith(".json")) continue;
  const spec = JSON.parse(await readFile(new URL(file, source)));
  if (!spec.id || !spec.parameters) continue;
  const id = Number(spec.id);
  assert(!labels.has(id), `Duplicate source ID in ${file}`);
  labels.set(id, spec);
}

for (const row of modules) {
  const bytes = await readFile(new URL(row.file, root));
  assert.equal(createHash("sha256").update(bytes).digest("hex"), row.sha256, row.file);
  assert.deepEqual(checkModule(bytes), {id: row.id, version: row.version}, row.file);
  // Authorship/provenance is independent of the installed UI capability.
  assert.ok(row.origin==="COMPUTE" || row.origin==="LEGACY", row.file);
  assert.equal(requiresMenuUI(bytes), row.uiVersion>=2, row.file);
  assert.equal(requiresReferences(bytes), row.uiVersion===3, row.file);
  if (requiresReferences(bytes)) assert.equal(row.minFirmware,"0.8.1",row.file);
  else if (bytes[6]===4 && bytes[32]>=2 && bytes.toString("ascii",68+24*(bytes[32]-2),79+24*(bytes[32]-2))==="FOOT SOURCE")
    assert.equal(row.minFirmware,"0.7.0-midi",row.file);
  else if (bytes[33]===7)
    assert.equal(row.minFirmware,"0.5.0-alpha-nam4",row.file);
  else if (splitFft256Declared(bytes))
    assert.equal(row.minFirmware,"0.5.0-alpha-fft3",row.file);
  else if (realFft2048Declared(bytes) || asyncDuckDeclared(bytes))
    assert.equal(row.minFirmware,"0.5.0-alpha-fft",row.file);
  else if (requiresMenuUI(bytes))
    assert.equal(row.minFirmware,requiresPanelUI(bytes)?"0.4.6":"0.4.5",row.file);
  assert.deepEqual(moduleMemory(bytes), {
    packageBytes: row.packageBytes, stateBytes: row.stateBytes, splitStateBytes: row.splitStateBytes,
  }, row.file);
  const [lcd, tag] = bytes.subarray(40, 60).toString("utf8").split("\0");
  const spec = labels.get(row.id);
  assert.equal(row.name, libraryName(row.name), row.file);
  assert(spec, `Missing source for ${row.file}`);
  assert.equal(row.version, spec.version, row.file);
  assert.equal(row.name, libraryName(spec.name), row.file);
  assert.equal(lcd.toUpperCase(), (spec.lcd_name ?? row.name).toUpperCase(), row.file);
  assert.equal(row.category, categoryName(tag), row.file);
  assert.equal(row.panelButton, panelButton(tag), row.file);
}
console.log(`PASS ${files.length} published LLFX: exact catalog inventory, identity, CRC, SHA-256 and memory`);
