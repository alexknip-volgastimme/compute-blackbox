# SPDX-License-Identifier: GPL-3.0-only
"""Capture version links, safe options, op 67 and panel events via USB and BLE."""

import json
import subprocess
from pathlib import Path
import shutil
import struct
from playwright.sync_api import sync_playwright, expect
from copilot_browser import EDITOR_CAPS, MIDI_SETTINGS, ORIGIN, PORTS, packed, serve
from editor_events_browser import EventPedal, connect


ROLLBACK = "0.9.4"
CURRENT, PREVIOUS, DEV = subprocess.check_output(
    ["node", "--input-type=module", "-e",
     'import {defaultVersion, previousVersion, installerChoices} from "./web/catalog.js"; console.log(defaultVersion, previousVersion, installerChoices.current)'],
    text=True,
).split()


def manifest(version):
    return json.loads((Path("web/firmware") / version / "manifest.json").read_bytes())


class Pedal(EventPedal):
    def __init__(self, modern, six, version=None):
        super().__init__()
        self.product = ("BlackBox_" + str(974 + modern + 2 * six)).encode()
        self.version = version or ("0.8.6-lib6" if six else "0.8.5-lib6-proxy")
        profile = "Modern" if modern else "Legacy"
        if self.version == "0.9.8i":
            # A local LIB6 identity. Only the selected public target can be fetched.
            build, abi = "0123456789ab", "1.6"
        else:
            build, abi = manifest(self.version)["build"], manifest(self.version)["llfxAbi"]
        self.info = (
            f"COMPUTE|{self.version}|{profile}|LIB{5 + six}|{abi}|{build}".encode()
        )
        self.bank = 0
        self.bank_count = 2

    def request(self, body):
        if body == [0]:
            return [0, 20, *self.product]
        op = body[0]
        if op == 9:
            return [*body[:7], 0, *(self.info if body[5] else EDITOR_CAPS)]
        if op == 5 and body[7:] == [2]:
            # Two banks of one page each plus the transaction page.
            entry = struct.pack("<IIIBBBH20s", 101, 1, 1, 0, 0, 0, 3840, b"Effect A")
            return [*body[:7], 0, *struct.pack("<IBBB", 1, 148, 144, 0), *entry]
        if op == 67:
            self.ops.append(op)
            assert body[7] == 0
            idx = body[8]
            name = (b"DEFAULT", b"Live")[idx] if idx < 2 else b""
            uid = idx + 1 if name else 0
            counts = (self.bank_count, 1) if name else (0, 0)
            data = struct.pack("<IIBBBBBB", self.rev, uid, self.bank, *counts, 144, 0, 1)
            return [*body[:7], 0, *data, *name]
        if op == 35 and body[5] == 13:
            return [*body[:7], 0, *MIDI_SETTINGS, 0, 0]
        if op == 36 and body[12] == 6:
            # ABI 1.6 can serve a legacy module's control page inline.
            assert body[11:] == [0, 6, 0]
            legacy = super().request([*body[:12], 4])
            return [*legacy[:8], 0, 0, *legacy[8:]]
        response = super().request(body)
        if op == 35 and body[5] == 8 and len(response) > 20:
            response[12:16] = self.rev.to_bytes(4, "little")
            response[20:24] = (144*3840).to_bytes(4, "little")
        if op == 35 and body[5] in (12, 14) and len(response) == 8 + 132:
            # The extended page reuses the free-space and balance fields for
            # the Split/Merge mix. Page 14 also carries the two USB routes.
            response[20:24] = [144, 50, 100, 50]
            response[8 + 52] = 100
            response[8 + 18] |= 64 | (1 << 1)
            if body[5] == 14:
                response[8 + 17] |= (2 << 2) | (1 << 4)
        return response

    def usb(self, frame):
        if frame == [240, 0, 50, 69, 0, 0, 0, 64, 127, 247]:
            p = self.product.ljust(27, b"\0")
            return packed(bytes([0, 89, 17, 27, 0, 0]) + p + bytes([~sum(p) & 255]))
        return super().usb(frame)


