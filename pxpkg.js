// SPDX-License-Identifier: GPL-3.0-only
// OpenPocket — .fwsc packages in the browser: the identity, the image the pedal reads during an update, and the
// check of an official package for the way back. Adapted from Felucca's web/fm1pkg.js (GPL-3.0, Leo Kuroshita,
// Hügelton Instruments).

const BLOCKS = 20, BLK = 0x30, KEEP = 0x2F;

// the package identity ("PocketX_924"): one marker byte after each of the first 20 blocks
export function productOf(fwsc) {
  if (fwsc.length < BLOCKS * BLK) throw new Error("not a .fwsc package (too short)");
  let s = "";
  for (let i = 0; i < BLOCKS; i++) {
    const m = fwsc[i * BLK + KEEP];
    if (m !== 0x7D) s += String.fromCharCode((m - i - 1) & 0xFF);
  }
  return s;
}

// the image the pedal addresses during an update: the .fwsc without its 20 marker bytes
export function logicalImage(fwsc) {
  const out = new Uint8Array(fwsc.length - BLOCKS);
  for (let i = 0; i < BLOCKS; i++) out.set(fwsc.subarray(i * BLK, i * BLK + KEEP), i * KEEP);
  out.set(fwsc.subarray(BLOCKS * BLK), BLOCKS * KEEP);
  return out;
}

export async function sha256hex(bytes) {
  const d = await crypto.subtle.digest("SHA-256", bytes);
  return [...new Uint8Array(d)].map((x) => x.toString(16).padStart(2, "0")).join("");
}

// JieLi UFW header (ENC 0xFFFF, CRC16): the entries of a package, or null when it is not a well-formed one
export function enc(b, key = 0xFFFF) {
  for (let i = 0; i < b.length; i++) {
    b[i] ^= key & 0xFF;
    key = ((key << 1) ^ (key & 0x8000 ? 0x1021 : 0)) & 0xFFFF;
  }
  return b;
}
export function crc16(b, c = 0) {
  for (const x of b) {
    c ^= x << 8;
    for (let i = 0; i < 8; i++) c = c & 0x8000 ? ((c << 1) ^ 0x1021) & 0xFFFF : (c << 1) & 0xFFFF;
  }
  return c;
}
export function ufwEntries(logical) {
  if (logical.length < 0x400) return null;
  const h = enc(logical.slice(0, 0x40));
  const dv = new DataView(h.buffer);
  const n = dv.getUint16(8, true);
  if (crc16(h.subarray(2, 0x40)) !== dv.getUint16(0, true) || !n || n > 11) return null;
  if (crc16(logical.subarray(0x40, 0x40 + n * 0x50)) !== dv.getUint16(2, true)) return null;
  const out = [];
  for (let i = 0; i < n; i++) {
    const e = enc(logical.slice(0x40 + i * 0x50, 0x40 + (i + 1) * 0x50));
    const v = new DataView(e.buffer);
    const name = new TextDecoder().decode(e.subarray(0x40)).replace(/\0[\s\S]*$/, "");
    const off = v.getUint32(8, true), len = v.getUint32(12, true);
    if (off + len > logical.length) return null;
    out.push({ type: v.getUint16(0, true), name, off, len, crcOk: crc16(logical.subarray(off, off + len)) === v.getUint16(4, true) });
  }
  return out;
}

// an OpenPocket package against its manifest entry ({ product, size, sha256 }), before anything is sent to a pedal:
// size, SHA-256, identity (Model_9NN) and the UFW structure. Returns { product, model, image } or throws an Error.
export async function verifyPackage(bytes, entry) {
  if (bytes.length !== entry.size) throw new Error(`the package is ${bytes.length} bytes, the manifest says ${entry.size}`);
  const sha = await sha256hex(bytes);
  if (sha !== entry.sha256) throw new Error(`SHA-256 mismatch: the package is ${sha}, the manifest says ${entry.sha256}`);
  const product = productOf(bytes);
  const m = /^(BlackBox)_9\d\d$/.exec(product);
  const expected = entry.protocolId ?? entry.product;
  if (!m || product !== expected) throw new Error(`the package identity is "${product}", the manifest says ${expected}`);
  const image = logicalImage(bytes);
  const ents = ufwEntries(image);
  const fl = ents && ents.find((e) => e.type === 0), ota = ents && ents.find((e) => e.type === 100);
  if (!fl || !ota || !fl.crcOk || !ota.crcOk) throw new Error("the package is damaged (UFW / CRC)");
  if (/^BlackBox_97[67]$/.test(product)) {
    const modern=product==="BlackBox_977",start=modern?0x6000:0x4000;
    const head=enc(image.slice(fl.off+96,fl.off+128));
    const marker=new TextDecoder().decode(image.subarray(ota.off+72,ota.off+140));
    if(entry.layout!=="LIB6" || entry.firmware!=="COMPUTE" || entry.appStart!==start ||
      entry.profile!==(modern?"Modern":"Legacy") || entry.loader!==(modern?"UFS8":"UFS7") ||
      fl.len!==0x54000 || ents.length!==2 || !marker.includes("FELUCCA-LOADER-1"+entry.loader) ||
      new DataView(head.buffer).getUint32(4,true)!==start || crc16(head.subarray(2))!==new DataView(head.buffer).getUint16(0,true))
      throw Error("Incompatible LIB6 package");
  }
  if (product==="BlackBox_974" || product==="BlackBox_975") {
    const modern=product==="BlackBox_975", loader=entry.layout==="LIB5" ? (modern?"UFS6":"UFS5") : (modern?"UFS4":"UFS3");
    const head=enc(image.slice(fl.off+96,fl.off+128));
    const start=new DataView(head.buffer).getUint32(4,true);
    if (start!==(modern?0x6000:0x4000) || (modern && start!==entry.appStart) ||
        crc16(head.subarray(2))!==new DataView(head.buffer).getUint16(0,true)) throw Error("Wrong JLFS profile");
    const marker=new TextDecoder().decode(image.subarray(ota.off+72,ota.off+140));
    if (entry.model!=="BlackBox" || entry.firmware!=="COMPUTE" || !["LIB4","LIB5"].includes(entry.layout) ||
        entry.loader!==loader || fl.len!==0x48000 || ents.length!==2 ||
        !marker.includes("FELUCCA-LOADER-1"+loader)) throw Error("Incompatible Unified package");
  }
  return { product, model: m[1], image, layout:entry.layout, firmware:entry.firmware };
}
