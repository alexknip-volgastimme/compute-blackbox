// SPDX-License-Identifier: GPL-3.0-only
// One origin-local virtual pedal. Keep raw LLFX images separate from edits.
// A stale tab must never overwrite a newer session or resurrect a reset.
import {moduleImage} from "./demo-pedal.js?v=lib6-1";

export async function demoStore(pedal,warn) {
  const db=await new Promise((resolve,reject)=>{
    const r=indexedDB.open("compute-virtual-pedal",1);
    r.onupgradeneeded=()=>r.result.createObjectStore("pedal");
    r.onsuccess=()=>resolve(r.result);
    r.onerror=()=>reject(r.error);
  });
  const read=key=>new Promise((resolve,reject)=>{
    const r=db.transaction("pedal").objectStore("pedal").get(key);
    r.onsuccess=()=>resolve(r.result);
    r.onerror=()=>reject(r.error);
  });
  const [stamp,state,images,banks,resources]=await Promise.all(["stamp","state","images","banks","resources"].map(read));
  if(state) {
    if(state.format!==1 || !images || !banks)throw Error("Unknown Demo data. Storage was left intact.");
    for(const {bytes,tail,generation} of images) {
      const m=moduleImage(bytes);
      pedal.modules.set(m.id,Object.assign(m,{bytes,tail,generation}));
    }
    Object.assign(pedal,state,resources,{banks});
    pedal.presets=banks[pedal.currentBank].presets;
  }
  let token=stamp, generation=state?.generation, library=state?.library, bank=state?.bank, stopped=false;
  function commit(clear=false) {
    if(stopped)return;
    const tx=db.transaction("pedal","readwrite"),store=tx.objectStore("pedal");
    const previous=token;
    token=crypto.randomUUID();
    const check=store.get("stamp");
    check.onsuccess=()=>{if(check.result!==previous)tx.abort();};
    if(clear) {store.clear();stopped=true;}
    else {
      const {modules,banks,presets,impulses,microStorage,transfer,readRow,onChange,...settings}=pedal;
      if(generation!==pedal.generation || library!==pedal.library) {
        store.put(Array.from(modules.values(),({bytes,tail,generation})=>({bytes,tail,generation})),"images");
        store.put({impulses,microStorage},"resources");
        generation=pedal.generation;
      }
      if(bank!==pedal.bank || library!==pedal.library)store.put(banks,"banks");
      bank=pedal.bank;library=pedal.library;
      store.put({...settings,format:1},"state");
    }
    store.put(token,"stamp");
    tx.onabort=()=>{stopped=true;warn("Demo storage changed or is full. Changes are not being saved. Export before reloading.");};
    if(clear)tx.oncomplete=()=>location.reload();
  }
  return {loaded:!!state,save:()=>commit(),reset:()=>commit(true)};
}
