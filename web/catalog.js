// SPDX-License-Identifier: GPL-3.0-only
import { sha256hex, verifyPackage } from "./pxpkg.js";

// Publish the newest build first.
const archivedModern = "m12-modern-01";
// tools/stage_firmware.py inserts immutable release entries from the firmware header.
const release = (version, digest) => ({version, digest, title:"COMPUTE "+version, series:"M12", paired:true});
const builds = [
  release("0.8.3-fix", "e627e66fb2431899db9310820bf9e4af8a6911b83cef82fafac27cfc4156e7fa"),
];
const experiments = [
  release("0.8.6-lib6", "16eec2ece8afd4d13f2ab81c036b59b5a94c3cfbcb82bd19a231846334fc2ae6"),
  release("0.8.5-lib6-proxy", "9d44b19f90436661b6ec750b820dbbe6454dd2dded8946a749bb84ab19dae395"),
  release("0.8.4-dma", "f00662f580fc77232a1502b0c728b7d55a746e94907b9d69e017800dfd609dfc"),
];
export const defaultVersion = builds[0].version;
// Keep recovery and diagnostic images out of the public picker.
export function installerChoices() {
  return [builds[0], ...experiments.filter(entry=>["0.8.4-dma","0.8.5-lib6-proxy","0.8.6-lib6"].includes(entry.version))];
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
      packages.length !== 2 || entry?.protocolId !== "BlackBox_"+((entry?.layout==="LIB6" ? 976 : 974)+Number(modern))))
    throw Error("Inconsistent firmware profile");
  const pkg = await verifyPackage(await getBytes(dir + entry.file), entry);
  return { ...pkg, label, displayLabel: build.modern || version===archivedModern ? "COMPUTE · Previous experimental build" : build.displayLabel ?? label, sha256: entry.sha256,
    version, selection:version, file:entry.file, profile:entry.profile, build:meta.build };
}