def connect_installer(browser, model, target):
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
    labels = {ROLLBACK: "Rollback", "0.9.6": "Earlier version", PREVIOUS: "Earlier version",
              CURRENT: "Previous Stable", DEV: "Current Dev"}
    target = target if target in labels else CURRENT
    if target not in (CURRENT, DEV):
        expect(page.locator("#version-control")).to_be_hidden()
    else:
        expect(page.locator("#version-control")).to_be_visible()
    assert not page.evaluate("performance.getEntriesByType('resource').some(r=>r.name.endsWith('.fwsc'))")
    expect(page.locator("#version-channel")).to_have_text(labels[target])
    expect(page.locator("#pkgver")).to_have_text("COMPUTE " + target, timeout=20000)
    page.locator("#connect").click()
    expect(page.locator("#d-fw")).to_have_text(
        "COMPUTE " + model.version, timeout=15000
    )
    # The identity arrives before the Modern manifest is fetched and verified.
    expect(page.locator("#state")).to_have_text("Connected", timeout=15000)
    expect(page.locator("#pkgver")).to_have_text("COMPUTE " + target)
    return page, errors


def expect_package(page, target, modern):
    loaded = page.evaluate(
        "performance.getEntriesByType('resource').map(e=>new URL(e.name).pathname)"
    )
    assert sum(url.endswith("/stock-plan.js") for url in loaded) == 1, loaded
    package = manifest(target)["packages"][int(modern)]
    assert package["profile"] == ("Modern" if modern else "Legacy")
    assert [url.split("/")[-1] for url in loaded if url.endswith(".fwsc")] == [package["file"]]


def same_lib6_update(browser, modern):
    routes = [(DEV, CURRENT, CURRENT), (CURRENT, DEV, DEV), (CURRENT, PREVIOUS, PREVIOUS), (PREVIOUS, CURRENT, CURRENT), ("0.9.8i", CURRENT, CURRENT),
              (ROLLBACK, CURRENT, CURRENT), (CURRENT, ROLLBACK, ROLLBACK), (ROLLBACK, "0.9.5", CURRENT)]
    if PREVIOUS != "0.9.6":
        routes.extend([("0.9.6", CURRENT, CURRENT), (CURRENT, "0.9.6", "0.9.6")])
    for installed, link, expected in routes:
        page, errors = connect_installer(browser, Pedal(modern, True, installed), link)
        expect_package(page, expected, modern)
        expect(page.locator("#install")).to_be_enabled()
        expect(page.locator("#clean-install")).not_to_be_checked()
        expect(page.locator("#basic-modules")).not_to_be_checked()
        page.locator("#connect").click()
        expect(page.locator("#state")).to_have_text("Connected")
        expect(page.locator("#pkgver")).to_have_text("COMPUTE " + expected)
        if installed == DEV and expected == CURRENT:
            for channel, version in (("current", DEV), ("previous", CURRENT)):
                page.locator("#version-" + channel).check()
                expect(page.locator("#install")).to_be_enabled(timeout=15000)
                expect(page.locator("#pkgver")).to_have_text("COMPUTE " + version)
                package = manifest(version)["packages"][int(modern)]
                assert page.evaluate("performance.getEntriesByType('resource').filter(r=>r.name.endsWith('.fwsc')).at(-1).name").endswith(package["file"])
        assert not errors, errors
        page.close()
    for installed in ("0.8.6-lib6", "0.8.7-switching", "0.8.8", "0.9.0", "0.9.1", "0.9.3"):
        pedal = Pedal(modern, True, installed)
        if installed == "0.8.8":
            pedal.info = pedal.info.rsplit(b"|", 1)[0] + b"|e8e465483ed3"
        page, errors = connect_installer(browser, pedal, installed)
        expect_package(page, CURRENT, modern)
        expect(page.locator("#migration-note")).to_be_hidden()
        expect(page.locator("#clean-install-note")).to_be_hidden()
        expect(page.locator("#install")).to_have_text("Install COMPUTE")
        expect(page.locator("#install")).to_be_enabled()
        for option in ("clean-install", "basic-modules"):
            if option=="basic-modules" and manifest(installed)["llfxAbi"]!="1.6":
                expect(page.locator("#" + option)).to_be_disabled()
            else:
                expect(page.locator("#" + option)).to_be_enabled()
            expect(page.locator("#" + option)).not_to_be_checked()
        page.locator("#mode-label summary").click()
        page.locator("#clean-install").check()
        expect(page.locator("#install")).to_have_text("Clean Install")
        page.locator("#clean-install").uncheck()
        expect(page.locator("#install")).to_have_text("Install COMPUTE")
        assert not errors, errors
        page.close()


