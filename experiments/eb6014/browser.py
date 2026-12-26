# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the built or live diagnostics in Chromium with synthetic USB."""
import argparse
import hashlib
import shutil
import struct
from pathlib import Path
from urllib.parse import urlparse
from playwright.sync_api import sync_playwright, expect
from build import OUT, build


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", nargs="?")
    parser.add_argument("assets", nargs="?")
    parser.add_argument("--archive", type=Path, default=Path("build/eb-model/safety.compute-device"))
    parser.add_argument("--url")
    args = parser.parse_args()
    if bool(args.firmware) != bool(args.assets):
        parser.error("Provide both original return files to check them.")
    if not args.url:
        build()
    url = args.url or "https://diagnostic.invalid/index.html"
    origin = urlparse(url)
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
        page.context.grant_permissions(["clipboard-read", "clipboard-write"],
                                       origin=f"{origin.scheme}://{origin.netloc}")
        if not args.url:
            page.route("**/*", serve)
        page.on("pageerror", lambda e: errors.append(str(e)))
        page.goto(url)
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
        log = page.locator("#log")
        expect(log).to_contain_text("EB6014 diagnostics · 27.2")
        if args.firmware:
            page.locator("summary").last.click()
            page.set_input_files("#firmware", args.firmware)
            page.set_input_files("#assets", args.assets)
            page.click("#resources")
            expect(log).to_contain_text("EB6014 writes blocked", timeout=30000)
        page.context.set_offline(True)
        original = args.archive.read_bytes()
        stored_length = struct.unpack_from("<I", original, 12 + 0xbcf2c)[0]
        page.set_input_files("#archive", args.archive)
        page.click("#check")
        expect(log).to_contain_text("Result · recognized backup (diagnostics only)")
        expect(log).to_contain_text("match the V20 vendor pattern")
        expect(log).to_contain_text(f"VM journal length (bytes) · {stored_length}")
        expect(log).to_contain_text(f"Restart VM length (bytes) · {stored_length}")
        expect(log).to_contain_text("Restart CRC16 · valid")
        page.click("#copy")
        expect(page.locator("#status")).to_have_text("Log copied")
        assert page.evaluate("navigator.clipboard.readText()") == log.text_content()
        assert args.archive.read_bytes() == original

        def check_bytes(data):
            page.set_input_files("#archive", {"name": args.archive.name, "mimeType": "application/octet-stream",
                                              "buffer": bytes(data)})
            page.click("#check")

        bad = bytearray(original)
        bad[12 + 0xbcf00] ^= 1
        bad[-32:] = hashlib.sha256(bad[:-32]).digest()
        check_bytes(bad)
        expect(log).to_contain_text("Result · refused · Invalid restart record CRC16")
        expect(log).to_contain_text("match the V20 vendor pattern")
        expect(log).not_to_contain_text("recognized backup")
        bad[12 + 0xb7000] ^= 1
        check_bytes(bad)
        expect(log).to_contain_text("Result · refused · Damaged device backup")
        assert page.evaluate("framesSent.length") == 1
        for w in (375, 1280):
            page.set_viewport_size({"width": w, "height": 850})
            assert page.evaluate("document.documentElement.scrollWidth <= innerWidth"), page.evaluate(
                "Array.from(document.querySelectorAll('*')).filter(e=>e.getBoundingClientRect().right>innerWidth).map(e=>e.tagName+e.id)")
        assert not errors, errors
        browser.close()
        print("PASS Chromium · identity only, offline Check Backup and clipboard, invalid CRC/archive, narrow and desktop")


if __name__ == "__main__":
    main()
