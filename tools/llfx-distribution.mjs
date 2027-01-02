// Refresh or verify the derived distribution files using the active catalog.
import {checkPrebuilt} from "./llfx-prebuilt.mjs";
import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {readFileSync as read, writeFileSync as write, readdirSync, existsSync, unlinkSync} from "node:fs";
import {basename} from "node:path";
import {checkModule} from "../web/module-library.js";
import {DemoPedal} from "../web/demo-pedal.js";
import {editorDefinition,editorSlot} from "../web/llfx.js";
import {controlKey,controlRecord} from "../web/control-cache.js";

const sha256 = bytes => createHash("sha256").update(bytes).digest("hex");
const json = file => JSON.parse(read(file));
const refresh = process.argv[2] === "--refresh";
assert(process.argv.length === 2 || (refresh && process.argv.length === 3),
       "Usage: node tools/llfx-distribution.mjs [--refresh]");
const catalog = json("web/modules/catalog.json");
// The approved IDs follow the catalog unless a shipped Basic Pack binary is pinned.
const selection = json("tools/basic-pack.json");
assert.equal(catalog.format, 1);
checkPrebuilt(catalog.modules);
assert.equal(selection.format, 1);
assert.equal(selection.modules.length, 49, "Basic Pack requires 49 approved IDs");
const byId = new Map(catalog.modules.map(row => [row.id, row]));
assert.equal(byId.size, catalog.modules.length);
assert.deepEqual(new Set(selection.modules.map(row => row.id)).size, selection.modules.length);
const files = readdirSync("web/basic").filter(file => file.endsWith(".llfx"));

const expected = new Map();
// Use the same definition reader as a connected editor. Mode 4 omits
// the editor grid and defaults embedded in ABI 1.6.
// No virtual device or LLFX binary ships in this index.
const controls = [];
for (const row of catalog.modules) {
  const bytes = read("web/modules/" + row.file);
  assert.equal(sha256(bytes), row.sha256, row.file);
  const pedal = new DemoPedal();
  const module = pedal.install(bytes);
  assert.equal(module.id, row.id, row.file);
  assert.equal(module.version, row.version, row.file);
  pedal.seed([module]);
  const slot = bytes[6] === 6 ? await editorDefinition(pedal.link(), 0, pedal.rev)
                              : await editorSlot(pedal.link(), 0, pedal.rev, true, true, true);
  const key = controlKey(module.id, module.crc);
  controls.push(JSON.stringify(key) + ":" + JSON.stringify(controlRecord(key, slot)));
}
expected.set("web/modules/controls.json", "{\n" + controls.join(",\n") + "\n}\n");

const modules = selection.modules.map(({id, pin}) => {
  const row = byId.get(id);
  assert(row, `Basic Pack module ${id} is not in the active catalog`);
  assert.equal(row.origin, "COMPUTE", `Basic Pack requires a native module: ${row.name}`);
  assert.notEqual(row.distribution,"prebuilt","Basic Pack requires separately cleared source modules");
  const file = basename(row.file);
  assert(file.endsWith(".llfx"), row.file);
  const {version, sha256: digest} = pin ?? row;
  const image = read(pin ? "web/basic/" + file : "web/modules/" + row.file);
  assert.deepEqual(checkModule(image), {id, version}, file);
  assert.equal(sha256(image), digest, file);
  expected.set("web/basic/" + file, image);
  const {name, category, panelButton, origin, variant} = row;
  return {id, version, name, category, panelButton, file, sha256: digest, origin,
          ...(row.uiVersion ? {uiVersion:row.uiVersion,minFirmware:row.minFirmware} : {}),
          ...(variant === undefined ? {} : {variant})};
});
const wantedFiles = modules.map(row => row.file);
assert.equal(new Set(wantedFiles).size, wantedFiles.length, "Basic Pack filename collision");
const obsolete = files.filter(file => !wantedFiles.includes(file));
if (!refresh) assert.deepEqual(wantedFiles.sort(), files.sort());
const manifest = JSON.stringify({format: 1, modules}, null, 2) + "\n";
expected.set("web/basic/manifest.json", manifest);
const digest = sha256(manifest);
const storage = read("web/storage.js", "utf8");
const manifestPin = /(?<=const basicManifestSHA256=")[a-f0-9]{64}(?=";)/;
assert.match(storage, manifestPin);
expected.set("web/storage.js", storage.replace(manifestPin, digest));

// Invalidate cached backup code when its imports or the Basic Pack pin change.
const revision = "dist-" + sha256(expected.get("web/storage.js") + read("web/catalog.js", "utf8")).slice(0, 12);
function versionImport(file, dependency, key=revision) {
  const source = expected.get(file) ?? read(file, "utf8");
  const query = new RegExp(`(?<=["/]\\b${dependency.replace(".", "\\.")}\\?v=)[\\w-]+(?=")`);
  assert.match(source, query);
  expected.set(file, source.replace(query, key));
}
// Carry an updated manifest pin and catalog through the browser's ES module cache.
versionImport("web/stock.js", "catalog.js");
versionImport("web/installer.js", "catalog.js");
versionImport("web/stock.js", "storage.js");
versionImport("web/installer.js", "storage.js");
const stockRevision = "stock-" + sha256(expected.get("web/stock.js")).slice(0,12);
versionImport("web/installer.js", "stock.js", stockRevision);
const installerRevision = "installer-" + sha256(expected.get("web/installer.js")).slice(0,12);
versionImport("web/index.html", "installer.js", installerRevision);
const countLabel = /(?<=Install Basic Pack <small>\()\d+(?= native effects,)/;
const installer = expected.get("web/index.html");
assert.match(installer, countLabel);
expected.set("web/index.html", installer.replace(countLabel, String(modules.length)));

const prefix = "pedal-effects-v1/";
const sums = catalog.modules.filter(row => row.file.startsWith(prefix))
  .map(row => [row.file.slice(prefix.length), row.sha256])
  .sort(([a], [b]) => a < b ? -1 : a > b ? 1 : 0)
  .map(([file, digest]) => `${digest}  ${file}\n`).join("");
expected.set("web/modules/" + prefix + "SHA256SUMS", sums);

for (const [file, value] of expected) {
  const bytes = Buffer.from(value);
  if (existsSync(file) && bytes.equals(read(file))) continue;
  assert(refresh, `Stale distribution file ${file}. Run node tools/llfx-distribution.mjs --refresh`);
  write(file, bytes);
}
for (const file of obsolete) {
  assert(refresh, `Obsolete Basic Pack file ${file}`);
  unlinkSync("web/basic/" + file);
}
console.log(`PASS Basic Pack (${modules.length} active LLFX), manifest pin, ${controls.length} control descriptions and library SHA256SUMS`);
