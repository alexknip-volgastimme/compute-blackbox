// SPDX-License-Identifier: GPL-3.0-only
import { sha256hex, verifyPackage } from "./pxpkg.js?v=lib5-1";

// Publish the newest build first.
const archivedModern = "m12-modern-01";
// tools/stage_firmware.py inserts immutable release entries from the firmware header.
const release = (version, digest) => ({version, digest, title:"COMPUTE "+version, series:"M12", paired:true});
const builds = [
  release("0.5.2-dma3", "4b64bdf207b8e8e1ca141b2e4106fe9a5036e603b8c2c492fdfe5e9fe9a28cf3"),
];
const experiments = [
  release("0.6.0-parallel", "8c58b9a39eb65a8f4ae1a4915507304dec5ed022ae72e8542c4106802664a3d9"),
  release("0.5.2-dma2", "c8f87c767e83f975bdbb76e1ca6b81e68a3b8ddb8fb0e9a74fede2337d38857c"),
  release("0.5.1-sram", "2cda6fbee89bbb4f6d3fa300a6f4a31d3f99ad6633155cd96ea00aa1fed8f969"),
  release("0.5.1-memory", "08385f3dc9db88ebc5f7baf4908c3e136cfa4878ce25cb6904d8d79ba0fdee3f"),
  {...release("0.5.0-alpha.hwdsp.1", "a9adbdf8aef21c991908aacd8702fd4b251878619a1eb1f4674ec2b872be0767"), displayLabel:"COMPUTE · Hardware DSP diagnostic"},
];
export const defaultVersion = builds[0].version;
// Keep recovery and diagnostic images out of the public picker.
export function installerChoices() {
  // loadBuild resolves the previous release against the pinned archive.
  return [...builds, ...experiments.filter(entry => ["0.6.0-parallel","0.5.2-dma2"].includes(entry.version)),
          {version:"0.5.2-dma", previous:true}];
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
    const {archive} = await import("./firmware-archive.js?v="+defaultVersion);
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
