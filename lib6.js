// SPDX-License-Identifier: GPL-3.0-only
// Pure, offline transformation. The RAM writer independently restricts the
// physical addresses. Neither application nor SPL bytes are taken from a bank.
import {checkModule} from "./module-library.js?v=ui-081";
import {checkImpulse} from "./llfx.js?v=editor-081";
import {readDirectory,physical,checkVm,resourceLabel} from "./unified.js";
import {crc32} from "./stock-assets.js?v=native-5";
import {crc16} from "./pxpkg.js";
import {midiDefaults} from "./midi-defaults.js";
import {presetColor,presetColorFlag} from "./preset-colors.js";
import {planPacking} from "./packing.js";

const range=(lo,end)=>Array.from({length:end-lo},(_,i)=>lo+i);
export const pages6=[191,192,...range(84,154),...range(155,161),164,...range(166,186),
  ...range(193,223),229,...range(231,238),...range(240,253)];
const pages5=range(0,146).map(physical);
const sec=(a,s)=>a.subarray(4096*s,4096*(s+1));
const view=a=>new DataView(a.buffer,a.byteOffset,a.length);
const get=(a,i)=>view(a).getUint32(i,true), half=(a,i)=>view(a).getUint16(i,true);
const set=(a,i,x)=>view(a).setUint32(i,x,true);
const eq=(a,b)=>a.length===b.length && a.every((v,i)=>v===b[i]);
const blank=a=>a.every(x=>x===255);
const fail=msg=>{throw Error(msg);};
const check=(ok,msg="Invalid preset data. Keep the original backup.")=>ok || fail(msg);
const ascii=s=>new TextEncoder().encode(s);
const mask=n=>(1<<n)-1;
const slots=()=>Array(40).fill(null);
const emptyBank=()=>({uid:1,name:"DEFAULT",positions:slots(),selected:40,index:0});
const sum=a=>crc16(a.subarray(4,-4));
const sealed=a=>get(a,a.length-4)===crc32(a.subarray(0,-4));
const seal=a=>set(a,a.length-4,crc32(a.subarray(0,-4)));
const newest=(a,b)=>!a || ((b.tick-a.tick)|0)>0 ? b : a;
export function checkPreset(p) {
  const wide=p?.length===1248, stride=wide?48:16, tail=wide?1212:700;
  check((wide || p?.length===736) && p[424]<64 && (p[426]&7)<=5 && p[427]>=50 && p[427]<=90 &&
    p[433]<128 && p[428]<=1);
  // Keep the offline migration / LLB validator in sync with llp_valid.
  const mix=p[425]>>1,parallel=p[425]&1,pre=p[426]>>3,mid=p[430]>>3,end=p[431]>>3;
  const mode=p[424]>>2&3;
  check(mode ? (mix|(p[424]&32)<<2)<=200 && p.subarray(tail+33).every(v=>v<=200)
             : p[424]<4 && get(p,tail+32)<=255 && mix<=101);
  check(mode || mix ? parallel && pre<=mid && mid<=end && end<=16 && pre!==end : !(pre|mid|end));
  // All three low bits of attack/release are valid in extended LLP6.
  check(wide ? p[429]<=73 : p[429]<=25 && (p[430]&7)<=4 && (p[431]&7)<=4);
  check(p[435]<=1 ? p[434]<=1 : p[435]>=30 && p[435]<=250 && p[434]<192);
  let live=0;
  for(let i=0;i<16;++i) {
    const off=32+24*i,id=get(p,off),count=p[off+20],n=p[off+21],tag=p[off+22],binding=p[off+23];
    const packed=([80,78,87,83,81,88,89].includes(tag) || wide && tag===90) && (binding===52 || (binding&192)===128);
    check(wide || tag!==90);
    const extra=tag===90 || tag===89 ? stride : tag===88 ? 16 : tag===87 || tag===81 ? 8 : 0;
    check(!extra || id && packed && (tag!==89 || count));
    check(!p.subarray(444+i*stride+extra,444+(i+1)*stride).some(Boolean));
    check(!n || n>=32 && n<=126);
    check(count<=(extra>=16 ? 255 : extra===8 ? 192 : packed ? 128 : 8) && !(parallel && !mode && !mix && i>=2 && id));
    if(id) live|=1<<i;
  }
  for(let i=0;i<4;++i) check(!(half(p,416+2*i)&~live));
  for(let i=0;i<32;i+=4) {
    if(!p[i]) {check(!(p[tail+32]>>(i/4)&1));continue;}
    check(p[i]<=(wide?3:2) && p[i+1]<=127 && p[i+2]<16);
    const tag=p[54+24*p[i+2]];
    check(p[i]!==3 || tag===89);
    check(tag===88 || tag===89 || tag===90 || p[i+3]<(p[i]===2 ? 192 : tag===87 || tag===81 ? 193 : 129));
  }
  return p;
}
function legacyGroup(raw,g,side) {
  const page=sec(raw,144+2*g+side), magic=get(page,0), ext=magic>>>24;
  if(blank(page)) return;
  const stride=magic===0x31504c4c ? 436 : magic===0x32504c4c ? 444 :
    (ext>=1 && ext<=6 && ({[0x335842]:572,[0x345842]:700,[0x355842]:736})[magic&0xffffff]);
  if(!stride) return;
  const body=new Uint8Array(20+8*stride), size=stride===436 ? body.length : 3572;
  body.set(page.subarray(0,size));
  if(stride>444) body.set(sec(raw,154+ext).subarray(0,body.length-size),size);
  if(sum(body)!==get(body,body.length-4)) return;
  const used=get(page,8), result={tick:get(page,4),selected:get(page,12),rows:[]};
  check(used>0 && used<=255 && result.selected<40);
  for(let j=0;j<8;++j) if(used&(1<<j)) {
    const p=new Uint8Array(736), start=16+stride*j;
    p.set(body.subarray(start,start+Math.min(stride,444)));
    if(stride===436) [0x47ff,0xfb20,0x8fe0,0xc31f].forEach((v,k)=>view(p).setUint16(436+2*k,v,true));
    if(stride>=700) p.set(body.subarray(start+444,start+stride),444);
    if(stride===572) for(let k=0;k<16;++k) p.set(body.subarray(start+444+8*k,start+452+8*k),444+16*k);
    if(stride!==436) {
      const col=get(page,size),clock=half(page,size+8);
      if((col^get(page,size+4))===-1 && col>>>24===67) p[434]=(p[434]&199)|((col>>>(3*j)&7)<<3);
      if((clock^half(page,size+10))===65535) p[434]=(p[434]&63)|((clock>>>(2*j)&3)<<6);
    }
    result.rows[j]=checkPreset(p);
  }
  for(let at=(size+15)&~15;at<3840;at+=16) {
    const row=page.subarray(at,at+16);
    if(blank(row)) break;
    if(sum(row)!==get(row,12)) continue;
    const pos=get(row,8), tick=get(row,4), j=(pos>>>2)%8;
    if(at===3584 && get(row,0)===0x3150544c && tick===result.tick)
      result.rows.forEach((p,k)=>p[432]=(p[432]&15)|((pos>>k&1)<<7)|((pos>>(8+2*k)&3)<<4)|((pos>>>(24+k)&1)<<6));
    if(get(row,0)===0x31525543 && (pos>>>5)===g && result.rows[j] && ((tick-result.tick)|0)>0) {
      result.tick=tick; result.selected=pos>>>2; result.rows[j][424]=result.rows[j][424]&252|pos&3;
    }
  }
  return result;
}
function read5(raw,store) {
  const bank=emptyBank();
  let active,work;
  for(let g=0;g<5;++g) {
    const a=legacyGroup(raw,g,0), b=legacyGroup(raw,g,1);
    if(!a && !b) {
      check(blank(sec(raw,144+2*g)) && blank(sec(raw,145+2*g)),"Both copies of preset group "+(g+1)+" are unreadable.");
      continue;
    }
    const group=b ? newest(a,b) : a;
    group.rows.forEach((p,i)=>bank.positions[g*8+i]=p);
    active=newest(active,group);
  }
  bank.selected=active?.selected ?? 40;
  for(const s of [161,162]) for(const len of [756,720]) for(let i=0;i<5;++i) {
    const row=sec(raw,s).subarray(i*len,(i+1)*len);
    if(get(row,0)!==(len===756 ? 0x32574c4c : 0x31574c4c) || sum(row)!==get(row,len-4)) continue;
    const p=new Uint8Array(736);
    p.set(row.subarray(16,-4));p[432]|=(row[14]&7)<<4;
    check(row[12]<=40 && row[13]<=1);
    work=newest(work,{tick:get(row,4),epoch:get(row,8),origin:row[12],dirty:row[13],preset:checkPreset(p)});
  }
  return {...store,banks:[bank],active:1,work:work?.epoch===(active?.tick ?? 0) ? work : null};
}
function write5(raw,bank,work) {
  let seq=1;
  for(let g=0;g<5;++g) {
    const rows=bank.positions.slice(8*g,8*g+8);
    if(!rows.some(Boolean)) continue;
    const body=new Uint8Array(5908), at=144+2*g, page=sec(raw,at);
    set(body,0,((g+1)<<24)|0x355842); set(body,4,++seq);
    set(body,12,bank.selected<40 ? bank.selected : g*8+rows.findIndex(Boolean));
    let prefs=0, colors=0x43000000, clocks=0;
    rows.forEach((p,i)=>{
      if(!p) return;
      set(body,8,get(body,8)|(1<<i));
      prefs|=(p[432]>>7)<<i | ((p[432]>>4)&3)<<(8+2*i) | (p[432]>>6&1)<<(24+i);
      colors|=(p[434]>>3&7)<<(3*i); clocks|=(p[434]>>6)<<(2*i);
      const data=p.slice();data[432]&=15;data[434]&=7;
      body.set(data,16+736*i);
    });
    set(body,5904,sum(body));page.set(body.subarray(0,3572));sec(raw,155+g).set(body.subarray(3572));
    set(page,3572,colors);set(page,3576,~colors);set(page,3580,clocks|(~clocks<<16));
    const row=page.subarray(3584,3600);
    set(row,0,0x3150544c);set(row,4,seq);set(row,8,prefs);set(row,12,sum(row));
  }
  if(work) {
    const row=sec(raw,161).subarray(0,756); row.fill(0);
    set(row,0,0x32574c4c);set(row,4,1);set(row,8,seq===1 ? 0 : seq);
    row[12]=work.origin;row[13]=work.dirty;row[14]=work.preset[432]>>4&7;
    row.set(work.preset,16);row[448]&=~112;set(row,752,sum(row));
  }
}
// Normalize only the individual slot extensions. The prefix contains
// opaque coordinates, name characters, binding masks and USB preferences.
export function expandPreset(p) {
  checkPreset(p);
  if(p.length===1248) return p;
  const out=new Uint8Array(1248);
  out.set(p.subarray(0,444));
  for(let i=0;i<16;i++) out.set(p.subarray(444+i*16,460+i*16),444+i*48);
  out.set(p.subarray(700),1212);
  return checkPreset(out);
}
export function presetFile(p) {
  checkPreset(p);
  const a=new Uint8Array(p.length+12);
  set(a,0,p.length===1248 ? 0x36504c4c : 0x35504c4c);
  set(a,4,a.length);a.set(p,8);
  if(p.length===736) a[440]&=~48;
  set(a,a.length-4,sum(a));
  return a;
}
// The caller has already checked the source LLP. Keep its format and CRC valid.
export function olderPalettePreset(file) {
  if(!(file[440]&presetColorFlag)) return file;
  const fallback=file.slice();
  fallback[440]&=~presetColorFlag;
  set(fallback,fallback.length-4,sum(fallback));
  return fallback;
}
// Table index is the persisted code, independent of slider order.
export const gateThresholds=[null,...range(0,25).map(i=>-84+3*i),
  ...range(-84,-11).filter(db=>db%3)];
