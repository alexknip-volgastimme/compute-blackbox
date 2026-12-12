"""Smoke-test the self-contained pages on a simulated localhost origin with the USB MIDI model."""
from pathlib import Path
import shutil
from playwright.sync_api import sync_playwright, expect
from editor_events_browser import MemoryPedal, PORTS

kit=Path("build/web-recovery/kit").resolve()
with sync_playwright() as pw:
    browser=pw.chromium.launch(executable_path=shutil.which("chromium"))
    for name in ("Recovery","Editor"):
        pedal=MemoryPedal()
        pedal.product=b"BlackBox_973"
        pedal.capacity=114
        errors=[]
        page=browser.new_page()
        page.on("pageerror", lambda e: errors.append(str(e)))
        page.on("request", lambda r: errors.append(r.url) if r.url.startswith("http") else None)
        page.expose_function("modelWire",pedal.usb)
        page.add_init_script("("+PORTS+")()")
        url="http://localhost/"+name+".html"
        page.route(url,lambda r:r.fulfill(path=kit/(name+".html"),content_type="text/html"))
        page.goto(url)
        errors.remove(url)
        assert not errors,errors
        page.locator("#connect").click()
        if name=="Recovery":
            expect(page.locator("#d-fw")).to_have_text("BlackBox_973")
            expect(page.locator("#device-migrate")).to_be_visible()
            expect(page.locator("#device-migrate")).to_be_enabled()
            expect(page.locator("#device-legacy")).to_be_visible()
            page.on("dialog",lambda d:d.dismiss())
            page.locator("#device-migrate").click()
            expect(page.locator("#device-verify")).to_be_hidden()
        else:
            expect(page.locator('[data-slot="0"] .tsel')).to_be_visible()
            page.locator("#tab-memory").click()
            expect(page.locator("#memory-total")).to_have_text("427.5 KiB")
            expect(page.locator("#memory-overhead")).to_contain_text("464 KiB")
        assert not errors,errors
        print("PASS offline", name)
        page.close()
    browser.close()
