// SPDX-License-Identifier: GPL-3.0-only
// Codec adapted from chocolate-midi-editor and Chocolate Studio (MIT, ../NOTICE.txt).
import {ADV,END,STRIDE,ID,SIZE,validate,slot,payload,validSysEx} from "./settings.js";

export function encode(cmd,body=[]) {
  const n=body.length, sum=body.reduce((a,b)=>a+b,0);
  const frame=[240];
  let acc=0,bits=0;
  for (const byte of [0,89,cmd,n&255,(n>>8)&255,n>>16,...body,~sum&255]) {
    acc|=byte<<bits;
    bits+=8;
    while (bits>=7) {
      frame.push(acc&127);
      acc>>>=7;
      bits-=7;
    }
  }
  if (bits) frame.push(acc);
  return Uint8Array.from([...frame,247]);
}

export function decode(frame) {
  if (frame[0]!==240 || frame.at(-1)!==247 || frame.length>2048) return null;
  let acc=0,bits=0;
  const raw=[];
  for (const byte of frame.subarray(1,-1)) {
    if (byte>127) return null;
    acc|=byte<<bits;
    bits+=7;
    if (bits>=8) {
      raw.push(acc&255);
      acc>>>=8;
      bits-=8;
    }
  }
  if (acc || bits===7 || raw[0]!==0 || raw[1]!==89 ||
      raw.length!==7+raw[3]+256*raw[4]+65536*raw[5] ||
      (raw.slice(6).reduce((a,b)=>a+b,0)&255)!==255) return null;
  return {cmd:raw[2],body:raw.slice(6,-1)};
}

const header=(p,n)=>[4,p&255,p>>8,0,0,n&255,n>>8,0];
const equal=(a,b)=>a.length===b.length && a.every((v,i)=>v===b[i]);

export async function identify(port) {
  const reply=await port.exchange(encode(0x11),0x11);
  const name=String.fromCharCode(...reply).split("\0")[0];
  if (!/^FootCtrlPlus_\d{3}$/.test(name)) throw Error("The selected device is not a Chocolate Plus.");
  return name;
}

async function read(port,start,length) {
  const bytes=new Uint8Array(length);
  for (let i=0;i<length;i+=1024) {
    const n=Math.min(1024,length-i), request=header(start+i,n);
    const reply=await port.exchange(encode(0x23,request),0x23);
    if (reply.length!==n+8 || !request.every((v,j)=>reply[j]===v)) throw Error("Unexpected configuration reply.");
    bytes.set(reply.slice(8),i);
  }
  return bytes;
}

export async function readDevice(port) {
  if (await identify(port)!==ID) throw Error("Unsupported revision. Configuration access requires "+ID+".");
  const bytes=await read(port,0,SIZE);
  validate(bytes);
  return bytes;
}

// CubeSuite uses whole assignment regions and individual scalar setters.
// Only send a region when its contents changed. Activate the mode last.
export function plan(before,after) {
  validate(before);
  const allowed=validate(after);
  for (let s=ADV;s<END;s+=STRIDE) {
    for (let b=0;b<2;b++) {
      const first=slot(s,b,0), raw=payload(s,b);
      if (!after[first] || after[first+2]!==4) continue;
      const data=after.subarray(raw+1,raw+1+after[raw]);
      const unchanged=before[first] && before[first+2]===4 &&
        equal(data,before.subarray(raw+1,raw+1+before[raw]));
      if (!unchanged && !validSysEx(data)) throw Error("Only complete SysEx messages can replace custom MIDI.");
    }
  }
  const ranges=[];
  const add=(start,n=1)=>ranges.push([start,n]);
  let expression=false, advanced=false;
  const switches=[];
  after.forEach((value,i)=>{
    if (before[i]===value) return;
    if (!allowed[i]) throw Error("Cannot write an unknown or inactive field.");
    if (!i) return;
    if (i>=13 && i<ADV) expression=true;
    else if (i>=ADV && i<END) {
      if ((i-ADV)%STRIDE===0) switches.push(i);
      else advanced=true;
    } else add(i);
  });
  if (advanced) ranges.unshift([ADV,END-ADV]);
  else switches.forEach(i=>add(i));
  if (expression) ranges.unshift([13,ADV-13]);
  if (after[0]!==before[0]) add(0);
  return ranges;
}

export async function writeDevice(port,baseline,target,backup) {
  const ranges=plan(baseline,target);
  const current=await readDevice(port);
  if (!equal(current,baseline)) throw Error("The controller changed. Read from Device before writing.");
  if (!ranges.length) return current;
  await backup(current.slice());
  for (const [start,length] of ranges) {
    for (let i=0;i<length;i+=1024) {
      const chunk=target.subarray(start+i,start+Math.min(i+1024,length));
      const ack=await port.exchange(encode(0x22,[...header(start+i,chunk.length),...chunk]),0);
      if (!equal(ack,[0])) throw Error("Controller rejected a write.");
    }
    const back=await read(port,start,length);
    if (!equal(back,target.subarray(start,start+length))) throw Error("Write verification failed.");
  }
  const verified=await read(port,0,SIZE);
  if (!equal(verified,target)) throw Error("Full readback differs. Check the backup before continuing.");
  return verified;
}
