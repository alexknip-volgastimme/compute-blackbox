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

// Keep the published Plus layout and its JSON v1 identifiers stable.
export const plus={
  name:"Chocolate Plus",id:ID,format:"COMPUTE/FootCtrlPlus",size:SIZE,read:1024,write:1024,
  advanced:3,custom:2,channel:2,trs:1,exp:12,exprBase:13,command:4,latch:3,
  groups:8,base:ADV,end:END,stride:STRIDE,at,payload,modes,editable:[0,1,2,3],limits
};
// FootCtrl measurements and captures, see NOTICE. Bank data and custom
// payloads are disjoint. The fifth 161-byte block belongs to the pedal.
export const original={
  name:"Chocolate",id:"FootCtrl_030",format:"COMPUTE/FootCtrl",size:1858,read:256,write:128,
  advanced:9,custom:7,channel:1,trs:12,exp:10,exprBase:658,command:2,latch:3,
  groups:1,base:13,end:657,stride:161,limits:[],
  at:(g,k)=>13+k*161,
  payload:(s,b)=>818+b*512+(s-13)/161*128,
  modes:["Program Change · A","Program Change · B","Touch Screen","Keyboard A","Keyboard B",
    "Multimedia","Manufacturer","Custom CC","Video","Advanced Custom","Custom Keyboard","Control Change · C"],
  editable:[0,1,11,7,9]
};
export const models=new Map([[ID,plus],[original.id,original],["FootCtrl_031",original]]);
export function layout(bytes) {
  if (bytes instanceof Uint8Array) {
    if (bytes.length===SIZE) return plus;
    if (bytes.length===original.size) return original;
  }
  throw Error("Unexpected configuration size.");
}
// Advanced Custom uses the same five-byte message rows on both models.
export function bankMessages(channel,bank,program) {
  if([channel,bank,program].some((v,i)=>!Number.isInteger(v)||v<0||v>=[16,8,40][i])) throw Error("Invalid bank selection");
  return [[1,channel,1,0,0],[1,channel,1,32,bank],[1,channel,0,program,0]];
}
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

