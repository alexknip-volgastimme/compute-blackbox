// SPDX-License-Identifier: GPL-3.0-only
// Connect the release browser code to the firmware's foreground/NOR model.
import {readBanks,importPositions,exportPositions,selectBank,makeLLB,parseLLB} from "../web/preset-banks.js";
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {readFile,writeFile} from "node:fs/promises";
import {pack7,unpack7} from "../web/pxota.js";
import {planUpgrade,verifyRestore,checkRefresh,basicFiles,replaceBasic,makeBackup,parseBackup,clear,prepareRestore,restore} from "../web/storage.js";
import {editorDefinition,editorValues,upload,installedEffects,uploadImpulse,microRequest,microList,midiState,liveState,editorState,editorSlot,editorEdit,edit,readPreset,writePreset,presetBank,effectCapabilities,storageRequest,le32} from "../web/llfx.js";
import {checkModule} from "../web/module-library.js";
import {packNamBank} from "../web/nam.js";
import {crc32} from "../web/stock-assets.js";

const root=new URL("../web/",import.meta.url);
const bytes=async path=>new Uint8Array(await readFile(new URL(path,root)));
globalThis.fetch=async path=>new Response(await bytes(path));
const currentPack=await basicFiles();
const previous=await basicFiles("0.8.7-switching");
assert(previous.every(e=>e.bytes[6]<5) && currentPack.some(e=>e.bytes[6]===5));
const rollback=await basicFiles("0.5.2-dma3");
assert.deepEqual(rollback.map(e=>e.id),previous.map(e=>e.id));
assert.equal(rollback.filter((e,i)=>e.version<previous[i].version).length,9);
assert.equal(previous.length,48);
assert.deepEqual(currentPack.map(e=>e.id),[...previous.map(e=>e.id),0x4e4f4431]);
assert.equal(currentPack.length,49);
for (const [id,name,version] of [[0x4e4f4431,"NATURAL OVERDRIVE",2],[1179405635,"FLÜRESCENT MICRO",6],[0x4e45424c,"NEBELMASCHINE",19]]) {
  const module=currentPack.find(m=>m.id===id);
  assert.equal(module.name,name);
  assert.equal(module.version,version);
}
assert.deepEqual(currentPack.map(e=>e.id), JSON.parse(await readFile("tools/basic-pack.json")).modules.map(e=>e.id));
for (const name of ["DIGITAL DELAY","MUFF PRO","TOMMY OD","JVM DISTORTION","MEGA DISTORTION","RED LLAMA","JVM AMP",
  "PLATFORM","CABINET","OCTAVER","POLYPITCH","TRANSPOSE","CHORUS BBD","ROTOVIBE","BLUES DRIVER","PV52 DISTORTION","HARMONIK FUZZ","RECTO AMP","BASS DRIVER","QUADRAMASCHINE","NIETZSCHE DLY","PALINDROM DLY","SPRING","REPEAT","MIC PRE","REVERB"]) assert(currentPack.some(e=>e.name===name));
