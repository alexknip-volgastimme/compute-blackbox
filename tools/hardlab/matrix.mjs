// SPDX-License-Identifier: GPL-3.0-only
import {join} from "node:path";
import {live} from "./device.mjs";
import {run} from "./run.mjs";
import {recall} from "./controls.mjs";
import {save,root,stamp} from "./safety.mjs";
import {snapshot} from "./telemetry.mjs";

export async function matrix(d,b,names,resume=false,options={}) {
  const s=await live(d);
  if(!names.length || !Array.isArray(names) || !names.every(n=>/^[a-z]+$/.test(n))) throw Error("Expected scenario names");
  if(s.dirty || s.bank!==b.baseline.state.bank || s.library!==b.baseline.state.library)
    throw Error("Bank, library or working preset changed");
  if(s.rev!==b.baseline.state.rev && !(resume && s.active===254 && !s.ids.some(Boolean)))
    throw Error("Different starting state");
  const results=[];
  try {
    for(const name of names) {
      for(const dma of options.modes??[8,16,"minimal"]) {
        const r=await run(d,b,join(import.meta.dirname,"scenarios",name+".json"),
          {...options,dma,expectedDma:dma==="minimal"?(options.expectedDma??8):dma},true);
        results.push({name,dma,...r});
        console.error(name,dma,r.status,r.error??"",r.dir);
        if(r.status==="FAIL") return {status:"FAIL",results};
      }
    }
    return {status:results.length && results.every(r=>r.status==="PASS")?"PASS":"OBSERVED",results};
  } finally {
    try { await recall(d,b); }
    finally { save(join(root,"build/hardlab",stamp()+"-after.json"),await snapshot(d)); }
  }
}
