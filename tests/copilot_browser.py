"""Chromium mobile regression with the actual browser MIDI transport and a two-preset pedal."""
from pathlib import Path
import mimetypes
import shutil
import struct
from urllib.parse import urlparse

from playwright.sync_api import expect, sync_playwright

WEB = Path(__file__).resolve().parents[1] / "web"
ORIGIN = "https://compute.test"
EDITOR_INFO = b"COMPUTE|0.8.0-alpha|Legacy|LIB5|1.4|5d80b381524c"
EDITOR_CAPS = bytes([16, 255, 1, 255, 255, 255, 255])
MIDI_SETTINGS = bytes([0, 16, *([128]*6)]) + bytes(78)
PORTS = """() => {
  const input=Object.assign(new EventTarget(),{id:"in",name:"COMPUTE",state:"connected",async open(){}});
  window.pushEditorEvent=data=>{
    const event=Object.assign(new Event("midimessage"),{data:Uint8Array.from(data)});
    input.dispatchEvent(event);
    input.onmidimessage?.(event);
  };
  const output={id:"out",name:"COMPUTE",state:"connected",async open(){},
    send(frame){modelWire(Array.from(frame)).then(data=>input.onmidimessage?.({data}));}};
  const access={inputs:new Map([["in",input]]),outputs:new Map([["out",output]])};
  window.unplug=()=>{input.state=output.state="disconnected";access.onstatechange({port:input});};
  window.plug=()=>{input.state=output.state="connected";};
  window.opens=0;window.awake=false;
  Object.defineProperty(navigator,"wakeLock",{value:{async request(type){
    if(type!=="screen") throw Error("Unexpected wake lock");
    window.awake=true;
    const lock=new EventTarget();
    lock.release=async()=>{window.awake=false;lock.dispatchEvent(new Event("release"));};
    return lock;
  }}});
  Object.defineProperty(navigator,"requestMIDIAccess",{value:async ({sysex})=>{
    if (!sysex) throw Error("SysEx permission missing");
    window.opens++;return access;
  }});
}"""


