# SPDX-License-Identifier: GPL-3.0-only
"""Drive Install firmware with the staged V20 or V23 NOR from the PI32 guest."""
from pathlib import Path
import shutil
from playwright.sync_api import sync_playwright, expect
from copilot_browser import ORIGIN, serve


def run(browser,modern=False):
    page = browser.new_page()
    page.route("**/*", lambda route: route.abort())
    page.route(ORIGIN + "/**", serve)
    page.route(ORIGIN + "/from20", lambda route: route.fulfill(
        body=Path("build/modern-test/23-stage" if modern else "build/stock-test/from20").read_bytes()))
    page.add_init_script("""Object.defineProperty(navigator,'requestMIDIAccess',
        {value:async()=>window.midi}); window.questions=[]; window.confirm=msg=>{questions.push(msg); return true;}""")
    page.goto(ORIGIN + "/index.html?version=m12-unified-03")
    page.evaluate("""async modern => {
      const {Updater,pack7,unpack7,TIMING}=await import("./pxota.js?v=identity-1");
      TIMING.afterUpgrade=TIMING.afterStep1=TIMING.afterWrite=0;
      const raw=new Uint8Array(await (await fetch("./from20")).arrayBuffer());
      const {crc32}=await import("./stock-assets.js?v=native-5");
      const port=id=>({id,name:"Mystery instrument "+id,state:"connected",open:async()=>{}});
      const input=port("in"), output=port("out");
      window.midi={inputs:new Map([["in",input]]),outputs:new Map([["out",output]])};
      // A single pedal among more than two seconds of serial probe time.
      for(let n=0;n<8;n++) {
        const name="Virtual controller "+n;
        midi.inputs.set(name,{...port(name),name});
        midi.outputs.set(name,{...port(name),name,send(){}});
      }
      let id=modern?"BlackBox_023":"BlackBox_020", saved=false, pages=0, checks=0;
      window.upgrades=[];
      output.send=frame=>{
        const reply=(cmd,body)=>input.onmidimessage({data:[240,...pack7([0,89,cmd,body.length&255,body.length>>8,0,
          ...body,~body.reduce((a,b)=>a+b,0)&255]),247]});
        if(frame[1]===34) { upgrades.push(id); return; }
        if(frame[7]===64 && frame.length===10) {
          const b=new Uint8Array(27); b.set(new TextEncoder().encode(id)); reply(17,[...b]); return;
        }
        const h=unpack7(frame.slice(1,-1)).slice(6,13), n=h[5]+256*h[6];
        if(id==="BlackBox_020" || id==="BlackBox_023") return reply(73,[...h,1]);
        const body=[...h,0];
        if(h[0]===9) body.push(16,0,0,0,0,0,64);
        else if(h[0]===61) {
          if(n===65535) body.push(20,96,133,0,0,0,16,0,4);
          else if(n<2048) {
            body.push(...raw.subarray(n*512,n*512+512));
            pages++;
          } else if(n<2304) {
            const off=(n-2048)*4096;
            body.push(...new Uint8Array(new Uint32Array([crc32(raw.subarray(off,off+4096))]).buffer));
            checks++;
          }
        } else throw Error("Unexpected request");
        reply(73,body);
      };
      window.showDirectoryPicker=async()=>({getFileHandle:async name=>{
        let file;
        return {createWritable:async()=>({write:async data=>{file=new Blob([data]);},close:async()=>{}}),
          getFile:async()=>{saved=name.endsWith(".staged.compute-device") && file.size===0x10002c;return file;}};
      }});
      Updater.prototype.serve=async(_,bytes,finish)=>{
        if(finish===0xe0000000) {
          if(bytes.length>0x3100 || !bytes.subarray(1056).every((x,i)=>x===raw[0xba020+i]))
            throw Error("Wrong temporary loader");
          id="ota-COMPUTE-Factory_005";
        } else {
          if(!saved || pages!==2048 || checks!==256 || questions.length!==1 || bytes[0x100018]!==2) throw Error("Unsafe transfer");
          if(modern && (!bytes.subarray(0,0x6000).every(b=>b===0) || bytes[0x6000]===0)) throw Error("SPL overwrite");
          id=modern?"BlackBox_975":"BlackBox_974";
        }
        return {finished:true};
      };
    }""",modern)
    stock="BlackBox_023" if modern else "BlackBox_020"
    page.locator("#connect").click()
    expect(page.locator("#state")).to_have_text("Connected")
    expect(page.locator("#firmware-details")).to_contain_text("Protocol ID: "+stock)
    page.evaluate("""midi.outputs.set("other",{...midi.outputs.get("out"),id:"other"})
        && true""")
    page.locator("#install").click()
    expect(page.locator("#msg")).to_contain_text("Another MIDI route answered")
    assert page.evaluate("upgrades") == []
    expect(page.locator("#stock-pair")).to_be_visible()
    page.evaluate('midi.outputs.delete("other")')
    page.locator("#connect").click()
    page.locator("#install").click()
    expect(page.locator("#msg")).to_contain_text("Package sent", timeout=20000)
    assert page.evaluate("upgrades") == [stock, "ota-COMPUTE-Factory_005"]
    print("PASS Chromium",stock,"→ Unified in one Install, verified staged backup, no M5")


if __name__ == "__main__":
    import sys
    with sync_playwright() as pw:
        run(pw.chromium.launch(executable_path=shutil.which("chromium") or shutil.which("google-chrome")), "--modern" in sys.argv)
