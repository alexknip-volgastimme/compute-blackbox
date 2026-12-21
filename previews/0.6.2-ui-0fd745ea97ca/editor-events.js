// SPDX-License-Identifier: GPL-3.0-only
import {unpack7} from "./pxota.js?v=copilot-01";

export function decodeEditorEvent(packet) {
  if (packet.byteLength!==11 || packet[0]!==1) return null;
  const view=new DataView(packet.buffer,packet.byteOffset,packet.byteLength);
  return {token:view.getUint32(1,true),sequence:view.getUint16(5,true),revision:view.getUint32(7,true)};
}

export function decodeUSBEditorEvent(frame) {
  if (frame.length!==23 || frame[0]!==0xf0 || frame[22]!==0xf7) return null;
  const bytes=unpack7(frame.slice(1,-1));
  if (bytes.length!==18 || bytes[0] || bytes[1]!==0x59 || bytes[2]!==0x4a ||
      bytes[3]!==11 || bytes[4] || bytes[5] ||
      (bytes.slice(6).reduce((sum,b)=>sum+b,0)&255)!==255) return null;
  return decodeEditorEvent(Uint8Array.from(bytes.slice(6,17)));
}
