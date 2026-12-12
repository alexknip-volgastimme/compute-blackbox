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
    page.add_init_script('Object.defineProperty(navigator,"requestMIDIAccess",{value:async()=>({})})')
    page.goto(ORIGIN + "/index.html")
    page.evaluate("""async () => {
      const {Updater,pack7,unpack7}=await import("./pxota.js?v=web-recovery-1");
      const raw=new Uint8Array(await (await fetch("./mock.bin")).arrayBuffer());
      const id={text:"BlackBox_972",model:"BlackBox",version:972};
      const pedal={inputId:"in",outputId:"out",name:"Model",id};
      let reply;
      window.pages=window.entered=0;
      Updater.prototype.identify=async()=>pedal;
      Updater.prototype.find=async()=>({id,link:{
        input:{id:"in"},output:{id:window.wrong?"other":"out"},close(){},
        send(frame) {
          if(frame.join()==="240,34,36,53,125,247"){window.entered++;return true;}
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
          reply=[240,...pack7([0,89,73,body.length,0,0,...body,~body.reduce((a,b)=>a+b,0)&255]),247];
          return true;
        }, async read(){return reply;}
      }});
    }""")
    page.locator("#connect").click()
    page.get_by_text("Recovery",exact=True).click()
    result = page.locator("#device-result")
    page.locator("#device-backup").click()
    expect(result).to_contain_text("Cannot confirm M12")
    page.evaluate("window.supported=true")
    with page.expect_download() as event:
        page.locator("#device-backup").click()
    saved = event.value.path().read_bytes()
    assert page.evaluate("pages") == 16384
    assert r.unpack(saved) == (nor, CHIP.flash_id)
    expect(result).to_contain_text("m12-test-01")
    page.on("dialog", lambda dialog: dialog.accept())
    changed = bytearray(nor)
    changed[0x90001] ^= 1
    for action in ("restore", "legacy", "factory"):
        page.evaluate("window.pages=0")
        page.locator("#device-"+action).click()
        upload = page.locator("#device-file")
        upload.set_input_files(dict(name="test.bin",mimeType="application/octet-stream",buffer=r.archive(changed,CHIP.flash_id)))
        if action == "factory":
            expect(result).to_contain_text("Select the V21")
            continue
        expect(result).to_contain_text("Save the safety copy")
        page.locator("#device-verify").click()
        upload.set_input_files(dict(name="wrong.compute-device",mimeType="application/octet-stream",buffer=r.archive(changed,CHIP.flash_id)))
        expect(result).to_contain_text("just downloaded")
        page.locator("#device-"+action).click()
        upload.set_input_files(dict(name="bad.bin",mimeType="application/octet-stream",buffer=saved[:-1]+bytes([saved[-1]^1])))
        expect(result).to_contain_text("Damaged device backup")
    page.get_by_text("Emergency USB ROM only").click()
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