export const gateAttacks=[null,1,4,12,30,0.1,0.5,2];
export const gateReleases=[null,40,100,250,600,1,5,15];

export function olderGatePreset(file) {
  if (file.length!==1260) throw Error("Expected LLP6.");
  const p=upgradeLLP(file).slice(8,-4);
  function nearest(table,code,last) {
    if (code<=last) return code;
    let best=1;
    for (let i=2;i<=last;i++)
      if (Math.abs(table[i]-table[code])<Math.abs(table[best]-table[code])) best=i;
    return best;
  }
  p[429]=nearest(gateThresholds,p[429],25);
  p[430]=(p[430]&248)|nearest(gateAttacks,p[430]&7,4);
  p[431]=(p[431]&248)|nearest(gateReleases,p[431]&7,4);
  return olderPalettePreset(presetFile(p));
}

export function upgradeLLP(file) {
  const version=[448,456,584,712,748,1260].indexOf(file.length)+1;
  check(version && get(file,0)===0x30504c4c+version*0x1000000 && get(file,4)===file.length &&
        get(file,file.length-4)===sum(file),"Invalid LLP size, version or checksum.");
  if(version===6) { checkPreset(file.subarray(8,-4)); return file; }
  const p=new Uint8Array(736);
  p.set(file.subarray(8,-4));
  if(version===1) p.set([255,71,32,251,224,143,31,195],436);
  if(version===3) for(let i=15;i>=0;i--) {
    p.copyWithin(444+i*16,444+i*8,452+i*8);p.fill(0,452+i*16,460+i*16);
  }
  check(!(p[432]&48));
  return presetFile(expandPreset(p));
}
function write6(raw,dir,allocate,banks,active,work,wide) {
  const rows=wide?3:5, size=wide?1248:736, head=wide?96:160;

  set(dir,3044,0x01900601);set(dir,3048,1+Math.max(...banks.map(b=>b.uid)));
  const journal=sec(raw,161).subarray(0,180); journal.fill(0);
  set(journal,0,0x364c4e4a);set(journal,4,1);set(journal,12,active);
  let tick=1;
  for(const b of banks) {
    const start=3060+b.index*40, list=b.positions.map((p,i)=>p && [i,p]).filter(Boolean);
    set(dir,start,b.uid);const bits=mask(Math.ceil(list.length/rows));dir[start+4]=bits;dir[start+6]=bits>>8;dir[start+5]=b.name.length;
    dir[start+7]=wide?2:1;dir.set(ascii(b.name),start+8);
    set(journal,16+b.index*20,b.uid); journal[20+b.index*20]=b.selected;
    for(let i=0;i<list.length;i+=rows) {
      const page=allocate(254).data.subarray(0,3840), group=list.slice(i,i+rows);
      page.fill(0,0,head);
      if(wide) {
        set(page,0,0x374b4e42);set(page,4,b.uid);set(page,8,++tick);
        page.set([i/rows,group.length,b.selected,40],12);
      } else {
      set(page,0,0x364b4e42);set(page,4,b.uid);page[8]=i/5;page[9]=group.length;
      set(page,10,++tick);page.set([b.selected,40,1],18);
      }
      group.forEach(([slot,p],k)=>{
        const h=(wide?16:24)+k*8;
        const data=page.subarray(head+size*k,head+size*(k+1));
        data.set(p);data[432]&=~presetColorFlag;
        page[h]=slot;view(page).setUint16(h+1,size,true);set(page,h+3,crc32(data));
        page[h+7]=(p[424]&3)|(presetColor(p)<<2);
        for(let j=0;j<16;++j) page[(wide?40:64)+16*k+j]=p[53+24*j];
      });
      set(page,head-8,crc32(page.subarray(head,256)));seal(page.subarray(0,head));
    }
  }
  allocate(254);
  set(journal,8,tick);seal(journal);
  if(work) {
    const row=sec(raw,161).subarray(wide?1280:1536,wide?2552:2296); row.fill(0);
    set(row,0,wide?0x37574c4c:0x36574c4c);set(row,4,1);set(row,8,tick);set(row,12,active);
    row[16]=work.origin;row[17]=work.dirty;row[18]=(work.preset[432]&presetColorFlag)>>6;
    row.set(work.preset,20);row[452]&=~presetColorFlag;seal(row);
  }
}
function read6(raw,store) {
  const {dir,owners}=store;
  const wide=dir[3067]===2,head=wide?96:160,size=wide?1248:736;
  const groups=wide?14:8, genOffset=wide?8:10, index=wide?12:8, selected=wide?14:18;
  const banks=[], winners=new Map();
  let required=1,tick=get(dir,3052);
  check(!half(dir,3042) && get(dir,3056)<=tick && tick<0xffffffff);
  for(let i=0;i<8;++i) {
    const a=3060+i*40, uid=get(dir,a), m=dir[a+4]+256*dir[a+6], len=dir[a+5];
    if(!uid) {check(!m && !len);continue;}
    const name=String.fromCharCode(...dir.subarray(a+8,a+8+len));
    check(uid<get(dir,3048) && m<2**groups && dir[a+7]===(wide?2:1) && /^[ -~]{1,31}$/.test(name) &&
      !dir[a+8+len] && name.trim()===name && !banks.some(b=>b.uid===uid || b.name===name));
    banks.push({uid,name,index:i,mask:m,positions:slots(),selected:40,times:Array(40).fill(0)});
    required+=range(0,groups).filter(j=>m>>j&1).length;
  }
  check(banks[0]?.uid===1 && banks[0].name==="DEFAULT" && banks[0].index===0 && owners.filter(x=>x===254).length===required);
  owners.forEach((v,s)=>{
    if(v!==254) return;
    const p=sec(raw,pages6[s]),h=p.subarray(0,head);
    if(get(h,0)!==(wide?0x374b4e42:0x364b4e42) || !sealed(h) || get(h,head-8)!==crc32(p.subarray(head,256))) return;
    const group=h[index],b=banks.find(x=>x.uid===get(h,4));
    if(!b || group>=groups || !(b.mask>>group&1)) return;
    const key=b.uid*groups+group, prev=winners.get(key);
    check(get(h,genOffset) && (wide || (!get(h,14) && h[20]===1)) && h[index+1]>0 && h[index+1]<=(wide?3:5) && h[selected]<=40);
    check(!prev || get(h,genOffset)!==get(prev.p,genOffset),"Ambiguous preset page.");
    if(!prev || get(h,genOffset)>get(prev.p,genOffset)) winners.set(key,{b,p});
  });
  check(winners.size===required-1,"Missing bank page.");
  let snapshot,side,active=1,selectedTick=0,work;
  for(const s of [161,162]) {
    const p=sec(raw,s).subarray(0,180);
    if(get(p,0)!==0x364c4e4a || !get(p,4) || !sealed(p)) continue;
    check(!snapshot || get(p,4)!==get(snapshot,4));
    if(!snapshot || get(snapshot,4)<get(p,4)) {snapshot=p;side=sec(raw,s);}
  }
  if(snapshot && get(snapshot,8)<get(dir,3056)) snapshot=side=null;
  if(snapshot) {
    selectedTick=get(snapshot,8);
    active=banks.find(b=>b.uid===get(snapshot,12))?.uid ?? 1;
    for(const b of banks) {
      const a=16+20*b.index;
      if(get(snapshot,a)===b.uid) b.selected=snapshot[a+4];
    }
  }
  const cursor=Array(8).fill(selectedTick);
  for(const {b,p} of winners.values()) {
    const gen=get(p,genOffset);
    tick=Math.max(tick,gen);
    for(let i=0;i<p[index+1];++i) {
      const a=(wide?16:24)+8*i,slot=p[a],data=p.slice(head+i*size,head+(i+1)*size);
      check(slot<40 && !b.positions[slot] && half(p,a+1)===size && get(p,a+3)===crc32(data) && !(data[432]&presetColorFlag),"Preset checksum or position conflict.");
      const j=16+20*b.index;
      if(snapshot && get(snapshot,j)===b.uid && gen<=get(snapshot,8) && (snapshot[j+15+(slot>>3)]>>(slot%8)&1))
        data[424]=data[424]&252|snapshot[j+5+(slot>>2)]>>(slot%4*2)&3;
      data[432]|=(p[a+7]&0x20)<<1;
      b.positions[slot]=checkPreset(data); b.times[slot]=gen;
    }
    if(p[selected+1]<40 && gen>cursor[b.index]) {
      cursor[b.index]=gen;
      b.selected=p[selected];
      if(gen>selectedTick) {selectedTick=gen;active=b.uid;}
    }
  }
  if(side) {
    let last=get(snapshot,8);
    for(let a=256;a<(wide?1280:1536);a+=16) {
      const d=side.subarray(a,a+16),t=get(d,0),pos=get(d,8),slot=pos>>>2;
      if(!sealed(d) || t<=last || pos>160) continue;
      last=t;
      const b=banks.find(x=>x.uid===get(d,4));
      if(!b) continue;
      if(t>b.times[slot] && b.positions[slot]) b.positions[slot][424]=b.positions[slot][424]&252|pos&3;
      if(t>cursor[b.index]) {b.selected=slot;cursor[b.index]=t;}
      if(t>selectedTick) {active=b.uid;selectedTick=t;}
    }
    tick=Math.max(tick,last);
    for(let i=0;i<(wide?2:3);++i) {
      const a=wide?1280+i*1280:1536+i*768,row=side.subarray(a,a+size+24);
      if(get(row,0)!==(wide?0x37574c4c:0x36574c4c) || !sealed(row) || get(row,8)!==selectedTick || get(row,12)!==active) continue;
      check(row[16]<=40 && row[17]<=1);
      const data=row.slice(20,-4);
      check(!(data[432]&presetColorFlag));
      data[432]|=(row[18]&1)<<6;
      work={tick:get(row,4),origin:row[16],dirty:row[17],preset:checkPreset(data)};
    }
  }
  for(const b of banks) {
    if(!b.positions[b.selected]) {
      const first=b.positions.findIndex(Boolean);
      b.selected=first<0 ? 40 : first;
    }
    delete b.times;
  }
  return {...store,banks,active,work:work??null};
}
export function validMicroBank(bytes,version) {
  if (![1,2].includes(version) || bytes.length<68 || bytes.length>3840 ||
      get(bytes,0)!==(version===2 ? 0x3255504d : 0x3155504d)) return false;
  const count=get(bytes,4);
  if (!count || count>68) return false;
  let offset=8;
  for (let i=0;i<count;++i) {
    if (offset+56>bytes.length-4) return false;
    const wide=bytes[offset+15];
    if (wide!==0 && (![1,2].includes(wide) || version!==2)) return false;
    const label=bytes.subarray(offset+16,offset+32), end=label.indexOf(0);
    if (!get(bytes,offset) || (!wide && bytes[offset+12]>192) || bytes[offset+13]>3 ||
        bytes[offset+14]>1 || (wide && !bytes[offset+12] && bytes[offset+14]) ||
        end<=0 || label.subarray(0,end).some(v=>v<32 || v>126)) return false;
    offset+=wide===2 ? 96 : wide ? 64 : 56;
  }
  return offset===bytes.length-4 && crc32(bytes.subarray(0,-4))===get(bytes,bytes.length-4);
}

