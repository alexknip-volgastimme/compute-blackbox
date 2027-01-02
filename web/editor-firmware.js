// SPDX-License-Identifier: GPL-3.0-only
import {firmwareVersion} from "./firmware-version.js?v=1";
import {readFirmwareInfo} from "./firmware-info.js?v=editor-081";
import {effectCapabilities,editorExtensions,presetColorExtension} from "./llfx.js?v=editor-081";

export const minimumFirmware="0.8.0-alpha";
const [minMajor,minMinor,minPatch]=firmwareVersion(minimumFirmware);
export function supportedFirmware(version) {
  const parts=firmwareVersion(version);
  if (!parts) return false;
  const [major,minor,patch]=parts;
  return major!==minMajor ? major>minMajor : minor!==minMinor ? minor>minMinor : patch>=minPatch;
}

export const updateMessage="Install COMPUTE "+minimumFirmware+" or newer in the firmware installer.";
// Only publish a session to Sound Editor or Copilot after both read-only
// identity pages agree. The installer has its own upgrade/recovery handshake.
export async function identifyEditor(selected,link) {
  const profile=({BlackBox_974:"Legacy",BlackBox_975:"Modern",BlackBox_976:"Legacy",BlackBox_977:"Modern"})[selected.id.text];
  const layout=/^BlackBox_97[67]$/.test(selected.id.text) ? "LIB6" : "LIB5";
  if (!profile) throw Error(/^ota-/.test(selected.id.text) ? "Open Installer to resume the update." : updateMessage);
  const caps=await effectCapabilities(link,true);
  if (!caps.firmwareInfoAvailable) throw Error(updateMessage);
  const info=await readFirmwareInfo(link,true,true);
  if (!supportedFirmware(info.version)) throw Error("COMPUTE "+info.version+" · "+updateMessage);
  // Only the editor protocol and route shape are mandatory. Keep feature bits for individual operations.
  if (info.profile!==profile || info.layout!==layout || caps.slots!==16 || !caps.editor)
    throw Error("Incompatible pedal profile or editor capabilities. "+updateMessage);
  const extensions=layout==="LIB6" ? await editorExtensions(link) : 0;
  if ((extensions&40)===40) throw Error("Storage needs recovery. Open Installer and reconnect via USB.");
  selected.otaPending=(extensions&24)===24;
  Object.assign(selected,caps,{firmwareInfo:info,smartGate:!!(extensions&2),maintenanceMute:!!(extensions&4),extendedColors:!!(extensions&presetColorExtension)});
}