// Type 4 is transmitted verbatim on FootCtrl. Accept complete MIDI messages
// with explicit status bytes, including framed SysEx, never partial data.
export function validMidi(bytes) {
  if (!bytes.length || bytes.length>127) return false;
  for (let i=0;i<bytes.length;) {
    const status=bytes[i++];
    if (status<128) return false;
    if (status===240) {
      const end=bytes.indexOf(247,i);
      if (end<0 || !validSysEx(bytes.slice(i-1,end+1))) return false;
      i=end+1;
      continue;
    }
    const n=status<240 ? ([12,13].includes(status>>4) ? 1 : 2) :
      ({241:1,242:2,243:1,246:0,248:0,250:0,251:0,252:0,254:0,255:0})[status];
    if (n===undefined || i+n>bytes.length) return false;
    for (let k=0;k<n;k++) if (bytes[i++]>=128) return false;
  }
  return true;
}
function parseMidi(text) {
  const values=text.trim().split(/\s+/);
  const bytes=values.map(x=>parseInt(x,16));
  if (!values.every(x=>/^[\da-f]{2}$/i.test(x)) || !validMidi(bytes))
    throw Error("Use complete MIDI messages, up to 127 hex bytes.");
  return bytes;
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
  constructor(image,id=image ? layout(image).id : ID) {
    this.model=models.get(id);
    this.id=id;
    if (!this.model || (image && layout(image)!==this.model)) throw Error("Incompatible controller image.");
    const {size,channel,advanced}=this.model;
    this.full=!!image;
    this.bytes=image ? image.slice() : new Uint8Array(size);
    this.mask=new Uint8Array(size);
    if (!image) {
      this.put(0,advanced);
      this.put(channel,0);
    }
  }
  put(offset,...values) {
    if (!Number.isInteger(offset) || offset<0 || offset+values.length>this.model.size ||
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
      if (message) this.put(slot(s,b,0),1,this.bytes[this.model.channel],...message);
    });
  }
  template(name,group) {
    const all=name==="All", m=this.model;
    if (!Number.isInteger(group) || group<0 || group>=m.groups || (all && m.groups<3))
      throw Error("Group unavailable on this model.");
    this.put(0,m.advanced);
    if (all) {
      this.put(limits[3],2);
      this.put(initial,0);
    } else if (m===plus && group>this.bytes[limits[3]]) this.put(limits[3],group);
    (all ? Object.values(templates) : [templates[name]]).forEach((row,g)=>
      row.forEach((action,k)=>this.assign(m.at(all ? g : group,k),action)));
    this.put(m.trs,0);
    if (m===plus) this.put(m.exp,cc.expression);
    this.put(m.exprBase,1,this.bytes[m.channel],cc.expression,0,127);
    for (let i=1;i<16;i++) this.put(m.exprBase+5*i,0);
  }
  sysex(s,b,text) {
    const data=this.model===original ? parseMidi(text) : parseSysEx(text);
    this.put(this.model.payload(s,b),data.length,...data);
    this.put(slot(s,b,0),1,this.bytes[this.model.channel],4,0,0);
  }
  copySwitch(s) {
    const m=this.model;
    return {model:m,block:this.bytes.slice(s,s+m.stride),raw:[0,1].map(b=>{
      const p=m.payload(s,b);
      return this.bytes.slice(p,p+128);
    })};
  }
  pasteSwitch(s,copy) {
    if (copy.model!==this.model) throw Error("Different controller model.");
    if (this.model===plus) return this.paste(s,copy.block);
    const candidate=this.bytes.slice();
    candidate.set(copy.block,s);
    copy.raw.forEach((v,b)=>candidate.set(v,this.model.payload(s,b)));
    const allowed=validate(candidate);
    const copyAt=(v,p)=>v.forEach((byte,i)=>{if (allowed[p+i]) this.put(p+i,byte);});
    copyAt(copy.block,s);
    copy.raw.forEach((v,b)=>copyAt(v,this.model.payload(s,b)));
  }
  merge(base) {
    if (layout(base)!==this.model) throw Error("Different controller model.");
    const out=base.slice();
    const allowed=validate(this.bytes);
    this.mask.forEach((flag,i)=>{if (flag && allowed[i]) out[i]=this.bytes[i];});
    if (this.model===plus && this.mask[limits[3]] && out[initial]>out[limits[3]]) out[initial]=0;
    validate(out);
    return out;
  }
  save() {
    return JSON.stringify({format:this.model.format,version:1,layout:this.id,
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
  const m=layout(bytes), mask=new Uint8Array(m.size);
  function field(p,max) {
    if (bytes[p]>max) throw Error("Unrecognized controller settings. Check the file or device revision.");
    mask[p]=1;
  }
  if (m===plus) {
    for (const [p,max] of globals) field(p,max);
  } else {
    field(0,11); field(m.channel,15); field(m.trs,1); field(m.exp,129);
    for (let i=0;i<4;i++) {field(m.command+2*i,133); field(m.latch+2*i,1);}
    // Preserve the second pedal bank, latch, keyboard and unused bytes.
  }
  for (let p=m.exprBase;p<m.exprBase+80;p+=5) {
    field(p,1);
    if (bytes[p]) {
      field(p+1,15);
      for (let j=2;j<5;j++) field(p+j,127);
    }
  }
  for (let s=m.base;s<m.end;s+=m.stride) {
    field(s,4);
    for (let b=0;b<2;b++) {
      for (let i=0;i<16;i++) {
        const p=slot(s,b,i);
        field(p,1);
        if (!bytes[p]) continue;
        field(p+2,4);
        if (bytes[p+2]===4) {
          const raw=m.payload(s,b);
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
  let bytes=data, edits=null, id=ID;
  if (!fcp) {
    const file=JSON.parse(new TextDecoder().decode(data));
    id=file?.layout;
    if (!models.has(id) || file.format!==models.get(id).format || file.version!==1)
      throw Error("Unsupported settings format or version.");
    const decode=value=>Uint8Array.from(atob(value),c=>c.charCodeAt(0));
    bytes=decode(file.bytes);
    if (file.edits!==null) {
      edits=decode(file.edits);
      if (edits.length!==models.get(id).size || edits.some(v=>v>1)) throw Error("Invalid offline settings.");
    }
  }
  const draft=new Draft(bytes,id), allowed=validate(bytes);
  if (!edits && draft.model===original && bytes.filter(Boolean).length<4)
    throw Error("Blank Chocolate image. Use a valid backup.");
  draft.full=!edits;
  draft.mask=edits ? allowed.map((v,i)=>v & edits[i]) : allowed;
  return draft;
}
