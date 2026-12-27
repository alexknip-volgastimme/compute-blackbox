// Verify each distributed manifest and package with the installer's own parser.
import {readFile, readdir} from "node:fs/promises";
import {defaultVersion, loadBuild} from "../web/catalog.js";
import {sha256hex,verifyPackage} from "../web/pxpkg.js";
import assert from "node:assert/strict";

const web = new URL("../web/", import.meta.url);
globalThis.fetch = async path => new Response(await readFile(new URL(path, web)));
const versions = new Set([defaultVersion]);
for (const dir of await readdir(new URL("firmware/", web), {withFileTypes:true})) {
  if (dir.isDirectory()) versions.add(dir.name);
}
for (const version of versions) {
  if (version!=="0.9.5") {
    await loadBuild(version);
    continue;
  }
  // Engineering reference only. The installer cannot resolve this pair.
  await assert.rejects(loadBuild(version),/Withdrawn/);
  const dir=new URL("firmware/0.9.5/",web);
  const raw=await readFile(new URL("manifest.json",dir));
  assert.equal(await sha256hex(raw),"a90e81b87a2d889fb70e6f9410dc5a8850ff7c8855f489c61a679bb06685bb0a");
  for (const entry of JSON.parse(raw).packages)
    await verifyPackage(new Uint8Array(await readFile(new URL(entry.file,dir))),entry);
}
console.log("PASS catalog, manifests and package digests for", versions.size, "firmware builds");
