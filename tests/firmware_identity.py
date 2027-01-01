# SPDX-License-Identifier: GPL-3.0-only
"""Read the running firmware over fake USB and fragmented BLE in Chromium."""
import sys
import shutil
from playwright.sync_api import expect, sync_playwright
from copilot_browser import EDITOR_CAPS, ORIGIN, PORTS, packed, serve
from editor_events_browser import EventPedal
from wireless_editor_browser import GATT
from lib6_connection import CURRENT as default_version, PREVIOUS as previous_version, DEV as dev_version, Pedal, same_lib6_update

identity = b"BlackBox_975"


class ModernPedal(EventPedal):
    def __init__(self, version, layout):
        super().__init__()
        self.info = f"COMPUTE|{version}|Modern|{layout}|1.4|feed1234beef".encode()
        self.requests = []

    def request(self, body):
        if body == [0]:
            return [0, 20, *identity]
        op, index = body[0], int.from_bytes(body[5:7], "little")
        self.requests.append((op, index))
        if op == 9:
            return [*body[:7], 0, *(self.info if index else EDITOR_CAPS)]
        return super().request(body)

    def wire(self, frame):
        if frame == [240, 0, 50, 69, 0, 0, 0, 64, 127, 247]:
            payload = identity.ljust(27, b"\0")
            return packed(bytes([0, 89, 17, len(payload), 0, 0]) + payload + bytes([~sum(payload) & 255]))
        return super().usb(frame)

def check(browser, editor, wireless=False, version=default_version, layout="LIB5", reject=False):
    model = Pedal(True, True, version) if layout == "LIB6" else ModernPedal(version, layout)
    page = browser.new_page(viewport={"width": 390, "height": 850})
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.route("**/*", lambda route: route.abort())
    page.route(ORIGIN + "/**", serve)
    if wireless:
        page.expose_function("modelRequest", model.request)
        setup = GATT.replace("COMPUTE-0123", "COMPUTE").replace(
            'options.filters[0].namePrefix!=="COMPUTE-"', '!options.filters.some(f=>f.name==="COMPUTE")')
    else:
        page.expose_function("modelWire", model.usb if layout == "LIB6" else model.wire)
        setup = PORTS.replace('name:"COMPUTE"', 'name:"Studio A"', 1).replace('name:"COMPUTE"', 'name:"Port B"')
        setup = setup.replace("window.unplug=", """
          access.inputs.set("controller",{...input,id:"controller",name:"Keys"});
          window.unplug=""")
    page.add_init_script("window.modern=true;("+setup+")()")
    page.goto(ORIGIN + ("/editor.html" if editor else "/index.html?version=" + default_version))
    page.locator("#connect").click()
    if wireless:
        expect(page.locator("#state")).to_contain_text("Confirm on pedal")
        page.evaluate("window.decide(1)")
    if reject:
        expect(page.locator("#state")).to_contain_text("Install COMPUTE 0.8.0-alpha")
        expect(page.locator("#live-new")).to_be_disabled()
        expect(page.locator("#connect")).to_have_text("Connect")
        assert model.requests == [(9, 0), (9, 1)], model.requests
        assert not errors, errors
        page.close()
        return
    label = page.locator("#pedal-version" if editor else "#d-fw")
    expect(label).to_have_text("COMPUTE " + version)
    expect(label).to_be_visible()
    if editor:
        expect(page.locator("#nam-backup")).to_have_count(0)
        expect(page.locator("#live-new")).to_be_enabled()
        page.locator("#tab-settings").click()
        assert page.locator("#diag-hwdsp").evaluate("option=>option.disabled && option.hidden")
        expect(page.locator("#firmware-details")).to_contain_text("Profile: Modern")
        expect(page.locator("#firmware-details")).to_contain_text(
            "Protocol ID: BlackBox_977" if layout == "LIB6" else "Protocol ID: BlackBox_975")
        if layout == "LIB6" and version != "0.9.6":
            expect(page.locator("#usb-send")).to_have_value("2")
            expect(page.locator("#usb-return")).to_have_value("1")
    else:
        expect(page.locator("#pkgver")).to_have_text("COMPUTE " + default_version)
        expect(page.locator("#firmware-details")).to_have_count(0)
        expect(page.locator("#version-previous")).to_be_checked()
        expect(page.locator("#advanced-options #nam-backup")).to_have_count(0)
        expect(page.locator("#basic-modules")).not_to_be_checked()
        expect(page.locator("#clean-install")).not_to_be_checked()
        expect(page.locator("#mode-label")).to_be_hidden()
        expect(page.locator("#install")).to_have_text("Install COMPUTE")
        if layout=="LIB5":
            expect(page.locator("#install")).to_be_enabled()
    scripts = page.evaluate("""() => performance.getEntriesByType('resource')
        .map(r=>new URL(r.name).pathname).filter(name=>name.endsWith('.js'))""")
    assert len(set(scripts)) == len(scripts), scripts
    assert "/nam-backup.js" not in scripts and "/foot-compat.js" not in scripts and "/firmware-archive.js" not in scripts
    assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
    assert not errors, errors
    page.close()


