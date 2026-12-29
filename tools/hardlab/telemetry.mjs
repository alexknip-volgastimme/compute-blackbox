// SPDX-License-Identifier: GPL-3.0-only
import * as fx from "../../web/llfx.js";
import {live} from "./device.mjs";
import {dmaLines} from "../../web/dma-report.js";

const reasons=["untested","scratch RAM","busy","start","fault","timeout","over budget","passed","no window","NAM miss","no NAM job","history veto","temporary floor","LLFX minimum","pinned","worker maximum","USB","forecast over limit","direct","cold fault","worker/FFT","cooldown","conflict"];
const trigger=["edit","hold","toggle","topology","pressure","services","recheck","recovery"];
const recovery=["none","downshift","USB/services","busy","no peak","high load","unchanged load","admission failed","no smaller DMA","cancelled","topology downshift","topology failed","topology unchanged"];
const fields=b=>{
  const v=new DataView(b.buffer,b.byteOffset,b.byteLength);
  return [i=>v.getUint16(i,true),i=>v.getUint32(i,true)];
};
export function decision(b) {
  const [u,w]=fields(b);
  return {serial:w(0),ms:w(88),graph:w(4),enabled:u(8),services:u(10),mhz:u(12),
    trigger:trigger[b[14]],previous:b[15],request:b[16],chosen:b[17],actual:b[18],
    declared:b[19],floor:b[20],effective:b[21],override:b[22],radio:b[23],
    eq:b[24],eligible:b[25],trial:reasons[b[26]],flags:b[27],priorPeak:u(104),priorGap:u(106),
    deadlineMisses:w(96),underruns:w(100),usbUnderruns:u(108),faults:u(110),
    priorGraph:w(92),qualified:b[112],failed:b[113],overBudget:b[114],faultMask:b[115],
    worker:b[116],recovery:b[117],from:b[118],to:b[119],status:b[120],stage:b[121],rollback:b[122],retry:b[123],candidates:[8,16,32,64,128].map((frames,i)=>{
      const o=28+12*i,flags=b[o+9],tested=!!(flags&4);
      return {frames,estimate:w(o)||null,peak:u(o+4)||null,window:u(o+6)||null,code:b[o+8],
        reason:reasons[b[o+8]],flags,tested,valid:!!(flags&8),limit:b[o+10],faults:b[o+11],
        measured:!!(flags&1),veto:!!(flags&2),bankFailed:!!(flags&16),
        sources:[flags&32 && "LLFX cache",flags&64 && "live slot",flags&128 && "worker"].filter(Boolean),
        trialBudget:tested && u(o+6)?Math.floor(u(o+6)*b[o+10]/100):null,
        eqReserve:tested && b[24]?24*(2+2*frames):0};
    })};
}
export function adaptive(b) {
  const [u,w]=fields(b);
  return {setting:b[126],declared:b[127],limit:b[128],eq:b[129],frames:b[122],requested:b[123],stable:b[135],graph:w(100),enabled:u(116),mhz:u(120),
    services:u(118),cpu0:b[134]===255?null:b[134],misses:w(108),windowPeak:w(104),
    pending:b[124],backoff:b[125],waitMs:w(112)/24000,checks:u(96),lastCheck:recovery[b[98]],checkPeak:w(92)};
}
export async function snapshot(d) {
  const state=await live(d);
  const minimum=await fx.dmaMinimumStats(d.link);
  const {adaptive:page,history,recall,cpu,timing,mode,buildId}=await fx.bluetoothDiagnostic(d.link,"dma");
  const [workerPeakUs,overruns,misses,drops,long,bound,dueUs,servicePeakUs,faults]=await fx.splitStats(d.link);
  const {wall,audio,timer,ownMax,vector,state:radioState,last,frames,phase,interrupted,...causes}=timing;
  return {time:performance.now(),buildId,state,minimum,radio:mode,cpu,recall,causes,
    split:{workerPeakUs,overruns,misses,drops,long,bound,dueUs},servicePeakUs,faults,
    timerHz:24000000,current:adaptive(page),history:history.map(decision),
    decoded:dmaLines(page,null,[],history),raw:{page:[...page],history:history.map(b=>[...b])}};
}
export const delta=(a,b)=>(b-a)>>>0;
export function summarize(a,b) {
  const dif=(name,keys)=>Object.fromEntries(keys.map(k=>[k,delta(a[name][k],b[name][k])]));
  return {elapsedMs:b.time-a.time,dma:b.current.frames,mhz:b.current.mhz,
    pairs:delta(a.recall.pairs,b.recall.pairs),cpu0LastSecond:b.current.cpu0,
    servicePeakUs:b.servicePeakUs,deadlineMisses:delta(a.current.misses,b.current.misses),
    faults:delta(a.faults,b.faults),causes:dif("causes",Object.keys(a.causes)),
    split:dif("split",["overruns","misses","drops"]),cpu1:dif("cpu",["complete","rejected","faults"])};
}
