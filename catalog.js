// SPDX-License-Identifier: GPL-3.0-only
import { sha256hex, verifyPackage } from "./pxpkg.js";

// Publish the newest build first.
const archivedModern = "m12-modern-01";
// tools/stage_firmware.py inserts immutable release entries from the firmware header.
const release = (version, digest) => ({version, digest, title:"COMPUTE "+version, series:"M12", paired:true});
const builds = [
  release("0.8.1", "28f75c94738c56f9a9be4dc073d557ebfdc8e4e539dd00983be65fa10041fba7"),
];
const experiments = [
  release("0.8.2-dma", "97780f29b8ed79e2a690c9698ca89d34e726d886653bb821da1ba036312cb18f"),
];
export const defaultVersion = builds[0].version;
// Keep recovery and diagnostic images out of the public picker.
export function installerChoices() {
  return [builds[0],...experiments.filter(build=>build.version==="0.8.2-dma")];
}

async function getBytes(url) {
  const response = await fetch(url, { cache: "no-store" });
  if (!response.ok) throw new Error("Could not load " + url + " — HTTP " + response.status);
  return new Uint8Array(await response.arrayBuffer());
}

export async function loadBuild(version, modern=false) {
  let build = builds.find(entry => entry.version === version) ||
              experiments.find(entry => entry.version === version);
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
  const profile = modern ? "Modern" : "Legacy";
  const entry = build.paired ? packages.find(p => p.profile === profile) : packages[0];
  if (build.paired && (meta.product !== "COMPUTE" || meta.version !== version ||
      packages.length !== 2 || entry?.protocolId !== (modern ? "BlackBox_975" : "BlackBox_974")))
    throw Error("Inconsistent firmware profile");
  const pkg = await verifyPackage(await getBytes(dir + entry.file), entry);
  return { ...pkg, label, displayLabel: build.modern || version===archivedModern ? "COMPUTE · Previous experimental build" : build.displayLabel ?? label, sha256: entry.sha256,
    version, selection:version, file:entry.file, profile:entry.profile, build:meta.build };
}
