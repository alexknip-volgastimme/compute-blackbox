// SPDX-License-Identifier: GPL-3.0-only
// Browser implementation of sdk/llfx/ir.py's LIR1 partition layout.
export function encodeCab(taps,slot,name) {
  if (!Number.isInteger(slot) || slot<0 || slot>7 || !taps.length || taps.length>8192 ||
      !taps.every(x=>Number.isFinite(x) && Math.abs(x)<=16)) throw Error("Invalid cabinet impulse");
  const sum=taps.reduce((s,x)=>s+Math.abs(x),0), gain=sum>1 ? .99/sum : 1;
  const n=taps.length, small=Math.floor((Math.min(n,512)-1)/32), large=Math.max(0,Math.ceil((n-512)/128));
  const b=new Uint8Array(172+132*small+516*large), v=new DataView(b.buffer);
  b.set([76,73,82,49]); v.setUint16(4,1,true); v.setUint16(6,slot,true);
  v.setUint32(8,b.length,true); v.setUint32(12,48000,true); v.setUint32(16,n,true);
  b.set(new TextEncoder().encode(name.replace(/[^ -~]/g," ").trim().slice(0,19)||"Cabinet"),20);
  for(let i=0;i<Math.min(n,32);i++) v.setFloat32(40+4*i,taps[i]*gain,true);
  let p=168;
  for(let offset=32;offset<n;) {
    const size=offset<512?32:128, bins=new Float64Array(2*size);
    for(let k=0;k<=size;k++) {
      let re=0,im=0;
      for(let t=0;t<size && offset+t<n;t++) {
        const a=Math.PI*k*t/size, x=taps[offset+t]*gain;
        re+=x*Math.cos(a); im-=x*Math.sin(a);
      }
      if(k===size) bins[1]=re;
      else {bins[2*k]=re;bins[2*k+1]=im;}
    }
    const scale=Math.max(...bins.map(Math.abs))/32767 || 1;
    v.setFloat32(p,scale,true); p+=4;
    for(const x of bins) {v.setInt16(p,Math.round(x/scale),true); p+=2;}
    offset+=size;
  }
  let crc=-1;
  for(const x of b.subarray(0,-4)) {crc^=x;for(let i=0;i<8;i++) crc=(crc>>>1)^((crc&1)?0xedb88320:0);}
  v.setUint32(p,~crc,true); return b;
}

export async function prepareCab(file,slot,long) {
  const raw=await file.arrayBuffer(), v=new DataView(raw);
  if(raw.byteLength<44 || v.getUint32(0)!==0x52494646 || v.getUint32(8)!==0x57415645) throw Error("Expected RIFF/WAVE");
  let rate;
  for(let p=12;p+8<=raw.byteLength;) {
    const size=v.getUint32(p+4,true);
    if(p+8+size>raw.byteLength) throw Error("Truncated WAV chunk");
    if(v.getUint32(p)===0x666d7420 && size>=16) {rate=v.getUint32(p+12,true);break;}
    p+=8+size+(size%2);
  }
  if(!rate) throw Error("Missing WAV sample rate");
  const decoded=await new OfflineAudioContext(1,1,48000).decodeAudioData(raw);
  if(decoded.numberOfChannels>2) throw Error("Expected mono or stereo cabinet WAV");
  const taps=new Float64Array(Math.min(decoded.length,long?8192:512));
  for(let c=0;c<decoded.numberOfChannels;c++) {
    const channel=decoded.getChannelData(c);
    for(let i=0;i<taps.length;i++) taps[i]+=channel[i]*(rate/48000)/decoded.numberOfChannels;
  }
  return encodeCab(taps,slot,file.name.replace(/\.wav$/i,""));
}
