// SPDX-License-Identifier: GPL-3.0-only
// In-memory editor peer. No Web MIDI, Bluetooth, audio, or browser storage.
// Uses the same LLFX file validation and editor messages as the real client.
import {checkModule} from "./module-library.js?v=midi-list-072";
import {decodeModuleUI} from "./module-ui.js?v=ui-046";
import {midiDefaults} from "./midi-defaults.js";
import {edit} from "./llfx.js?v=panel-075";
import {sectorBytes as unitBytes,freePages,planPacked} from "./lib5-space.js";

const enc=new TextEncoder(), dec=new TextDecoder();
const empty=new Uint8Array(), freeUnits=144;
const text=b=>dec.decode(b).split("\0")[0];
const fixed=(s,n)=>{const a=new Uint8Array(n);a.set(enc.encode(s).subarray(0,n));return a;};
const u16=n=>[n&255,(n>>>8)&255];
const u32=n=>[...u16(n),...u16(n>>>16)];
const get16=(b,i=0)=>b[i]+256*b[i+1];
const get32=(b,i=0)=>(get16(b,i)+65536*get16(b,i+2))>>>0;
const copy=structuredClone;
const matches=(values,ref,mask,value)=>!ref || (mask ? !!(value&(1<<values[ref-1])) : values[ref-1]===value);
const grid=["1/1","1/2","1/4","1/8","1/16","1/32"];
const syncLabels=["OFF",...grid,...grid.map(x=>x+"T"),...grid.map(x=>x+"D")];
const palette=[0xffe0,0xfd20,0x07ff,0x2dff,0x87e0,0xa11f,0xf81f,0xfca0];

export function describeModule(bytes) {
  const b=Uint8Array.from(bytes), {id,version}=checkModule(b);
  const packed=b[6]===4, wide=b[6]>=2, count=b[32];
  const start=packed?68:64, stride=packed?24:16, labels=start+stride*count;
  const end=packed?labels+get32(b,64):labels;
  const meta=(b[4]&128)?end-get16(b,end-2):0;
  const flags=meta?b[meta+9]:0;
  const params=[];
  for(let i=0;i<count;i++) {
    const at=start+i*stride, width=wide&&!packed?8:12, v=at+width;
    const min=wide?get16(b,v):b[v], max=wide?get16(b,v+2):b[v+1];
    const value=wide?get16(b,v+4):b[v+2], step=wide?b[v+6]:b[v+3];
    const unit=wide?b[v+7]:0, table=packed?get16(b,at+22):0, size=1+(max-min)/step;
    const m=meta?meta+10+14*i:0;
    let choices=[];
    if(table) {
      const first=labels+table-1;
      choices=Array.from({length:size},(_,k)=>{
        if(unit===9 || unit===10) {
          const n=get16(b,first+2*k);
          return unit===9?(n===0?"SYNC":(n/100).toFixed(2)+" Hz"):(n===0?"SYNC":n+" ms");
        }
        return text(b.subarray(first+12*k,first+12*k+12));
      });
    } else if(unit===4 || unit===8) choices=["OFF","ON"];
    else if(unit===7) choices=["OFF","TAP","ATTACK"].slice(0,size);
    else if(unit===6) choices=syncLabels.slice(min,max+1);
    params.push({name:text(b.subarray(at,at+width)),min,max,value,step,unit,choices,
      order:m?b[m+2]:255,promoted:m&&get16(b,m+6)?1+(get16(b,m+6)-min)/step:0,
      hidden:!!(m&&b[m+8]),rules:m?[[b[m+3],b[m+9],get16(b,m+4)],[b[m+10],b[m+11],get16(b,m+12)]]:[],
      offset:packed?b[at+20]:i*(wide?16:8),bits:packed?b[at+21]:wide?16:8});
  }
  let ui=empty, layout=null, rules=[], limit=0;
  if(flags&16) {
    const size=get16(b,end-4);
    ui=b.slice(end-2-size,end-4);
    layout=decodeModuleUI(ui,count);
    const first=(ui[0]&128)?9+ui[7]:22;
    let at=first+2*count+17*(ui[0]&63);
    for(let i=0;i<ui[1];i++,at+=8)
      rules.push({field:ui[at],kind:ui[at+1],ref:ui[at+2],mask:ui[at+3],match:get16(ui,at+4),max:get16(ui,at+6)});
  }
  if(flags&8) limit=b[meta+10+14*count+((b[4]&64)?1+count:0)+(flags&4?7:0)];
  const payload=packed?Math.ceil(end/16)*16:end, cab=b[35]===2;
  const ir=cab?b[payload+12]:-1, longIR=cab?b[payload+13]:-1;
  const nam=b[33]===5 || b[33]===7;
  const factoryPatterns=(flags&1)?b.slice(payload+get16(b,28),payload+get16(b,28)+64):empty;
  const factory=[];
  if((b[4]&63)===2) {
    const bank=b.length-4-get16(b,b.length-6), width=b[bank+6];
    for(let k=0;k<b[bank+5];k++) {
      const at=bank+8+k*(16+width), bits=b.subarray(at+16,at+16+width);
      factory.push({id:k,name:text(b.subarray(at,at+16)),values:params.map(p=>{
        let val=0;
        for(let i=0;i<p.bits;i++) val+=((bits[(p.offset+i)>>3]>>((p.offset+i)&7))&1)*2**i;
        return val;
      })});
    }
  }
  const [name,category=""]=dec.decode(b.subarray(40,60)).split("\0");
  return {id,version,name,category,tag:b.slice(40,60),size:b.length,crc:get32(b,b.length-4),
    params,ui,layout,rules,limit,ir,longIR,nam,factoryPatterns,factory,
    features:(cab?10:0)|(nam?4:0)|(ui.length?16:0),generation:0};
}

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

