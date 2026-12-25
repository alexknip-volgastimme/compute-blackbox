# SPDX-License-Identifier: GPL-3.0-only
"""Chromium, intercepted static assets and synthetic USB. No real MIDI."""
import shutil
import sys
from pathlib import Path
from urllib.parse import urlparse
from playwright.sync_api import sync_playwright, expect
from build import OUT, build


def main():
    build()
    errors = []

    def serve(route):
        url = urlparse(route.request.url)
        path = OUT / url.path.lstrip("/")
        if url.netloc != "diagnostic.invalid" or not path.is_file() or route.request.method != "GET":
            errors.append(route.request.url)
            route.abort()
        else:
            route.fulfill(path=path)

    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        page = browser.new_page(viewport={"width": 375, "height": 780})
        page.route("**/*", serve)
        page.on("pageerror", lambda e: errors.append(str(e)))
        page.goto("https://diagnostic.invalid/index.html")
        page.evaluate("""async () => {
          const {pack7,HS_QUERY}=await import("./pxota.js");
          window.framesSent=[];
          const input={id:"in",state:"connected",name:"BB",connection:"open",open(){}};
          const output={...input,id:"out",send(frame) {
            framesSent.push(frame.join());
            if(frame.join()!==HS_QUERY.join()) throw Error("Unexpected MIDI command");
            const data=Array.from(new TextEncoder().encode("BlackBox_020".padEnd(27,"\\0")));
            const checksum=~data.reduce((a,b)=>a+b,0)&255;
            input.onmidimessage({data:[240,...pack7([0,89,17,27,0,0,...data,checksum]),247]});
          }};
          Object.defineProperty(navigator,"requestMIDIAccess",{value:async()=>({
            inputs:new Map([["in",input]]),outputs:new Map([["out",output]])})});
        }""")
        page.click("#detect")
        expect(page.locator("#device")).to_contain_text("Stock V20")
        expect(page.locator("#backup")).to_be_disabled()
        assert page.evaluate("framesSent.length") == 1
        page.locator("summary").last.click()
        page.set_input_files("#firmware", sys.argv[1])
        page.set_input_files("#assets", sys.argv[2])
        page.click("#resources")
        log = page.locator("#log")
        expect(log).to_contain_text("EB6014 writes blocked", timeout=30000)
        page.context.set_offline(True)
        copy = Path("build/eb-model/safety.compute-device")
        page.set_input_files("#archive", copy)
        page.click("#check")
        expect(log).to_contain_text("match modeled vendor pattern")
        bad = bytearray(copy.read_bytes())
        bad[0xb7000] ^= 1
        page.set_input_files("#archive", {"name": copy.name, "mimeType": "application/octet-stream", "buffer": bytes(bad)})
        page.click("#check")
        expect(log).to_contain_text("Damaged device backup")
        assert page.evaluate("framesSent.length") == 1
        for w in (375, 1280):
            page.set_viewport_size({"width": w, "height": 850})
            assert page.evaluate("document.documentElement.scrollWidth <= innerWidth"), page.evaluate(
                "Array.from(document.querySelectorAll('*')).filter(e=>e.getBoundingClientRect().right>innerWidth).map(e=>e.tagName+e.id)")
        assert not errors, errors
        browser.close()
        print("PASS Chromium · identity only, offline CNOR check, damaged backup, originals, narrow and desktop")


if __name__ == "__main__":
    main()
