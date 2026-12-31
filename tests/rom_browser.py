# SPDX-License-Identifier: GPL-3.0-only
"""Run the installer against mock USB MIDI and synthetic NOR only."""
import json
import shutil
import sys
from pathlib import Path
from playwright.sync_api import sync_playwright, expect
from copilot_browser import ORIGIN, serve
from rom_recovery import fixture, r, CHIP

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/compumulator"))
from fixture import prepare, unified_fixture


def presets(page):
    # Independent host fixtures use the same physical groups as the firmware.
    base = prepare(["web/modules/pedal-effects-v1/KENTAUR.llfx"], 16, presets=[{"index": 37}])
    for generation in range(2, 6):
        raw = bytearray(b"\xff" * r.SIZE)
        offset = 0x40000 if generation == 2 else 0x48000
        store = base if generation == 2 else unified_fixture(base, generation >= 4, generation == 5)
        raw[offset:offset+len(store)] = store
        data = r.archive(raw, CHIP.flash_id)
        page.locator("#device-presets").click()
        page.locator("#device-file").set_input_files(dict(name="source.compute-device", mimeType="application/octet-stream", buffer=data))
        expect(page.locator("#device-result")).to_contain_text(f"LIB{generation}")
        with page.expect_download() as download:
            page.locator("#preset-downloads a", has_text="DEFAULT").click()
        document = json.loads(download.value.path().read_bytes())
        assert [i for i, row in enumerate(document["bank"]["positions"]) if row] == [0, 37]
        if generation == 2:
            original = document
        assert original == document

    # Place both catalog builds and hardware profiles over known user data.
    # This models a version label coexisting with an older physical directory.
    page.route(ORIGIN + "/lib5.bin", lambda route: route.fulfill(body=bytes(raw)))
    page.evaluate("""async () => {
      const {loadBuild}=await import("./catalog.js");
      const {extractPresets,inspectDevice,deviceArchive}=await import("./recovery.js?v=editor-081");
      const {ufwEntries,sha256hex}=await import("./pxpkg.js");
      const {readLibrary,encodeLibrary}=await import("./lib6.js");
      const {parseLLB}=await import("./preset-banks.js");
      const original=new Uint8Array(await (await fetch("./lib5.bin")).arrayBuffer());
      const logical=readLibrary(original,"LIB5");
      const bank=logical.banks[0];
      const wide=encodeLibrary(original,{...logical,banks:[bank,{...bank,name:"LIVE",index:3,uid:2}]},"LIB6",1,true).target;
      for(const revision of [0,1]) for(const modern of [false,true]) {
        const {image,layout}=await loadBuild("0.9.3",modern,revision);
        if(layout!=="LIB6") throw Error("Unexpected catalog fixture");
        const app=ufwEntries(image).find(e=>e.name==="flash.bin" && e.crcOk);
        for(const [generation,fixture] of [["LIB5",original],["LIB6",wide]]) {
          const raw=fixture.slice();
          raw.set(image.subarray(app.off,app.off+app.len));
          const hash=await sha256hex(raw);
          const info=await inspectDevice(raw,hash);
          if(info.layout!==generation) throw Error("Storage misidentified");
          const result=await extractPresets(raw,hash);
          const names=[];
          for(const file of result.files) {
            const {name,positions}=await parseLLB(JSON.parse(new TextDecoder().decode(file.bytes)));
            if(!positions[0] || !positions[37] || positions.filter(Boolean).length!==2) throw Error("Lost preset");
            names.push(name);
          }
          if(names.join()!==(generation==="LIB5"?"DEFAULT":"DEFAULT,LIVE") || await sha256hex(raw)!==hash)
            throw Error("Incorrect banks or modified source");
        }
      }
      const corrupt=original.slice();
      for(const addr of [0xbf000,0xc0000]) corrupt[addr+3040]^=1;
      const archive=await deviceArchive({bytes:corrupt,jedec:0x856014,sha256:await sha256hex(corrupt)});
      if((await inspectDevice(archive)).kind!=="unknown") throw Error("Bad directory accepted");
      try { await extractPresets(archive); } catch(error) {
        if(error.message.includes("CRC")) return;
        throw error;
      }
      throw Error("Damaged directories accepted");
    }""")



