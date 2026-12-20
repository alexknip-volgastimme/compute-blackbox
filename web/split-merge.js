// SPDX-License-Identifier: GPL-3.0-only
// Mirrors m8_chain.h. Physical indices stay stable across bypass and recall.
export const sections=["PRE","A","B","POST"];
export const insert=18;
export const supported=device=>device?.demo || ["0.6.0-parallel","0.6.1-parallel"].includes(device?.firmwareInfo?.version);
export const edges=s=>[s.pre,s.mid,s.end,16];
export const section=(s,i)=>edges(s).findIndex(end=>i<end);
export function validateRoute(pre,mid,end,balance) {
  if (![pre,mid,end,balance].every(Number.isInteger) || pre<0 || mid<pre || end<mid ||
      end>16 || pre===end || balance<0 || balance>100) throw Error("Invalid Split/Merge boundaries or balance.");
}
export function destination(s,from,to) {
  if (from<0 || from>=16 || to<0 || (to>=16 && (!s.parallel || to<insert || to>=insert+4)))
    throw Error("Invalid destination.");
  if (!s.parallel) return {slot:to};
  const part=to>=insert ? to-insert : section(s,to);
  const updated=edges(s).map((edge,j)=>edge-Number(from<edge)+Number(part<=j));
  const [pre,mid,end]=updated;
  if (pre===end) throw Error("Use Remove parallel to move the last branch slot outside the split.");
  return {slot:to>=insert ? updated[part]-1 : to,pre,mid,end};
}
