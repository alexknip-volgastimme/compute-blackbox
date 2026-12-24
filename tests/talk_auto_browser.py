"""Exercise the split TALK control through the USB and BLE editor transports."""
import json
import shutil
import struct
from pathlib import Path

from playwright.sync_api import expect, sync_playwright
from copilot_browser import EDITOR_CAPS, EDITOR_INFO, MIDI_SETTINGS, ORIGIN, PORTS, packed, serve
from wireless_editor_browser import GATT

ROOT = Path(__file__).resolve().parents[1]


def run(browser, slug, wireless, mobile):
    module = json.loads((ROOT / "modules/pedal-effects" / slug / "module.json").read_text())
    module_id = int(module["id"], 16)
    talk = module["parameters"][2]
    choices = talk["choices"]
    auto = choices.index("AUTO")
    rev, scene, preset, value = 1, 0, 0, 0
    writes = []

    def request(body):
        nonlocal rev, scene, value
        if body == [1]:
            return [1]
        if body == [0]:
            return [0, 20, *b"BlackBox_974"]
        op, index = body[0], int.from_bytes(body[5:7], "little")
        data = b""
        if op == 9:
            data = EDITOR_INFO if index else EDITOR_CAPS
        elif op == 59:
            data = bytes(12) if index else b""
        elif op == 35 and index == 11:
            data = MIDI_SETTINGS
        elif op == 35:
            if index == 6:
                data = bytes(16)
            else:
                data = bytearray(132)
                data[18], data[23], data[24], data[52] = 128, 8, 16, 50
                struct.pack_into("<III", data, 0, rev, 1, 1)
                data[16:18] = bytes([preset, scene])
                struct.pack_into("<4H", data, 26, 1, 1, 1, 1)
                struct.pack_into("<I", data, 53, module_id)
        elif op == 5:
            data = struct.pack("<IIIB20s", module_id, module["version"], 1, 0, module["name"].encode())
        elif op == 37:
            data = bytes(56) if index == 40 else struct.pack("<BB17s", 40, 0, b"Current")
        elif op == 36:
            if body[12] == 3:
                data = (struct.pack("<IIB", module_id, rev, 3) + struct.pack("<HHB", 0, 0, 1)*2
                        + struct.pack("<HHB", value, talk["max"], 0))
            else:
                assert body[12] == 4
                data = (struct.pack("<20sBB", module["name"].encode(), 3, 0)
                        + struct.pack("<12sHHHHBBBB", b"", 0, 0, 1, 0, 32, 0, 255, 0)*2
                        + struct.pack("<12sHHHHBBBB", b"TALK", 0, talk["max"], 1, 0, 0, len(choices), 2, auto+1))
        elif op == 39:
            assert body[11] == 2
            data = b"".join(struct.pack("<12s", label.encode()) for label in choices[body[12]:body[12]+8])
        elif op == 38:
            assert int.from_bytes(body[7:11], "little") == rev
            arg = index & 0x7fff
            if arg == 1:
                assert body[11:13] == [0, 2]
                value = int.from_bytes(body[-2:], "little")
                writes.append(value)
            else:
                assert arg == 7
                scene = body[-1]
            rev += 1
            if wireless:
                assert index & 0x8000
                ack = struct.pack("<IHB", rev, 1, scene)
                return [0, *ack, *(struct.pack("<H", value) if arg == 1 else b"")]
            assert index < 0x8000
        elif op in (40, 42):
            data = bytes(40)
        else:
            assert op == 12, op
        return [*body[:7], 0, *data]

    page = browser.new_page(viewport={"width": 390 if mobile else 1280, "height": 800},
                            is_mobile=mobile, has_touch=mobile)
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    page.route(ORIGIN+"/**", serve)
    page.route("https://raw.githubusercontent.com/**", lambda route: route.abort())
    if wireless:
        page.expose_function("modelRequest", request)
        page.add_init_script("window.modern=true;("+GATT+")()")
    else:
        def usb_wire(frame):
            if frame == [240, 0, 50, 69, 0, 0, 0, 64, 127, 247]:
                return packed(b"\0\x59\x11" + bytes(3) + b"BlackBox_974".ljust(28, b"\0"))
            if frame[:3] == [240, 0x7d, 76]:
                return []
            wire = sum(v << (7*i) for i, v in enumerate(frame[1:-1]))
            data = wire.to_bytes((len(frame)-2)*7//8, "little")
            answer = bytes(request(list(data[6:-1])))
            return packed(b"\0\x59\x49" + bytes([len(answer), 0, 0]) + answer + bytes([~sum(answer)&255]))

        page.expose_function("modelWire", usb_wire)
        page.add_init_script("("+PORTS+")()")
    page.goto(ORIGIN+"/editor.html")
    page.locator("#connect").click()
    if wireless:
        expect(page.locator("#state")).to_have_text("Confirm on pedal")
        page.evaluate("decide(1)")
    if mobile:
        page.locator(".tile.sel .tsel").tap()
    slider = page.get_by_role("slider", name="TALK", exact=True)
    toggle = page.get_by_role("checkbox", name="AUTO TALK")
    expect(slider).to_be_visible()
    expect(slider).to_have_attribute("aria-valuetext", "OFF")
    slider.press("End")
    expect(slider).to_have_attribute("aria-valuetext", "2000 ms")
    page.wait_for_function("!document.querySelector('#block [aria-busy]')")
    assert writes[-1] == choices.index("2000 ms")
    (toggle.tap if mobile else toggle.click)()
    expect(slider).to_be_disabled()
    expect(toggle).to_be_checked()
    assert writes[-1] == auto
    if mobile:
        page.get_by_role("button", name="Back to signal chain").click()
    page.locator("#live-scenes button").nth(1).click()
    expect(page.locator("#live-scenes button").nth(1)).to_have_attribute("aria-pressed", "true")
    if mobile:
        page.locator(".tile.sel .tsel").tap()
    expect(toggle).to_be_checked()
    (toggle.tap if mobile else toggle.click)()
    expect(slider).to_be_enabled()
    expect(slider).to_have_attribute("aria-valuetext", "2000 ms")
    assert writes[-1] == choices.index("2000 ms")

    # The pedal recalls another preset in AUTO, then changes TALK externally.
    rev, preset, value = rev+1, 1, auto
    expect(toggle).to_be_checked()
    expect(slider).to_be_disabled()
    expect(slider).to_have_attribute("aria-valuetext", next(s for s in choices if s[0].isdigit()))
    rev, value = rev+1, choices.index("120 ms")
    expect(toggle).not_to_be_checked()
    expect(slider).to_be_enabled()
    expect(slider).to_have_attribute("aria-valuetext", "120 ms")
    assert not errors, errors
    page.close()


if __name__ == "__main__":
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        for slug in ("stimmaschine", "sc-02maschine"):
            for wireless in (False, True):
                for mobile in (False, True):
                    run(browser, slug, wireless, mobile)
                    print("PASS", slug, "BLE" if wireless else "USB", "mobile" if mobile else "desktop", flush=True)
        browser.close()
