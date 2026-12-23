# SPDX-License-Identifier: GPL-3.0-only
"""Read the running firmware over fake USB and fragmented BLE in Chromium."""
import shutil
import subprocess
from playwright.sync_api import expect, sync_playwright
from copilot_browser import ORIGIN, PORTS, packed, serve
from wireless_editor_browser import GATT

# Deliberately different from any installer choice.
version = "0.4.0-rc.1"
identity = b"BlackBox_975"
info = f"COMPUTE|{version}|Modern|LIB4|1.4|feed1234beef".encode()
default_version = subprocess.check_output(
    ["node", "--input-type=module", "-e",
     'import {defaultVersion} from "./web/catalog.js"; console.log(defaultVersion)'],
    text=True,
).strip()


def request(body):
    if body == [0]:
        return [0, 20, *identity]
    if body == [1]:
        return [1]
    op, index = body[0], int.from_bytes(body[5:7], "little")
    assert op in (5, 9)
    payload = (info if index else bytes([16, 255, 0, 255, 255, 255, 255])) if op == 9 else b""
    return [*body[:7], 0, *payload]


def wire(frame):
    if frame[7] == 64 and len(frame) == 10:
        payload = identity.ljust(27, b"\0")
        cmd = 17
    else:
        bits = sum(v << (7*i) for i, v in enumerate(frame[1:-1]))
        data = bits.to_bytes((len(frame)-2)*7//8, "little")
        assert data[:3] == b"\0\x59\x48" and sum(data[6:]) % 256 == 255
        payload = bytes(request(list(data[6:-1])))
        cmd = 73
    return packed(bytes([0, 89, cmd, len(payload), 0, 0]) + payload + bytes([~sum(payload) & 255]))


def check(browser, editor, wireless=False):
    page = browser.new_page(viewport={"width": 390, "height": 850})
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.route("**/*", lambda route: route.abort())
    page.route(ORIGIN + "/**", serve)
    if wireless:
        page.expose_function("modelRequest", request)
        setup = GATT.replace("COMPUTE-0123", "COMPUTE").replace(
            'options.filters[0].namePrefix!=="COMPUTE-"', '!options.filters.some(f=>f.name==="COMPUTE")')
    else:
        page.expose_function("modelWire", wire)
        setup = PORTS.replace('name:"COMPUTE"', 'name:"Studio A"', 1).replace('name:"COMPUTE"', 'name:"Port B"')
        setup = setup.replace("window.unplug=", """
          access.inputs.set("controller",{...input,id:"controller",name:"Keys"});
          window.unplug=""")
    page.add_init_script("("+setup+")()")
    page.goto(ORIGIN + ("/editor.html" if editor else "/index.html"))
    page.locator("#connect").click()
    label = page.locator("#pedal-version" if editor else "#d-fw")
    expect(label).to_have_text("COMPUTE " + version)
    expect(label).to_be_visible()
    if editor:
        page.locator("#tab-settings").click()
        expect(page.locator("#firmware-details")).to_contain_text("Profile: Modern")
        expect(page.locator("#firmware-details")).to_contain_text("Protocol ID: BlackBox_975")
    else:
        expect(page.locator("#pkgver")).to_have_text("COMPUTE " + default_version)
        expect(page.locator("#firmware-details")).to_have_count(0)
        picker = page.locator("#firmware-version")
        expect(picker).to_have_value(default_version)
        expect(page.locator("#basic-modules")).to_be_checked()
        page.locator("#basic-modules").uncheck()
        targets = ("0.7.15-ble", "0.7.14-ble", "0.7.13-ble", "0.7.12-ble", "0.7.11-ble", "0.7.10-ble", "0.7.7-memory", "0.5.2-dma3", default_version)
        expect(picker.locator("option")).to_have_count(len(targets))
        for target in targets:
            picker.select_option(target)
            expect(page.locator("#pkgver")).to_have_text("COMPUTE " + target)
            expect(page.locator("#basic-modules")).not_to_be_checked()
            if b"|LIB5|" in info:
                expect(page.locator("#clean-install")).not_to_be_checked()
                expect(page.locator("#keep-data")).to_be_visible()
            else:
                expect(page.locator("#clean-install")).to_be_checked()
                expect(page.locator("#keep-data")).to_be_hidden()
    assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
    assert not errors, errors
    page.close()


if __name__ == "__main__":
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        check(browser, False)
        check(browser, True)
        check(browser, True, True)
        info = info.replace(b"|LIB4|", b"|LIB5|")
        check(browser, False)
        print("PASS Chromium installer, renamed MIDI ports, editor USB and BLE firmware identity")