// Firmware reads MID1 directly, but only accepts MEQ2. The two EQ formats
// have identical frequency, Q and slot fields and 1 dB steps. Convert the
// last valid MEQ1 in its own slot, even if the journal is completely full.
export function upgradePanel(raw) {
  let eq,recall=false;
  for (let off=0x9af00;off+24<=0x9b000;off+=24) {
    const row=raw.subarray(off,off+24);
    if (!sealed(row)) continue;
    if (get(row,0)===0x3144494d && row[4]<=16) {
      const cc=row.subarray(5,12);
      if (cc.every((n,i)=>n===128 || n<128 && cc.indexOf(n)===i)) recall=row[16]===1;
    }
    if (get(row,0)===0x3151454d && row[19]<=3 && [4,9,14].every(i=>
      row[i]<=12 && row[i+1]<=12 && row[i+2]<=12 && row[i+3]<=90 &&
      row[i+4]>=4 && row[i+4]<=100)) eq=row;
  }
  if (eq) {
    set(eq,0,0x3251454d); // MEQ2
    for (const i of [4,9,14]) for (let j=i;j<i+3;++j) eq[j]+=6;
    seal(eq);
  }
  return recall;
}

// readDirectory has already verified the allocation, identities and CRCs.
// Validate the installed bytes for the target, independent of the catalog,
// old firmware's store_file verdict or the currently running graph.
export function checkMigrationResources(logical,abi) {
  if (abi!=="1.6") throw Error("Expected an ABI 1.6 target.");
  for (const object of logical.files.values()) {
    const {entry,file}=object, kind=entry[11]>>>6;
    try {
      if (kind===0) {
        if (file[5]!==1 || file[6]<1 || file[6]>6)
          throw Error("Unsupported LLFX ABI "+file[5]+"."+file[6]+" for target "+abi);
        checkModule(file);
      } else if (kind===1) {
        if (checkImpulse(file)>=32) throw Error("Invalid IR slot.");
      } else if (get(entry,0)!==1 || !validMicroBank(file,get(file,0)===0x3255504d ? 2 : 1))
        throw Error("Invalid Micro Preset library.");
    } catch (error) {
      throw Error(resourceLabel(object)+" · "+error.message);
    }
  }
  const missing=new Set();
  const inspect=p=>{
    if (!p) return;
    for (let i=0;i<16;++i) {
      const id=get(p,32+24*i);
      if (id && !logical.files.has("0/"+id)) missing.add("0x"+id.toString(16).padStart(8,"0"));
    }
  };
  for (const bank of logical.banks) bank.positions.forEach(inspect);
  inspect(logical.work?.preset);
  return [...missing];
}

