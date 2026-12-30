// SPDX-License-Identifier: GPL-3.0-only
// Validated LLFX image. No device, browser state or transport dependencies.
import {checkModule,compactScale,moduleDeveloper} from "./module-library.js?v=ui-081";
import {editorLayout,decodeModuleUI} from "./module-ui.js?v=ui-081";

const empty=new Uint8Array(), dec=new TextDecoder();
const text=b=>dec.decode(b).split("\0")[0];
const get16=(b,i=0)=>b[i]+256*b[i+1];
const get32=(b,i=0)=>(get16(b,i)+65536*get16(b,i+2))>>>0;
const grid=["1/1","1/2","1/4","1/8","1/16","1/32"];
const syncLabels=["OFF",...grid,...grid.map(x=>x+"T"),...grid.map(x=>x+"D")];

export function describeModule(bytes,definition=null) {
  const b=Uint8Array.from(bytes), {id,version}=definition ? {id:get32(b,12),version:get32(b,16)} : checkModule(b);
  const packed=b[6]>=4, wide=b[6]>=2, count=b[32];
  const start=packed?68:64, stride=packed?24:16, labels=start+stride*count;
  const end=packed?labels+get32(b,64):labels;
  if(definition && (!packed || b[6]>6 || end!==b.length || text(b.slice(0,4))!=="LLFX")) throw Error("Invalid LLFX definition");
  const meta=(b[4]&128)?end-get16(b,end-2):0;
  const flags=meta?b[meta+9]:0;
  const sequence=b[33]===4 || b[33]===6;
  let schema=Math.imul(2166136261^Math.min(4,b[6]),16777619)>>>0;
  const hash=bytes=>{for(const value of bytes) schema=Math.imul(schema^value,16777619)>>>0;};
  const rev=meta && (b[4]&64) ? meta+10+14*count : 0;
  const stableSchema=rev ? b[rev] : 0;
  const params=[];
  for(let i=0;i<count;i++) {
    const at=start+i*stride, width=wide&&!packed?8:12, v=at+width;
    const min=wide?get16(b,v):b[v], max=wide?get16(b,v+2):b[v+1];
    const value=wide?get16(b,v+4):b[v+2], step=wide?b[v+6]:b[v+3];
    const unit=wide?b[v+7]:0, table=packed?get16(b,at+22):0, size=1+(max-min)/step;
    if(definition && (!step || !Number.isInteger(size) || size<1 || table && size>255)) throw Error("Invalid LLFX control range");
    const m=meta?meta+10+14*i:0;
    const word=wide?2:1;
    hash(b.subarray(at,v+2*word));
    hash(b.subarray(v+3*word,v+3*word+(packed?4:word)));
    let choices=[];
    if (b[6]>=5 && (table&32768)) {
      compactScale(b,labels+(table&32767)-1,end,size,choices);
      const encoder=new TextEncoder();
      for (const c of choices) hash(encoder.encode(c.padEnd(12,"\0")));
    } else if(table) {
      const first=labels+table-1;
      hash(b.subarray(first,first+size*(unit===9 || unit===10?2:12)));
      choices=Array.from({length:size},(_,k)=>{
        if(unit===9 || unit===10) {
          const n=get16(b,first+2*k);
          if (sequence && unit===9 && !k && !n) return "SYNC";
          return unit===9 ? (n/100).toFixed(2)+" Hz" : n+" ms";
        }
        return text(b.subarray(first+12*k,first+12*k+12));
      });
    } else if(unit===4 || unit===8 || (unit===7 && max===1)) choices=["Off","On"];
    else if(unit===7) choices=["OFF","ON","TAP"];
    else if(unit===12) choices=["OFF","ON"];
    else if(unit===6) choices=syncLabels.slice(min,max+1);
    const stable=m && b[m+1] ? {offset:b[m]|((b[m+1]&224)<<3),bits:b[m+1]&31,since:rev?b[rev+1+i]:1} : null;
    params.push({stable,name:b[33]===7 && i===2 ? "Volume" : text(b.subarray(at,at+width)),min,max,value,step,unit,choices,
      order:m?b[m+2]:255,promoted:m&&get16(b,m+6)?1+(get16(b,m+6)-min)/step:0,
      hidden:!!(m&&b[m+8]===1),editorOnly:!!(m&&b[m+8]===2),initial:value,rules:m?[[b[m+3],b[m+9],get16(b,m+4)],[b[m+10],b[m+11],get16(b,m+12)]]:[],
      offset:packed?b[at+20]|((b[at+21]&224)<<3):i*(wide?16:8),bits:packed?b[at+21]&31:wide?16:8});
  }
  let ui=empty, layout=null, rules=[], limit=0;
  const snapshotTag=b[4]&32 ? "Z" : b[4]&64 ? "X" : sequence ? "W" : b[33]===3 ? "N" : "P";
  const migrations=[];
  if(meta) {
    let at=meta+10+14*count+((b[4]&64)?1+count:0)+(flags&4?7:0)+(flags&8?7:0);
    if(flags&64) at+=2+5*b[at+1];
    for(let i=0;i<b[meta+8];i++,at+=6+2*count) {
      if(at+6+2*count>end-2) throw Error("Invalid LLFX migration table.");
      migrations.push({tag:String.fromCharCode(b[at]),count:b[at+1],schema:get32(b,at+2),fields:b.slice(at+6,at+6+2*count)});
    }
  }
  if(flags&16) {
    const size=get16(b,end-4);
    ui=b.slice(end-2-size,end-4);
    layout=decodeModuleUI(ui,count);
    const extension=editorLayout(b,end-2-size,meta,count);
    if(extension) layout.editor=extension.editor;
    const first=(ui[0]&128)?9+ui[7]:22;
    let at=first+2*count+17*(ui[0]&63);
    for(let i=0;i<ui[1];i++,at+=8) if(ui[at+1]<3)
      rules.push({field:ui[at],kind:ui[at+1],ref:ui[at+2],mask:ui[at+3],match:get16(ui,at+4),max:get16(ui,at+6)});
  }
  if(flags&8) limit=b[meta+10+14*count+((b[4]&64)?1+count:0)+(flags&4?7:0)];
  const payload=packed?Math.ceil(end/16)*16:end, cab=b[35]===2;
  const ir=cab?(definition?.ir??b[payload+12]):-1, longIR=cab?(definition?.longIR??b[payload+13]):-1;
  const nam=b[33]===5 || b[33]===7;
  const factoryPatterns=(flags&1)?b.slice(payload+get16(b,28),payload+get16(b,28)+64):empty;
  const factory=[];
  if(!definition && (b[4]&31)===2) {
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
  const developer=definition ? undefined : moduleDeveloper(b);
  return {id,version,name,category,...(developer===undefined ? {} : {developer}),placement:(b[34]>>1)&15,tag:b.slice(40,60),size:b.length,crc:get32(b,b.length-4),
    params,ui,layout,rules,limit,ir,longIR,nam,factoryPatterns,factory,snapshotTag,stableSchema,schema,migrations,
    features:(cab?18:0)|(nam?4:0)|(ui.length?8:0)|(ui[2]?1:0)};
}
