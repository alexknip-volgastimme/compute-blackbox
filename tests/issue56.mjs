// SPDX-License-Identifier: GPL-3.0-only
// Model the older V23 → V20 residue underneath a real/synthetic Factory handoff.
// The caller verifies the official V20 package and supplies a synthetic RF journal.
import assert from "node:assert/strict";
import {crc16,sha256hex,logicalImage,ufwEntries} from "../web/pxpkg.js";

export async function issue56(raw,stock,length=631) {
  const view=new DataView(raw.buffer,raw.byteOffset);
  const put=(a,v)=>view.setUint32(a,v,true);
  const seal=(a,n)=>view.setUint16(a,crc16(raw.subarray(a+2,a+n)),true);
  const logical=logicalImage(stock), entry=ufwEntries(logical).find(e=>e.type===100);
  assert(entry.crcOk && entry.len===19969);
  const loader=logical.subarray(entry.off,entry.off+entry.len);
  for (const [start,end,hash] of [
    [32,4096,"32c2186875342fe1c89c537a6429590ca92b9b3151c1e5e6db4a54e4a72be957"],
    [4096,8192,"53d670ce90e2d651913b2417f8c10ea611db6277c5700873502e6818fe3652f8"],
    [32,19969,"a19bb1bee72c12af9db218fd713b903273ad9d4ae868d1300d8041d6235dc134"]
  ]) assert.equal(await sha256hex(loader.subarray(start,end)),hash);
  raw.fill(255,0xb2000,0xba000);
  for (const a of [0xb2000,0xb8000]) {
    put(a+4,a);
    put(a+8,loader.length);
    put(a+12,0xffffff41);
    raw.set(new TextEncoder().encode("LOADER.BIN\0SHA-2"),a+16);
    seal(a,32);
    raw.set(loader.subarray(32,a===0xb8000?8192:undefined),a+32);
  }
  const old=0xb7000,r=old+0xf00,n=view.getUint32(0xbcf2c,true);
  assert(length>n+4 && length<=0xf00);
  raw.copyWithin(old,0xbd000,0xbd000+n);
  const data=new Uint8Array(length-n-4).fill(0x56);
  put(old+n,(data.length<<20)|(321<<8)|(crc16(data)&255));
  raw.set(data,old+n+4);
  raw.copyWithin(r,0xbcf00,0xbcf70);
  put(r+40,old);
  put(r+44,length);
  put(r+72,0xb2000);
  seal(r,80);
  return raw;
}