// Recovery reads only the verified preset records and their directory.
export function snapshotPresets(raw,directory) {
  if(directory?.layout==="LIB6") return read6(raw,directory);
  const result=read5(raw,{});
  check(directory || result.banks[0].positions.some(Boolean) || result.work,
    "No supported preset directory or verified legacy preset records.");
  return result;
}

export function readLibrary(raw,layout) {
  check(raw.length===1048576 && ["LIB5","LIB6"].includes(layout));
  checkVm(raw,true);
  const six=layout==="LIB6",pages=six ? pages6 : pages5;
  const store=readDirectory(raw,true,true,true,six ? pages6 : null);
  check(store.state==="valid","Missing library directory.");
  for(const s of pages) check(blank(sec(raw,s).subarray(3840)),"Reserved bytes are occupied at sector "+s);
  return six ? read6(raw,store) : read5(raw,store);
}
// Rebuild ownership, never reorder the actual directory slots or preset positions.
export function encodeLibrary(raw,logical,layout,chosen=logical.active,wide=false) {
  if(wide) logical={...logical,banks:logical.banks.map(b=>({...b,positions:b.positions.map(p=>p&&expandPreset(p))})),
    work:logical.work && {...logical.work,preset:expandPreset(logical.work.preset)}};
  if(layout==="LIB5" && logical.banks.some(b=>b.positions.some(p=>p?.length===1248)))
    throw Error("Use the original pre-upgrade backup for LIB5.");
  const six=layout==="LIB6",pages=six ? pages6 : pages5;
  check(six || layout==="LIB5");
  const target=new Uint8Array(raw),dir=new Uint8Array(six?3384:3044);
  const bank=logical.banks.find(b=>b.uid===chosen);
  check(bank && (!six || chosen===logical.active));
  const banks=six ? logical.banks : [bank],work=chosen===logical.active ? logical.work : null;
  const holes=new Map(),objects=[...logical.files.values()];
  const used=new Set(),order=planPacking(objects.map(o=>o.file.length));
  let required=2;
  for(const s of [...pages5,...pages6,161,162]) sec(target,s).fill(255);
  function allocate(owner,head,lo=2) {
    ++required;
    for(let i=lo;i<pages.length;++i) {
      const s=pages[i];
      if(used.has(i) || (head?.length>=4 && get(head,0)===0x55aaaa55 &&
        ((s>=163 && s<190) || s===231 || s===232))) continue;
      used.add(i);dir[2892+i]=owner;
      return {id:i,data:sec(target,s)};
    }
    // Complete the dry run in virtual pages to quantify the entire deficit.
    return {id:required+150,data:new Uint8Array(4096)};
  }
  set(dir,0,six?0x3642494c:0x3542494c);set(dir,4,1);set(dir,8,~1);
  for(const j of order) {
    const {entry,file,i}=objects[j],e=dir.subarray(12+20*i,32+20*i);
    check(i<144 && entry.length===20);
    e.set(entry); set(e,8,(get(e,8)&0xc0000000)|1);
    e[18]=e[19]=0;
    let at=0,lo=2;
    while(file.length-at>=3840) {
      const data=file.subarray(at,at+3840),p=allocate(i+1,data,lo);
      p.data.set(data);lo=p.id+1;at+=3840;
    }
    if(at<file.length) {
      const tail=file.subarray(at),n=(tail.length+15)&~15;
      let page;
      for(const x of holes.values()) if(x.used+n<=3840 && (!page || x.used>page.used)) page=x;
      if(!page) {page={...allocate(255,tail),used:0};holes.set(page.id,page);}
      e[18]=page.id;e[19]=page.used/16;page.data.set(tail,page.used);page.used+=n;
    }
  }
  if(six) write6(target,dir,allocate,banks,chosen,work,wide);
  else {write5(target,bank,work);++required;}
  check(required<=pages.length && used.size===required-(six?2:3),
    "Cannot place all objects. Release "+(required-pages.length)*3840+" bytes ("+(required-pages.length)+" pages).");
  set(dir,dir.length-4,sum(dir));
  for(const s of [191,192]) sec(target,s).set(dir);
  const actual=readLibrary(target,layout);
  check(actual.files.size===objects.length && actual.banks.length===banks.length,"Object count mismatch.");
  for(const [key,o] of logical.files) check(eq(o.file,actual.files.get(key).file),"Object changed during migration.");
  banks.forEach((b,i)=>{
    const after=actual.banks[i];
    check(!six || (after.name===b.name && after.uid===b.uid && actual.active===chosen));
    check(after.selected===b.selected || !b.positions.some(Boolean),"Preset selection changed.");
    b.positions.forEach((p,k)=>check(p ? eq(p,after.positions[k]) : !after.positions[k],"Preset mismatch at "+(k+1)));
  });
  check(!work || actual.work && eq(work.preset,actual.work.preset) && work.origin===actual.work.origin && work.dirty===actual.work.dirty,
    "Working sound mismatch.");
  return {target,required,free:pages.length-required};
}
// The stock panel sector contains application bytes, not COMPUTE preferences.
export function factoryLibrary(raw,wide=false) {
  const clean=raw.slice();
  const panel=sec(clean,154);
  panel.fill(255);
  // Seed the same 24-byte record the app would otherwise append at first boot.
  const prefs=panel.subarray(3840,3864);
  prefs.fill(0);
  prefs.set(ascii("MID1"));
  prefs.set(midiDefaults,4);
  seal(prefs);
  const bank=emptyBank();
  return encodeLibrary(clean,{banks:[bank],active:bank.uid,files:new Map()},"LIB6",bank.uid,wide).target;
}
export function convertLibrary(raw,source,chosen,wide=false) {
  return encodeLibrary(raw,readLibrary(raw,source),source==="LIB5" ? "LIB6" : "LIB5",chosen,wide);
}
