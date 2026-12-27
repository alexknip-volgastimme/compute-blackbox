// SPDX-License-Identifier: GPL-3.0-only
// In-memory editor peer. No Web MIDI, Bluetooth, audio, or browser storage.
// Uses the same LLFX file validation and editor messages as the real client.
import {describeModule} from "./llfx-description.js?v=tempo-1";
export {describeModule};
import {midiDefaults} from "./midi-defaults.js";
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
const matches=(values,ref,mask,value)=>!ref || (mask ? !!(value&(1<<values[ref-1])) : values[ref-1]===value);
const palette=[0xffe0,0xfd20,0x07ff,0x2dff,0x87e0,0xa11f,0xf81f,0xfca0];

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
  return {name,maps:Array(8).fill(null),color:0,scene:0,parallel:0,pre:0,mid:1,end:2,mode:1,mix:defaults(1),manual:0,balance:50,latency:0,limit:85,bpm:120,overclock:0,gate:[0,0,0,0],
    slots:Array(16).fill(null),sceneColors:[palette[0],palette[1],palette[2],palette[3]]};
}
function instance(m) {return {id:m.id,values:m.params.map(p=>p.value),enabled:[true,true,true,true]};}

function restoreValues(module,old,values) {
  const row=module.migrations.find(m=>m.tag===old.snapshotTag && m.count===old.params.length && m.schema===old.schema);
  if(!row) return module.params.map((p,k)=>{
    if (p.unit===12 && old.params.at(-1)?.unit!==12)
      return Number(!!values[old.params.findIndex(c=>c.unit===6)]);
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

export class DemoPedal {
  constructor() {
    this.modules=new Map();this.impulses=new Map();this.micros=new Map();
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
    const next=planPacked(entries,this.capacity,record.size,entries.find(e=>e.source===old));
    if (!next) return false;
    record.tail=next.pop().tail;
    for (const e of next) e.source.tail=e.tail;
    return true;
  }
  install(bytes) {
    const m=describeModule(bytes), old=this.modules.get(m.id);
    if(bytes[6]>=4) m.definition=bytes.slice(0,68+24*bytes[32]+get32(bytes,64));
    if(!this.allocate(m,old)) throw Error("Virtual library is full.");
    m.generation=++this.generation;this.modules.set(m.id,m);
    if(old) {
      for(const preset of [this.working,...this.banks.flatMap(b=>b?.presets.filter(Boolean)??[])])
        for(const slot of preset.slots) if(slot?.id===m.id) slot.values=restoreValues(m,old,slot.values);
      for(const row of this.micros.get(m.id)||[]) row.values=restoreValues(m,old,row.values);
    }
    this.library++;this.rev++;
    return m;
  }
  seed(modules) {
    modules.forEach((m,i)=>{if(i<16)this.working.slots[i]=instance(m);});
    this.presets[0]=copy(this.working);this.rev++;
  }
  link() {
    return {demo:true,installModule:bytes=>this.install(bytes),uploadChunk:1024,close(){},exchange:async (header,data)=>this.exchange(header,Uint8Array.from(data))};
  }
  mask(scene) {return this.working.slots.reduce((a,m,i)=>a|(m?.enabled[scene]?(1<<i):0),0);}
  change(dirty=true) {this.rev++;if(dirty)this.dirty=true;}
  state(index) {
    const w=this.working,b=new Uint8Array(132),v=new DataView(b.buffer);
    [this.rev,this.bank,this.library,this.free*unitBytes].forEach((n,i)=>v.setUint32(4*i,n,true));
    b.set([this.active,w.scene,w.parallel,w.latency,w.limit,...w.gate,[8,8,16,32,64,128][w.latency]||8],16);
    for(let i=0;i<4;i++){v.setUint16(26+2*i,this.mask(i),true);v.setUint16(120+2*i,w.sceneColors[i],true);}
    b.set(fixed(w.name,17),36);w.slots.forEach((m,i)=>v.setUint32(53+i*4,m?.id||0,true));
    b.set([w.bpm,this.midiBpm|(this.midiClock<<1)|(this.midiThru<<3)|(this.latencyOverride<<4)|128,w.bpm],117);
    if (index===8 || index===12) {
      b[18]|=128; b[19]|=w.pre<<3; b[23]|=w.mid<<3; b[24]|=w.end<<3; b[52]=w.balance;
      if (index===12) {
        b[18]|=64|(w.mode<<1)|(w.manual<<3);
        b.set([this.free,...w.mix.slice(0,3)],12);
        b[52]=w.mix[3];
      }
    }
    b.set([w.color,w.overclock,this.longTapMute,this.sceneCc|(this.dirty?128:0)],128);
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
        if(op===edit.add && !room(w)) throw Error("Chain full.");
        if(!x||x.generation!==get32(data,4)||(op===edit.add&&w.slots[pos]))throw Error("Invalid virtual module or slot.");
        if(op===edit.add && pos>=auto && pos<auto+4) {
          const rank=m=>m.placement || ({Comp:2,Drive:4,Amp:5,Cab:6,EQ:7,Pitch:3,Modulation:8,Delay:10,Reverb:11,Synth:3})[categoryName(m.category)] || 9;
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
        if(this.panel[2] && this.presets[this.active])this.presets[this.active].scene=i;
        this.change(false);return;
      case edit.name: w.name=text(data);break;
      case edit.load: if(!this.presets[i])throw Error("Empty preset.");this.working=copy(this.presets[i]);if(!this.panel[2])this.working.scene=0;this.active=i;this.dirty=false;this.change(false);return;
      case edit.save: this.presets[i]=copy(w);this.bank++;this.dirty=false;this.change(false);return;
      case edit.saveAs: w.color=data[1];w.name=text(data.subarray(2));this.active=i;this.presets[i]=copy(w);this.bank++;this.dirty=false;this.change(false);return;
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
      case edit.overclock: w.overclock=i;break;
      case edit.presetColor: w.color=i;break;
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
  micro(index,data) {
    const [s,m]=this.slot(index),op=data[4],id=data[5],users=this.micros.get(m.id)||[];
    const rows=[...m.factory,...users],item=rows.find(x=>x.id===id);
    if(op===0)return [rows.length,...rows.slice(id,id+7).flatMap(x=>[x.id,...fixed(x.name,16)])];
    if(op===2 && item)s.values=item.values.map((value,k)=>
      ["FOOT SOURCE","FOOT CC"].includes(m.params[k]?.name) ? s.values[k] : value);
    else if(op===3) {
      const next=Array.from({length:68},(_,i)=>128+i).find(i=>!users.some(x=>x.id===i));
      const bytes=m.snapshotTag==="Z"?96:["X","Y"].includes(m.snapshotTag)?64:56, size=(this.microStorage?.size??12)+bytes;
      if(next===undefined||size>3840)throw Error("Virtual micro preset bank is full.");
      const record={id:1,kind:2,version:1,name:"Micro Presets",size};
      if (!this.allocate(record,this.microStorage)) throw Error("Virtual library is full.");
      record.generation=++this.generation;
      this.microStorage=record;
      this.library++;
      users.push({id:next,bytes,name:text(data.subarray(6)),values:s.values.slice()});
    } else if(op===4&&id>=128&&item)item.values=s.values.slice();
    else if(op===5&&id>=128&&item)item.name=text(data.subarray(6));
    else if(op===6&&id>=128&&item) {
      const count=[...this.micros.values()].reduce((sum,list)=>sum+list.length,0)-1;
      const record={...this.microStorage,size:this.microStorage.size-item.bytes};
      if (count && !this.allocate(record,this.microStorage)) throw Error("Virtual library is full.");
      users.splice(users.indexOf(item),1);
      record.generation=++this.generation;
      this.microStorage=count ? record : null;
      this.library++;
    }
    else throw Error("Operation not available in the demo.");
    this.micros.set(m.id,users);this.change();return empty;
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
        if(bytes.length%1249 || this.transfer.pos!==bytes.length || this.free<Math.ceil(bytes.length/3747)) throw Error("Bank does not fit.");
        for(let i=0;i<bytes.length;i+=1249) {
          const raw=bytes.slice(i+1,i+1249),preset=fresh(text(Uint8Array.from({length:16},(_,k)=>raw[53+24*k])));
          const mode=(raw[424]>>2)&3,parallel=raw[425]&1,code=raw[425]>>1;
          if (parallel && (mode || code || (get32(raw,32) && get32(raw,56)))) {
            const b=code ? code-1 : 50;
            Object.assign(preset,{parallel,mode:mode||3,pre:raw[426]>>3,mid:mode||code ? raw[430]>>3 : 1,end:mode||code ? raw[431]>>3 : 2,
              manual:mode ? (raw[424]>>4)&1 : Number(b!==50),mix:mode ? [code|((raw[424]&32)<<2),...raw.slice(1245)] : [100-b,100,b,100]});
          }
          Object.assign(preset,{raw,scene:raw[424]&3,bpm:raw[435],color:raw[434]>>3&7,limit:raw[427]});
          for(let k=0;k<16;k++) {
            const m=this.modules.get(get32(raw,32+24*k));
            if(m) {
              const x=instance(m),a=32+24*k;
              const wide=raw[a+22]===89 && m.stableSchema;
              if(wide || (raw[a+22]===m.snapshotTag.charCodeAt(0) && raw[a+20]===m.params.length)) {
                const bytes=new Uint8Array(64);
                bytes.set(raw.subarray(a+4,a+20));bytes.set(raw.subarray(444+k*48,492+k*48),16);
                x.values=m.params.map(p=>{
                  if(wide && (!p.stable || p.stable.since>raw[a+20])) return p.value;
                  const {offset,bits}=wide ? p.stable : p;
                  let v=0;
                  for(let j=0;j<bits;j++) v|=((bytes[(offset+j)>>3]>>((offset+j)%8))&1)<<j;
                  return Math.max(p.min,Math.min(v,p.max));
                });
                x.saved={bytes,wide:!!wide,values:x.values.slice(),revision:raw[a+20]};
              }
              x.enabled=x.enabled.map((_,j)=>!!(get16(raw,416+2*j)&(1<<k)));
              preset.slots[k]=x;
            }
          }
          presets[bytes[i]]=preset;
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
    } else if(action===6 && b) {
      const row=b.presets.map((x,k)=>x&&[k,x]).filter(Boolean)[data[10]];
      if(!row)throw Error("Missing preset.");
      const [slot,preset]=row,off=get16(data,11),raw=preset.raw?.slice()??new Uint8Array(1248);
      const name=fixed(preset.name,16);
      raw[424]=preset.scene;raw[427]=preset.limit;raw[435]=preset.bpm;raw[434]=(raw[434]&7)|(preset.color<<3)|(preset.overclock<<6);
      if (preset.raw && !preset.routeEdited) raw[424]|=preset.raw[424]&252;
      else {
        raw[425]=0;raw.fill(0,1245);
        for (const [k,v] of [[426,preset.pre],[430,preset.mid],[431,preset.end]]) raw[k]=(raw[k]&7)|(preset.parallel ? v<<3 : 0);
        if (preset.parallel) {
          const [a,...rest]=preset.mix;
          raw[424]|=preset.mode<<2|preset.manual<<4|(a&128)>>2;
          raw[425]=1|(a<<1);
          raw.set(rest,1245);
        }
      }
      for(let k=0;k<16;k++) {
        const a=32+k*24,x=preset.slots[k],m=this.modules.get(x?.id);
        raw[a+21]=name[k];
        if(!m || (preset.raw && !x.saved && get32(raw,a)===m.id)) continue;
        raw.set(u32(x.id),a);
        const wide=x.saved?.wide ?? !!m.stableSchema, bytes=x.saved?.bytes.slice() ?? new Uint8Array(64);
        m.params.forEach((p,j)=>{
          if(x.saved?.values[j]===x.values[j] && (!wide || x.saved.revision>=p.stable?.since)) return;
          const coord=wide ? p.stable : p;
          if(!coord) return;
          for(let z=0;z<coord.bits;z++) {
            const bit=coord.offset+z, mask=1<<(bit%8);
            if(x.values[j]>>z&1) bytes[bit>>3]|=mask;
            else bytes[bit>>3]&=~mask;
          }
        });
        raw.set(bytes.slice(0,16),a+4);raw.set(bytes.slice(16),444+k*48);
        raw[a+20]=wide ? Math.max(m.stableSchema,x.saved?.revision??0) : m.params.length;
        raw[a+22]=wide ? 89 : m.snapshotTag.charCodeAt(0);
        if(!x.saved) raw[a+23]=52;
        x.enabled.forEach((v,j)=>{
          const at=416+2*j+(k>>3), mask=1<<(k%8);
          raw[at]=v ? raw[at]|mask : raw[at]&~mask;
        });
      }
      return Uint8Array.of(slot,...raw).slice(off,off+128);
    } else throw Error("Invalid bank command.");
    this.bank++;this.library++;this.change(false);return empty;
  }
  exchange(header,data) {
    const [op]=header,index=get16(header,5),w=this.working;
    let result=empty;
    switch(op) {
      case 9: result=index===3?[1,1]:index===2?[1,255]:[16,255,1,255,255,255,58];break;
      case 35:
        if(index>=9 && index<=11 || index===13)result=[...this.globalCc.slice(0,8),0,0,0,...w.maps.flatMap(m=>m ? [1,...m] : Array(9).fill(0)),...(index===9 ? [] : this.panel.slice(0,index-8)),...(index===13 ? this.globalCc.slice(8):[])];
        else if(index===6)result=w.slots.map(s=>this.modules.get(s?.id)?.limit||0);
        else result=data.length&&get32(data)===this.rev?empty:this.state(index);
        break;
      case 37:
        if(index===40)result=[...palette.flatMap(u16),...this.presets.map(p=>p?.color||0)];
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
        map.delete(id);
        if(op===6)for(const p of [w,...this.presets.filter(Boolean)])p.slots=p.slots.map(s=>s?.id===id?null:s);
        this.library++;this.change();break;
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
          const record={id,tag,name:text(tag),version:1,size:index,kind:1};
          if(!this.allocate(record,old))return Uint8Array.of(7);
          record.generation=++this.generation;
          this.impulses.set(id,record);
          this.library++;this.rev++;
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
