# SPDX-License-Identifier: GPL-3.0-only
"""Run the installer against mock USB MIDI and synthetic NOR only."""
import shutil
from playwright.sync_api import sync_playwright, expect
from copilot_browser import ORIGIN, serve
from rom_recovery import fixture, r, CHIP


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
      const raw=new Uint8Array(await (await fetch("./mock.bin")).arrayBuffer());
      const id={text:"BlackBox_972",model:"BlackBox",version:972};
      window.pages=window.entered=0;
      const input={id:"in",state:"connected",name:"BlackBox",connection:"open",open(){}};
      const output={id:"out",state:"connected",name:"BlackBox",connection:"open",open(){},
        send(frame) {
          if(frame.join()==="240,34,36,53,125,247"){window.entered++;return;}
          if(frame[7]===64 && frame.length===10) {
            const data=Array.from(new TextEncoder().encode(id.text.padEnd(27," ")),x=>x===32?0:x);
            const checksum=~data.reduce((a,b)=>a+b,0)&255;
            input.onmidimessage({data:[240,...pack7([0,89,17,27,0,0,...data,checksum]),247]});
            return;
          }
          const h=unpack7(frame.slice(1,-1)).slice(6,13), i=h[5]+256*h[6];
          let body=[...h,0];
          if(h[0]===9) body.push(16,0,0,0,0,0,window.supported?64:0);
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
    page.on("dialog", lambda dialog: dialog.accept())
    page.evaluate("window.wrong=true")
    page.locator("#device-rom").click()
    expect(result).to_contain_text("Reconnect the selected pedal")
    assert not page.evaluate("entered")
    page.evaluate("window.wrong=false")
    page.locator("#device-rom").click()
    expect(result).to_contain_text("Follow the local tool")
    assert page.evaluate("entered") == 1 and not unexpected
    page.close()


if __name__ == "__main__":
    with sync_playwright() as pw:
        run(pw.chromium.launch(executable_path=shutil.which("chromium")))
    print("PASS Chromium backup, Python interoperability, integrity, local previews and USB selection")
