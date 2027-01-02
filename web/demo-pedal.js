// SPDX-License-Identifier: GPL-3.0-only
// In-memory editor peer. No Web MIDI, Bluetooth, audio, or browser storage.
// Uses the same LLFX file validation and editor messages as the real client.
import {describeModule} from "./llfx-description.js?v=tempo-1";
export {describeModule};
import {presetColor,presetColorWords,setPresetColor} from "./preset-colors.js";
import {midiDefaults} from "./midi-defaults.js";
import {crc32} from "./stock-assets.js?v=native-5";
import {presetFile,checkPreset,upgradeLLP,validMicroBank} from "./lib6.js";
import {edit} from "./llfx.js?v=editor-081";
import {sectorBytes as unitBytes,freePages,planPacked} from "./lib5-space.js";

const enc=new TextEncoder(), dec=new TextDecoder();
const empty=new Uint8Array(), freeUnits=148;
const text=b=>dec.decode(b).split("\0")[0];
const fixed=(s,n)=>{const a=new Uint8Array(n);a.set(enc.encode(s).subarray(0,n));return a;};
const u16=n=>[n&255,(n>>>8)&255];
const u32=n=>[...u16(n),...u16(n>>>16)];
const get16=(b,i=0)=>b[i]+256*b[i+1];
const get32=(b,i=0)=>(get16(b,i)+65536*get16(b,i+2))>>>0;
const copy=structuredClone;
const stable=m=>m.params.some(p=>p.stable);
function unpack(bytes,p) {
  let n=0;
  for(let i=0;i<p.bits;i++) n|=(bytes[(p.offset+i)>>3]>>((p.offset+i)&7)&1)<<i;
  return n;
}
function pack(bytes,p,n) {
  for(let z=0;z<p.bits;z++) {
    const bit=p.offset+z,mask=1<<(bit%8);
    if(n>>z&1) bytes[bit>>3]|=mask;
    else bytes[bit>>3]&=~mask;
  }
}
const matches=(values,ref,mask,value)=>!ref || (mask ? !!(value&(1<<values[ref-1])) : values[ref-1]===value);
const legacyPalette=[0xffe0,0xfd20,0x07ff,0x2dff,0x87e0,0xa11f,0xf81f,0xfca0];

function controlValues(module,instance) {
  const values=instance.values.slice(), seq=module.layout?.sequence;
  if(seq?.pattern>=0 && values[seq.pattern]<4 && module.factoryPatterns.length) {
    seq.steps.forEach((k,i)=>{
      const x=module.factoryPatterns[16*values[seq.pattern]+i];
      values[k]=24+(x>127?x-256:x);
    });
  }
  return module.params.map((p,k)=>{
    let hidden=p.hidden||p.rules.some(rule=>!matches(values,...rule));
    let readOnly=!!(seq?.pattern>=0 && values[seq.pattern]<4 && seq.steps.includes(k)), max=p.max;
    for(const rule of module.rules.filter(r=>r.field===k)) {
      if(rule.kind===0 && (!rule.ref || !matches(values,rule.ref,rule.mask,rule.match))) readOnly=true;
      if(rule.kind===1 && matches(values,rule.ref,rule.mask,rule.match)) max=Math.min(max,rule.max);
    }
    return {value:Math.min(values[k],max),max,hidden,readOnly,semitones:module.layout?.fields[k]?.widget===3};
  });
}

import {categoryName} from "./module-library.js?v=ui-081";
import {auto,before,checkMix,defaults,insert,insertion,room,transfer,validateRoute} from "./split-merge.js?v=editor-081";
function fresh(name="Demo") {
  return {name,maps:Array(8).fill(null),color:0,scene:0,parallel:0,pre:0,mid:1,end:2,mode:1,mix:defaults(1),manual:0,balance:50,latency:0,limit:85,bpm:120,overclock:0,usbSend:0,usbReturn:0,gate:[0,0,0,0],
    slots:Array(16).fill(null),sceneColors:legacyPalette.slice(0,4)};
}
function instance(m) {return {id:m.id,values:m.params.map(p=>p.value),enabled:[true,true,true,true]};}

function restoreValues(module,old,values) {
  const row=module.migrations.find(m=>m.tag===old.snapshotTag && m.count===old.params.length && m.schema===old.schema);
  const nativeSync=old.params.at(-1)?.unit!==12 ? old.params.findIndex(c=>c.unit===6) : -1;
  if(!row) return module.params.map((p,k)=>{
    if (p.unit===12 && nativeSync>=0)
      return Number(!!values[nativeSync]);
    const v=values[k];
    return v>=p.min && v<=p.max && !((v-p.min)%p.step) ? v : p.value;
  });
  const packed=new Uint8Array(64);
  old.params.forEach(({offset,bits},k)=>{
    for(let bit=0;bit<bits;bit++) packed[(offset+bit)>>3]|=((values[k]>>bit)&1)<<((offset+bit)&7);
  });
  return module.params.map((p,k)=>{
    const offset=row.fields[2*k]+256*(row.fields[2*k+1]>>5), bits=row.fields[2*k+1]&31;
    if(!bits) return p.value;
    let value=0;
    for(let bit=0;bit<bits;bit++) value|=((packed[(offset+bit)>>3]>>((offset+bit)&7))&1)<<bit;
    if(value<p.min) return p.min;
    if(value>p.max) return p.max;
    return p.min+Math.floor((value-p.min+p.step/2)/p.step)*p.step;
  });
}