import {insert,insertion,room,transfer,validateRoute} from "./split-merge.js?v=panel-075";
function fresh(name="Demo") {
  return {name,maps:Array(8).fill(null),color:0,scene:0,parallel:0,pre:0,mid:1,end:2,balance:50,latency:0,limit:85,bpm:120,overclock:0,gate:[0,0,0,0],
    slots:Array(16).fill(null),sceneColors:[palette[0],palette[1],palette[2],palette[3]]};
}
function instance(m) {return {id:m.id,values:m.params.map(p=>p.value),enabled:[true,true,true,true]};}

export class DemoPedal {
  constructor() {
    this.modules=new Map();this.impulses=new Map();this.micros=new Map();
    this.rev=1;this.bank=1;this.library=1;this.generation=0;this.active=0;this.dirty=false;
    this.working=fresh();this.presets=Array(40).fill(null);this.presets[0]=copy(this.working);
    this.midiBpm=0;this.midiClock=1;this.midiThru=0;this.latencyOverride=0;this.longTapMute=0;this.sceneCc=16;this.globalCc=[...midiDefaults];this.panel=[0,0,0];
  }
  objects() {
    return [...this.modules.values(),...this.impulses.values(),...(this.microStorage ? [this.microStorage] : [])];
  }
  get free() {
    return freePages(this.objects(),freeUnits);
  }
  allocate(record,old) {
    const entries=this.objects().map(source=>({size:source.size,tail:source.tail,source}));
    const next=planPacked(entries,freeUnits,record.size,entries.find(e=>e.source===old));
    if (!next) return false;
    record.tail=next.pop().tail;
    for (const e of next) e.source.tail=e.tail;
    return true;
  }
  install(bytes) {
    const m=describeModule(bytes), old=this.modules.get(m.id);
    if(!this.allocate(m,old)) throw Error("Virtual library is full.");
    m.generation=++this.generation;this.modules.set(m.id,m);
    if(old) {
      for(const preset of [this.working,...this.presets.filter(Boolean)])
        for(const slot of preset.slots) if(slot?.id===m.id) slot.values=m.params.map((p,k)=>slot.values[k]??p.value);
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
    if (index===8) {
      b[18]|=128; b[19]|=w.pre<<3; b[23]|=w.mid<<3; b[24]|=w.end<<3; b[52]=w.balance;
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
        const x=this.modules.get(get32(data)),pos=data[8];
        if(op===edit.add && !room(w)) throw Error("Chain full.");
        if(!x||x.generation!==get32(data,4)||(op===edit.add&&w.slots[pos]))throw Error("Invalid virtual module or slot.");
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
        if(i===2 && w.parallel) {
          const mid=data[1],width=w.end-w.mid;
          validateRoute(w.pre,mid,mid+width,w.balance);
          const b=w.slots.splice(w.mid,width);
          w.slots.splice(mid,0,...b);w.mid=mid;w.end=mid+width;
        } else {
          const [,pre=0,mid=1,end=2,balance=50]=data;
          if(i>1 || (i && !w.parallel && w.slots.filter(Boolean).length>14)) throw Error("Invalid route");
          validateRoute(pre,mid,end,balance);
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
        if(data.length===8) {
          this.globalCc=Array.from(data);this.change(false);return;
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
      const next=Array.from({length:80},(_,i)=>128+i).find(i=>!users.some(x=>x.id===i));
      const count=[...this.micros.values()].reduce((sum,list)=>sum+list.length,0);
      if(next===undefined||count>=48)throw Error("Virtual micro preset bank is full.");
      const record={id:1,kind:2,version:1,name:"Micro Presets",size:12+(count+1)*64};
      if (!this.allocate(record,this.microStorage)) throw Error("Virtual library is full.");
      record.generation=++this.generation;
      this.microStorage=record;
      this.library++;
      users.push({id:next,name:text(data.subarray(6)),values:s.values.slice()});
    } else if(op===4&&id>=128&&item)item.values=s.values.slice();
    else if(op===5&&id>=128&&item)item.name=text(data.subarray(6));
    else if(op===6&&id>=128&&item) {
      const count=[...this.micros.values()].reduce((sum,list)=>sum+list.length,0)-1;
      const record={...this.microStorage,size:12+count*64};
      if (count && !this.allocate(record,this.microStorage)) throw Error("Virtual library is full.");
      users.splice(users.indexOf(item),1);
      record.generation=++this.generation;
      this.microStorage=count ? record : null;
      this.library++;
    }
    else throw Error("Operation not available in the demo.");
    this.micros.set(m.id,users);this.change();return empty;
  }
  exchange(header,data) {
    const [op]=header,index=get16(header,5),w=this.working;
    let result=empty;
    switch(op) {
      case 9: result=index===2?[1,255]:[16,255,1,255,255,255,58];break;
      case 35:
        if(index>=9 && index<=11)result=[...this.globalCc,0,0,0,...w.maps.flatMap(m=>m ? [1,...m] : Array(9).fill(0)),...(index===9 ? [] : this.panel.slice(0,index-8))];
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
        if(mode===3) {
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
      case 66: result=[...this.modules.values()].filter(m=>m.nam).flatMap(m=>
        m.params[0]?.choices.map((name,i)=>[...u32(m.id),i,...fixed(name,12)])||[]).slice(index,index+7).flat();break;
      default:return Uint8Array.of(19);
    }
    return Uint8Array.from([0,...result]);
  }
}