def packed(data):
    value = int.from_bytes(data, "little")
    return [240, *[(value >> (7*i)) & 127 for i in range((8*len(data)+6)//7)], 247]


class Pedal:
    def __init__(self):
        self.scene, self.slot, self.epoch, self.tuner = 0, 0, 9, False
        self.ops = []
        self.caps = EDITOR_CAPS
        self.names = ["", "W"*16]
        self.change_before_load = False

    def wire(self, frame):
        if frame == [240, 0, 50, 69, 0, 0, 0, 64, 127, 247]:
            return packed(b"\0\x59\x11" + bytes(3) + b"BlackBox_974".ljust(28, b"\0"))
        value = sum(v << (7*i) for i, v in enumerate(frame[1:-1]))
        data = value.to_bytes((len(frame)-2)*7//8, "little")
        assert data[:3] == b"\0\x59\x48" and sum(data[6:]) % 256 == 255
        head = data[6:13]
        op, index = head[0], int.from_bytes(head[5:7], "little")
        if op in (40, 42):
            assert (index == 1 if op == 40 else index >> 8 == 1)
            index = 0 if op == 40 else index & 255
        self.ops.append((op, index))
        args, status, result = data[13:-1], 0, b""
        if op == 9:
            result = EDITOR_INFO if index else self.caps
        elif op in (40, 42):
            if op == 42:
                if index == 1 and self.change_before_load:
                    self.epoch += 1
                    self.change_before_load = False
                if index <= 1 and int.from_bytes(args[:4], "little") != self.epoch:
                    status = 5
                elif index == 0:
                    self.scene = args[4]
                elif index == 1:
                    self.slot, self.scene, self.epoch = args[4], 0, self.epoch+1
                else:
                    self.tuner = index == 2
            if self.tuner:
                result = struct.pack("<BBbH", 2, 69, -2, 442)
            else:
                result = struct.pack("<BIBB5H17s6B", 0, self.epoch, self.slot, self.scene,
                                     0xc31f, 0x47ff, 0xfb20, 0x8fe0, 0xc31f,
                                     self.names[int(self.slot == 3)].encode(), 9, 0, 0, 0, 0, 0)
        else:
            # The Sound editor may start a transaction when revisited.
            status = 5
        body = head + bytes([status]) + result
        return packed(b"\0\x59\x49" + bytes([len(body), 0, 0]) + body + bytes([~sum(body) & 255]))


def serve(route):
    path = WEB / urlparse(route.request.url).path.lstrip("/")
    if not path.is_file():
        return route.abort()
    route.fulfill(body=path.read_bytes(), content_type=mimetypes.guess_type(path)[0] or "application/octet-stream")


def run():
    model = Pedal()
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        page = browser.new_page(viewport={"width": 360, "height": 740}, is_mobile=True, has_touch=True)
        page.route(ORIGIN+"/**", serve)
        page.route("https://raw.githubusercontent.com/**", lambda route: route.abort())
        page.expose_function("modelWire", model.wire)
        page.add_init_script("("+PORTS+")()")
        errors = []
        page.on("pageerror", lambda e: errors.append(str(e)))
        page.goto(ORIGIN+"/editor.html#copilot")
        cp = lambda name: page.locator("#cp-"+name)
        expect(cp("scene-0")).to_be_disabled()
        expect(cp("connect")).to_be_enabled()
        page.get_by_role("button", name="Connect pedal", exact=True).tap()
        expect(cp("status")).to_have_text("USB connected · COMPUTE")
        expect(cp("scene-0")).to_have_attribute("aria-pressed", "true")
        expect(cp("scene-0")).to_have_css("background-color", "rgb(66, 255, 255)")
        for i in (1, 2, 3):
            scene = cp("scene-"+str(i))
            expect(scene).to_have_css("background-color", "rgb(48, 48, 48)")
            expect(scene).to_have_css("border-top-color", "rgb(119, 119, 119)")
            expect(scene).to_have_css("color", "rgb(221, 221, 221)")
        expect(cp("connect-pedal")).to_be_hidden()
        expect(cp("name")).to_be_visible()
        expect(cp("name")).to_have_text("Untitled")
        page.evaluate("document.fonts.ready")
        editor_font = page.locator("#editor-view h1").evaluate("el => getComputedStyle(el).fontFamily")
        for name in ("name", "number", "next", "note"):
            expect(cp(name)).to_have_css("font-family", editor_font)
        control_font = page.locator("#editor-view #connect").evaluate("el => getComputedStyle(el).fontFamily")
        for name in ("tuner", "status"):
            expect(cp(name)).to_have_css("font-family", control_font)
        cp("scene-2").tap()
        expect(cp("scene-2")).to_have_attribute("aria-pressed", "true")
        expect(cp("scene-2")).to_have_css("background-color", "rgb(140, 255, 0)")
        expect(cp("scene-0")).to_have_css("background-color", "rgb(48, 48, 48)")
        assert page.locator(".cp-scene").all_inner_texts() == list("ABCD")
        assert model.scene == 2
        model.scene = 1
        expect(cp("scene-1")).to_have_attribute("aria-pressed", "true")
        expect(cp("scene-2")).to_have_css("background-color", "rgb(48, 48, 48)")
        cp("next").tap()
        expect(cp("number")).to_have_text("03")
        expect(cp("name")).to_have_text(model.names[1])
        assert model.slot == 3 and model.ops.count((42, 1)) == 1
        cp("next").tap()
        expect(cp("number")).to_have_text("00")
        cp("prev").tap()
        expect(cp("number")).to_have_text("03")
        assert model.slot == 3 and model.ops.count((42, 1)) == 3
        model.change_before_load = True
        cp("prev").tap()
        expect(cp("status")).to_contain_text("Pedal changed")
        assert model.slot == 3
        expect(cp("scene-0")).to_be_enabled()
        for width, height in ((320, 568), (568, 320), (360, 740), (740, 360), (390, 844)):
            page.set_viewport_size({"width": width, "height": height})
            for expected in ("Untitled", model.names[1]):
                cp("next").tap()
                expect(cp("name")).to_have_text(expected)
                assert cp("name").evaluate("""el => {
                    const range = document.createRange();
                    range.selectNodeContents(el);
                    const text = range.getBoundingClientRect(), box = el.getBoundingClientRect();
                    return range.getClientRects().length === 1 && text.left >= box.left-1 && text.right <= box.right+1;
                }"""), (width, height, expected)
            boxes = [cp("scene-"+str(i)).bounding_box() for i in range(4)]
            assert all(b["width"] >= 64 and b["height"] >= 64 for b in boxes), boxes
            assert (boxes[0]["y"] == boxes[3]["y"]) == (width > height)
            assert boxes[1]["y"] == boxes[0]["y"] and boxes[1]["x"] > boxes[0]["x"]
            assert page.evaluate("document.documentElement.scrollWidth <= innerWidth && document.documentElement.scrollHeight <= innerHeight")
        cp("full").tap()
        page.wait_for_function("document.fullscreenElement?.id === 'copilot'")
        cp("full").tap()
        page.wait_for_function("!document.fullscreenElement")
        cp("tuner").tap()
        expect(cp("note")).to_have_text("A")
        expect(cp("octave")).to_have_text("4")
        expect(cp("cents")).to_contain_text("In tune")
        expect(cp("muted")).to_have_text("MUTED")
        expect(cp("a4")).to_have_text("A4 442 Hz")
        assert page.evaluate("window.awake")
        page.evaluate("""Object.defineProperty(document,"hidden",{configurable:true,value:true});
                         document.dispatchEvent(new Event("visibilitychange"));""")
        reads = len(model.ops)
        page.wait_for_timeout(400)
        assert len(model.ops) == reads and not page.evaluate("window.awake")
        page.evaluate("""delete document.hidden;document.dispatchEvent(new Event("visibilitychange"));""")
        expect(cp("note")).to_have_text("A")
        assert page.evaluate("window.awake")
        model.tuner = False
        expect(cp("play")).to_be_visible()
        model.tuner = True
        expect(cp("tuning")).to_be_visible()
        cp("tuner").tap()
        expect(cp("play")).to_be_visible()
        assert not model.tuner and all(op in (9, 40, 42) for op, _ in model.ops)
        assert page.evaluate("window.opens") == 1
        page.evaluate("window.unplug()")
        expect(cp("status")).to_contain_text("USB disconnected")
        expect(cp("connect-pedal")).to_be_enabled()
        expect(cp("name")).to_be_hidden()
        expect(cp("scene-0")).to_be_disabled()
        page.evaluate("window.plug()")
        cp("connect").tap()
        expect(cp("status")).to_have_text("USB connected · COMPUTE")
        assert page.evaluate("window.opens") == 1
        page.evaluate("""navigator.locks.request("compute-pedal-midi",()=>new Promise(r=>window.unlock=r));true""")
        expect(cp("status")).to_contain_text("USB busy")
        expect(cp("next")).to_be_disabled()
        page.evaluate("window.unlock()")
        expect(cp("status")).to_have_text("USB connected · COMPUTE")
        page.locator('#copilot a[href="#sound"]').tap()
        expect(page.locator("#editor-view")).to_be_visible()
        count = model.ops.count((40, 0))
        page.wait_for_timeout(450)
        assert model.ops.count((40, 0)) == count
        page.locator('a[href="#copilot"]').tap()
        expect(cp("status")).to_have_text("USB connected · COMPUTE")
        assert page.evaluate("window.opens") == 1
        page.evaluate("window.unplug(); window.plug()")
        model.caps = bytes([16, 63, 1])
        cp("connect").tap()
        expect(cp("status")).to_contain_text("Install COMPUTE 0.8.0-alpha")
        expect(cp("scene-0")).to_be_disabled()
        assert not errors, errors
        browser.close()
    print("PASS editor font, fitted preset names, one-tap recall, touch layouts, scenes, physical tuner sync, shared editor ports, busy USB and reconnect")


if __name__ == "__main__":
    run()
