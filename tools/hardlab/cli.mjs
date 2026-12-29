// SPDX-License-Identifier: GPL-3.0-only
import {validate} from "./argv.mjs";
import {model,compare} from "./model.mjs";
import {writeFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {connect,locked,status,live} from "./device.mjs";
import {backup,safety,verify,recover,save} from "./safety.mjs";
import {action,recall} from "./controls.mjs";
import {dumpNor} from "../../web/llfx.js";
import {probe,resume} from "./probe.mjs";
import {matrix} from "./matrix.mjs";
import {graph,run,scenario} from "./run.mjs";
import {snapshot} from "./telemetry.mjs";
import {update,bareLab} from "./ota.mjs";
import * as diag from "./diagnostic.mjs";
import assert from "node:assert/strict";

const [cmd,...args]=process.argv.slice(2);
const value=v=>{try {return JSON.parse(v);} catch {return v;}};
const dir=process.env.HARDLAB_BACKUP;
function help() {
  if(["help","--help",undefined].includes(cmd)) {
    return {
      read:["detect","status","telemetry","phase","info","download","backup [manifest]"],
      guarded:["bare run [--dry-run]","bare rollback","verify [--idle]","restore","flash diagnostic|candidate|rollback [--dry-run]","reboot","nor"],
      runtime:["chain FILE [OPTIONS]","preset N","scene N","parameter SLOT INDEX VALUE","bypass SLOT 0|1",
        "ram SLOT FILE","install SLOT FILE","temp","remove SLOT","add|replace SLOT ID VERSION",
        "route JSON","clock 360|auto|396","dma minimal|8|16|32|64|128 [LIMIT]","usb SEND RETURN"],
      measurement:["probe","resume","reference MASK","reset","arm SIGNAL","start LENGTH MS","stop","run FILE [OPTIONS]",
        "quick NAME","dma-lab NAME ...","matrix [OPTIONS] NAME ..."],
      offline:["model DIRECTORY","compare HARDWARE REFERENCE"],
      manual:"docs/HARDLAB.md"
    };
  }
}
async function execute(d) {
  if(cmd==="detect") return d.identity;
  if(!d.identity.firmware) throw Error("No running COMPUTE firmware. Inspect detect before recovery.");
  if(cmd==="status") return status(d);
  if(cmd==="telemetry") return snapshot(d);
  if(cmd==="info") return diag.info(d.link);
  if(cmd==="download") return diag.download(d.link);
  if(cmd==="backup") return backup(d,args[0]);
  const b=await safety(d,dir);
  if(cmd==="phase") return diag.phase(d.link);
  if(cmd==="reference") {
    const mask=Number(args[0]);
    assert(Number.isInteger(mask) && mask>=0 && mask<=3);
    await diag.info(d.link);
    await diag.request(d.link,36,[mask]);
    const state=await diag.phase(d.link);
    assert.equal(state.reference,mask);
    return state;
  }
  if(cmd==="probe") return probe(d,b,args[0]==="--resume-empty");
  if(cmd==="resume") return resume(d,b);
  if(cmd==="verify") return verify(d,b,args[0]==="--idle");
  if(cmd==="nor") {
    const {bytes,sha256,jedec}=await dumpNor(d.link,()=>{});
    writeFileSync(join(dir,"COMPUTE-NOR-original.bin"),bytes,{flag:"wx"});
    save(join(dir,"nor.json"),{sha256,jedec});
    return {sha256,bytes:bytes.length};
  }
  if(cmd==="restore") {
    if(args[0]==="--replace-library") return recover(d,b);
    return recall(d,b);
  }
  if(cmd==="flash" || cmd==="reboot") return update(d,b,cmd==="reboot"?cmd:args[0],args.includes("--dry-run"));
  if(cmd==="quick" || cmd==="dma-lab") {
    const diagnostic=d.identity.firmware.build!==b.ready.build;
    const settings=diagnostic?{build:"diagnostic",diagnostic:true,signal:{type:"burst",level:128}}:{build:b.ready.build};
    if(cmd==="quick") {
      assert.equal(args.length,1,"Choose one scenario");
      settings.modes=[8];
    }
    return matrix(d,b,args,false,settings);
  }
  if(cmd==="matrix") {
    const options=args[0]?.startsWith("{")?JSON.parse(args.shift()):{};
    return matrix(d,b,args.filter(n=>n!=="--resume-empty"),args.includes("--resume-empty"),options);
  }
  if(cmd==="run") return run(d,b,args[0],JSON.parse(args[1]??"{}"));
  const s=await live(d);
  assert(!b.baseline.state.dirty && b.baseline.state.active<40 && s.bank===b.baseline.state.bank);
  if(["install","chain","temp","preset","ram"].includes(cmd))
    assert(!s.dirty && s.library===b.baseline.state.library,"Unsaved work or library change");
  if(cmd==="install") {
    assert.equal(s.rev,b.baseline.state.rev);
    assert.equal((await snapshot(d)).current.services&12,0,"Close USB Audio");
  }
  if(cmd==="chain") {
    const spec=scenario(args[0],JSON.parse(args[1]??"{}"));
    if(spec.build==="diagnostic") {
      await diag.info(d.link);
      spec.build=d.identity.firmware.build;
    }
    assert.equal(spec.build,d.identity.firmware.build);
    spec.file=resolve(args[0]);
    return graph(d,b,spec,[]);
  }
  if(["reset","arm","start","stop"].includes(cmd)) {
    await diag.info(d.link);
    if(cmd==="arm") return {pcm:await diag.arm(d.link,value(args[0]??"physical"))};
    if(cmd==="start") await diag.start(d.link,...args.map(Number));
    else await diag.request(d.link,cmd==="stop"?5:1);
    return diag.info(d.link);
  }
  return action(d,s,[cmd,...args.map(value)]);
}

try {
  validate(cmd,args);
  const result=help()??(cmd==="model"?model(...args):cmd==="compare"?compare(...args):await locked(async()=>{
    if(cmd==="bare") return bareLab(args[0],args.includes("--dry-run"),dir);
    const d=await connect();
    try { return await execute(d); }
    finally {d.close();}
  }));
  if(result.status==="FAIL") process.exitCode=1;
  console.log(JSON.stringify(result,null,2));
} catch(e) {
  console.error(JSON.stringify({error:e.message,status:e.pedalStatus,stack:e.stack}));
  process.exitCode=1;
}
