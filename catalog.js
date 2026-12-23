// SPDX-License-Identifier: GPL-3.0-only
import { sha256hex, verifyPackage } from "./pxpkg.js?v=lib5-1";

// Publish the newest build first.
const archivedModern = "m12-modern-01";
// tools/stage_firmware.py inserts immutable release entries from the firmware header.
const release = (version, digest) => ({version, digest, title:"COMPUTE "+version, series:"M12", paired:true});
const builds = [
  release("0.7.9", "56eea249a3ae614b2526507a15e9cd4ba57c3dc58bd84bf89a8e183579b54d0b"),
];
const experiments = [
  release("0.7.15-ble", "3f4c79e4e0df467fe919fad16e33e829463e596c00df7ad4dd143c4773599c82"),
  release("0.7.14-ble", "e50c401d866e9e051beb957d77217676c16e42a03de0a8573b336f1db247db8c"),
  release("0.7.13-ble", "d2f30f619c42bbd67da3e83c72216373b4ba89b7b494fdaeb23fc280c4669e3b"),
  release("0.7.12-ble", "a88a417d45d7dceab1cf1312a597766b2a6bf6176dbe363bb212bd243ac48b14"),
  release("0.7.11-ble", "bd939c94632a67d855e8dbceae5ab3fa2852fa4f736495c009d384fbc9390f67"),
  release("0.7.10-ble", "bd62a47ce1ddf413858828bb3325e44798866eb79bad035673396eba70a9141a"),
  release("0.7.7-memory", "e092b94330298f59998c2b89edb76ffc2c0386bfcd418ad85d81e44fd6071dcc"),
  release("0.7.6-ble", "722de8a694c0897cf48b608519b8c8b09e3d9cb99ef33825deba92fb5cff19b6"),
  release("0.6.2-ui", "e3a438d7de0a5fea53b93fd8d58078fea0647b95b46cf61366ad6e8c637fd02e"),
  release("0.6.1-parallel", "a127585369948d07f6d01a94d086e44a4e503ce80b45f9b7fef6d906d2b4e183"),
  release("0.5.2-dma2", "c8f87c767e83f975bdbb76e1ca6b81e68a3b8ddb8fb0e9a74fede2337d38857c"),
  release("0.5.1-sram", "2cda6fbee89bbb4f6d3fa300a6f4a31d3f99ad6633155cd96ea00aa1fed8f969"),
  release("0.5.1-memory", "08385f3dc9db88ebc5f7baf4908c3e136cfa4878ce25cb6904d8d79ba0fdee3f"),
  {...release("0.5.0-alpha.hwdsp.1", "a9adbdf8aef21c991908aacd8702fd4b251878619a1eb1f4674ec2b872be0767"), displayLabel:"COMPUTE · Hardware DSP diagnostic"},
];
export const defaultVersion = builds[0].version;
// Keep recovery and diagnostic images out of the public picker.
export function installerChoices() {
  return [...builds, experiments.find(entry => entry.version === "0.7.15-ble"),
          experiments.find(entry => entry.version === "0.7.14-ble"),
          experiments.find(entry => entry.version === "0.7.13-ble"),
          experiments.find(entry => entry.version === "0.7.12-ble"),
          experiments.find(entry => entry.version === "0.7.11-ble"),
          experiments.find(entry => entry.version === "0.7.10-ble"),
          experiments.find(entry => entry.version === "0.7.7-memory"),
          {version:"0.5.2-dma3",previous:true}];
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
