"""Chromium + synthetic Chocolate and Chocolate Plus USB pairs. No physical MIDI or pedal."""
import json
import os
import shutil
from playwright.sync_api import expect, sync_playwright
from copilot_browser import ORIGIN, serve


def run():
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        page = browser.new_page()
        page.route(ORIGIN+"/**", serve)
        errors = []
        page.on("pageerror", lambda e: errors.append(str(e)))
        page.on("dialog", lambda dialog: dialog.accept())
        page.add_init_script("""window.opens=window.writes=0;
        window.device = new Uint8Array(23646);
        device[11]=170;device[0x347d]=66;device[0x5c57]=7;device[0x5c58]=6;
        window.identity="FootCtrlPlus_016";
        const input={state:"connected",name:"SINCO",open(){},close(){}};
        window.unplug=()=>{input.state="disconnected";input.onstatechange()};
        const output={...input,async send(frame){
          const {decode,encode}=await import("/chocolate/protocol.js");
          const {cmd,body}=decode(frame);
          const p=body[1]+256*body[2], n=body[5]+256*body[6];
          if (cmd===34) {
            if (!localStorage.getItem("compute.chocolate.original."+identity)) throw Error("missing backup");
            window.writes++;device.set(body.slice(8),p);
          }
          const data=cmd===17 ? encode(17,new TextEncoder().encode(identity)) :
            cmd===35 ? encode(35,[...body,...device.slice(p,p+n)]) : encode(0,[0]);
          input.onmidimessage({data});
        }};
        Object.defineProperty(navigator,"requestMIDIAccess",{value:async ({sysex})=>{
          if (!sysex) throw Error("SysEx required");
          window.opens++;return {inputs:new Map([[1,input]]),outputs:new Map([[2,output]])};
        }});""")
        page.goto(ORIGIN+"/chocolate.html")
        label = lambda name: page.get_by_label(name, exact=True)
        click = lambda name: page.get_by_role("button", name=name, exact=True).click()
        switches = page.locator("#switches button")
        click("All")
        label("Group").select_option(label="2")
        expect(switches.nth(2)).to_contain_text("FX Foot 1")
        switches.nth(2).click()
        click("Copy switch")
        switches.nth(3).click()
        click("Paste switch")
        expect(switches.nth(3)).to_contain_text("FX Foot 1")
        click("Copy group")
        label("Group").select_option(label="3")
        click("Paste group")
        expect(switches.nth(0)).to_contain_text("Scene Previous")
        click("Presets")
        expect(switches.nth(3)).to_contain_text("Tuner")
        label("Behavior").select_option(label="Short/Long Press")
        page.locator(".bank").first.get_by_text("+ Message").click()
        label("Message").nth(1).select_option(label="Note On")
        label("Note").select_option("67")
        for width in (320,390,830,1280):
            page.set_viewport_size({"width":width,"height":800})
            assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
            positions = switches.evaluate_all("items=>items.map(x=>x.offsetTop)")
            assert len(set(positions)) == (2 if width<640 else 1)
        with page.expect_download() as save:
            click("Save Settings")
        settings = save.value.path().read_bytes()
        assert json.loads(settings)["version"] == 1
        click("All")
        page.locator("#file").set_input_files({"name":"offline.json","mimeType":"application/json","buffer":settings})
        expect(page.locator("#status")).to_contain_text("Loaded offline.json")
        label("Group").select_option(label="3")
        switches.nth(3).click()
        expect(label("Note")).to_have_value("67")
        assert page.evaluate("opens===0 && writes===0")
        for wrong in ("FootCtrl_029","BlackBox_972","FootCtrlPlus_012"):
            page.evaluate("id=>identity=id",wrong)
            click("Connect")
            expect(page.locator("#status")).to_contain_text("Unverified" if wrong.startswith("FootCtrl") else "not a Chocolate controller")
            expect(page.locator("#write")).to_be_disabled()
            expect(page.locator("#model")).to_be_visible()
        page.evaluate("identity='FootCtrlPlus_016'")
        click("Connect")
        expect(page.locator("#write")).to_be_enabled()
        click("All")
        assert page.evaluate("writes===0")
        with page.expect_download() as backup:
            click("Write to Device")
        expect(page.locator("#status")).to_contain_text("Write verified")
        assert json.loads(backup.value.path().read_bytes())["edits"] is None
        assert page.evaluate("writes>0 && device[11]===170 && device[0x347d]===66 && device[0]===3")
        click("Read from Device")
        expect(page.locator("#status")).to_contain_text("Complete")
        with page.expect_download() as save:
            click("Export .fcp")
        assert save.value.path().read_bytes() == bytes(page.evaluate("Array.from(device)"))
        click("Disconnect")
        click("Presets")
        page.evaluate("device[2]=2")
        click("Connect")
        expect(page.locator("#status")).to_contain_text("Device changed")
        expect(page.locator("#write")).to_be_disabled()
        click("Read from Device")
        expect(label("MIDI Channel")).to_have_value("2")
        label("MIDI Channel").select_option("0")
        click("Write to Device")
        expect(page.locator("#status")).to_contain_text("Write verified")
        assert page.evaluate('localStorage.getItem("compute.chocolate.original.FootCtrlPlus_016")') == backup.value.path().read_text()
        expect(page.locator("#latest")).to_be_visible()
        def capture(name):
            for width in (320,390,830,1280):
                page.set_viewport_size({"width":width,"height":920})
                assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
                if width in (390,1280) and os.getenv("CAPTURE"):
                    page.evaluate("document.activeElement.blur()")
                    page.mouse.move(1,1)
                    page.screenshot(path=f"{os.environ['CAPTURE']}/{name}-{width}.png",full_page=True)

        click("Disconnect")
        click("Scenes")
        capture("plus")
        label("Offline model").select_option("FootCtrl_030")
        expect(page.locator("#all-template")).to_be_hidden()
        expect(page.locator("#fcp")).to_be_hidden()
        expect(label("Groups")).to_have_count(0)
        expect(label("Polarity")).to_have_count(0)
        expect(label("COMPUTE action")).to_be_visible()
        click("Performance")
        expect(page.locator("#context")).to_contain_text("FOOT SOURCE")
        capture("chocolate")
        page.evaluate("""identity="FootCtrl_030";writes=0;device=new Uint8Array(1858);
            device.set([7,0,66,1,67,0,68,1,69,0,11,0,1]);device[1842]=17;""")
        click("Connect")
        expect(page.locator("#state")).to_have_text("FootCtrl_030")
        expect(switches.first).to_contain_text("Scene Previous")
        page.locator("#file").set_input_files({"name":"plus.json","mimeType":"application/json","buffer":settings})
        expect(page.locator("#status")).to_contain_text("different controller")
        assert page.evaluate("writes===0")
        with page.expect_download() as save:
            click("Write to Device")
        expect(page.locator("#status")).to_contain_text("1,858 bytes match")
        original=save.value.path().read_bytes()
        assert json.loads(original)["layout"]=="FootCtrl_030"
        assert page.evaluate("device[0]===9 && device[1842]===17 && device[17]===20 && device[98]===0")
        page.locator("#file").set_input_files({"name":"restore.json","mimeType":"application/json","buffer":original})
        expect(page.locator("#status")).to_contain_text("Loaded restore.json")
        click("Write to Device")
        expect(page.locator("#status")).to_contain_text("Write verified")
        assert page.evaluate("device[0]===7 && device[2]===66 && device[1842]===17")
        click("Copy switch")
        switches.nth(1).click()
        click("Paste switch")
        expect(label("Command")).to_have_value("66")
        page.evaluate("unplug()")
        expect(page.locator("#write")).to_be_disabled()
        assert not errors, errors
        print("PASS Chocolate Editor offline, mobile, files, identity, backup and simulated USB roundtrip")


if __name__ == "__main__":
    run()
