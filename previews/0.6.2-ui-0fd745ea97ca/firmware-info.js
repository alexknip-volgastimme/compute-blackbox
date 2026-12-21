// SPDX-License-Identifier: GPL-3.0-only
import {storageRequest} from "./llfx.js?v=identity-1";

// The original M-UPGRADE handshake supplies the protocol ID separately.
// The optional capabilities page never mounts storage or pauses the pedal.
export async function readFirmwareInfo(link, supported, strict=false) {
  try {
    if (supported===undefined) supported=(await storageRequest(link,9,0,[],1))[6]&128;
    if (!supported) return null;
    const bytes=await storageRequest(link,9,1,[],1);
    const fields=new TextDecoder().decode(bytes).split("|");
    const [product,version,profile,layout,abi,build]=fields;
    if (fields.length!==6 || product!=="COMPUTE" || !["Legacy","Modern"].includes(profile) ||
        !/^LIB\d+$/.test(layout) || !/^\d+\.\d+$/.test(abi) || !/^[a-f0-9]{12,40}$/.test(build) ||
        !/^\d+\.\d+\.\d+(?:-[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?(?:\+[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?$/.test(version))
      throw Error("Invalid firmware information");
    return {product,version,profile,layout,abi,build};
  } catch(error) {
    if (strict) throw error;
    return null; // A missing optional page must not prevent an update.
  }
}

// Three-digit factory IDs use the 001–099 range. The ID is a label
// and protocol hint. Flash validation decides which image can be written.
export function stockVersion(id) {
  const match=/^BlackBox_0(?!00)([0-9]{2})$/.exec(id?.text || "");
  return match ? Number(match[1]) : null;
}

function openPocketVersion(id) {
  return /^BlackBox_9[0-4][0-9]$/.test(id.text);
}

export function installedLabel({id,firmwareInfo:info}) {
  if (info) return info.product+" "+info.version;
  const stock=stockVersion(id), openPocket=openPocketVersion(id);
  if (stock!==null) return "Stock V"+stock;
  if (openPocket) return "OpenPocket family · "+id.text;
  if (id.model.startsWith("ota-")) return "Update loader";
  if (/^BlackBox_97[0-5]$/.test(id.text)) return "COMPUTE · Version unknown";
  return "Version unknown";
}

export function firmwareDetails({id,firmwareInfo:info}) {
  const stock=stockVersion(id);
  if (!info && stock!==null)
    return ["Product: Black Box","Firmware: Stock V"+stock,"Protocol ID: "+id.text].join("\n");
  const product=info?.product ?? (/^BlackBox_97[0-5]$/.test(id.text) ? "COMPUTE" : "Unknown");
  return ["Product: "+product, "Version: "+(info?.version ?? "Unknown"),
    "Profile: "+(info?.profile ?? "Unknown"), "Flash layout: "+(info?.layout ?? "Unknown"),
    "LLFX ABI: "+(info?.abi ?? "Unknown"), "Build: "+(info?.build ?? "Unknown"),
    "Protocol ID: "+id.text].join("\n");
}
