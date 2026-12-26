// SPDX-License-Identifier: GPL-3.0-only
export const sectorBytes=3840, reserveSectors=1;
export const tailBytes=size=>Math.ceil((size%sectorBytes)/16)*16;

export function freePages(entries,capacity) {
  const dedicated=entries.reduce((n,e)=>n+Math.floor(e.size/sectorBytes),0);
  const shared=new Set(entries.map(e=>e.tail).filter(Boolean));
  return capacity-dedicated-shared.size;
}

// Mirrors the space part of one store_change_kind transaction. The firmware
// additionally excludes full pages whose leading bytes could look like RF.
export function planPacked(entries,capacity,size,old,reserve=reserveSectors,slots=capacity) {
  const kept=entries.filter(e=>e!==old);
  if (!old && entries.length>=slots) return null;
  const full=Math.floor(size/sectorBytes), tail=tailBytes(size);
  const free=freePages(entries,capacity);
  if (free<full+Number(!!tail)) return null;
  const used=new Map();
  for (const e of kept) if (e.tail) used.set(e.tail,(used.get(e.tail) ?? 0)+tailBytes(e.size));
  let source=0, best=0, target=0;
  if (tail) {
    for (const [page,n] of used) {
      if (n+tail<=sectorBytes && (n>best || n===best && page<source)) {
        source=page;
        best=n;
      }
    }
    const occupied=new Set(entries.map(e=>e.tail));
    for (target=2;occupied.has(target);++target) { /* lowest free shared page */ }
  }
  const next=kept.map(e=>source && e.tail===source ? {...e,tail:target} : e);
  next.push({size,tail:target});
  return freePages(next,capacity)>=reserve ? next : null;
}
