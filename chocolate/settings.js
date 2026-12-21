// SPDX-License-Identifier: GPL-3.0-only
// FootCtrlPlus layout adapted from Chocolate Studio's MAPPING.md and
// chocolate-midi-editor (including custom MIDI payloads). MIT credits in ../NOTICE.txt.
import {cc} from "../midi-defaults.js";

export const SIZE=0x5c5e, ID="FootCtrlPlus_016";
export const ADV=93, STRIDE=417, END=ADV+32*STRIDE;
export const limits=[0x5c55,0x5c56,null,0x5c57], initial=0x5c58, polarity=0x5c5a;
export const modes=["Program Change · A","Control Change · B","Custom CC","Advanced Custom",
  "Manufacturer","Touch Screen","Video","Keyboard A","Keyboard B","Multimedia","Custom Keyboard","Mix Key","Speaker"];
export const triggers=["Single Step","Toggle","Press/Release","Long Press","Short/Long Press"];
export const banks=[["Press"],["First press","Second press"],["Press","Release"],["Hold"],["Short","Long"]];
export const types=["Program Change","Control Change","Note On","Note Off","SysEx"];
export const letters="ABCD";
export const at=(group,key)=>ADV+(group*4+key)*STRIDE;
export const slot=(s,b,i)=>s+1+80*b+5*i;
export const payload=(s,b)=>s+161+128*b;
export const sequence=(bytes,s,b)=>Array.from({length:16},(_,i)=>slot(s,b,i)).filter(p=>bytes[p]);
export const hex=bytes=>Array.from(bytes,n=>n.toString(16).padStart(2,"0")).join(" ").toUpperCase();
export function validSysEx(bytes) {
  return bytes.length>=3 && bytes.length<=127 && bytes[0]===240 && bytes.at(-1)===247 &&
    bytes.slice(1,-1).every(n=>n<128);
}
export function parseSysEx(text) {
  const values=text.trim().split(/\s+/);
  if (!values.every(x=>/^[\da-f]{2}$/i.test(x))) throw Error("Use hexadecimal bytes separated by spaces.");
  const data=values.map(x=>parseInt(x,16));
  if (!validSysEx(data)) throw Error("Use F0 … F7 with 1–125 seven-bit data bytes.");
  return data;
}

const moment=(name,number)=>({name,trigger:2,press:[1,number,127],release:[1,number,0]});
export const templates={
  Scenes:Array.from(letters,(letter,i)=>({name:"Scene "+letter,trigger:0,press:[1,cc.scene,i]})),
  Performance:[moment("Scene Previous",cc.scenePrev),moment("Scene Next",cc.sceneNext),
    moment("FX Foot 1",cc.foot1),moment("FX Foot 2",cc.foot2)],
  Presets:[moment("Preset Previous",cc.presetPrev),moment("Preset Next",cc.presetNext),
    moment("Tap Tempo",cc.tap),moment("Tuner",cc.tuner)]
};
export const actions=[...Object.values(templates).flat(),moment("Expression",cc.expression),
  ...Array.from({length:40},(_,i)=>({name:"Preset "+String(i).padStart(2,"0"),trigger:0,press:[0,i]}))];

export function assigned(bytes,s) {
  return actions.find(a=>a.trigger===bytes[s] && [a.press,a.release].every((msg,b)=>{
    const seq=sequence(bytes,s,b);
    return msg ? seq.length===1 && msg.every((v,i)=>bytes[seq[0]+2+i]===v) &&
      (!b || bytes[seq[0]+1]===bytes[sequence(bytes,s,0)[0]+1]) : !seq.length;
  }));
}