def installer_choices(browser, origin=ORIGIN, local=True):
    page_url = origin + ("/index.html" if local else "/")
    for previous in ("", "0.8.8", "0.8.6-lib6", default_version, "0.8.7-switching", "0.8.3-fix",
                     "0.8.4-dma", "0.8.5-lib6-proxy", "unknown", "0.9.4", "0.9.5", "0.9.6", previous_version, dev_version):
        query = "?version=" + previous if previous else ""
        page = browser.new_page(viewport={"width": 390 if previous else 1280, "height": 850})
        errors = []
        page.on("pageerror", lambda error: errors.append(str(error)))
        if local:
            page.route(ORIGIN + "/**", serve)
        page.goto(page_url + query)
        picker = page.locator("#version-control")
        basic = page.locator("#basic-modules")
        clean = page.locator("#clean-install")
        status = page.locator("#pkgver")
        labels = {"0.9.4": "Rollback", "0.9.6": "Earlier version", previous_version: "Earlier version",
                  default_version: "Previous Stable", dev_version: "Current Dev"}
        expected = previous if previous in labels else default_version
        expect(status).to_have_text("COMPUTE " + expected)
        expect(page.locator("#version-channel")).to_have_text(labels[expected])
        if expected not in (default_version, dev_version):
            expect(picker).to_be_hidden()
        else:
            expect(picker).to_be_visible()
            expect(picker.get_by_role("radio")).to_have_count(2)
            expect(page.locator("#version-previous" if expected==default_version else "#version-current")).to_be_checked()
            if not previous:
                picker.get_by_role("radio", name=dev_version + " Current Dev", exact=True).check()
                expect(status).to_have_text("COMPUTE " + dev_version)
                assert "version=" + dev_version in page.url
                page.reload()
                expect(page.locator("#version-current")).to_be_checked()
                picker.get_by_role("radio", name=default_version + " Previous Stable", exact=True).check()
                expect(status).to_have_text("COMPUTE " + default_version)
        assert not page.evaluate("performance.getEntriesByType('resource').some(r=>r.name.endsWith('.fwsc'))")
        if not query:
            page.locator("#advanced-options summary").first.click()
            expect(page.locator("#advanced-options #nam-backup")).to_have_count(0)
            expect(page.locator("#backup")).to_be_visible()
            expect(page.locator("#restore")).to_be_visible()
        expect(basic).to_be_disabled()
        expect(basic).not_to_be_checked()
        expect(clean).not_to_be_checked()
        expect(page.locator("#install")).to_be_disabled()
        assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
        assert not errors, errors
        page.close()


if __name__ == "__main__":
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        installer_choices(browser)
        check(browser, False, version="0.4.0-rc.1", layout="LIB4")
        check(browser, False, version="0.7.9")
        check(browser, False, version="0.8.1")
        check(browser, False, version="0.8.2-dma")
        check(browser, False, version="0.8.3")
        check(browser, False, version="0.8.4-dma")
        check(browser, False, version="0.8.5-lib6-proxy")
        if "--installer-only" in sys.argv:
            for modern in (False, True):
                same_lib6_update(browser, modern)
            print("PASS Chromium version picker, old links, native profiles and update options")
            sys.exit(0)
        for wireless in (False, True):
            check(browser, True, wireless, version="0.7.15-ble", reject=True)
            check(browser, True, wireless, version="0.8.0-alpha")
            check(browser, True, wireless, version="0.8.1")
            check(browser, True, wireless, version="0.8.2-dma")
            check(browser, True, wireless, version="0.8.3")
            check(browser, True, wireless, version="0.8.4-dma")
            check(browser, True, wireless, version="0.8.5-lib6-proxy")
            check(browser, True, wireless, version=default_version, layout="LIB6")
            check(browser, True, wireless, version=previous_version, layout="LIB6")
        print("PASS Chromium installer, renamed MIDI ports, editor USB and BLE firmware identity")
