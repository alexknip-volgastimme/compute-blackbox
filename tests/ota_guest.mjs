// SPDX-License-Identifier: GPL-3.0-only
// Full physical NOR, PI32V2 guests, USB MIDI traffic driven by Updater.
// Run after stock.mjs with the same external V20 file.
import assert from "node:assert/strict";
import {spawn,execFileSync} from "node:child_process";
import {createInterface} from "node:readline";
import {once} from "node:events";
import {readFileSync,writeFileSync} from "node:fs";
import {Updater,UPGRADE,parseIdentity} from "../web/pxota.js";
import {stageGuard} from "../web/stock.js";
import {crc16,ufwEntries} from "../web/pxpkg.js";

export function guest(emu,v20,dir,guard=true) {
  const read=name=>new Uint8Array(readFileSync(dir+name));
  async function stage(id,job,data,finish,before) {
    writeFileSync(dir+"ota.json",JSON.stringify({verified_spl:job.firmware!==v20,update_probe:true,...job}));
    const proc=spawn(emu,[dir+"ota.json"],{stdio:["pipe","pipe","inherit"]});
    const done=once(proc,"exit");
    const replies=createInterface({input:proc.stdout})[Symbol.asyncIterator]();
    const link={
      send(frame) {
        proc.stdin.write(JSON.stringify(frame)+"\n");
        return true;
      },
      async read() {
        const {value,done}=await replies.next();
        assert(!done,"guest stopped");
        return JSON.parse(value);
      }
    };
    try {
      assert((await link.read()).product);
      link.send([240,0,50,69,0,0,0,64,127,247]);
      assert.equal(parseIdentity(await link.read()).text,id);
      if (before) data=await before(link);
      else if (!data) return; // restart probe
      if (!data) {
        link.send([240,0,50,69,0,0,0,64,127,247]);
        assert((await link.read()).reset_requested);
        return;
      }
      link.send(UPGRADE);
      const updater=new Updater({},null,{perRequest:0});
      const result=await updater.serve(link,data,finish,10000,n=>{if(n%500===0) console.log(n);},finish===0xe0000000 && guard ? stageGuard(data.length,/^BlackBox_0(20|21|22|23)$/.test(id)) : undefined);
      console.log(id,result);
      assert(result.finished);
      assert((await link.read()).reset_requested);
    } finally {
      proc.stdin.end();
      assert.equal((await done)[0],0);
    }
  }

  // Reproduce the handoff, including reading and decompressing the actual
  // staged loader. The emulator does not execute the mask ROM or vendor SPL.
  function handoff(id,addr,data) {
    const flash=read(id), v=new DataView(flash.buffer);
    const u32=i=>v.getUint32(i,true), u16=i=>v.getUint16(i,true);
    assert.equal(u16(addr+6),0x5441);
    assert.equal(u16(addr),crc16(flash.subarray(addr+2,addr+80)));
    const base=u32(addr+72), length=u32(base+8);
    assert.equal(u32(base+4),base);
    assert.equal(u16(base),crc16(flash.subarray(base+2,base+32)));
    const ota=ufwEntries(data).find(e=>e.type===100);
    assert(ota.crcOk && length===ota.len && base+length<=addr);
    const bytes=flash.slice(base+32,base+length);
    assert.deepEqual(bytes,data.slice(ota.off+32,ota.off+length));
    const path=dir+id+".bin";
    writeFileSync(path,bytes);
    execFileSync("python3",["-c",`
import sys,struct
sys.path.insert(0,"tools")
from pathlib import Path
from lz4blk import decompress
from pxpkg import crc16
path=Path(sys.argv[1])
b=path.read_bytes()
header,crc,size,entry=struct.unpack_from("<HHII",b)
assert header==crc16(b[2:32]) and entry==0x1c0a800 and size<=0x14000
i=32
code=bytearray()
while i<len(b):
    n,m=struct.unpack_from("<II",b,i)
    assert 0<n<=4096 and 0<m<=4096
    block=decompress(b[i+8:i+8+n])
    assert len(block)==m
    code.extend(block)
    i+=8+n
assert i==len(b) and len(code)==size and crc16(code)==crc
path.write_bytes(code)
`,path],{stdio:"inherit"});
    return path;
  }
  return {stage,handoff};
}