def run(browser):
    nor = fixture()
    page = browser.new_page()
    unexpected = []
    page.route("**/*", lambda route: (unexpected.append(route.request.url), route.abort()))
    page.route(ORIGIN + "/**", serve)
    page.route(ORIGIN + "/mock.bin", lambda route: route.fulfill(body=nor))
    page.add_init_script('Object.defineProperty(navigator,"requestMIDIAccess",{writable:true,value:async()=>({})})')
    page.goto(ORIGIN + "/index.html?recovery=advanced")
    page.evaluate("""async () => {
      const {Updater,pack7,unpack7}=await import("./pxota.js?v=identity-1");
      const {currentService,stock6}=await import("./stock-plan.js?v=backup-089-pono");
      const {crc16,ufwEntries}=await import("./pxpkg.js");
      const {TIMING}=await import("./pxota.js?v=identity-1");
      Object.assign(TIMING,{afterUpgrade:0,afterStep1:0});
      const serviceID=currentService(stock6[0]);
      const raw=new Uint8Array(await (await fetch("./mock.bin")).arrayBuffer());
      const id={text:"BlackBox_988",model:"BlackBox",version:988};
      window.pages=window.entered=window.stages=window.upgrades=0;
      window.startReaderTest=()=>{id.text="BlackBox_976";window.capacity=144;window.readerTest=true;};
      Updater.prototype.serve=async(_,bytes,finish)=>{
        if(finish!==0xe0000000 || ufwEntries(bytes).map(e=>e.name).join()!=="ota.bin")
          throw Error("Unexpected OTA transfer");
        window.stages++;
        const stage=raw.subarray(0xe0000,0xe5000), v=new DataView(stage.buffer,stage.byteOffset);
        stage.fill(255);stage.set(bytes.subarray(1024));stage.fill(0,0,32);
        v.setUint16(2,65535,true);v.setUint32(4,0xe0000,true);v.setUint32(8,bytes.length-1024,true);
        stage.set([65,255,255,255],12);stage.set(new TextEncoder().encode("LOADER.BIN"),16);
        v.setUint16(0,crc16(stage.subarray(2,32)),true);
        const rec=0x4f00;
        stage.fill(0,rec,rec+112);v.setUint16(rec+2,0x5a0d,true);v.setUint16(rec+4,0x5a01,true);
        v.setUint16(rec+6,0x5441,true);stage.set(new TextEncoder().encode("ota-FM-1_015"),rec+8);
        v.setUint32(rec+72,0xe0000,true);v.setUint16(rec,crc16(stage.subarray(rec+2,rec+80)),true);
        id.text=serviceID;window.pages=0;
        return {finished:true};
      };
      const input={id:"in",state:"connected",name:"BlackBox",connection:"open",open(){}};
      const output={id:"out",state:"connected",name:"BlackBox",connection:"open",open(){},
        send(frame) {
          if(frame.join()==="240,34,36,53,127,247"){window.upgrades++;return;}
          if(frame.join()==="240,34,36,53,125,247"){window.entered++;return;}
          if(frame[7]===64 && frame.length===10) {
            const data=Array.from(new TextEncoder().encode(id.text.padEnd(27," ")),x=>x===32?0:x);
            const checksum=~data.reduce((a,b)=>a+b,0)&255;
            input.onmidimessage({data:[240,...pack7([0,89,17,27,0,0,...data,checksum]),247]});
            return;
          }
          const h=unpack7(frame.slice(1,-1)).slice(6,13), i=h[5]+256*h[6];
          let body=[...h,0];
          if(h[0]===9 && id.text===serviceID) body.push(16,0,0,0,0,0,64);
          else if(h[0]===9 && window.readerTest && i===1)
            body.push(...new TextEncoder().encode("COMPUTE|0.9.3|Legacy|LIB6|1.6|d73a80a405f0"));
          else if(h[0]===9 && window.readerTest) body.push(16,0,1,0,0,0,128);
          else if(h[0]===5 && window.readerTest) body.push(1,0,0,0,window.capacity,120,0);
          else if(h[0]===32 && window.readerTest) body.push(1,0,0,0,40,0,0,0,0,0,255,0);
          else if(h[0]===62 && i===0x5354 && id.text===serviceID) id.text="BlackBox_976";
          else if(h[0]===9) body.push(24,0,0,0,0,0,window.supported?64:0,1);
          else if(h[0]!==61) throw Error("Unexpected USB operation");
          else if(i===65535) body.push(20,96,133,0,0,0,16,0);
          else if(i!==65534) {
            if(i!==window.pages++) throw Error("Incorrect order");
            const offset=(128*i)%raw.length;
            body.push(...raw.subarray(offset,offset+128));
          }
          input.onmidimessage({data:[240,...pack7([0,89,73,body.length,0,0,...body,~body.reduce((a,b)=>a+b,0)&255]),247]});
        }};
      navigator.requestMIDIAccess=async()=>({inputs:new Map([["in",input]]),outputs:new Map([["out",output]])});
      Updater.prototype.find=async()=>({id,link:{input,output:window.wrong?{id:"other"}:output,
        send(frame){output.send(frame);return true;},close(){}}});
    }""")
    page.locator("#connect").click()
    page.locator("summary", has_text="Recovery").click()
    result = page.locator("#device-result")
    page.locator("#device-backup").click()
    expect(result).to_contain_text("NOR read access unavailable")
    page.evaluate("window.supported=true")
    with page.expect_download() as event:
        page.locator("#device-backup").click()
    saved = event.value.path().read_bytes()
    assert page.evaluate("pages") == 16384
    assert r.unpack(saved) == (nor, CHIP.flash_id)
    expect(result).to_contain_text("m12-test-01")
    for action in ("restore", "legacy", "factory"):
        page.locator("#device-"+action).click()
        upload = page.locator("#device-file")
        upload.set_input_files(dict(name="test.bin",mimeType="application/octet-stream",buffer=saved))
        if action == "factory":
            expect(result).to_contain_text("Unqualified firmware")
            continue
        expect(result).to_contain_text("device_recovery.py "+action+" ./backup.compute-device")
        upload.set_input_files(dict(name="bad.bin",mimeType="application/octet-stream",buffer=saved[:-1]+bytes([saved[-1]^1])))
        expect(result).to_contain_text("Damaged device backup")
    presets(page)
    page.on("dialog", lambda dialog: dialog.accept())
    page.get_by_text("USB ROM backup", exact=True).click()
    page.route("https://raw.githubusercontent.com/**", lambda route: route.fulfill(body=b"wrong helper"))
    page.locator("#device-helper").click()
    expect(result).to_contain_text("checksum failed")
    expect(page.locator("#device-download")).to_be_hidden()
    page.evaluate("window.wrong=true")
    page.locator("#device-rom").click()
    expect(result).to_contain_text("Reconnect the selected pedal")
    assert not page.evaluate("entered")
    page.evaluate("window.wrong=false")
    page.locator("#device-rom").click()
    expect(result).to_contain_text("Follow the local tool")
    assert page.evaluate("entered") == 1
    page.evaluate("startReaderTest()")
    page.locator("#connect").click()
    page.locator("#device-reader").click()
    expect(result).to_contain_text("Unrecognized storage directory")
    assert page.evaluate("upgrades") == 0
    page.evaluate("window.capacity=148")
    with page.expect_download() as download:
        page.locator("#device-reader").click()
    assert download.value.suggested_filename.endswith(".staged.compute-device")
    staged, chip = r.unpack(download.value.path().read_bytes())
    assert chip == CHIP.flash_id and staged[:0xe0000] == nor[:0xe0000] and staged[0xe5000:] == nor[0xe5000:]
    assert staged[0xe0000:0xe5000] != nor[0xe0000:0xe5000]
    expect(result).to_contain_text("Verified staged backup")
    assert page.evaluate("[upgrades,stages]") == [1,1]
    assert not unexpected
    page.close()


if __name__ == "__main__":
    with sync_playwright() as pw:
        run(pw.chromium.launch(executable_path=shutil.which("chromium")))
    print("PASS Chromium backup, Python interoperability, integrity, local previews and USB selection")