for (const name of ["COMPUTRESSOR","TRIANGLE MUFF","RITMIK AMP","CAB OPEN","HALL","KENTAUR","ORGANOID"]) assert(!currentPack.some(e=>e.name===name));
const six=process.argv.includes("--lib6");
const kit=six ? currentPack : await basicFiles("0.8.9","1.5");
if (!six) assert.deepEqual(kit.map(e=>e.sha256),previous.map(e=>e.sha256));
const model=spawn(process.env.CAPTURE_089 || (six ? "build/host/lib6-store" : "build/host/unified-store"),["--storage"],{stdio:["pipe","pipe","inherit"]});
const chunks=model.stdout[Symbol.asyncIterator]();
let pending=Buffer.alloc(0);
const operations=[];
let traffic=0;
const link={
  send(frame) {
    traffic+=frame.length;
    const body=unpack7(frame.slice(1,-1)).slice(6,-1);
    operations.push(body[0]);
    const size=Buffer.alloc(2);
    size.writeUInt16LE(body.length);
    model.stdin.write(Buffer.concat([size,Buffer.from(body)]));
    return true;
  },
  async read() {
    while (pending.length<2 || pending.length<2+pending.readUInt16LE()) {
      const {value,done}=await chunks.next();
      if (done) throw Error("NOR model stopped");
      pending=Buffer.concat([pending,value]);
    }
    const length=pending.readUInt16LE();
    const body=pending.subarray(2,2+length);
    pending=pending.subarray(2+length);
    const reply=[240,...pack7([0,89,73,length,0,0,...body,~body.reduce((a,b)=>a+b,0)&255]),247];
    traffic+=reply.length;
    return reply;
  }
};
const status=()=>{};
const snapshot=async()=>parseBackup(await makeBackup(link,status));
const signature=b=>[b.active,b.prefs,...b.files.map(f=>[f.kind,f.id,f.sha256].join("/")).sort()];
try {
  if(process.env.UNMOUNTED_089) {
    await assert.rejects(checkRefresh(link));
    const b=planUpgrade(await parseBackup(new Blob([await readFile("build/host/089.compute-backup")])));
    const {mounted}=await prepareRestore(link,b,status);
    assert.equal(mounted,false);
    await restore(link,b,status);
    await verifyRestore(link,b,status);
    console.log("PASS first boot with incompatible 0.8.9 directory, USB initialization and full recovery");
    model.stdin.end();
    process.exit(0);
  }
  if (six) {
    await checkRefresh(link);
    assert.deepEqual(operations,[43]);
    await assert.rejects(checkRefresh({send(){throw Error("Read failed");}}));
  }
  const nam=packNamBank(await bytes("modules/pedal-effects-v1/NAM-DUAL.llfx"),
    Array.from({length:7},(_,i)=>({name:"Test "+i,weights:new Array(1871).fill(0)})));
  assert(nam.length>16*3840);
  const ir=await bytes("modules/pedal-effects-v1/ir/Atlanta.llir");
  await upload(link,nam,1,false,true);
  const newer=nam.slice(), namHeader=new DataView(newer.buffer);
  namHeader.setUint32(16,namHeader.getUint32(16,true)+1,true);
  namHeader.setUint32(newer.length-4,crc32(newer.subarray(0,-4)),true);
  await upload(link,newer,1,false,true);
  await uploadImpulse(link,ir,{destinationSlot:7});
  const packFx=kit.find(m=>m.name==="ORANGE SQUEEZER");
  await upload(link,packFx.bytes,1,false,true);
  const original=await snapshot();
  assert.equal(original.format,six ? 3 : 2);
  assert.equal(original.layout,six ? "LIB6" : "LIB5");
  if(!six && process.argv.includes("--capture-lib5"))
    await writeFile("build/host/lib5.compute-backup",new Uint8Array(await (await makeBackup(link,status)).arrayBuffer()));
  if(six) {
    const rows=await readBanks(link);
    const saved=await exportPositions(link,rows[0]);
    const positions=Array(40).fill(null);
    positions[6]=saved[39];positions[31]=saved[39];
    const doc=await makeLLB("LIVE",positions);
    assert.deepEqual((await parseLLB(doc)).positions,positions);
    await assert.rejects(parseLLB({...doc,sha256:"bad"}));
    await importPositions(link,rows[2],"LIVE",positions);
    await assert.rejects(importPositions(link,rows[3],"Old",positions));
    const active=(await readBanks(link))[2];
    assert.deepEqual(await exportPositions(link,active),positions);
    await selectBank(link,active);
    const backup=await snapshot();
    assert.equal(backup.activeBank,2);
    assert.equal(backup.banks.length,2);
    const old="build/host/089.compute-backup";
    if(process.env.CAPTURE_089) {
      await writeFile(old,new Uint8Array(await (await makeBackup(link,status)).arrayBuffer()));
      model.stdin.end();
      process.exit(0);
    }
    if(process.argv.includes("--upgrade")) {
      const source=await parseBackup(new Blob([await readFile(old)]));
      const partial={...source,dirtyWithoutWork:true};
      assert.throws(()=>planUpgrade(partial,true),/Save your edited preset/);
      const converted=planUpgrade(source,true);
      assert.deepEqual(planUpgrade(partial).banks,converted.banks);
      await prepareRestore(link,converted,status);
      await assert.rejects(restore(link,converted,t=>{if(t.includes("Restoring ir")) throw Error("unplugged");}),/unplugged/);
      await restore(link,converted,status);
      await verifyRestore(link,converted,status);
      console.log("PASS migration from 0.8.9, interrupted restore, verified retry");
    }
    if(process.argv.includes("--import-lib5")) {
      const legacy=await parseBackup(new Blob([await readFile("build/host/lib5.compute-backup")]));
      assert.equal(legacy.format,2);
      assert.throws(()=>planUpgrade(legacy,true),/complete LIB6/);
      for(const src of [legacy,{...legacy,format:1,layout:undefined}]) {
        await prepareRestore(link,src,status);
        await restore(link,src,status);
        await verifyRestore(link,planUpgrade(src),status);
        const b=await snapshot();
        assert.equal(b.banks[0].name,"DEFAULT");
        assert.deepEqual(b.banks[0].positions.map(Boolean),Array.from({length:40},(_,i)=>i===39));
      }
      console.log("PASS pre-bank Backup formats, sparse DEFAULT, resource and preset readback");
    }
    await prepareRestore(link,backup,status);
    await restore(link,backup,status);
    await verifyRestore(link,planUpgrade(backup),status);
    const after=await readBanks(link);
    assert.equal(after[0].active,2);
    assert.deepEqual(await exportPositions(link,after[0]),saved);
    assert.deepEqual(await exportPositions(link,after[2]),positions);
    await prepareRestore(link,original,status);
    await restore(link,original,status);
    console.log("PASS LIB6 full logical backup, stale import, active secondary, DEFAULT, NAM and IR");
  }
  operations.length=0;
  await assert.rejects(prepareRestore(link,{...original,format:1,layout:undefined},status),/same LIB/);
  await assert.rejects(restore(link,{...original,format:1,layout:undefined},status),/same LIB/);
  assert(!operations.includes(47));
  assert.equal(original.active,40);
  assert.equal(original.files.length,4);
  const movedIr=original.files.find(f=>f.kind==="ir");
  assert.equal(movedIr.id,7);
  assert.equal(new DataView(movedIr.bytes.buffer).getUint16(6,true),7);
  assert.deepEqual(movedIr.bytes.subarray(8,-4),ir.subarray(8,-4));
  const envelope=JSON.parse(await (await makeBackup(link,status)).text());
  envelope.content.files[0].data="";
  await assert.rejects(parseBackup(new Blob([JSON.stringify(envelope)])),/damaged/);
  const broken=kit.map(e=>({...e}));
  broken.at(-1).bytes=broken.at(-1).bytes.slice();
  broken.at(-1).bytes[0]^=1;
  operations.length=0;
  await assert.rejects(replaceBasic(link,broken,status,"abcdef123456"));
  assert(!operations.includes(6));
  const oversized={...original,files:[...Array(145).fill(original.files.find(f=>f.kind==="fx")),...original.files.filter(f=>f.kind==="preset")]};
  await assert.rejects(prepareRestore(link,oversized,status),/storage|LIB5 transaction/);
  const invalid=original.files.find(f=>f.kind==="preset").bytes.slice();
  invalid[0]^=1;
  await assert.rejects(prepareRestore(link,{...original,files:[{kind:"preset",bytes:invalid}]},status));
  // Keep an unknown parameter layout in a structurally valid backup.
  const presetFile=original.files.find(f=>f.kind==="preset");
  const incompatible=presetFile.bytes.slice(), view=new DataView(incompatible.buffer);
  view.setUint32(40+3*24,packFx.id,true);
  function sealPreset(file) {
    let crc=0;
    for (const byte of file.subarray(4,-4)) {
      crc^=byte<<8;
      for (let i=0;i<8;i++) crc=((crc<<1)^((crc&0x8000)?0x1021:0))&65535;
    }
    new DataView(file.buffer,file.byteOffset).setUint32(file.length-4,crc,true);
  }
  sealPreset(incompatible);
  await prepareRestore(link,{...original,files:original.files.map(f=>
    f===presetFile ? {...f,bytes:incompatible} : f)},status);
  assert.deepEqual(signature(await snapshot()),signature(original));
  const kitEvents=[];
  globalThis.localStorage={getItem:()=>null};
  globalThis.fetch=async (url,options)=>{
    assert.match(url,/workers.dev\/event$/);
    kitEvents.push(JSON.parse(options.body));
    return new Response(null,{status:204});
  };
  await replaceBasic(link,kit,status,"abcdef123456");
  await new Promise(resolve=>setTimeout(resolve,10));
  const expected=kit.map(e=>["llfx_install",e.id,e.version]);
  const actual=kitEvents.map(e=>[e.type,Number(e.module),Number(e.version)]);
  assert.deepEqual(six ? actual.sort() : actual,six ? expected.sort() : expected);
  assert.equal(new Set(kitEvents.map(e=>e.id)).size,kit.length);
  delete globalThis.localStorage;
  const afterKit=await snapshot();
  assert.equal(afterKit.files.length,kit.length+3);
  for (const f of original.files) assert(afterKit.files.some(e=>e.sha256===f.sha256));
  await clear(link,status);
  const empty=await snapshot();
  assert.equal(empty.prefs,0xffffffff);
  assert.equal(empty.active,null);
  if (six) assert.deepEqual(empty.files.map(f=>[f.kind,f.origin,f.dirty]),[["working",40,0]]);
  else assert.deepEqual(empty.files,[]);
  globalThis.fetch=()=>{throw Error("Offline restore performed network I/O");};
  await prepareRestore(link,original,status);
  // Disconnect after data was removed and one resource was written. Reuse
  // the same local archive after reconnect, independently of the release CDN.
  let writes=0;
  const interrupted={read:link.read,send(frame) {
    if (unpack7(frame.slice(1,-1))[6]===1 && ++writes===2) throw Error("Disconnected");
    return link.send(frame);
  }};
  await assert.rejects(restore(interrupted,original,status),/Disconnected/);
  await prepareRestore(link,original,status);
  await restore(link,original,status);
  assert.deepEqual(signature(await snapshot()),signature(original));
  const kentaur={bytes:await bytes("modules/pedal-effects-v1/KENTAUR.llfx")};
  // Legacy module without a factory bank: use the public editor protocol,
  // then remove every user record and restore the packed bank offline.
  await upload(link,kentaur.bytes,1,false);
  const revision=async()=>(await editorState(link)).rev;
  const action=async(op,id,data=[])=>microRequest(link,0,await revision(),op,id,data);
  const name=new Uint8Array(16);name.set(new TextEncoder().encode("Solo"));
  await action(3,0,name);
  assert.deepEqual(await microList(link,0,await revision()),[["Solo",128]]);
  await action(4,128);
  name[0]=77; await action(5,128,name);
  await action(2,128);
  const row=await action(1,128);
  await action(7,0,row);
  const withMicro=await snapshot();
  assert.equal(withMicro.files.filter(f=>f.kind==="micro").length,1);
  await action(6,129); await action(6,128);
  assert.deepEqual(await microList(link,0,await revision()),[]);
  await prepareRestore(link,withMicro,status);
  await restore(link,withMicro,status);
  assert.deepEqual(signature(await snapshot()),signature(withMicro));
  const probe=new Uint8Array(await readFile("build/host/fixtures/snapshot32.llfx"));
  const probeId=checkModule(probe).id;
  assert((await effectCapabilities(link)).snapshot32);
  assert.throws(()=>checkModule(probe,...Array(15).fill(true),false),/32-byte/);
  await upload(link,probe,1,false,true);
  await upload(link,kentaur.bytes,1,false);
  const replacement=(await installedEffects(link)).find(entry=>entry.id===probeId);
  const beforeReplace=await revision();
  const replaceData=[...le32(probeId),...le32(replacement.generation),0];
  await editorEdit(link,beforeReplace,edit.replace,replaceData);
  assert.equal((await editorState(link)).ids[0],probeId);
  await assert.rejects(editorEdit(link,beforeReplace,edit.replace,replaceData),e=>e.pedalStatus===5);
  const apply=(op,data)=>revision().then(rev=>editorEdit(link,rev,op,data));
  const controls=async()=> (await editorSlot(link,0,await revision(),false,true)).params;
  const values=async()=> (await controls()).map(p=>p.value);
  const describe=await controls();
  assert.equal(describe.length,226);
  assert.equal(describe[225].order,0);
  assert.deepEqual(describe.map(p=>p.value),Array(226).fill(0));
  const factory=await action(1,0);
  assert.equal(factory.length,64);
  await action(2,0);
  assert.deepEqual(await values(),describe.map(p=>p.max));
  const edited=describe.map(({max},i)=>(i*13+1)%(max+1));
  for (const [i,v] of edited.entries()) await apply(edit.param,[0,i,v,0]);
  assert.deepEqual(await values(),edited);
  await action(3,0,name);
  const userIndex=(await microList(link,0,await revision())).find(([,id])=>id>=128)[1];
  const user=await action(1,userIndex);
  assert.equal(user[15],1);
  assert.equal(user.length,64);
  await action(7,0,user);
  await action(2,0);
  await action(2,userIndex+1);
  assert.deepEqual(await values(),edited);
  // Slot 40 already has a legacy W snapshot with a missing module.
  await apply(edit.save,[39]);
  const wide=await readPreset(link,40,(await presetBank(link)).generation);
  assert.equal(wide.length,six?1260:712);
  assert.equal(wide[40+22],89); // Y
  assert.equal(wide[40+24*3+22],87); // W
  assert.equal(wide[8+444+(six?48:16)*3],17);
  await action(2,0);
  await writePreset(link,40,(await presetBank(link)).generation,wide);
  await apply(edit.load,[39]);
  assert.deepEqual(await values(),edited);
  const extended=await snapshot();
  assert.equal(extended.files.find(f=>f.kind==="micro").version,2);
  assert.equal(extended.files.find(f=>f.kind==="preset").version,six?6:4);
  assert(extended.files.some(f=>f.kind==="fx" && f.id===probeId));
  await prepareRestore(link,extended,status);
  await restore(link,extended,status);
  assert.deepEqual(signature(await snapshot()),signature(extended));
  assert.deepEqual(await values(),edited);
  // The working state is backed up even before the next deferred Flash write.
  await storageRequest(link,49,0,le32(0x43540000 | (2<<14) | (25<<2) | 0x501));
  await apply(edit.bpm,[149]);
  await apply(edit.scene,[2]);
  const dirtyBank=await snapshot(), dirty=dirtyBank.files.find(f=>f.kind==="working");
  assert(dirty && dirty.origin===39 && dirty.dirty===1);
  await prepareRestore(link,dirtyBank,status);
  await restore(link,dirtyBank,status);
  let live=await editorState(link);
  assert(live.active===39 && live.scene===2 && live.bpm===149);
  assert.deepEqual(signature(await snapshot()),signature(dirtyBank));

  await apply(edit.temp,[]);
  live=await editorState(link);
  assert(live.active===254 && live.ids.every(id=>!id));
  await apply(edit.bpm,[133]);
  await apply(edit.scene,[3]);
  const scratch=await snapshot(), work=scratch.files.find(f=>f.kind==="working");
  assert(work && work.origin===40 && work.dirty===1 && scratch.active===null);
  await prepareRestore(link,scratch,status);
  await restore(link,scratch,status);
  live=await editorState(link);
  assert(live.active===254 && live.scene===3 && live.bpm===133);
  assert.deepEqual(signature(await snapshot()),signature(scratch));
  await clear(link,status);
  const cleared=await snapshot();
  assert.equal(cleared.prefs,0xffffffff);
  assert.equal(cleared.active,null);
  if (six) assert.deepEqual(cleared.files.map(f=>[f.kind,f.origin,f.dirty]),[["working",40,0]]);
  else assert.deepEqual(cleared.files,[]);
  // The actual STRECKWERK package uses fields across both LLP4 pages.
  const streckwerk=await bytes("modules/pedal-effects-v1/STRECKWERK.llfx");
  const streckId=checkModule(streckwerk).id;
  await upload(link,streckwerk,1,false,true);
  const installed=(await installedEffects(link)).find(entry=>entry.id===streckId);
  await apply(edit.add,[...le32(streckId),...le32(installed.generation),0]);
  const slot=()=>revision().then(rev=>editorSlot(link,0,rev,false,true));
  let streck=await slot();
  assert.equal(streck.name,"STRECKWERK");
  assert.deepEqual(streck.layout.sections.map(group=>group.title),
    ["TEXTURE","ENVELOPE","TRIGGER"]);
  const field=name=>streck.params.findIndex(param=>param.name===name);
  assert.equal(streck.params[field("ENGINE")].value,0);
  assert(!streck.params[field("XFADE")].hidden && streck.params[field("STRETCH")].hidden);
  assert(streck.params[field("SYNC")].hidden && streck.params[field("SIZE RAND")].hidden);
  assert.equal(streck.params[field("SIZE RAND")].value,60);
  assert.equal(streck.params[field("STRCH RAND")].value,49);
  for (const [name,value] of [["WINDOW RAND",91],["CHANGE FADE",86],["ENGINE",1],["SIZE RAND",77],
                             ["STRCH RAND",88],["DETUNE",83],["INITIAL ATK",37],["AMP RELEASE",4320],
                             ["RETRIG RATE",1],["SYNC",14],["POLY",1]]) {
    assert(field(name)>=0,name);
    await apply(edit.param,[0,field(name),value&255,value>>8]);
  }
  streck=await slot();
  assert(streck.params[field("XFADE")].hidden && !streck.params[field("STRETCH")].hidden);
  assert(!streck.params[field("SYNC")].hidden && !streck.params[field("DETUNE")].hidden);
  assert(streck.params[field("CHANGE FADE")].hidden && !streck.params[field("SIZE RAND")].hidden);
  assert(!streck.params[field("STRCH RAND")].hidden && streck.params[field("WINDOW RAND")].hidden);
  assert.equal(streck.params[field("STRCH RAND")].value,88);
  const saved=streck.params.map(param=>param.value);
  await apply(edit.save,[0]);
  await apply(edit.param,[0,field("POLY"),0,0]);
  await apply(edit.load,[0]);
  assert.deepEqual((await slot()).params.map(param=>param.value),saved);
  // Schema 1 predates the new fields. Reserved bits can contain arbitrary values.
  const legacy=await readPreset(link,1,(await presetBank(link)).generation);
  assert.equal(legacy[40+20],6);
  const migrated=saved.slice();
  migrated[field("STRCH RAND")]=49;
  legacy[40+20]=4;
  sealPreset(legacy);
  await writePreset(link,1,(await presetBank(link)).generation,legacy);
  await apply(edit.load,[0]);
  assert.deepEqual((await slot()).params.map(param=>param.value),migrated);
  migrated[field("SIZE RAND")]=60;
  legacy[40+20]=3;
  sealPreset(legacy);
  await writePreset(link,1,(await presetBank(link)).generation,legacy);
  await apply(edit.load,[0]);
  assert.deepEqual((await slot()).params.map(param=>param.value),migrated);
  migrated[field("POLY")]=0;
  legacy[40+20]=2;
  sealPreset(legacy);
  await writePreset(link,1,(await presetBank(link)).generation,legacy);
  await apply(edit.load,[0]);
  assert.deepEqual((await slot()).params.map(param=>param.value),migrated);
  legacy[40+20]=1;
  sealPreset(legacy);
  await writePreset(link,1,(await presetBank(link)).generation,legacy);
  await apply(edit.load,[0]);
  migrated[field("DETUNE")]=0;
  migrated[field("WINDOW RAND")]=50;
  assert.deepEqual((await slot()).params.map(param=>param.value),migrated);
  console.log("PASS STRECKWERK install, visibility, snapshot round trip and schema 1/2/3/4 recall");
  const midi=async()=>midiState(link,await revision(),13);
  assert.equal((await midi()).liveFsw,0);
  assert.equal((await midi()).recallScene,0);
  await apply(edit.panel,[1,3]);
  await apply(edit.panel,[2,1]);
  assert.equal((await midiState(link,await revision(),10)).liveFsw,0);
  assert.equal((await midiState(link,await revision(),9)).liveFsw,undefined);
  await apply(edit.panel,[0,1]);
  await apply(edit.globalCc,[3,21]);
  await apply(edit.map,[0,0,field("SIZE RAND"),18,1,90,0,10,0]);
  await apply(edit.map,[1,0,255,18,1,0,0,0,0]);
  await apply(edit.param,[0,field("FOOT SOURCE"),2,0]);
  await apply(edit.param,[0,field("FOOT CC"),19,0]);
  await apply(edit.save,[0]);
  await apply(edit.globalCc,[8,40]);
  await apply(edit.globalCc,[9,41]);
  const expectedMidi=await midi();
  assert.equal(expectedMidi.defaultLive,1);
  assert.equal(expectedMidi.liveFsw,3);
  assert.equal(expectedMidi.global[3],21);
  assert.deepEqual(expectedMidi.maps[0],{slot:0,field:field("SIZE RAND"),cc:18,custom:1,lo:90,hi:10});
  assert.equal(expectedMidi.maps[1].custom,1);
  const mapped=await snapshot();
  assert.equal(mapped.liveFsw,3);
  assert.equal(mapped.recallScene,1);
  assert.deepEqual(mapped.midi,expectedMidi.global);
  await apply(edit.globalCc,[3,128]);
  assert.equal((await midi()).global[3],128);
  assert(mapped.files.some(f=>f.kind==="preset" && f.version===(six?6:5) && f.bytes.length===(six?1260:748)));
  await apply(edit.map,[0]);
  assert.equal((await midi()).maps[0],null);
  await prepareRestore(link,mapped,status);
  await restore(link,mapped,status);
  await apply(edit.load,[0]);
  assert.deepEqual(await midi(),expectedMidi);
  assert.equal((await slot()).params[field("FOOT CC")].value,19);
  assert.equal((await slot()).params[field("FOOT SOURCE")].value,2);
  await apply(edit.map,[0]);
  await apply(edit.map,[1]);
  console.log("PASS LLP5 inverse range, toggle and independent foot CC through backup and restore");
  // Clock-aware LLP4 (stable Y and positional X). NEBEL SIZE VAR crosses bit 127.
  // The archived positional POLY24 package precedes the stable Sync layout.
  for (const [file,version,fields] of [
    ["nebelmaschine",18, [["GRAIN SIZE",758],["DENSITY",46],["RHYTHM",17],["SIZE VAR",87]]],
    ["poly24",16, [["DRIFT WAVE",3],["CUTOFF",55],["ENV AMOUNT",188],["ENV MODE",0],["LFO SYNC",4]]]
  ]) {
    const image=await bytes("../archive/llfx/"+file+"/"+file+"-v"+version+".llfx");
    assert.equal(image[33],3);
    assert(image[4]&64);
    const {id}=checkModule(image);
    await upload(link,image,1,false,true);
    const entry=(await installedEffects(link)).find(e=>e.id===id);
    await apply(edit.replace,[...le32(id),...le32(entry.generation),0]);
    const original=await slot();
    const expected=original.params.map(p=>p.value);
    for (const [name,value] of fields) {
      const index=original.params.findIndex(p=>p.name===name);
      assert(index>=0,name);
      assert.notEqual(expected[index],value,`${file} ${name} fixture equals the module default`);
      expected[index]=value;
      await apply(edit.param,[0,index,value&255,value>>8]);
    }
    assert.deepEqual((await slot()).params.map(p=>p.value),expected);
    if (file==="nebelmaschine") await apply(edit.map,[0,0,1,55,0,0,0,0,0]);
    await apply(edit.save,[0]);
    const bytesOnDisk=await readPreset(link,1,(await presetBank(link)).generation);
    assert.equal(bytesOnDisk[40+22],(file==="nebelmaschine" ? "Y" : "X").charCodeAt(0));
    for (const [name] of fields) {
      const index=original.params.findIndex(p=>p.name===name);
      const old=original.params[index].value;
      await apply(edit.param,[0,index,old&255,old>>8]);
    }
    await apply(edit.load,[0]);
    assert.deepEqual((await slot()).params.map(p=>p.value),expected,file);
    console.log("PASS Clock LLP4 extension page",file);
    if (file==="nebelmaschine") {
      const assignment=(await midi()).maps[0];
      assert.equal(assignment.field,1);
      const next=await bytes("modules/pedal-effects-v1/nebelmaschine.llfx");
      assert.deepEqual(checkModule(next),{id,version:19});
      await upload(link,next,1,false,true);
      assert.deepEqual((await slot()).params.map(p=>p.value),expected);
      await apply(edit.load,[0]);
      assert.deepEqual((await slot()).params.map(p=>p.value),expected);
      assert.deepEqual((await midi()).maps[0],assignment);
      assert.deepEqual(await readPreset(link,1,(await presetBank(link)).generation),bytesOnDisk);
      console.log("PASS NEBELMASCHINE v18 to v19, DENSITY 46, MIDI and stable snapshot");
    }
    if(file==="poly24") {
      const newImage=await bytes("modules/pedal-effects-v1/poly24.llfx");
      assert.equal(newImage[33],2);
      const sync=original.params.findIndex(p=>p.name==="LFO SYNC");
      const rate=original.params.findIndex(p=>p.name==="LFO RATE");
      await apply(edit.map,[0,0,sync,18,0,0,0,0,0]);
      const microName=new Uint8Array(16);
      microName.set(new TextEncoder().encode("Old clock"));
      await action(3,0,microName);
      const [,microIndex]=(await microList(link,0,await revision())).find(([label])=>label==="Old clock");
      await upload(link,newImage,1,false,true);
      const migrated=expected.slice();
      migrated[sync]=1;
      migrated.push(4);
      assert.deepEqual((await slot()).params.map(p=>p.value),migrated);
      assert.equal((await midi()).maps[0].field,sync);
      await apply(edit.load,[0]);
      assert.deepEqual((await slot()).params.map(p=>p.value),migrated);
      await apply(edit.save,[0]);
      assert.equal((await readPreset(link,1,(await presetBank(link)).generation))[40+22],"Y".charCodeAt(0));
      await apply(edit.param,[0,sync,0,0]);
      assert.equal((await slot()).params[rate].value,expected[rate]);
      await action(2,microIndex);
      assert.deepEqual((await slot()).params.map(p=>p.value),migrated);
      await apply(edit.load,[0]);
      assert.deepEqual((await slot()).params.map(p=>p.value),migrated);
      console.log("PASS POLY24 live upgrade, positional X recall and stable Y save/reload");
    }
  }
  const stimm=await bytes("modules/pedal-effects-v1/sc-02maschine.llfx");
  const stimmId=checkModule(stimm).id;
  assert.equal(stimmId,0x53433032);
  await upload(link,stimm,1,false,true);
  const stimmEntry=(await installedEffects(link)).find(entry=>entry.id===stimmId);
  await apply(edit.replace,[...le32(stimmId),...le32(stimmEntry.generation),0]);
  let voice=await slot();
  assert.equal(voice.name,"STIMMASCHINE");
  const slew=voice.params.findIndex(param=>param.name==="SLEW");
  const talk=voice.params.findIndex(param=>param.name==="TALK");
  assert(voice.params[slew].hidden && voice.params[slew].value===0);
  assert.equal(voice.layout.fields[slew].widget,1);
  await apply(edit.param,[0,talk,201,0]);
  assert(!(await slot()).params[slew].hidden);
  await apply(edit.param,[0,slew,87,0]);
  await apply(edit.save,[0]);
  await apply(edit.param,[0,slew,50,0]);
  await apply(edit.load,[0]);
  assert.equal((await slot()).params[slew].value,87);
  // Older stable snapshots leave the new byte at offset 13 absent.
  const beforeSlew=await readPreset(link,1,(await presetBank(link)).generation);
  assert.equal(beforeSlew[40+22],"S".charCodeAt(0));
  assert.equal(beforeSlew[40+4+13],88);
  beforeSlew[40+4+13]=0;
  sealPreset(beforeSlew);
  await writePreset(link,1,(await presetBank(link)).generation,beforeSlew);
  await apply(edit.load,[0]);
  voice=await slot();
  assert.equal(voice.params[talk].value,201);
  assert.equal(voice.params[slew].value,0);
  console.log("PASS STIMMASCHINE SLEW slider, visibility, snapshot round trip and absent-field default");

  const strip=await bytes("modules/pedal-effects-v1/di-console.llfx");
  await upload(link,strip,1,false,true);
  const stripId=checkModule(strip).id;
  const channel=(await installedEffects(link)).find(entry=>entry.id===stripId);
  await apply(edit.replace,[...le32(channel.id),...le32(channel.generation),0]);
  const eq=await slot();
  assert.equal(eq.name,"DI CONSOLE");
  assert.deepEqual(eq.layout.fields.map(f=>f.widget),[5,5,4,5,7,4,4,4,4,4]);
  assert.deepEqual(eq.params.map(p=>p.name),["BASS","MIDDLE","MID FREQ","TREBLE","TREBLE MODE",
    "TREBLE FREQ","COMP","VOL","LOW CUT","HIGH CUT"]);
  assert.equal(eq.params.filter(p=>!p.hidden).length,9);
  assert(eq.params[5].hidden);
  assert.equal(eq.params[5].choices[eq.params[5].value],"5000 Hz");
  await apply(edit.param,[0,4,1,0]);
  assert.equal((await slot()).params.filter(p=>!p.hidden).length,10);
  await apply(edit.param,[0,5,32,0]);
  await apply(edit.learn,[1,0,5]);
  assert.equal((await midi()).field,5);
  await apply(edit.learn,[0,0,0]);
  await apply(edit.map,[0,0,5,27,0,0,0,0,0]);
  await apply(edit.param,[0,4,0,0]);
  await apply(edit.enable,[0,0]);
  await apply(edit.scene,[1]);
  await apply(edit.scene,[0]);
  await apply(edit.save,[0]);
  await apply(edit.param,[0,4,1,0]);
  await apply(edit.param,[0,5,0,0]);
  await apply(edit.load,[0]);
  assert((await slot()).params[5].hidden);
  assert.equal((await midi()).maps[0].field,5);
  await apply(edit.param,[0,4,1,0]);
  assert.equal((await slot()).params[5].value,32);
  if(six) for(const [fixture,count] of [["UI4",64],["MAX255",255]]) {
    await clear(link,status);
    const image=new Uint8Array(await readFile("build/host/fixtures/"+fixture+".llfx"));
    await upload(link,image,1,false,true);
    await upload(link,image,1,false);
    const rev=await revision();
    operations.length=traffic=0;
    const old=await editorSlot(link,0,rev,true,true,true);
    const before=[operations.length,traffic];
    operations.length=traffic=0;
    const def=await editorDefinition(link,0,rev);
    console.log(fixture,"definition requests / SysEx bytes",before,"=>",[operations.length,traffic]);
    assert.deepEqual(def.params.map(p=>p.choices),old.params.map(p=>p.choices));
    assert.equal(def.params.length,count);
    if(count===64) {
      assert.equal(def.layout.editor.blocks[1].table.length,4);
      assert(def.params[33].editorOnly && operations.length<before[0]);
    }
    await action(2,0);
    await apply(edit.map,[0,0,count-1,58,0,0,0,0,0]);
    await apply(edit.save,[0]);
    const maximum=def.params.map(p=>p.max);
    const live=async()=>await editorValues(link,0,await revision());
    assert.deepEqual((await live()).values.map(p=>p.value),maximum);
    assert(!(await live()).values.at(-1).hidden);
    await action(3,0,name);
    assert.equal((await action(1,128)).length,96);
    await apply(edit.param,[0,count-1,0,0]);
    await apply(edit.load,[0]);
    assert.deepEqual((await live()).values.map(p=>p.value),maximum);
    assert.equal((await midi()).maps[0].field,count-1);
    const saved=await snapshot();
    await prepareRestore(link,saved,status);
    await restore(link,saved,status);
    await verifyRestore(link,saved,status);
    assert.deepEqual((await live()).values.map(p=>p.value),maximum);
    assert.equal((await midi()).maps[0].field,count-1);
  }
  if(six) {
    await clear(link,status);
    const routes=()=>liveState(link,null,true,"0.9.7");
    await apply(edit.empty,[0]);
    await apply(edit.usbRoutes,[2,1]);
    await apply(edit.save,[0]);
    const oldPage=await liveState(link,null,true,"0.9.6");
    assert.equal(oldPage.usbSend,undefined);
    assert.equal(oldPage.scene,0);
    await apply(edit.empty,[1]);
    assert.equal((await routes()).usbReturn,0);
    await apply(edit.load,[0]);
    const restored=await routes();
    assert.deepEqual([restored.usbSend,restored.usbReturn,restored.scene],[2,1,0]);
    await clear(link,status);
    await (await import("./sound_pack.mjs")).interop(link);
  }
  console.log("PASS DI CONSOLE Sound Editor install, widget hints, hidden frequency, scene, mapping and recall");
  console.log("PASS dirty bank and preset 00 backup/restore, global settings and clearing working NOR");
  console.log("PASS 247-bit LLFX through Sound Editor, SysEx, LLP4, mixed micro presets and offline backup/restore");
  console.log(`PASS storage NOR round trip, ${kit.length}-module kit, IR/NAM, slot 40, missing LLFX, settings, offline restore and rejected preflights`);
} finally {
  model.stdin.end();
}
