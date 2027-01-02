// SPDX-License-Identifier: GPL-3.0-only
import { sha256hex, verifyPackage } from "./pxpkg.js";

// Stable releases in release order. The installer choices are configured separately.
const archivedModern = "m12-modern-01";
// tools/stage_firmware.py inserts immutable release entries from the firmware header.
const release = (version, digest) => ({version, digest, title:"COMPUTE "+version, series:"M12", paired:true});
const builds = [
  release("0.9.9-alpha", "c6962c3261739016be2a0c109a01324b201b688d39ae75adfeca81b2ff34614a"),
  release("0.9.7", "457fa68fea026218b0badbcbfaf8f411b2a3bf6c05c4e9e41b0eed50d59baa24"),
];
export const recommendedVersion = builds[0].version;
export const defaultVersion = recommendedVersion;
export const previousVersion = builds[1].version;
export const rollbackVersion = "0.9.4";
// These public links select a named version, never an old build of it.
const linked = ["0.9.6",rollbackVersion];
const testing = [
  release("0.9.9h", "33537cac520aa2d9174cb7ce727310d23c2977757bc4fa8e8a926c45a96116a0"),
  release("0.9.9g", "e0281ddf5733d3075525e20da6e700634044a5589b1d3dba17c9b4896569b0e6"),
  release("0.9.9f", "2529917a9bf45f541d6caa97076d2b226f7d4abe8a515b27d483f8536e5dbf17"),
  release("0.9.9e", "73c5a7305f1cd727c508a64198b29bfabb0d7267d8466824475a43f8fc530482"),
  release("0.9.9d", "225ac63d166dc90e921b2224c09a3aed63aa24bc571458c6b68399ab6518c56e"),
  release("0.9.9c", "82c0f8d136eb7c772e5b4794d938baddbd8e744e9f6e3a73524b2b164ead3874"),
  release("0.9.9b", "9523e7a02d79f5587438599c1baf367a0dcb89ba0c671107018dd7d02589f584"),
];
// Offer the current development build and preselect the recommended stable pair.
export const installerChoices = Object.freeze({current:"0.9.9h",previous:recommendedVersion});
export const installerVersion = requested =>
  linked.includes(requested) || [...builds,...testing].some(entry=>entry.version===requested)
    ? requested : defaultVersion;
export const installerChannel = version => version===installerChoices.current ? "Current Dev" :
  version===installerChoices.previous ? "Previous Stable" : version===rollbackVersion ? "Rollback" :
  version===previousVersion || linked.includes(version) ? "Earlier version" : "Testing";
// An interrupted transaction can pin a package older than either radio option.
export const recoveryVersions = Object.freeze([...builds,...testing].map(entry=>entry.version)
  .concat("0.9.7",...linked,"0.9.3","0.9.1","0.9.0","0.8.9"));
const archivedPairs = {
  "0.9.6": [
    {...release("0.9.6", "e44ac1dc557a9e4a47b1780e803788b8bbafcd128f2a60d1648e674af4d7454d"),
      manifest:"manifest-f6224d7764ba.json"},
  ],
  "0.9.3": [
    {...release("0.9.3", "9032b76678d27ee254f9756e6237e591851c9619ddf0aa2eaa1d417d6de21148"),
      manifest:"manifest-b7e06875a5f1.json"},
  ],
  "0.8.9": [
    {...release("0.8.9", "e910b4775cf103ccef46be608e8ca8f721d157a78727db50dd5415eced183245"),
      manifest:"manifest-d6abd858b1d0.json"},
    {...release("0.8.9", "0f1630392d42b4f6880380d526744cff793530f1bdb8b17d263b8d1b49e63016"),
      manifest:"manifest-120b31202a92.json"},
  ],
};
export function archivedBuildCount(version) { return archivedPairs[version]?.length ?? 0; }

async function getBytes(url) {
  const response = await fetch(url, { cache: "no-store" });
  if (!response.ok) throw new Error("Could not load " + url + " — HTTP " + response.status);
  return new Uint8Array(await response.arrayBuffer());
}

export async function loadBuild(version, modern=false, revision=0) {
  if (version==="0.9.5") throw Error("Withdrawn COMPUTE build");
  if (!Number.isInteger(revision) || revision<0 || revision>archivedBuildCount(version))
    throw Error("Unknown archived build");
  let build = revision ? archivedPairs[version][revision-1] :
    builds.find(entry => entry.version === version) ?? testing.find(entry => entry.version === version);
  if (!build) {
    const {archive} = await import("./firmware-archive.js?v=archive4-"+defaultVersion);
    build = archive(release, archivedModern).find(entry => entry.version === version);
  }
  if (!build) throw new Error("Unknown COMPUTE build");
  if (modern && build.modern) return {...await loadBuild(build.modern), selection:version};
  const dir = "./firmware/" + version + "/";
  const manifest = await getBytes(dir + (build.manifest ?? "manifest.json"));
  if (await sha256hex(manifest) !== build.digest) throw new Error("Manifest SHA-256 mismatch");
  const meta = JSON.parse(new TextDecoder().decode(manifest));
  const { packages, label } = meta;
  // Stock MIDI has no trustworthy physical profile. Defer the only FWSC
  // request until the staged backup reveals the native JLFS boundary.
  if (modern===null) {
    if (revision || version!==installerVersion(version) || meta.version!==version || !build.paired || packages.length!==2 ||
        !packages.every(entry=>entry.layout==="LIB6")) throw Error("Invalid factory release");
    return {version,selection:version,build:meta.build,label,layout:"LIB6",llfxAbi:meta.llfxAbi,packageFor:modern=>load(modern)};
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
