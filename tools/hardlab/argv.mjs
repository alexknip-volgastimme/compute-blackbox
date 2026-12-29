// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";

export function validate(cmd,args) {
  const count={help:0,"--help":0,detect:0,status:0,telemetry:0,info:0,download:0,
    phase:0,reference:1,resume:0,nor:0,reboot:0,reset:0,stop:0,temp:0,model:1,compare:2,quick:1,preset:1,scene:1,
    clock:1,gate:1,remove:1,route:1,start:2,install:2,ram:2,usb:2,bypass:2,
    add:3,replace:3,parameter:3};
  const invalid="Invalid arguments. See hardlab help.";
  if(cmd===undefined) return;
  if(cmd==="bare") {
    assert(args.length===1 && ["run","rollback"].includes(args[0]) ||
      args.length===2 && args[0]==="run" && args[1]==="--dry-run",invalid);
    return;
  }
  if(cmd==="flash") {
    assert(["diagnostic","candidate","rollback"].includes(args[0]) &&
      (args.length===1 || args.length===2 && args[1]==="--dry-run"),invalid);
    return;
  }
  if(cmd==="probe") {
    assert(!args.length || args.length===1 && args[0]==="--resume-empty",invalid);
    return;
  }
  if(cmd==="restore" || cmd==="verify") {
    assert(!args.length || args.length===1 && args[0]===(cmd==="verify"?"--idle":"--replace-library"),invalid);
    return;
  }
  assert(!args.some(s=>s.startsWith("--") && !(cmd==="matrix" && s==="--resume-empty")),invalid);
  if(["backup","arm"].includes(cmd)) assert(args.length<=1,invalid);
  else if(["chain","run","dma"].includes(cmd)) assert(args.length===1 || args.length===2,invalid);
  else if(["matrix","dma-lab"].includes(cmd)) assert(args.length,invalid);
  else assert(Object.hasOwn(count,cmd) && args.length===count[cmd],invalid);
}
