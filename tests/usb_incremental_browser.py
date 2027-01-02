"""Continuous parameter editing over the browser USB MIDI transport."""
import shutil
import struct
from pathlib import Path
from playwright.sync_api import expect, sync_playwright
from copilot_browser import EDITOR_CAPS, EDITOR_INFO, MIDI_SETTINGS, ORIGIN, serve, PORTS, packed

def incremental():
    requests, writes = [], []
    rev, mask, value, scene = 1, 3, 10, 0
    slots = [101, 102]
    library, reject_uninstall = 1, False
    reject_edit = None
    effects = {101: b"Effect A\0Drive", 102: b"Effect B\0Amp", 103: b"Effect C\0Cab"}
    removals = []
    tuning = False

    def request(body):
        nonlocal rev, mask, value, scene, tuning, library
        if body == [1]:
            return [1]
        if body == [0]:
            return [0, 20, *b"BlackBox_974"]
        op, index = body[0], int.from_bytes(body[5:7], "little")
        requests.append((op, index, body[12] if op == 36 else None))
        data = b""
        if op == 9:
            data = EDITOR_INFO if index else EDITOR_CAPS
        elif op == 59:
            data = bytes(12) if index else b""
        elif op == 35 and index == 11:
            data = MIDI_SETTINGS
        elif op == 35:
            if index == 7:
                data = b"CPU1: wet effect"
            elif index == 6:
                data = bytes(16)
            elif len(body) == 7 or int.from_bytes(body[7:11], "little") != rev:
                data = bytearray(132)
                data[18], data[23], data[24], data[52] = 128, 8, 16, 50
                struct.pack_into("<III", data, 0, rev, 1, library)
                data[17] = scene
                struct.pack_into("<H", data, 26 + 2 * scene, mask)
                struct.pack_into("<"+"I"*len(slots), data, 53, *slots)
        elif op == 5:
            data = b"".join(struct.pack("<IIIB20s", n, 1, 1, 0, name)
                            for n, name in effects.items())
        elif op == 6:
            module, generation = struct.unpack("<II", bytes(body[7:15]))
            removals.append((module, generation))
            assert generation == 1 and module in effects
            if reject_uninstall:
                return [*body[:7], 8]
            del effects[module]
            library += 1
            rev += 1
            return [*body[:7], 0]
        elif op == 37:
            data = bytes(56) if index == 40 else struct.pack("<BB17s", 40, 0, b"Current")
        elif op == 36:
            if body[12] == 3:
                if len(body) == 19 or int.from_bytes(body[19:23], "little") != value:
                    data = struct.pack("<IIBHHB", slots[index], value, 1, value, 99, 0)
            else:
                assert body[12] == 4
                data = struct.pack("<20sBB12sHHHHBBBB", effects[slots[index]].split(b"\0")[0], 1, 0, b"Gain", 0, 99, 1, value, 0, 0, 255, 0)
        elif op == 38:
            # USB store_service deliberately rejects the Bluetooth quick flag.
            if index & 0x8000:
                return [*body[:7], 1]
            assert int.from_bytes(body[7:11], "little") == rev
            arg = index & 0x7fff
            if arg == reject_edit:
                return [*body[:7], 6]
            writes.append((arg, body[-2] if arg == 1 else body[-1]))
            rev += 1
            if arg == 2:
                mask = (mask & ~(1 << body[11])) | (body[12] << body[11])
            elif arg == 1:
                value = int.from_bytes(body[-2:], "little")
            elif arg == 4:
                slots[body[11]] = 0
                mask &= ~(1 << body[11])
            elif arg in (5, 26):
                module, generation, slot = struct.unpack("<IIB", bytes(body[11:20]))
                assert generation == 1 and module in effects and bool(slots[slot]) == (arg == 26)
                slots[slot] = module
                mask |= 1 << slot
            else:
                assert arg == 7
                scene = body[-1]
            return [*body[:7], 0]
        elif op in (40, 42):
            if op == 42:
                tuning = (index & 255) == 2
            data = struct.pack("<BBbH", 2, 69, -2, 442) if tuning else bytes(40)
        else:
            assert op == 12, op
        return [*body[:7], 0, *data]

    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        page = browser.new_page()
        errors = []
        page.on("pageerror", lambda e: errors.append(str(e)))
        page.route(ORIGIN+"/**", serve)
        catalog=(Path(__file__).resolve().parents[1]/"web/modules/catalog.json").read_bytes()
        page.route("https://raw.githubusercontent.com/**", lambda route: route.fulfill(body=catalog,content_type="application/json"))
        def usb_wire(frame):
            if frame == [240,0,50,69,0,0,0,64,127,247]:
                return packed(b"\0\x59\x11" + bytes(3) + b"BlackBox_974".ljust(28,b"\0"))
            if frame[:3] == [240, 0x7d, 76]:
                return []
            wire=sum(v << (7*i) for i,v in enumerate(frame[1:-1]))
            data=wire.to_bytes((len(frame)-2)*7//8,"little")
            answer=request(list(data[6:-1]))
            return packed(b"\0\x59\x49"+bytes([len(answer),0,0])+bytes(answer)+bytes([~sum(answer)&255]))
        page.expose_function("modelWire",usb_wire)
        page.add_init_script("("+PORTS+")()")
        page.goto(ORIGIN+"/editor.html")
        page.locator("#connect").click()
        knob = page.get_by_role("spinbutton", name="Gain value")
        expect(knob).to_have_value("10")
        assert page.locator(".tile.on").first.evaluate("""el => {
          const sample=document.createElement('span');
          sample.style.color=getComputedStyle(el).getPropertyValue('--c');
          el.append(sample);
          const same=getComputedStyle(el.querySelector('.pw')).backgroundColor===getComputedStyle(sample).color;
          sample.remove();
          return same;
        }""")
        page.wait_for_timeout(1600)
        assert "drain" not in page.locator("#live-status").inner_text()
        assert "drain" not in page.locator("#library-status").inner_text()
        assert page.locator("#live-save").is_enabled()
        power=page.locator('[data-slot="0"] .pw')
        expect(power).to_have_text("ON")
        on_color=power.evaluate("el => getComputedStyle(el.parentElement).backgroundColor")
        reject_edit = 2
        power.click()
        feedback = page.locator("#sound-feedback")
        expect(feedback).to_be_visible()
        expect(feedback).to_have_class("sound-feedback msg error")
        expect(page.locator("#sound-feedback-text")).to_have_text("CPU1: wet effect")
        expect(power).to_have_text("ON")
        page.wait_for_timeout(1600)
        expect(feedback).to_be_visible()
        expect(page.locator("#sound-feedback-text")).to_have_text("CPU1: wet effect")
        reject_edit = None
        power.click()
        expect(power).to_have_text("BYPASS")
        expect(feedback).to_be_hidden()
        assert power.evaluate("el => getComputedStyle(el).color") == "rgb(212, 216, 223)"
        assert power.evaluate("el => getComputedStyle(el.parentElement).backgroundColor") != on_color
        power.click()
        expect(power).to_have_text("ON")
        page.locator("#live-scenes button").nth(1).click()
        expect(page.locator("#live-scenes button").nth(1)).to_have_attribute("aria-pressed","true")
        page.locator("#live-scenes button").nth(0).click()
        expect(page.locator("#live-scenes button").nth(0)).to_have_attribute("aria-pressed","true")
        writes.clear()
        slider=page.locator('#block input[type=range]')
        bounds=slider.bounding_box()
        page.evaluate("window.dragNode=document.querySelector('#block input[type=range]')")
        page.mouse.move(bounds['x']+8,bounds['y']+bounds['height']/2)
        page.mouse.down()
        for step in range(1,11):
            page.mouse.move(bounds['x']+8+(bounds['width']-16)*step/10,bounds['y']+bounds['height']/2)
            page.wait_for_timeout(20)
        assert page.evaluate("window.dragNode===document.querySelector('#block input[type=range]')")
        page.mouse.up()
        page.wait_for_function("document.querySelector('#block [aria-busy]')===null")
        assert writes and writes[-1][1] > 90, writes
        writes.clear()
        page.evaluate("""async () => { const el=document.querySelector('#block input[type=range]'); window.testRange=el; el.dispatchEvent(new PointerEvent('pointerdown')); for(let n=20;n<=60;n++){el.value=n;el.dispatchEvent(new Event('input',{bubbles:true})); await new Promise(r=>setTimeout(r,8));} }""")
        before=[v for op,v in writes if op==1]
        assert len(before)>=2 and len(before)<41, before
        page.evaluate("window.testRange.dispatchEvent(new Event('change',{bubbles:true}))")
        page.wait_for_function("document.querySelector('#block [aria-busy]')===null")
        assert [v for op,v in writes if op==1][-1]==60, writes
        expect(page.locator("#connect")).to_have_text("Disconnect")
        page.locator("#connect").click()
        expect(page.locator("#connect")).to_have_text("Connect")
        expect(page.locator("#state")).to_have_text("Disconnected")
        expect(page.locator("#live-save")).to_be_disabled()
        page.locator("#connect").click()
        expect(page.locator("#connect")).to_have_text("Disconnect")
        expect(page.locator("#library-status")).not_to_have_text("Applied")
        chain = page.locator("#live-chain")
        page.locator('[data-slot="1"] .tsel').hover()
        page.mouse.down()
        page.mouse.move(8, 8, steps=8)
        expect(chain).to_have_class("chain moving")
        page.mouse.up()
        expect(chain).to_have_class("chain")
        remove = page.get_by_role("button", name="Remove Effect B from slot 2")
        expect(remove).to_be_enabled()
        remove.hover()
        page.mouse.down()
        page.mouse.move(8, 8, steps=8)
        expect(chain).to_have_class("chain")
        page.mouse.up()
        assert (4, 1) not in writes
        remove.click()
        expect(remove).to_have_count(0)
        expect(page.get_by_role("button", name="Remove Effect A from slot 1")).to_be_visible()
        assert writes.count((4, 1)) == 1
        page.get_by_text("+ ADD FX", exact=True).click()
        expect(page.locator("#add-results")).to_contain_text("EFFECT B")
        dialog = page.locator("#add-dialog")
        apply = page.locator("#add-apply")
        selection = page.locator("#add-module")
        search = page.locator("#add-search")
        results = dialog.locator(".add-result")
        expect(apply).to_be_disabled()
        expect(dialog.locator('.add-result[aria-pressed="true"]')).to_have_count(0)
        dialog.get_by_role("button", name="Local file").click()
        expect(apply).to_be_disabled()
        page.locator("#add-file").set_input_files("web/modules/pedal-effects-v1/KENTAUR.llfx")
        expect(apply).to_be_enabled()
        dialog.get_by_role("button", name="Installed").click()
        expect(apply).to_be_disabled()
        uninstall = dialog.get_by_role("button", name="Uninstall Effect B from the pedal")
        expect(uninstall).to_be_enabled()
        expect(uninstall.locator("..").locator(".add-result small")).to_have_text("Amp")
        dialog.get_by_role("button",name="Available").click()
        expect(dialog.locator(".add-uninstall")).to_have_count(0)
        dialog.get_by_role("button",name="Installed").click()
        dialog.locator(".add-result").filter(has_text="Effect C").click()
        expect(selection).to_have_value("103")
        search.fill("Effect C")
        expect(selection).to_have_value("103")
        search.fill("Effect B")
        expect(selection).to_have_value("")
        expect(apply).to_be_disabled()
        search.clear()
        expect(apply).to_be_disabled()
        results.filter(has_text="Effect C").click()
        page.once("dialog", lambda d: d.dismiss())
        uninstall.click()
        expect(uninstall).to_be_enabled()
        assert removals == []
        reject_uninstall = True
        page.once("dialog", lambda d: d.accept())
        uninstall.click()
        expect(page.locator("#add-status")).to_have_text("effect storage I/O error")
        expect(uninstall).to_be_enabled()
        expect(page.locator("#add-module")).to_have_value("103")
        assert removals == [(102,1)] and 102 in effects
        reject_uninstall = False
        page.once("dialog", lambda d: d.accept())
        uninstall.click()
        expect(page.locator("#add-status")).to_have_text("EFFECT B uninstalled.")
        expect(uninstall).to_have_count(0)
        expect(dialog).to_be_visible()
        expect(page.locator("#add-module")).to_have_value("103")
        assert removals == [(102,1),(102,1)] and 102 not in effects
        assert writes.count((4,1)) == 1 and slots == [101,0]
        # An uninstall updates the device revision; a remaining module can
        # be added from the same dialog without a stale-chain rejection.
        reject_edit = 5
        page.locator("#add-apply").click()
        expect(dialog).to_be_hidden()
        expect(feedback).to_be_visible()
        expect(page.locator("#sound-feedback-text")).to_have_text("CPU1: wet effect")
        page.wait_for_timeout(1600)
        expect(feedback).to_be_visible()
        assert slots == [101,0]
        page.locator("#sound-feedback-dismiss").click()
        expect(feedback).to_be_hidden()
        reject_edit = None
        page.locator("#tab-library").click()
        # Device-only LLFX have no catalog origin. Select the installed
        # inventory before adding one from the library.
        inventory = page.locator("#library-filter")
        expect(inventory).to_have_value("compute")
        effect_c = page.locator(".package-row").filter(has_text="Effect C")
        expect(effect_c).to_be_hidden()
        inventory.select_option("installed")
        expect(effect_c).to_be_visible()
        effect_c.get_by_role("button", name="Add", exact=True).click()
        expect(selection).to_have_value("103")
        expect(apply).to_be_enabled()
        apply.click()
        expect(page.get_by_role("button", name="Remove Effect C from slot 2")).to_be_visible()
        expect(feedback).to_be_hidden()
        assert slots == [101,103]

        replace = page.locator("#block").get_by_role("button", name="Replace", exact=True)
        replace.click()
        expect(dialog).to_be_visible()
        expect(apply).to_have_text("Replace in slot")
        expect(apply).to_be_disabled()
        results.filter(has_text="Effect A").click()
        expect(apply).to_be_enabled()
        page.keyboard.press("Escape")
        expect(dialog).to_be_hidden()
        replace.click()
        expect(apply).to_be_disabled()
        results.filter(has_text="Effect A").click()
        page.locator("#add-cancel").click()
        expect(dialog).to_be_hidden()
        assert slots == [101,103]
        replace.click()
        expect(apply).to_be_disabled()
        results.filter(has_text="Effect A").click()
        apply.click()
        expect(page.get_by_role("button", name="Remove Effect A from slot 2")).to_be_visible()
        assert slots == [101,101] and writes.count((26,1)) == 1
        page.get_by_text("+ ADD FX", exact=True).click()
        results.filter(has_text="Effect C").click()
        expect(apply).to_be_enabled()
        page.once("dialog", lambda d: d.accept())
        dialog.get_by_role("button", name="Uninstall Effect C from the pedal").click()
        expect(page.locator("#add-status")).to_have_text("EFFECT C uninstalled.")
        expect(results.filter(has_text="Effect A")).to_be_visible()
        expect(selection).to_have_value("")
        expect(apply).to_be_disabled()
        page.locator("#add-cancel").click()
        # No firmware-specific capability. Only this local add opens a prompt.
        effects.update({104:b"Opaque\0AMP",105:b"Speaker\0CAB"})
        slots.extend([0,0])
        rev += 1
        library += 1
        page.locator("#tab-library").click()
        inventory.select_option("installed")
        expect(page.locator(".package-row").filter(has_text="Opaque")).to_be_visible(timeout=10000)
        page.locator("#tab-sound").click()
        page.get_by_text("+ ADD FX", exact=True).click()
        expect(results.filter(has_text="Opaque")).to_be_visible()
        results.filter(has_text="Opaque").click()
        apply.click()
        prompt = page.locator("#cabinet-dialog")
        expect(prompt).to_be_visible()
        prompt.get_by_text("Yes",exact=True).click()
        expect(page.get_by_role("button", name="Remove Speaker from slot 4")).to_be_visible()
        expect(prompt).to_be_hidden()
        assert slots == [101,101,104,105]
        assert not errors, errors
        print("PASS USB gestures, Add/Replace selection, Cancel/Escape, local files, Library Add and picker uninstall")
        browser.close()


if __name__ == "__main__":
    incremental()