def migrating_update(browser, modern):
    page, errors = connect_installer(browser, Pedal(modern, True, "0.8.9"), "0.8.9")
    expect_package(page, CURRENT, modern)
    expect(page.locator("#install")).to_have_text("Install COMPUTE")
    expect(page.locator("#basic-modules")).to_be_disabled()
    page.locator("#mode-label summary").click()
    page.locator("#clean-install").check()
    expect(page.locator("#install")).to_have_text("Clean Install")
    expect(page.locator("#basic-modules")).to_be_enabled()
    assert not errors, errors
    page.close()


def installer(browser, modern):
    page, errors = connect_installer(browser, Pedal(modern, False), "0.8.3-fix")
    expect_package(page, CURRENT, modern)
    expect(page.locator("#migration-note")).to_contain_text("backup")
    for key in ("clean-install", "basic-modules"):
        expect(page.locator("#" + key)).to_be_disabled()
        expect(page.locator("#" + key)).not_to_be_checked()
    expect(page.locator("#install")).to_be_enabled()
    assert not errors, errors
    page.close()


def editor(browser, ble):
    model = Pedal(ble, True)
    page, errors = connect(browser, ble, model)
    choices = page.locator("#bank-list")
    expect(choices).to_have_value("0")
    expect(choices.locator("option")).to_have_count(2)
    if ble:
        # The eight bank requests must not hold up the first effect controls.
        assert model.ops.index(36) < model.ops.index(67), model.ops
        assert model.ops.count(67) == 8
        expect(page.locator("#banks")).to_have_js_property("inert", False)
    model.bank = 1
    model.rev += 1
    model.emit(page, ble)
    expect(choices).to_have_value("1", timeout=12000)
    expect(page.locator("#pedal-version")).to_have_text("COMPUTE 0.8.6-lib6")
    if page.locator("body.inspecting").count():
        page.locator("#block .close-effect").click()
    page.locator("#tab-memory").click()
    tiles = page.locator('#memory-map [data-kind="bank"]')
    expect(tiles).to_have_count(2)
    expect(page.locator("#memory-used")).to_have_text("11.25 KiB")
    expect(page.locator("#memory-free")).to_have_text("540.0 KiB")
    expect(page.locator("#memory-reserved")).to_have_text("3.75 KiB")
    live = tiles.filter(has_text="Live")
    expect(live).to_contain_text("2/40")
    # A save in an existing page changes the count without allocating more space.
    if ble:
        page.locator("#tab-sound").click()
    model.bank_count = 3
    model.rev += 1
    if ble:
        # No event. Opening a cached map must still reconcile the bank list.
        page.locator("#tab-memory").click()
    else:
        model.emit(page, ble)
    expect(live).to_contain_text("3/40", timeout=12000)
    expect(page.locator("#memory-used")).to_have_text("11.25 KiB")
    assert not errors, errors
    page.close()


if __name__ == "__main__":
    with sync_playwright() as pw:
        chrome = pw.chromium.launch(executable_path=shutil.which("chromium"))
        for modern in (False, True):
            same_lib6_update(chrome, modern)
            migrating_update(chrome, modern)
            installer(chrome, modern)
            editor(chrome, modern)
        print(
            "PASS Legacy and Modern version links, guarded LIB transitions, panel events on USB and BLE"
        )
