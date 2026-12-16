"""Demo editor regression: genuine LLFX metadata, zero hardware access."""
from pathlib import Path
import shutil
from urllib.parse import urlparse
from playwright.sync_api import expect, sync_playwright
from copilot_browser import ORIGIN, WEB, serve

def run():
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        page = browser.new_page(viewport={"width": 1280, "height": 900})
        errors, external = [], []
        page.on("pageerror", lambda error: errors.append(str(error)))
        def route(request):
            url = urlparse(request.request.url)
            if request.request.url.startswith(ORIGIN+"/"):
                return serve(request)
            if url.hostname == "raw.githubusercontent.com" and "/web/modules/" in url.path and request.request.method == "GET":
                path = WEB / "modules" / url.path.split("/web/modules/", 1)[1]
                if path.is_file():
                    return request.fulfill(body=path.read_bytes(), headers={"Access-Control-Allow-Origin": "*"}, content_type="application/json" if path.suffix==".json" else "application/octet-stream")
            external.append(request.request.url)
            request.abort()
        page.route("**/*",route)
        page.add_init_script("""window.hardwareCalls=0;
            Object.defineProperty(navigator,'requestMIDIAccess',{value:()=>{hardwareCalls++;throw Error('MIDI forbidden')}});
            Object.defineProperty(navigator,'bluetooth',{value:{requestDevice(){hardwareCalls++;throw Error('BLE forbidden')}}});
        """)
        page.goto(ORIGIN+"/demo.html")
        expect(page.locator("#state")).to_have_text("DEMO · Virtual pedal connected")
        expect(page.locator(".tile.on")).to_have_count(3)
        expect(page.locator("#connect")).to_be_hidden()
        comp=page.get_by_role("slider",name="COMP",exact=True)
        expect(comp).to_be_visible()
        value=int(comp.input_value())+int(comp.get_attribute("step"))
        comp.press("ArrowRight")
        expect(comp).to_have_value(str(value))
        page.wait_for_function("!document.querySelector('#block [aria-busy]')")
        power=page.locator('[data-slot="0"] .pw')
        power.click()
        expect(power).to_have_text("BYPASS")
        page.locator("#live-scenes button").nth(1).click()
        expect(power).to_have_text("ON")
        page.locator('[data-slot="1"] .chain-remove').click()
        expect(page.locator(".tile.on")).to_have_count(2)
        page.get_by_text("+ ADD FX",exact=True).first.click()
        dialog=page.locator("#add-dialog")
        dialog.get_by_role("button",name="Available").click()
        dialog.locator(".add-result").filter(has_text="OPTO COMP").click()
        page.locator("#add-apply").click()
        expect(page.locator(".tile.on").filter(has_text="OPTO COMP")).to_have_count(1)
        page.locator('[data-slot="0"] .tsel').click()
        expect(comp).to_have_value(str(value))
        page.locator("#tab-memory").click()
        expect(page.locator("#memory-map > button").first).to_be_visible()
        page.locator("#tab-library").click()
        expect(page.locator("#library-online")).to_contain_text("SCHWARZLOCH")
        page.locator("#tab-sound").click()
        page.locator("#live-save").click()
        expect(page.locator("#live-status")).not_to_contain_text("*")
        assert page.evaluate("hardwareCalls")==0 and not errors and not external,(errors,external)
        page.reload()
        expect(page.locator("#state")).to_have_text("DEMO · Virtual pedal connected")
        expect(page.locator(".tile.on").filter(has_text="OPTO COMP")).to_have_count(0)
        expect(page.locator(".tile.on")).to_have_count(3)
        assert page.evaluate("hardwareCalls")==0
        browser.close()
        print("PASS demo page: genuine controls, scene/bypass, virtual install, removal, memory, save, reset, no USB/BLE/telemetry")

if __name__=="__main__":
    run()
