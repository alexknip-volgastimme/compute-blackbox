// SPDX-License-Identifier: GPL-3.0-only
import {firmwareVersion} from "./firmware-version.js?v=1";
// Mirrors m8_chain.h. A missing LLFX still owns its physical position.
export const sections=["PRE","A","B","POST"];
export const insert=18, before=32, auto=64;
export const defaults=mode=>mode===2 ? [100,0,100,200] : [50,100,50,100];
export const mixBytes=(s,mode=s.mode,mix=s.mix,manual=s.manual,pre=s.pre)=>
  [mode,pre,s.mid,s.end,...(manual ? mix : defaults(mode)),manual];
export function checkMix(mode,mix,manual) {
  if (![1,2,3].includes(mode) || ![0,1].includes(manual) || mix.length!==4 ||
      mix.some(n=>!Number.isInteger(n) || n<0 || n>200)) throw Error("Invalid Split/Merge controls.");
}
// The installer uses this when checking backups before upgrading an older pedal.
export function supported(device) {
  if (device?.demo) return true;
  const version=firmwareVersion(device?.firmwareInfo?.version);
  return !!version && (version[0]>0 || version[1]>=6);
}
export const edges=s=>[s.pre,s.mid,s.end,16];
export const section=(s,i)=>edges(s).findIndex(end=>i<end);
const contents=s=>s.ids ?? s.slots;
export const room=s=>contents(s).filter(Boolean).length<(s.parallel ? 14 : 16);
export function validateRoute(pre,mid,end,balance) {
  if (![pre,mid,end,balance].every(Number.isInteger) || pre<0 || mid<pre || end<mid ||
      end>16 || pre===end || balance<0 || balance>100) throw Error("Invalid Split/Merge boundaries or balance.");
}
export function splitAt(s,at) {
  if (s.parallel || contents(s).filter(Boolean).length>14 || at<0 || at>=16)
    throw Error("SPLIT and MERGE need two free slots.");
  const pairs=contents(s).flatMap((id,i)=>i>=at && id ? [i+1] : []);
  const mid=pairs[0] ?? at+1;
  return [1,at,mid,pairs[1] ?? mid,50];
}

export function mergePosition(s,mid,i) {
  const width=s.end-s.mid;
  if (i>=s.mid && i<s.end) return mid+i-s.mid;
  if (i>=mid && i<s.mid) return i+width;
  if (i>=s.end && i<mid+width) return i-width;
  return i;
}

const moved=(i,from,to)=>i===from ? to : from<i && i<=to ? i-1 : to<=i && i<from ? i+1 : i;
export function destination(s,from,to) {
  const ahead=to>=before;
  if (ahead) to-=before;
  if (from<0 || from>=16 || to<0 || (to>=16 && (ahead || !s.parallel || to<insert || to>=insert+4)))
    throw Error("Invalid destination.");
  let slot=to-Number(ahead && from<to);
  if (!s.parallel) return {slot};
  const part=to>=insert ? to-insert : section(s,to);
  let [pre,mid,end]=edges(s).map((edge,j)=>edge-Number(from<edge)+Number(part<=j));
  if (to===insert+3) {
    let tail=16;
    while (tail>s.end && !contents(s)[tail-1]) --tail;
    slot=tail-Number(from<tail);
  } else if (to>=insert) slot=[pre,mid,end][part]-1;
  if (pre!==end) return {slot,pre,mid,end};
  // Keep the dry placeholder required by older LLP readers.
  const gap=contents(s).findIndex((id,i)=>!id && i!==from);
  if (gap<0) throw Error("Keep one position inside the fork or remove the pair.");
  const spare=moved(gap,from,slot);
  pre-=Number(spare<pre);
  return {slot,pre,mid:pre+1,end:pre+1,spare};
}

export function transfer(s,from,to,value) {
  const {slot,spare,...route}=destination(s,from,to);
  s.slots.splice(from,1);
  s.slots.splice(slot,0,value);
  if (spare!==undefined) s.slots.splice(route.pre,0,...s.slots.splice(spare,1));
  Object.assign(s,route);
}

export function insertion(s,to) {
  const ids=contents(s);
  if (!room(s)) throw Error("Chain full.");
  if (to<16) return {slot:to};
  const part=to-insert;
  const [lo,hi]=to>=before ? [to-before,to-before] : [[0,s.pre],[s.pre,s.mid],[s.mid,s.end],[s.end,16]][part];
  let at=hi;
  while (at>lo && !ids[at-1]) --at;
  if (at<hi) return {slot:at};
  let from=ids.findIndex((id,i)=>i>=at && !id);
  if (from<0) from=ids.findLastIndex(id=>!id);
  const {slot,spare,pre}=destination(s,from,to);
  return {from,slot:spare===undefined ? slot : moved(slot,spare,pre)};
}
