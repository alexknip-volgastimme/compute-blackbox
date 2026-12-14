// SPDX-License-Identifier: GPL-3.0-only
// Local originals only. All NOR data outside the packages is synthetic.
import assert from "node:assert/strict";
import {readFileSync,writeFileSync,mkdirSync} from "node:fs";
import {spawn,execFileSync} from "node:child_process";
import {once} from "node:events";
import {Updater} from "../web/pxota.js";
import {officialImage,serviceImage,stockPlan} from "../web/stock-plan.js";
import {factoryBank} from "../web/stock-assets.js";
import {deviceArchive} from "../web/recovery.js";
import {crc16,logicalImage,sha256hex,ufwEntries} from "../web/pxpkg.js";

const [fw,zip,emu]=process.argv.slice(2);
const work="build/stock-test/";
mkdirSync(work,{recursive:true});
const read=path=>new Uint8Array(readFileSync(path));
const write=(name,bytes)=>writeFileSync(work+name,bytes);
const run=(bin,...args)=>execFileSync(bin,args,{stdio:"inherit"});
function compute(id) {
  const dir="web/firmware/"+id+"/";
  return logicalImage(read(dir+JSON.parse(readFileSync(dir+"manifest.json")).packages[0].file));
}
const m12=compute("m12-nor-dump-02");
const flash=ufwEntries(m12).find(e=>e.type===0);
const bytes=read(fw), image=await officialImage(bytes);
const bank=await factoryBank([new Blob([read(zip)])]);
const loader=read("web/stock-020.bin"), ufw=await serviceImage(loader);
bytes[1245]^=1; await assert.rejects(officialImage(bytes));
loader[90]^=1; await assert.rejects(serviceImage(loader));
await assert.rejects(factoryBank([new Blob([bank])]));
run("python3","-c",'import sys; sys.path.insert(0,"tests"); from rom_recovery import fixture; open(sys.argv[1],"wb").write(fixture())',work+"fixture");
const seed=read(work+"fixture");
seed.set(image); seed.set(m12.subarray(flash.off+0x4000,flash.off+flash.len),0x4000);
seed.fill(255,0xa5000,0xa6000);
const mac=Uint8Array.of(10,11,12,13,14,15);
seed.set([crc16(mac)&255,102,96,0,...mac],0xbe000);
seed.fill(0x55,0x40000,0xa3000);
seed.fill(0x33,0xbf000,0xbf000+bank.length);
seed.fill(0x62,0xff000);
const archive=async raw=>deviceArchive({bytes:raw,jedec:0x856014,sha256:await sha256hex(raw)});
const backup=await archive(seed);
const transfer=await stockPlan(backup,image,bank,ufw);
for (const offset of [155,0x4002,0xa3001,0xa5015,0xb5011,0xbd022,0xbe008,0xfd000]) {
  const bad=seed.slice(); bad[offset]^=1;
  await assert.rejects(stockPlan(await archive(bad),image,bank,ufw));
}
const native=seed.slice(); native.copyWithin(0xa5000,0xbd000,0xbe000); native.fill(255,0xbd000,0xbe000);
await assert.rejects(stockPlan(await archive(native),image,bank,ufw));
const bad=backup.slice(); bad[100]^=1;
await assert.rejects(stockPlan(bad,image,bank,ufw));
bank[400]^=1; await assert.rejects(stockPlan(backup,image,bank,ufw)); bank[400]^=1;
write("input",seed); write("transfer",transfer); write("service",ufw); write("backup",backup);
write("m5",compute("m5-dma16-01")); write("m12",m12);
for (const i of [0,1]) run("cc","-O2","-std=c11","-DCOMPUTE_M6="+i,"tests/stock.c","-o",work+"model"+i);
const test=(model,...args)=>run(work+"model"+model,...args.map(a=>a==="bridge"?a:work+a));
test(1,"input","service","transfer","out");
const want=seed.slice(); want.copyWithin(0xa5000,0xbd000,0xbe000); want.set(image); want.set(bank,0xbf000);
assert.deepEqual(read(work+"out"),want);
// Use the browser responder directly against the C SysEx parser.
const proc=spawn(work+"model1",[work+"input","midi","stock",work+"wire"],{stdio:["pipe","pipe","inherit"]});
const done=once(proc,"exit"), packets=proc.stdout[Symbol.asyncIterator]();
let queue=Buffer.alloc(0);
const link={
  async read() {
    while (!queue.includes(247)) {
      const item=await packets.next();
      assert(!item.done);
      queue=Buffer.concat([queue,item.value]);
    }
    const n=queue.indexOf(247)+1, data=queue.subarray(0,n);
    queue=queue.subarray(n);
    return data;
  },
  send(bytes) { return proc.stdin.write(Buffer.from(bytes)); }
};
try {
  const updater=new Updater({},null,{perRequest:0});
  assert((await updater.serve(link,ufw,0xe0000000,5000)).finished);
  assert((await updater.serve(link,transfer,0xf0000000,5000)).finished);
} finally {
  proc.stdin.end();
  assert.equal((await done)[0],0);
}
assert.deepEqual(read(work+"wire"),want);
console.log("PASS Web MIDI OTA responder against both C stages");
test(0,"out","m5","bridge","middle");
test(1,"middle","m12","bridge","again");
const again=read(work+"again");
assert.deepEqual(again.slice(0x4000,0x40000),seed.slice(0x4000,0x40000));
write("second",await stockPlan(await archive(again),image,bank,ufw));
test(1,"again","service","second","repeat");
assert.deepEqual(read(work+"repeat"),want);
console.log("PASS COMPUTE → V20 → M5 → COMPUTE → V20, full NOR");
if (emu) {
  write("job",JSON.stringify({firmware:fw,flash_in:work+"out",stock_probe:work+"after"}));
  run("node","tests/stock_probe.mjs",emu,work+"job");
  const after=read(work+"after");
  for (const [a,b] of [[0,0xa5075],[0xbd000,0xfd000],[0xfe000,1<<20]])
    assert.deepEqual(after.slice(a,b),want.slice(a,b));
  assert.equal(new TextDecoder().decode(after.subarray(0xfd000,0xfd005)),"save\0");
}