export function moduleImage(bytes) {
  const m=describeModule(bytes);
  m.bytes=bytes;
  if(bytes[6]>=4)m.definition=bytes.subarray(0,68+24*bytes[32]+get32(bytes,64));
  return m;
}

export class DemoPedal {
  constructor() {
    this.modules=new Map();this.impulses=new Map();
    this.rev=1;this.bank=1;this.library=1;this.generation=0;this.active=0;this.dirty=false;
    this.working=fresh();this.presets=Array(40).fill(null);this.presets[0]=copy(this.working);
    this.banks=Array(8).fill(null);
    this.banks[0]={name:"DEFAULT",uid:1,presets:this.presets,last:0};
    this.currentBank=0;this.nextUid=2;
    this.midiBpm=0;this.midiClock=1;this.midiThru=0;this.latencyOverride=0;this.longTapMute=0;this.sceneCc=16;this.globalCc=[...midiDefaults,128,128];this.panel=[0,0,0];
  }
  objects() {
    return [...this.modules.values(),...this.impulses.values(),...(this.microStorage ? [this.microStorage] : [])];
  }
  get capacity() {
    return freeUnits-this.banks.reduce((n,b)=>n+(b?Math.ceil(b.presets.filter(Boolean).length/3):0),0);
  }
  get free() {
    return freePages(this.objects(),this.capacity)-1;
  }
  allocate(record,old) {
    const entries=this.objects().map(source=>({size:source.size,tail:source.tail,source}));
    const next=planPacked(entries,this.capacity-1,record.size,entries.find(e=>e.source===old),0,144);
    if (!next) return false;
    record.tail=next.pop().tail;
    for (const e of next) e.source.tail=e.tail;
    return true;
  }
  referencing(id) {
    return [this.working,...this.banks.flatMap(b=>b?.presets.filter(Boolean)??[])]
      .filter(p=>p.slots.some(x=>x?.id===id));
  }
  install(bytes) {
    const m=moduleImage(bytes), old=this.modules.get(m.id);
    if(!this.allocate(m,old)) throw Error("Virtual library is full.");
    m.generation=++this.generation;this.modules.set(m.id,m);
    for(const preset of this.referencing(m.id)) {
      if(preset.slots.some(x=>x?.id===m.id && x.opaque)) {
        // Resolve stable MIDI coordinates together with the previously missing snapshot.
        Object.assign(preset,this.decode(this.encode(preset)));
      } else if(old) {
        for(const slot of preset.slots)if(slot?.id===m.id)slot.values=restoreValues(m,old,slot.values);
      }
    }
    this.library++;this.change(false);
    return m;
  }
  ensureRoom(i) {
    if(i>=40 || (!this.presets[i] && this.presets.filter(Boolean).length%3===0 && this.free<1))
      throw Error("No room for another preset.");
  }
  seed(modules) {
    modules.forEach((m,i)=>{if(i<16)this.working.slots[i]=instance(m);});
    this.presets[0]=copy(this.working);this.rev++;
  }
  examples(chains) {
    for(const [i,[name,modules,parallel]] of chains.entries()) {
      if(!modules.every(Boolean))continue;
      const p=fresh(name);
      p.color=i;
      modules.forEach((m,k)=>{p.slots[k]=instance(m);});
      p.slots.at(modules.length-1).enabled[2]=false;
      if(parallel)Object.assign(p,{parallel:1,pre:0,mid:1,end:2});
      this.presets[i]=p;
    }
    this.working=copy(this.presets[0]);
    this.bank++;this.change(false);
  }
  link() {
    return {demo:true,installModule:bytes=>this.install(bytes),uploadChunk:1024,close(){},exchange:async (header,data)=>this.exchange(header,Uint8Array.from(data)),
      snapshot:()=>copy({working:this.working,dirty:this.dirty,midiBpm:this.midiBpm,longTapMute:this.longTapMute}),
      restore:(rev,snapshot)=>{
        if (this.rev!==rev) throw Error("Virtual pedal changed.");
        Object.assign(this,copy(snapshot));
        this.change(false);
      }};
  }
  mask(scene) {return this.working.slots.reduce((a,m,i)=>a|(m?.enabled[scene]?(1<<i):0),0);}
  change(dirty=true) {this.rev++;if(dirty)this.dirty=true;this.onChange?.();}
  state(index) {
    const w=this.working,b=new Uint8Array(132),v=new DataView(b.buffer);
    [this.rev,this.bank,this.library,this.free*unitBytes].forEach((n,i)=>v.setUint32(4*i,n,true));
    b.set([this.active,w.scene,w.parallel,w.latency,w.limit,...w.gate,[8,8,16,32,64,128][w.latency]||8],16);
    for(let i=0;i<4;i++){v.setUint16(26+2*i,this.mask(i),true);v.setUint16(120+2*i,w.sceneColors[i],true);}
    v.setUint16(34,w.slots.reduce((mask,x,i)=>x && (x.opaque || !this.modules.has(x.id))?mask|(1<<i):mask,0),true);
    b.set(fixed(w.name,17),36);w.slots.forEach((m,i)=>v.setUint32(53+i*4,m?.id||0,true));
    b.set([w.bpm,this.midiBpm|(this.midiClock<<1)|(this.midiThru<<3)|(this.latencyOverride<<4)|128,w.bpm],117);
    if (index===8 || index===12 || index===14 || index===15) {
      b[18]|=128; b[19]|=w.pre<<3; b[23]|=w.mid<<3; b[24]|=w.end<<3; b[52]=w.balance;
      if (index>=14) b[17]|=(w.usbSend<<2)|(w.usbReturn<<4);
      if (index>=12) {
        b[18]|=64|(w.mode<<1)|(w.manual<<3);
        b.set([this.free,...w.mix.slice(0,3)],12);
        b[52]=w.mix[3];
      }
    }
    b.set([index===15 ? w.color : w.color&7,w.overclock,this.longTapMute,this.sceneCc|(this.dirty?128:0)],128);
    return b;
  }
  directory(cursor,extended,ir=false) {
    const entries=[...(ir?this.impulses:this.modules).values()];
    if(!extended) return entries.slice(cursor,cursor+4).flatMap(m=>[...u32(m.id),...u32(m.version),...u32(m.generation),0,...m.tag]);
    const all=this.objects();
    return [...u32(this.library),freeUnits,this.free,cursor+3<all.length?cursor+3:0,
      ...all.slice(cursor,cursor+3).flatMap(m=>[...u32(m.id),...u32(m.version),...u32(m.generation),m.kind||0,0,extended===2 ? m.tail : Math.ceil(m.size/unitBytes),...u16(m.size),...fixed(m.name,20)])];
  }
  slot(index) {
    const s=this.working.slots[index],m=this.modules.get(s?.id);
    if(!m) throw Error("No virtual module in this slot.");
    return [s,m];
  }
  edit(op,data) {
    const w=this.working,i=data[0],s=w.slots[i],m=this.modules.get(s?.id);
    const original=w.slots.slice();
    if([edit.save,edit.saveAs,edit.empty,edit.create].includes(op)) this.ensureRoom(i);
    switch(op) {
      case edit.param: {
        const p=m?.params[data[1]], val=get16(data,2);
        if(!p||val<p.min||val>p.max||(val-p.min)%p.step) throw Error("Invalid control value.");
        s.values[data[1]]=val;break;
      }
      case edit.enable: if(s)s.enabled[w.scene]=!!data[1];break;
      case edit.remove: w.slots[i]=null;break;
      case edit.add: case edit.replace: {
        const x=this.modules.get(get32(data));
        let pos=data[8];
        if(x?.limit && w.slots.filter((v,k)=>v?.id===x.id && !(op===edit.replace && k===pos)).length>=x.limit)
          throw Error("Module instance limit reached.");
        if(op===edit.add && !room(w)) throw Error("Chain full.");
        if(!x||x.generation!==get32(data,4)||(op===edit.add&&w.slots[pos]))throw Error("Invalid virtual module or slot.");
        if(op===edit.add && pos>=auto && pos<auto+4) {
          const rank=m=>m?.placement || ({Comp:2,Drive:4,Amp:5,Cab:6,EQ:7,Pitch:3,Modulation:8,Delay:10,Reverb:11,Synth:3})[categoryName(m?.category)] || 9;
          const part=pos-auto, edge=[0,w.pre,w.mid,w.end,16];
          const at=w.slots.findIndex((s,i)=>s && (!w.parallel || (i>=edge[part] && i<edge[part+1])) && rank(this.modules.get(s.id))>rank(x));
          if (at>=0) pos=before+at;
          else if (w.parallel) pos=insert+part;
          else {
            pos=w.slots.findLastIndex(Boolean)+1;
            if (pos===16) {transfer(w,w.slots.indexOf(null),15,instance(x));break;}
          }
        }
        if(pos>=insert && op===edit.add) {
          const {from,slot}=insertion(w,pos);
          if (from===undefined) w.slots[slot]=instance(x);
          else transfer(w,from,pos,instance(x));
        } else {
          if(pos>=16) throw Error("Invalid slot");
          const next=instance(x);
          if(op===edit.replace && w.slots[pos]) next.enabled=[...w.slots[pos].enabled];
          w.slots[pos]=next;
        }
        break;
      }
      case edit.move: {
        const to=data[1];
        if(!s) throw Error("Empty slot");
        transfer(w,i,to,s);
        break;
      }
      case edit.route: {
        if (data.length===9) {
          const [mode,pre,mid,end]=data,manual=data[8],mix=Array.from(data.slice(4,8));
          checkMix(mode,mix,manual);
          validateRoute(pre,mid,end,50);
          if (w.slots.filter(Boolean).length>14) throw Error("Chain full.");
          Object.assign(w,{parallel:1,mode,pre,mid,end,manual,mix:manual ? mix : defaults(mode),balance:50});
        } else if(i===2 && w.parallel) {
          const mid=data[1],width=w.end-w.mid;
          validateRoute(w.pre,mid,mid+width,w.balance);
          const b=w.slots.splice(w.mid,width);
          w.slots.splice(mid,0,...b);w.mid=mid;w.end=mid+width;
        } else {
          const [,pre=0,mid=1,end=2,balance=50]=data;
          if(i>1 || (i && !w.parallel && w.slots.filter(Boolean).length>14)) throw Error("Invalid route");
          validateRoute(pre,mid,end,balance);
          if (!i || !w.parallel) Object.assign(w,{mode:1,mix:defaults(1),manual:0});
          if (i && balance!==50) Object.assign(w,{mode:3,mix:[100-balance,100,balance,100],manual:1});
          Object.assign(w,{parallel:i,pre,mid,end,balance});
        }
        break;
      }
      case edit.scene:
        w.scene=i;
        if(this.panel[2] && this.presets[this.active]){this.presets[this.active].scene=i;this.bank++;}
        this.change(false);return;
      case edit.name: {
        const saved=this.presets[this.active];
        w.name=text(data);
        if (saved && w.name===saved.name) {
          const left=this.encode(w), right=this.encode(saved);
          this.dirty=!left.every((byte,j)=>j===424 ? (byte&252)===(right[j]&252) : byte===right[j]);
          this.change(false);return;
        }
        break;
      }
      case edit.load: if(!this.presets[i])throw Error("Empty preset.");this.banks[this.currentBank].last=i;this.working=copy(this.presets[i]);if(!this.panel[2])this.working.scene=0;this.active=i;this.dirty=false;this.change(false);return;
      case edit.save: this.presets[i]=copy(w);delete this.presets[i].storedRecord;this.bank++;this.dirty=false;this.change(false);return;
      case edit.saveAs: w.color=data[1];w.name=text(data.subarray(2));this.active=i;this.presets[i]=copy(w);delete this.presets[i].storedRecord;this.bank++;this.dirty=false;this.change(false);return;
      case edit.temp: this.working=fresh("Untitled");this.active=254;this.dirty=false;this.change(false);return;
      case edit.empty: case edit.create: this.working=fresh("Untitled");this.active=i;this.presets[i]=copy(this.working);this.bank++;this.dirty=false;this.change(false);return;
      case edit.latency: w.latency=i;w.limit=data[1];break;
      case edit.latencyOverride: this.latencyOverride=i;this.change(false);return;
      case edit.gate: w.gate=Array.from(data);break;
      case edit.bpm: w.bpm=i;break;
      case edit.midiBpm: this.midiBpm=i;break;
      case edit.midiConfig: this.midiClock=i;this.midiThru=data[1];break;
      case edit.longTapMute: this.longTapMute=i;break;
      case edit.panel: this.panel[i]=data[1];this.change(false);return;
      case edit.globalCc:
        if(data.length===8 || data.length===10) {
          this.globalCc=[...data,...(data.length===8?[128,128]:[])];this.change(false);return;
        }
        if(i && data[1]<128 && this.globalCc.some((cc,k)=>k && k!==i && cc===data[1])) throw Error("CC already assigned.");
        this.globalCc[i]=data[1];this.change(false);return;
      case edit.map: w.maps[i]=data.length===1 ? null : Array.from(data.slice(1));break;
      case edit.sceneCc: this.sceneCc=i;break;
      case edit.usbRoutes:
        if(data.length!==2 || i>2 || data[1]>2)throw Error("Invalid USB routes");
        w.usbSend=i;w.usbReturn=data[1];break;
      case edit.overclock: w.overclock=i;break;
      case edit.presetColor: if(i>=presetColorWords.length) throw Error("Invalid preset color.");w.color=i;break;
      case edit.sceneColor: w.sceneColors[i]=get16(data,1);break;
      case edit.copyCustom: {
        const seq=m?.layout?.sequence;if(!seq||seq.pattern<0)break;
        const values=controlValues(m,s);seq.steps.forEach(k=>s.values[k]=values[k].value);s.values[seq.pattern]=4;break;
      }
      case edit.namModel: {
        const target=this.modules.get(get32(data,1));if(!target?.nam)throw Error("Missing virtual NAM bank.");
        w.slots[i]=instance(target);w.slots[i].values[0]=data[5];break;
      }
      default:throw Error("Operation not available in the demo.");
    }
    if (op===edit.route || op===edit.move || op===edit.add) w.routeEdited=true;
    if ([edit.remove,edit.move,edit.replace,edit.add,edit.route].includes(op)) {
      w.maps=w.maps.map(map=>{
        if (!map) return null;
        const slot=w.slots.indexOf(original[map[0]]);
        if (slot>=0) return [slot,...map.slice(1)];
        return op===edit.replace && map[1]===255 ? map : null;
      });
    }
    this.change();
  }
  decodeSlot(raw,k) {
    const a=32+24*k,id=get32(raw,a),m=this.modules.get(id);
    if(!id)return null;
    const enabled=Array.from({length:4},(_,j)=>!!(get16(raw,416+2*j)&(1<<k)));
    const tag=String.fromCharCode(raw[a+22]),wide="YSQ".includes(tag);
    const bytes=new Uint8Array(64);
    bytes.set(raw.subarray(a+4,a+20));bytes.set(raw.subarray(444+k*48,492+k*48),16);
    const revision=raw[a+20],binding=raw[a+23];
    if(!m || (wide ? !stable(m) : tag!==m.snapshotTag || revision!==m.params.length)) {
      const opaque=new Uint8Array(1248);
      opaque.set(raw.subarray(a,a+24),32);opaque.set(bytes.subarray(16),444);
      return {id,opaque,enabled,values:m?.params.map(p=>p.value)??[]};
    }
    const values=m.params.map(p=>{
      const coord=wide?p.stable:p;
      if(!coord || (tag==="Y" && coord.since>revision))return p.value;
      const n=unpack(bytes,coord);
      return n>=p.min && n<=p.max && !((n-p.min)%p.step)?n:p.value;
    });
    return {id,values,enabled,saved:{bytes,wide,values:values.slice(),revision,binding,tag}};
  }
  decode(raw) {
    checkPreset(raw);
    const p=fresh(text(Uint8Array.from({length:16},(_,k)=>raw[53+24*k])));
    const mode=raw[424]>>2&3,parallel=raw[425]&1,code=raw[425]>>1;
    if(parallel) {
      const b=code?code-1:50;
      Object.assign(p,{parallel,mode:mode||3,pre:raw[426]>>3,mid:mode||code?raw[430]>>3:1,end:mode||code?raw[431]>>3:2,
        manual:mode?raw[424]>>4&1:Number(b!==50),mix:mode?[code|((raw[424]&32)<<2),...raw.slice(1245)]:[100-b,100,b,100]});
    }
    Object.assign(p,{raw,scene:raw[424]&3,bpm:raw[435]<=1?120:raw[435],color:presetColor(raw),overclock:raw[434]>>6,
      usbSend:raw[432]&16?2:raw[434]&1,usbReturn:raw[432]&32?1:(raw[435]<=1?raw[435]:raw[434]&2)?2:0,
      limit:raw[427],latency:raw[426]&7,gate:[raw[428],raw[429],raw[430]&7,raw[431]&7],
      sceneColors:p.sceneColors.map((_,j)=>get16(raw,436+2*j)),slots:p.slots.map((_,k)=>this.decodeSlot(raw,k))});
    p.maps=p.maps.map((_,i)=>{
      const [used,cc,slot,c]=raw.subarray(i*4,i*4+4);
      if(!used)return null;
      const m=this.modules.get(p.slots[slot]?.id);
      const field=used===1 ? c===8?255:c-Number(c>8) : m?.params.findIndex(x=>x.stable?.offset===c+256*(used-2));
      return [slot,field>=0?field:256,cc,raw[1244]>>i&1,...raw.slice(1212+i*4,1216+i*4)];
    });
    return p;
  }
  encode(p) {
    const raw=p.raw?.slice()??new Uint8Array(1248),name=fixed(p.name,16);
    raw[424]=p.scene;raw[427]=p.limit;raw[435]=p.bpm;
    raw[432]=(raw[432]&~48)|(p.usbSend===2?16:0)|(p.usbReturn===1?32:0);
    raw[434]=(raw[434]&4)|(p.usbSend===1?1:0)|(p.usbReturn===2?2:0)|(p.overclock<<6);
    setPresetColor(raw,p.color);
    raw[426]=p.latency;raw.set(p.gate,428);
    p.sceneColors.forEach((v,i)=>raw.set(u16(v),436+i*2));
    if(p.raw && !p.routeEdited) {
      raw[424]|=p.raw[424]&252;
      for(const i of [426,430,431])raw[i]|=p.raw[i]&248;
    } else {
      raw[425]=0;raw.fill(0,1245);
      if(p.parallel) {
        raw[426]|=p.pre<<3;raw[430]|=p.mid<<3;raw[431]|=p.end<<3;
        const [a,...rest]=p.mix;
        raw[424]|=p.mode<<2|p.manual<<4|(a&128)>>2;
        raw[425]=1|(a<<1);raw.set(rest,1245);
      }
    }
    p.maps.forEach((map,i)=>{
      if(map?.[1]===256) {raw[4*i+2]=map[0];return;}
      if(!map && !raw[4*i])return;
      raw.fill(0,i*4,i*4+4);raw.fill(0,1212+i*4,1216+i*4);raw[1244]&=~(1<<i);
      if(!map)return;
      const [slot,field,cc,custom,...range]=map;
      const d=this.modules.get(p.slots[slot]?.id)?.params[field]?.stable;
      const bit=d?.offset;
      raw.set([d?2+(bit>>8):1,cc,slot,d?bit:field===255?8:field+Number(field>=8)],4*i);
      raw.set(range,1212+4*i);raw[1244]|=custom<<i;
    });
    raw.fill(0,416,424);
    p.slots.forEach((x,k)=>{
      const a=32+k*24,ext=444+k*48,m=this.modules.get(x?.id);
      if(!x && !get32(raw,a)) {raw[a+21]=name[k];return;}
      raw.fill(0,a,a+24);raw.fill(0,ext,ext+48);
      if(x?.opaque) {
        raw.set(x.opaque.subarray(32,56),a);raw.set(x.opaque.subarray(444,492),ext);
      } else if(m) {
        raw.set(u32(m.id),a);
        const wide=x.saved?.wide??stable(m),bytes=x.saved?.bytes.slice()??new Uint8Array(64);
        const tag=x.saved?.tag??(wide ? m.stableSchema?"Y":m.snapshotTag==="W"?"Q":"S" : m.snapshotTag);
        m.params.forEach((param,j)=>{
          if(x.saved?.values[j]===x.values[j])return;
          const coord=wide?param.stable:param;
          if(coord)pack(bytes,coord,x.values[j]);
        });
        raw.set(bytes.subarray(0,16),a+4);raw.set(bytes.subarray(16),ext);
        raw[a+20]=tag==="Y"?Math.max(m.stableSchema,x.saved?.revision??0):m.params.length;
        raw[a+22]=tag.charCodeAt(0);raw[a+23]=x.saved?.binding??52;
      }
      raw[a+21]=name[k];
      x?.enabled.forEach((v,j)=>{if(v)raw[416+2*j+(k>>3)]|=1<<(k%8);});
    });
    return checkPreset(raw);
  }
  setMicro(bytes) {
    if(bytes && !validMicroBank(bytes,bytes[3]-48))throw Error("Invalid Micro Preset bank.");
    const record=bytes && {id:1,kind:2,version:1,name:"Micro Presets",size:bytes.length,bytes};
    if(record) {
      if(!this.allocate(record,this.microStorage))throw Error("Virtual library is full.");
      record.generation=++this.generation;
    }
    this.microStorage=record;this.library++;this.change(false);
  }
  micro(index,data) {
    const [s,m]=this.slot(index),op=data[4],id=data[5],file=this.microStorage?.bytes,records=[];
    for(let i=8;i<file?.length-4;) {
      const size=[56,64,96][file[i+15]];
      records.push(file.slice(i,i+size));i+=size;
    }
    const users=records.flatMap((r,i)=>get32(r)===m.id?[{id:128+i,name:text(r.slice(16,32)),record:r}]:[]);
    const rows=[...m.factory,...users],item=rows.find(x=>x.id===id);
    if(op===0)return [rows.length,...rows.slice(id,id+7).flatMap(x=>[x.id,...fixed(x.name,16)])];
    const capture=(values,label,wide=stable(m))=>{
      const width=m.snapshotTag==="Z"?2:m.snapshotTag==="X"?1:0;
      const r=new Uint8Array([56,64,96][width]);
      r.set(u32(m.id));r.set(u32(wide?0x31444d4c:m.schema),4);
      r.set([wide && width?m.stableSchema:m.params.length,0,+wide,width],12);
      r.set(fixed(label,16),16);
      if(m.nam || m.ir>=0) {
        const ir=this.impulses.get(values[m.ir]);
        r[13]=m.nam?2:ir?1:3;
        r.set(u32(m.nam?m.crc:ir?get32(ir.bytes,ir.size-4):0),8);
      }
      m.params.forEach((p,k)=>{const coord=wide?p.stable:p;if(coord)pack(r.subarray(32),coord,values[k]);});
      return r;
    };
    if(op===1 && item)return item.record??capture(item.values,item.name,false);
    if(op===2 && item) {
      const r=item.record;
      if(r && get32(r,4)!==(r[14]?0x31444d4c:m.schema))throw Error("Incompatible Micro Preset.");
      if(r && r[13]===2 && get32(r,8)!==m.crc)throw Error("NAM bank changed.");
      if(r && r[13]===1 && ![...this.impulses.values()].some(e=>get32(e.bytes,e.size-4)===get32(r,8)))throw Error("Missing IR.");
      s.values=m.params.map((p,k)=>{
        if(["FOOT SOURCE","FOOT CC"].includes(p.name))return s.values[k];
        if(!r)return item.values[k];
        const coord=r[14]?p.stable:p;
        if(!coord || r[14] && r[15] && coord.since>r[12])return p.value;
        const n=unpack(r.subarray(32),coord);
        if(n<p.min || n>p.max || (n-p.min)%p.step)throw Error("Invalid Micro Preset value.");
        return n;
      });
      this.change();return empty;
    }
    if(op===3)records.push(capture(s.values,text(data.subarray(6))));
    else if(op===7 && get32(data,6)===m.id)records.push(data.slice(6));
    else if(op===4 && item?.record)records[id-128]=capture(s.values,item.name);
    else if(op===5 && item?.record)item.record.set(data.slice(6),16);
    else if(op===6 && item?.record)records.splice(id-128,1);
    else throw Error("Invalid Micro Preset operation.");
    const bytes=Uint8Array.of(77,80,85,records.some(r=>r[15])?50:49,...u32(records.length),...records.flatMap(r=>[...r]),0,0,0,0);
    bytes.set(u32(crc32(bytes.subarray(0,-4))),bytes.length-4);
    this.setMicro(records.length?bytes:null);
    return empty;
  }
  storedPreset(preset) {
    if (!preset.storedRecord) return this.encode(preset);
    const record=preset.storedRecord.slice();
    record[424]=(record[424]&252)|preset.scene;
    return record;
  }
  bankMessage(data) {
    const [action,index]=data,b=this.banks[index];
    const rows=b?.presets.filter(Boolean).length??0;
    if(!action) return [...u32(this.rev),...u32(b?.uid??0),this.currentBank,rows,Math.ceil(rows/3),this.free,+this.dirty,130,b?.presets[b.last]?b.last:40,...enc.encode(b?.name??"")];
    if(get32(data,2)!==this.rev || get32(data,6)!==(b?.uid??0)) throw Error("Bank changed.");
    const name=text(data.slice(action===7 ? 14 : 10));
    if(action===1 || action===7) {
      if(b || !index) throw Error("No free banks.");
      const presets=Array(40).fill(null);
      if(action===7) {
        const bytes=this.transfer.bytes;
        if(crc32(bytes)!==get32(data,10) || bytes.length%1249 || this.transfer.pos!==bytes.length || this.free<Math.ceil(bytes.length/3747)) throw Error("Bank does not fit.");
        this.transfer=null;
        for(let i=0;i<bytes.length;i+=1249) {
          const storedRecord=bytes.slice(i+1,i+1249);
          presets[bytes[i]]=Object.assign(this.decode(storedRecord),{storedRecord});
        }
      }
      this.banks[index]={uid:this.nextUid++,name,presets,last:presets.findIndex(Boolean)};
    } else if(action===2 && index) b.name=name;
    else if(action===3 && index && index!==this.currentBank) this.banks[index]=null;
    else if(action===4 && b) {
      this.banks[this.currentBank].last=this.active;
      this.currentBank=index;
      this.presets=b.presets;
      const at=b.presets[b.last] ? b.last : b.presets.findIndex(Boolean);
      this.active=at<0?254:at;this.working=at<0?fresh("Untitled"):copy(b.presets[at]);this.dirty=false;
    } else if(action===5 && index===this.currentBank) {
      const slot=data[10];
      if (!this.presets[slot] || slot===this.active) throw Error("Cannot delete the active or an empty slot.");
      this.presets[slot]=null;
      this.bank++;this.change(false);return empty;
    } else if(action===6 && b) {
      const row=b.presets.map((x,k)=>x&&[k,x]).filter(Boolean)[data[10]];
      if(!row)throw Error("Missing preset.");
      const [slot,preset]=row,offset=get16(data,11),off=offset&0x7fff;
      if(!off) {
        const raw=this.storedPreset(preset);
        if(!(offset&0x8000)) setPresetColor(raw,preset.color&7);
        this.readRow=Uint8Array.of(slot,...raw);
      }
      const part=this.readRow.slice(off,off+128);
      if(off+128>=this.readRow.length)this.readRow=null;
      return part;
    } else throw Error("Invalid bank command.");
    this.bank++;this.library++;this.change(false);return empty;
  }
  exchange(header,data) {
    const [op]=header,index=get16(header,5),w=this.working;
    let result=empty;
    switch(op) {
      case 32: {
        const mask=[0,0,0,0,0];
        this.presets.forEach((p,k)=>{if(p)mask[k>>3]|=1<<(k%8);});
        result=[...u32(this.bank),40,...mask,this.active<40?this.active:255,w.scene];break;
      }
      case 33: case 45: {
        if(get32(data)!==this.bank || !this.presets[index])return Uint8Array.of(5);
        const off=get16(data,4);
        const preset=this.presets[index],raw=this.storedPreset(preset);
        if(data[6]!==1) setPresetColor(raw,preset.color&7);
        result=presetFile(raw).subarray(off,off+128);break;
      }
      case 52: {
        if(get32(data,1)!==this.bank || this.transfer?.pos!==index)return Uint8Array.of(5);
        this.ensureRoom(data[0]);
        const storedRecord=upgradeLLP(this.transfer.bytes).slice(8,-4);
        const preset=Object.assign(this.decode(storedRecord),{storedRecord});
        this.transfer=null;this.presets[data[0]]=preset;
        if(this.active===data[0]) this.dirty=!this.encode(this.working).every((byte,j)=>
          j===424 ? (byte&252)===(storedRecord[j]&252) : byte===storedRecord[j]);
        this.bank++;this.change(false);break;
      }
      case 44: {
        const id=get32(data,1),obj=data[0]===2 ? this.microStorage :
          data[0]===1 ? this.impulses.get(id-1) : this.modules.get(id);
        if(!obj || obj.generation!==get32(data,5) || index>=obj.size || index%128)return Uint8Array.of(5);
        result=[...u16(obj.size),...obj.bytes.subarray(index,index+128)];break;
      }
      case 51:
        if(this.transfer?.pos!==index)return Uint8Array.of(5);
        this.setMicro(this.transfer.bytes);this.transfer=null;break;
      case 9: result=index===3?[1,65]:index===2?[1,255]:[16,255,1,255,255,255,58];break;
      case 35:
        if(index>=9 && index<=11 || index===13)result=[...this.globalCc.slice(0,8),0,0,0,...w.maps.flatMap(m=>m ? [m[1]===256?129:1,...m] : Array(9).fill(0)),...(index===9 ? [] : this.panel.slice(0,index-8)),...(index===13 ? this.globalCc.slice(8):[])];
        else if(index===6)result=w.slots.map(s=>this.modules.get(s?.id)?.limit||0);
        else result=data.length&&get32(data)===this.rev?empty:this.state(index);
        break;
      case 37:
        if(index===40 || index===41) {
          const palette=index===40 ? legacyPalette : presetColorWords;
          result=[...palette.flatMap(u16),...this.presets.map(p=>(p?.color||0)&(palette.length-1))];
        }
        else if(index>=256) {let first=index-256;const rows=[];while(first<40&&rows.length<6){const p=this.presets[first];if(p)rows.push([first,...fixed(p.name,17)]);first++;}result=[first,...rows.flat()];}
        else result=this.presets.slice(index,index+6).flatMap(p=>[p?1:0,...fixed(p?.name||"",17)]);
        break;
      case 36: {
        const [s,m]=this.slot(index),first=data[4],mode=data[5],values=controlValues(m,s);
        if(mode===6) {
          if(!m.definition) break;
          const off=first+256*data[6];
          result=[...u16(m.definition.length),m.ir+1,m.longIR+1,...m.definition.slice(off,off+128)];
        } else if(mode===3) {
          if(data.length===10&&get32(data,6)===this.rev)break;
          result=[...u32(m.crc),...u32(this.rev),m.params.length,...values.slice(first,first+24).flatMap(p=>[...u16(p.value),...u16(p.max),Number(p.hidden)|(Number(p.readOnly)<<1)])];
        } else if(mode===5)result=[m.ir+1,m.longIR+1,...u16(m.ui.length),...m.ui.slice(first*96,first*96+96)];
        else {
          const definition=mode===4;
          result=[...m.tag,m.params.length,m.features,...m.params.slice(first,first+4).flatMap((p,k)=>{
            const live=values[first+k], flags=p.unit|(live.hidden?32:0)|(live.readOnly?64:0)|(live.semitones?128:0);
            return [...fixed(p.name,12),...u16(p.min),...u16(definition?p.max:live.max),...u16(p.step),...u16(live.value),flags,p.choices.length,p.order,p.promoted];
          })];
        }break;
      }
      case 39: {const [,m]=this.slot(index);result=m.params[data[4]].choices.slice(data[5],data[5]+8).flatMap(x=>Array.from(fixed(x,12)));break;}
      case 38: if(get32(data)!==this.rev)return Uint8Array.of(5);this.edit(index&0x7fff,data.subarray(4));break;
      case 5: result=this.directory(index,data[0]);break;
      case 12: result=this.directory(index,false,true);break;
      case 6: case 14: {
        const map=op===6?this.modules:this.impulses,id=get32(data),m=map.get(id);
        if(!m||m.generation!==get32(data,4))return Uint8Array.of(5);
        const saved=op===6?this.referencing(id).map(p=>[p,this.encode(p)]):[];
        map.delete(id);
        for(const [preset,raw] of saved)Object.assign(preset,this.decode(raw));
        this.library++;this.change(false);break;
      }
      case 1:this.transfer={bytes:new Uint8Array(index),pos:0};break;
      case 2:if(!this.transfer||index!==this.transfer.pos)return Uint8Array.of(5);
        this.transfer.bytes.set(data,index);this.transfer.pos+=data.length;break;
      case 4: case 11:{
        const t=this.transfer;this.transfer=null;
        if(!t||t.pos!==index||t.bytes.length!==index)return Uint8Array.of(5);
        if(op===4)this.install(t.bytes);
        else {
          const id=get16(t.bytes,6),tag=t.bytes.slice(20,40),old=this.impulses.get(id);
          const record={bytes:t.bytes,id,tag,name:text(tag),version:1,size:index,kind:1};
          if(!this.allocate(record,old))return Uint8Array.of(7);
          record.generation=++this.generation;
          this.impulses.set(id,record);
          this.library++;this.change(false);
        }break;
      }
      case 13:result=new Uint8Array(36);break;
      case 50:result=this.micro(index,data);break;
      case 67:case 68: result=this.bankMessage(data);break;
      case 66: result=[...this.modules.values()].filter(m=>m.nam).flatMap(m=>
        m.params[0]?.choices.map((name,i)=>[...u32(m.id),i,...fixed(name,12)])||[]).slice(index,index+7).flat();break;
      default:return Uint8Array.of(19);
    }
    return Uint8Array.from([0,...result]);
  }
}
