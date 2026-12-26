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
  release("0.8.8", "f3d0f34021661c6878d3af06e324b920096f8dbc660ded94952442adefe8492e"),
  release("0.8.7-switching", "3c329a73a0e18b7ffae0bfa96c066d5c998e0a7ce087de5592fc4dc25f535cc9"),
  release("0.8.6-lib6", "de82a881e2978c31ee2988fff25399ef022b85893eb2a332a3f7244d840d70be"),
  release("0.8.5-lib6-proxy", "9d44b19f90436661b6ec750b820dbbe6454dd2dded8946a749bb84ab19dae395"),
  release("0.8.4-dma", "f00662f580fc77232a1502b0c728b7d55a746e94907b9d69e017800dfd609dfc"),
];
export const defaultVersion = builds[0].version;
// The public installer can recommend an existing package independently of the LIB5 tools.
export function installerChoices() {
  return [
    {version:"0.8.6-lib6", label:"Recommended"},
    {version:"0.8.8", label:"Experimental"},
    {version:"0.8.7-switching", label:"Experimental"},
    {version:defaultVersion, label:"LIB5 Legacy"},
  ];
}
export function installerLinkChoice(version) {
  if (version==="0.8.4-dma" || version==="0.8.5-lib6-proxy")
    return {version, label:"Experimental"};
  return installerChoices().find(entry=>entry.version===version);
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
    version, selection:version, file:entry.file, profile:entry.profile, llfxAbi:meta.llfxAbi, build:meta.build };
}
