// SPDX-License-Identifier: GPL-3.0-only
import { sha256hex, verifyPackage } from "./pxpkg.js";

// Publish the newest build first.
const archivedModern = "m12-modern-01";
// tools/stage_firmware.py inserts immutable release entries from the firmware header.
const release = (version, digest) => ({version, digest, title:"COMPUTE "+version, series:"M12", paired:true});
const builds = [
  release("0.8.8", "04dcbb032d0f2e37e818a4eeb59f817ee19914d7b79db7220db3dafedfe65c9a"),
];
export const defaultVersion = builds[0].version;

async function getBytes(url) {
  const response = await fetch(url, { cache: "no-store" });
  if (!response.ok) throw new Error("Could not load " + url + " — HTTP " + response.status);
  return new Uint8Array(await response.arrayBuffer());
}

export async function loadBuild(version, modern=false) {
  let build = builds.find(entry => entry.version === version);
  if (!build) {
    const {archive} = await import("./firmware-archive.js?v=archive2-"+defaultVersion);
    build = archive(release, archivedModern).find(entry => entry.version === version);
  }
  if (!build) throw new Error("Unknown COMPUTE build");
  if (modern && build.modern) return {...await loadBuild(build.modern), selection:version};
  const dir = "./firmware/" + version + "/";
  const manifest = await getBytes(dir + "manifest.json");
  if (await sha256hex(manifest) !== build.digest) throw new Error("Manifest SHA-256 mismatch");
  const meta = JSON.parse(new TextDecoder().decode(manifest));
  const { packages, label } = meta;
  // Stock MIDI has no trustworthy physical profile. Defer the only FWSC
  // request until the staged backup reveals the native JLFS boundary.
  if (modern===null) {
    if (version!==defaultVersion || !build.paired || packages.length!==2 ||
        !packages.every(entry=>entry.layout==="LIB6")) throw Error("Invalid factory release");
    return {version,label,layout:"LIB6",llfxAbi:meta.llfxAbi,packageFor:modern=>load(modern)};
  }
  return load(modern);

  async function load(modern) {
    const profile = modern ? "Modern" : "Legacy";
    const entry = build.paired ? packages.find(p => p.profile === profile) : packages[0];
    if (build.paired && (meta.product !== "COMPUTE" || meta.version !== version ||
        packages.length !== 2 || entry?.protocolId !== "BlackBox_"+((entry?.layout==="LIB6" ? 976 : 974)+Number(modern))))
      throw Error("Inconsistent firmware profile");
    const pkg = await verifyPackage(await getBytes(dir + entry.file), entry);
    return { ...pkg, label, displayLabel: build.modern || version===archivedModern ? "COMPUTE · Previous experimental build" : build.displayLabel ?? label, sha256: entry.sha256,
      version, selection:version, file:entry.file, profile:entry.profile, llfxAbi:meta.llfxAbi, build:meta.build };
  }
}