// Offline projects describe only intentional edits. A zero-filled scratch
// buffer is never a device image. Imported snapshots keep even opaque bytes.
export class Draft {
  constructor(image) {
    this.full=!!image;
    this.bytes=image ? image.slice() : new Uint8Array(SIZE);
    this.mask=new Uint8Array(SIZE);
    if (!image) {
      this.put(0,3);
      this.put(2,0);
    }
  }
  put(offset,...values) {
    if (!Number.isInteger(offset) || offset<0 || offset+values.length>SIZE ||
        values.some(v=>!Number.isInteger(v) || v<0 || v>255)) throw Error("Invalid configuration value.");
    this.bytes.set(values,offset);
    this.mask.fill(1,offset,offset+values.length);
  }
  paste(start,records) {
    // Transfer assignments without exporting the source bank's unused payload
    // or spare bytes over the destination's original data.
    const candidate=this.bytes.slice();
    candidate.set(records,start);
    const allowed=validate(candidate);
    records.forEach((value,i)=>{if (allowed[start+i]) this.put(start+i,value);});
  }
  assign(s,action) {
    this.put(s,action.trigger);
    [action.press,action.release].forEach((message,b)=>{
      for (let i=0;i<16;i++) this.put(slot(s,b,i),0);
      if (message) this.put(slot(s,b,0),1,this.bytes[2],...message);
    });
  }
  template(name,group) {
    const all=name==="All";
    this.put(0,3);
    if (all) {
      this.put(limits[3],2);
      this.put(initial,0);
    } else if (group>this.bytes[limits[3]]) this.put(limits[3],group);
    (all ? Object.values(templates) : [templates[name]]).forEach((row,g)=>
      row.forEach((action,k)=>this.assign(at(all ? g : group,k),action)));
    this.put(1,0);
    this.put(12,cc.expression);
    this.put(13,1,this.bytes[2],cc.expression,0,127);
  }
  sysex(s,b,text) {
    const data=parseSysEx(text);
    this.put(payload(s,b),data.length,...data);
    this.put(slot(s,b,0),1,this.bytes[2],4,0,0);
  }
  merge(base) {
    const out=base.slice();
    const allowed=validate(this.bytes);
    this.mask.forEach((flag,i)=>{if (flag && allowed[i]) out[i]=this.bytes[i];});
    if (this.mask[limits[3]] && out[initial]>out[limits[3]]) out[initial]=0;
    validate(out);
    return out;
  }
  save() {
    return JSON.stringify({format:"COMPUTE/FootCtrlPlus",version:1,layout:ID,
      bytes:btoa(String.fromCharCode(...this.bytes)),
      edits:this.full ? null : btoa(String.fromCharCode(...this.mask))});
  }
}

const globals=new Map([[0,12],[1,1],[2,15],[12,129],[limits[0],31],[limits[1],31],
  [limits[3],7],[initial,7],[polarity,1],[0x5c5b,1],[0x5c5c,1]]);
for (let i=3;i<11;i++) globals.set(i,i%2 ? 1 : 133);

// Return the editable footprint. Never transplant keyboard, mix, unknown
// bytes, inactive records, spare PC bytes or custom payload padding from files.
export function validate(bytes) {
  if (!(bytes instanceof Uint8Array) || bytes.length!==SIZE) throw Error("Expected a 23,646-byte Chocolate Plus image.");
  const mask=new Uint8Array(SIZE);
  function field(p,max) {
    if (bytes[p]>max) throw Error("Unrecognized Chocolate Plus settings. Check the file or device revision.");
    mask[p]=1;
  }
  for (const [p,max] of globals) field(p,max);
  for (let p=13;p<ADV;p+=5) {
    field(p,1);
    if (bytes[p]) {
      field(p+1,15);
      for (let j=2;j<5;j++) field(p+j,127);
    }
  }
  for (let s=ADV;s<END;s+=STRIDE) {
    field(s,4);
    for (let b=0;b<2;b++) {
      for (let i=0;i<16;i++) {
        const p=slot(s,b,i);
        field(p,1);
        if (!bytes[p]) continue;
        field(p+2,4);
        if (bytes[p+2]===4) {
          const raw=payload(s,b);
          if (i || sequence(bytes,s,b).length!==1 || !bytes[raw] || bytes[raw]>127)
            throw Error("Custom MIDI must be the only message in its bank.");
          field(p+1,15);
          mask.fill(1,raw,raw+1+bytes[raw]);
        } else {
          field(p+1,15);
          field(p+3,127);
          if (bytes[p+2]!==0) field(p+4,127);
        }
      }
    }
  }
  return mask;
}

export function loadSettings(data,fcp=false) {
  let bytes=data, edits=null;
  if (!fcp) {
    const file=JSON.parse(new TextDecoder().decode(data));
    if (file?.format!=="COMPUTE/FootCtrlPlus" || file.version!==1 || file.layout!==ID)
      throw Error("Unsupported settings format or version.");
    const decode=value=>Uint8Array.from(atob(value),c=>c.charCodeAt(0));
    bytes=decode(file.bytes);
    if (file.edits!==null) {
      edits=decode(file.edits);
      if (edits.length!==SIZE || edits.some(v=>v>1)) throw Error("Invalid offline settings.");
    }
  }
  const allowed=validate(bytes), draft=new Draft(bytes);
  draft.full=!edits;
  draft.mask=edits ? allowed.map((v,i)=>v & edits[i]) : allowed;
  return draft;
}
