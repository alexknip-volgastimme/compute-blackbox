// SPDX-License-Identifier: GPL-3.0-only
import {firmwareVersion} from "./firmware-version.js?v=1";
import {readFirmwareInfo} from "./firmware-info.js?v=editor-081";
import {effectCapabilities} from "./llfx.js?v=editor-081";

export const minimumFirmware="0.8.0-alpha";
const [minMajor,minMinor,minPatch]=firmwareVersion(minimumFirmware);
export function supportedFirmware(version) {
  const parts=firmwareVersion(version);
  if (!parts?.every(Number.isSafeInteger)) return false;
  const [major,minor,patch]=parts;
  return major!==minMajor ? major>minMajor : minor!==minMinor ? minor>minMinor : patch>=minPatch;
}

// Validate the full editor and LLFX baseline once per connection. NOR dump
// and wireless file transfer are independent optional transport capabilities.
const required=[
  "editor","incremental","editorEvents","presetColors","copilot","presetMidi","globalMidi",
  "workingPreset","replaceInstalled","longTapMute","overclock","irRemove","wet","split",
  "extended","hostControls","levels","tails","pitchUnits","nativeClock","attackRetrig",
  "sequence","namDual","classicPitch","microPresets","metadata","rawInput","snapshot32",
  "midiIO","managedVoice","auxAudio","rawSplit","moduleUI","audioHeadroom","sequenceUI",
  "sharedTables","retainedBypassState"
];

export const updateMessage="Install COMPUTE "+minimumFirmware+" or newer in the firmware installer.";
// Only publish a session to Sound Editor or Copilot after both read-only
// identity pages agree. The installer has its own upgrade/recovery handshake.
export async function identifyEditor(selected,link) {
  const profile=({BlackBox_974:"Legacy",BlackBox_975:"Modern",BlackBox_976:"Legacy",BlackBox_977:"Modern"})[selected.id.text];
  const layout=/^BlackBox_97[67]$/.test(selected.id.text) ? "LIB6" : "LIB5";
  if (!profile) throw Error(updateMessage);
  const caps=await effectCapabilities(link,true);
  if (!caps.firmwareInfoAvailable) throw Error(updateMessage);
  const info=await readFirmwareInfo(link,true,true);
  if (!supportedFirmware(info.version)) throw Error("COMPUTE "+info.version+" · "+updateMessage);
  if (info.profile!==profile || info.layout!==layout || caps.slots!==16 ||
      !required.every(key=>caps[key]))
    throw Error("Incompatible pedal profile or editor capabilities. "+updateMessage);
  Object.assign(selected,caps,{firmwareInfo:info});
}
