"""Exercise live length/step changes, discard and stale browser edits over Web MIDI."""
from playwright.sync_api import expect, sync_playwright
from editor_events_browser import EventPedal, ORIGIN, PORTS, WEB, serve
import shutil
import struct

class SequencePedal(EventPedal):
    def __init__(self):
        super().__init__()
        self.values = [2, 4, 6, 3]
        self.change_on_edit = False
        self.ui = bytes([128, 0, 0, 0, 0, 0, 4, 3, 0, 1, 2, 3]) + bytes(8)

    def request(self, body):
        op = body[0]
        if op == 9:
            data = bytes([16, 255, 1, 255, 255, 95, 3])
        elif op == 36:
            part = body[12]
            if part == 5:
                data = struct.pack("<BBH", 0, 0, len(self.ui)) + self.ui
            elif part == 3:
                data = struct.pack("<IIB", 101, self.rev, 4) + b"".join(
                    struct.pack("<HHB", v, 3 if k==3 else 6, 0) for k,v in enumerate(self.values))
            else:
                assert part == 4
                data = struct.pack("<20sBB", b"Pulse probe", 4, 8) + b"".join(
                    struct.pack("<12sHHHHBBBB", name, 2 if k==3 else 0, 3 if k==3 else 6,
                                1, self.values[k], 0, 0, 255, 0)
                    for k,name in enumerate((b"First", b"Second", b"Third", b"Length")))
        elif op == 38:
            assert int.from_bytes(body[5:7], "little")==1
            # Change the value after the command is in flight so an earlier
            # poll cannot turn the stale edit into a valid new gesture.
            if self.change_on_edit:
                self.change_on_edit = False
                self.values[0] = 1
                self.rev += 1
            if int.from_bytes(body[7:11], "little")!=self.rev:
                return [*body[:7], 5]
            k = body[12]
            self.values[k] = int.from_bytes(body[13:15], "little")
            self.writes.append((k,self.values[k]))
            self.rev += 1
            data = b""
        else:
            return super().request(body)
        return [*body[:7], 0, *data]

if __name__=="__main__":
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        page = browser.new_page()
        pedal = SequencePedal()
        errors = []
        page.on("pageerror", lambda error: errors.append(str(error)))
        page.route(ORIGIN+"/**", serve)
        page.route("https://raw.githubusercontent.com/**", lambda route: route.fulfill(
            body=(WEB/"modules/catalog.json").read_bytes(),content_type="application/json"))
        page.expose_function("modelWire",pedal.usb)
        page.add_init_script("("+PORTS+")()")
        page.goto(ORIGIN+"/editor.html")
        page.locator("#connect").click()
        step = page.get_by_role("slider",name="First",exact=True)
        last = page.get_by_role("slider",name="Third",exact=True)
        length = page.get_by_role("slider",name="Length",exact=True)
        expect(last).to_have_value("6")
        pedal.values[0],pedal.values[3] = 3,2
        pedal.rev+=1
        pedal.emit(page,False)
        expect(step).to_have_value("3")
        expect(length).to_have_value("2")
        expect(page.locator(".pitch-step.inactive")).to_have_count(1)
        assert last.evaluate("el=>el.parentElement.inert")
        expect(last).to_have_value("6")
        step.press("ArrowRight")
        expect(step).to_have_value("4")
        page.wait_for_function("!document.querySelector('#block [aria-busy]')")
        assert pedal.writes==[(0,4)]
        # DISCARD on pedal restores the length and retains the newer browser edit.
        pedal.values[3]=3
        pedal.rev+=1
        pedal.emit(page,False)
        expect(length).to_have_value("3")
        expect(last).to_have_value("6")
        expect(step).to_have_value("4")
        # A concurrent same-field change makes an outstanding revision stale.
        pedal.change_on_edit=True
        step.press("ArrowRight")
        expect(step).to_have_value("1")
        assert pedal.writes==[(0,4)] and not errors, (pedal.writes,errors)
        browser.close()
        print("PASS sequence edit, length, discard, event refresh and stale-write rejection")
