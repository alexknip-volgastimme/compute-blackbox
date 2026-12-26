# SPDX-License-Identifier: GPL-3.0-only
"""Capture version links, safe options, op 67 and panel events via USB and BLE."""

import json
from pathlib import Path
import shutil
import struct
from playwright.sync_api import sync_playwright, expect
from copilot_browser import EDITOR_CAPS, ORIGIN, PORTS, packed, serve
from editor_events_browser import EventPedal, connect


def manifest(version):
    return json.loads((Path("web/firmware") / version / "manifest.json").read_bytes())


class Pedal(EventPedal):
    def __init__(self, modern, six):
        super().__init__()
        self.product = ("BlackBox_" + str(974 + modern + 2 * six)).encode()
        self.version = "0.8.6-lib6" if six else "0.8.5-lib6-proxy"
        profile = "Modern" if modern else "Legacy"
        build = manifest(self.version)["build"]
        self.info = (
            f"COMPUTE|{self.version}|{profile}|LIB{5 + six}|1.4|{build}".encode()
        )
        self.bank = 0

    def request(self, body):
        if body == [0]:
            return [0, 20, *self.product]
        op = body[0]
        if op == 9:
            return [*body[:7], 0, *(self.info if body[5] else EDITOR_CAPS)]
        if op == 67:
            assert body[7] == 0
            idx = body[8]
            name = (b"DEFAULT", b"Live")[idx] if idx < 2 else b""
            uid = idx + 1 if name else 0
            counts = (2, 1) if name else (0, 0)
            data = struct.pack("<IIBBBBBB", self.rev, uid, self.bank, *counts, 41, 0, 1)
            return [*body[:7], 0, *data, *name]
        response = super().request(body)
        if op == 35 and body[5] == 8 and len(response) > 20:
            response[12:16] = self.rev.to_bytes(4, "little")
        return response

    def usb(self, frame):
        if frame == [240, 0, 50, 69, 0, 0, 0, 64, 127, 247]:
            p = self.product.ljust(27, b"\0")
            return packed(bytes([0, 89, 17, 27, 0, 0]) + p + bytes([~sum(p) & 255]))
        return super().usb(frame)


def installer(browser, modern, six):
    model = Pedal(modern, six)
    target = "0.8.5-lib6-proxy" if six else "0.8.6-lib6"
    page = browser.new_page(viewport={"width": 390, "height": 844})
    errors = []
    page.on("pageerror", lambda exc: errors.append(str(exc)))
    page.route(ORIGIN + "/**", serve)
    page.expose_function("modelWire", model.usb)
    # Deliver the fixed handshake locally, independent of Python scheduling
    # latency during the 300 ms multi-input discovery window.
    frame = [240, 0, 50, 69, 0, 0, 0, 64, 127, 247]
    ports = PORTS.replace(
        "modelWire(Array.from(frame))",
        f"(String(frame)===String({frame})?Promise.resolve({model.usb(frame)}):modelWire(Array.from(frame)))",
    )
    page.add_init_script("(" + ports + ")()")
    page.goto(ORIGIN + "/index.html?version=" + target)
    expect(page.locator("#firmware-version")).to_have_value(target)
    expect(page.locator("#pkgver")).to_have_text("COMPUTE " + target, timeout=20000)
    page.locator("#connect").click()
    expect(page.locator("#d-fw")).to_have_text(
        "COMPUTE " + model.version, timeout=15000
    )
    expect(page.locator("#migration-note")).to_be_visible()
    for key in ("clean-install", "basic-modules"):
        expect(page.locator("#" + key)).to_be_disabled()
        expect(page.locator("#" + key)).not_to_be_checked()
    expect(page.locator("#install")).to_be_enabled()
    loaded = page.evaluate(
        "performance.getEntriesByType('resource').map(e=>new URL(e.name).pathname)"
    )
    package = manifest(target)["packages"][int(modern)]
    assert package["profile"] == ("Modern" if modern else "Legacy")
    assert any(url.endswith("/" + package["file"]) for url in loaded)
    assert not errors, errors
    page.close()


def editor(browser, ble):
    model = Pedal(ble, True)
    page, errors = connect(browser, ble, model)
    choices = page.locator("#bank-list")
    expect(choices).to_have_value("0")
    expect(choices.locator("option")).to_have_count(2)
    model.bank = 1
    model.rev += 1
    model.emit(page, ble)
    expect(choices).to_have_value("1", timeout=12000)
    expect(page.locator("#pedal-version")).to_have_text("COMPUTE 0.8.6-lib6")
    assert not errors, errors
    page.close()


with sync_playwright() as pw:
    chrome = pw.chromium.launch(executable_path=shutil.which("chromium"))
    for modern in (False, True):
        for six in (False, True):
            installer(chrome, modern, six)
        editor(chrome, modern)
    print(
        "PASS Legacy and Modern version links, guarded LIB transitions, panel events on USB and BLE"
    )
