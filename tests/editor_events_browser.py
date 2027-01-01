"""Use the production USB and MTU-23 Bluetooth clients with an event-capable pedal model."""
from binascii import crc_hqx
import json
import shutil
import struct
from pathlib import Path
from time import perf_counter

from playwright.sync_api import expect, sync_playwright
from copilot_browser import EDITOR_CAPS, EDITOR_INFO, MIDI_SETTINGS, ORIGIN, PORTS, packed, serve, WEB
from wireless_editor_browser import GATT


class EventPedal:
    def __init__(self):
        self.rev, self.value, self.scene, self.mask, self.active = 1, 10, 0, 1, 0
        self.token, self.sequence = 0, 0
        self.ops, self.writes = [], []
        self.gate, self.gate_writes = [0, 0, 0, 0], []
        self.reply_bytes = 0
        self.move_between_reads = False

    def request(self, body):
        if body == [0]:
            return [0, 20, *b"BlackBox_974"]
        if body == [1]:
            return [1]
        op, index = body[0], int.from_bytes(body[5:7], "little")
        self.ops.append(op)
        data, status = b"", 0
        if op == 9:
            data = EDITOR_INFO if index else EDITOR_CAPS
        elif op == 59 and index == 0:
            assert body[7] == 1
            token = int.from_bytes(body[8:12], "little")
            if self.token != token:
                self.token, self.sequence = token, 0
        elif op == 59 and index == 1:
            data = struct.pack("<III", self.sequence, 0, 0)
        elif op == 5:
            data = struct.pack("<IIIB20s", 101, 1, 1, 0, b"Effect A") if index < 12 else b""
        elif op == 35 and index == 6:
            data = bytes(16)
        elif op == 35 and index == 11:
            data = MIDI_SETTINGS
        elif op == 35:
            known = int.from_bytes(body[7:11], "little")
            if len(body) == 7 or known != self.rev:
                data = bytearray(132)
                struct.pack_into("<III", data, 0, self.rev, 1, 1)
                data[16:18] = bytes([self.active, self.scene])
                data[21:25] = bytes(self.gate)
                data[18], data[52] = 128, 50
                data[23] |= 8
                data[24] |= 16
                struct.pack_into("<H", data, 26 + 2*self.scene, self.mask)
                struct.pack_into("<I", data, 53, 101)
        elif op == 37:
            data = bytes(56) if index == 40 else struct.pack("<B", 40)+struct.pack("<B17s", 0, b"Preset A")+struct.pack("<B17s", 1, b"Preset B")
        elif op == 36 and body[12] == 3:
            assert bytes(body[13:19]) == struct.pack("<IBB", 101, self.active, self.scene)
            if self.move_between_reads:
                self.move_between_reads = False
                self.value += 1
                self.rev += 1
            if len(body) == 19 or int.from_bytes(body[19:23], "little") != self.value:
                data = struct.pack("<IIBHHB", 11, self.value, 1, self.value, 99, 0)
        elif op == 36:
            assert body[12] == 4
            data = struct.pack("<20sBB12sHHHHBBBB", b"Effect A", 1, 0, b"Gain", 0, 99, 1, self.value, 0, 0, 255, 0)
        elif op == 38:
            kind = index & 0x7fff
            if int.from_bytes(body[7:11], "little") != self.rev:
                status = 5
            elif kind == 1:
                self.value = int.from_bytes(body[-2:], "little")
                self.rev += 1
                self.writes.append(self.value)
            elif kind == 13:
                self.gate = body[11:]
                self.gate_writes.append(self.gate)
                self.rev += 1
            else:
                raise AssertionError(kind)
            if index & 0x8000:
                return [status, *(struct.pack("<IHBH", self.rev, self.mask, self.scene, self.value) if not status else b"")]
        else:
            assert op == 12, op
        self.reply_bytes += 8 + len(data)
        return [*body[:7], status, *data]

    def usb(self, frame):
        if frame == [240,0,50,69,0,0,0,64,127,247]:
            return packed(b"\0\x59\x11" + bytes(3) + b"BlackBox_974".ljust(28,b"\0"))
        if frame[:3] == [240, 0x7d, 76]:
            return []
        wire = sum(v << (7*i) for i,v in enumerate(frame[1:-1]))
        data = wire.to_bytes((len(frame)-2)*7//8, "little")
        reply = bytes(self.request(list(data[6:-1])))
        return packed(b"\0\x59\x49" + bytes([len(reply),0,0]) + reply + bytes([~sum(reply)&255]))

    def emit(self, page, bluetooth, *, skip=0, sequence=None, token=None):
        if sequence is None:
            self.sequence = (self.sequence+1+skip)&65535
            sequence = self.sequence
        data = struct.pack("<BIHI", 1, self.token if token is None else token, sequence, self.rev)
        wire = list(data) if bluetooth else packed(b"\0\x59\x4a"+bytes([len(data),0,0])+data+bytes([~sum(data)&255]))
        page.evaluate("window.pushEditorEvent", wire)
        return len(wire)+(6 if bluetooth else 0)


def connect(browser, bluetooth, pedal, scale=1, init_script=None):
    errors = []
    viewport = {"width": 390, "height": 844} if bluetooth else {"width": 1280, "height": 900}
    page = browser.new_page(viewport=viewport, is_mobile=bluetooth, has_touch=bluetooth, device_scale_factor=scale)
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.route(ORIGIN+"/**", serve)
    catalog = (WEB/"modules/catalog.json").read_bytes()
    page.route("https://raw.githubusercontent.com/**", lambda route: route.fulfill(body=catalog,content_type="application/json"))
    if init_script:
        page.add_init_script(init_script)
    if bluetooth:
        page.expose_function("modelRequest", pedal.request)
        page.add_init_script("window.modern=true;("+GATT+")()")
    else:
        page.expose_function("modelWire", pedal.usb)
        page.add_init_script("("+PORTS+")()")
    page.goto(ORIGIN+"/editor.html")
    # The shared entry point dynamically imports the editor after page load.
    page.wait_for_function("document.getElementById('connect').onclick !== null")
    page.locator("#connect").click()
    if bluetooth:
        page.wait_for_function("typeof window.decide==='function'")
        page.evaluate("window.decide(1)")
    page.wait_for_function("document.querySelector('[data-slot=\"0\"] .tsel')!==null")
    for row in ("usb-send-row", "usb-return-row"):
        assert page.locator("#"+row).evaluate("e => e.hidden") == (not getattr(pedal,"usb_routes",False))
    if bluetooth and not page.locator("#block").is_visible():
        page.locator('[data-slot="0"] .tsel').tap()
    return page, errors


class RoutePedal(EventPedal):
    route = [0,0,1,2,50]
    recall_on_ack = False

    def request(self, body):
        if len(body)<7:
            return super().request(body)
        op, index = body[0], int.from_bytes(body[5:7], "little")
        if op==38 and index==6:
            assert int.from_bytes(body[7:11], "little")==self.rev
            self.writes.append(body[11:])
            self.route=body[11:] if body[11] else [0,0,1,2,50]
            if self.recall_on_ack:
                self.recall_on_ack=False
                self.active=1
                self.route=[1,0,1,1,41]
            self.rev+=1
            return [*body[:7],0]
        reply=super().request(body)
        if op==35 and index==8 and len(reply)>8:
            parallel,pre,mid,end,balance=self.route
            reply[8+18]=128|parallel
            reply[8+19]=pre<<3
            reply[8+23]=mid<<3
            reply[8+24]=end<<3
            reply[8+36:8+52]=b"1234567890ABCDEF"
            reply[8+52]=balance
        return reply


class MidiPedal(RoutePedal):
    def __init__(self):
        super().__init__()
        self.panel = [0,0,0]
        self.config = [0,16]+[128]*6
        self.learn = [0]*3
        self.row = bytes(9)

    def request(self, body):
        if len(body) >= 7:
            op, index = body[0], int.from_bytes(body[5:7], "little")
            if op == 35 and index == 11:
                return [*body[:7],0,*self.config,*self.learn,*self.row,*bytes(63),*self.panel]
            if op == 38 and index in (30,31,32,33):
                assert int.from_bytes(body[7:11],"little")==self.rev
                if index == 30:
                    if len(body) == 19:
                        self.config = list(body[11:])
                    else:
                        self.config[body[11]] = body[12]
                elif index == 33:
                    self.panel[body[11]] = body[12]
                elif index == 31:
                    assert body[11] == 0
                    self.row = [1,*body[12:]] if len(body)>12 else bytes(9)
                else:
                    self.learn = body[11:]
                self.rev += 1
                return [*body[:7],0]
        return super().request(body)


def verify_momentary(browser, transport):
    module_path = "modules/pedal-effects-v1/fluerescent-micro.llfx"
    image = (WEB/module_path).read_bytes()
    module, crc = struct.unpack_from("<I", image, 12)[0], struct.unpack_from("<I", image, -4)[0]
    key = f"1/{module}/{crc}"
    record = json.loads((WEB/"modules/controls.json").read_text())[key]
    params = record[1]["params"]
    names = ("START/STOP", "PREV BEAT", "NEXT BEAT")
    fields = [next(i for i, p in enumerate(params) if p["name"] == name) for name in names]
    ble = transport == "BLE"
    kind = 0x8001 if ble else 1

    class MomentaryPedal(MidiPedal):
        def __init__(self):
            super().__init__()
            self.values = [1 if i in fields else p["min"] for i, p in enumerate(params)]
            self.reject_release = False

        def request(self, body):
            if len(body) >= 7:
                op, index = body[0], int.from_bytes(body[5:7], "little")
                if op == 9 and index == 1:
                    return [*body[:7], 0, *EDITOR_INFO.replace(b"0.8.0-alpha", b"0.8.2-dma")]
                if op == 36:
                    assert body[12] == 3 and bytes(body[13:19]) == struct.pack("<IBB", module, self.active, self.scene)
                    data = struct.pack("<IIB", crc, self.rev, len(params))
                    data += b"".join(struct.pack("<HHB", v, p["max"], 0) for v, p in zip(self.values, params))
                    return [*body[:7], 0, *data]
                if op == 38 and (index & 0x7fff) == 1:
                    if not ble and index & 0x8000:
                        return [*body[:7], 1]  # FX_FORMAT on USB.
                    assert index == kind and body[11] == 0
                    assert int.from_bytes(body[7:11], "little") == self.rev
                    field, value = body[12], int.from_bytes(body[13:15], "little")
                    if self.reject_release and value == 0:
                        self.reject_release = False
                        self.rev += 1
                        return [5] if ble else [*body[:7], 5]
                    self.values[field] = value
                    self.writes.append([field, value])
                    self.rev += 1
                    if ble:
                        return [0, *struct.pack("<IHBH", self.rev, self.mask, self.scene, value)]
                    return [*body[:7], 0]
            reply = super().request(body)
            if len(body) >= 7 and body[0] == 35 and body[5] == 8 and len(reply) > 8:
                reply[61:65] = struct.pack("<I", module)
            return reply

    if transport == "Demo":
        page = browser.new_page(viewport={"width": 1280, "height": 900})
        errors = []
        page.on("pageerror", lambda e: errors.append(str(e)))
        page.route(ORIGIN+"/**", serve)
        # Seed the real virtual pedal with the published v3 image and log accepted writes.
        hook = f"""
const image = new Uint8Array(await (await fetch("./{module_path}")).arrayBuffer());
const seed = DemoPedal.prototype.seed, exchange = DemoPedal.prototype.exchange;
window.momentaryWrites = [];
DemoPedal.prototype.examples = function() {{
  seed.call(this,[this.install(image)]);
  for (const field of {fields}) this.working.slots[0].values[field] = 1;
}};
DemoPedal.prototype.exchange = function(header,data) {{
  if (header[0] === 38 && header[6] & 128) throw Error("Unexpected quick edit");
  const reply = exchange.call(this,header,data);
  if (header[0] === 38 && header[5] === 1 && reply[0] === 0)
    window.momentaryWrites.push([data[5],get16(data,6)]);
  return reply;
}};
"""
        page.route("**/demo-pedal.js?*", lambda route: route.fulfill(
            body=(WEB/"demo-pedal.js").read_text()+hook, content_type="text/javascript"))
        page.goto(ORIGIN+"/demo.html")
        writes = lambda: page.evaluate("window.momentaryWrites")
    else:
        pedal = MomentaryPedal()
        init = f"localStorage.setItem({json.dumps('compute-controls/'+key)}, {json.dumps(json.dumps(record))})"
        page, errors = connect(browser, ble, pedal, init_script=init)
        writes = lambda: pedal.writes

    # Dispatch several clicks in one browser turn, including an immediate repeat.
    expect(page.locator("#block").get_by_role("button", name=names[0], exact=True)).to_be_enabled()
    order = [0, 0, 1, 2, 1, 2]
    page.locator("#block").evaluate("""(block, names) => {
        const byName = new Map([...block.querySelectorAll("button")].map(b => [b.textContent,b]));
        for (const name of names) byName.get(name).click();
    }""", [names[i] for i in order])
    expect(page.locator("#block [aria-busy]")).to_have_count(0)
    expected = [[fields[i], level] for j, i in enumerate(order)
                for level in ([0, 1, 0] if i not in order[:j] else [1, 0])]
    assert writes() == expected, writes()
    expect(page.locator("#sound-feedback")).to_be_hidden()

    if transport != "Demo":
        pedal.reject_release = True
        page.locator("#block").get_by_role("button", name=names[0], exact=True).click()
        expect(page.locator("#sound-feedback")).to_be_visible()
        expect(page.locator("#block [aria-busy]")).to_have_count(0)
        assert pedal.writes == expected + [[fields[0], 1], [fields[0], 0]]
        assert all(pedal.values[i] == 0 for i in fields)
        learn = page.locator(f'#block [data-control-index="{fields[1]}"] .midi-learn')
        learn.click()
        expect(learn).to_have_text("Cancel")
        assert pedal.learn == [1, 0, fields[1]]
    gain = page.locator('#block input[aria-label="LEVEL"]')
    # Learn updates its label before the BLE transaction releases the fieldset.
    # A synthetic input event bypasses that disabled state.
    expect(gain).to_be_enabled()
    gain.evaluate("""slider => {
        slider.value = 12;
        slider.dispatchEvent(new Event("input"));
    }""")
    expect(gain).to_have_value("12")
    expect(page.locator("#block [aria-busy]")).to_have_count(0)
    # BLE queues the slider edit after the local input event. Wait for the write.
    for _ in range(60):
        if writes()[-1] == [3, 12]:
            break
        page.wait_for_timeout(20)
    assert writes()[-1] == [3, 12] and not errors, (writes(), errors)
    page.close()
    print("PASS FLÜRESCENT MICRO v3 momentary pulses, rearming, rapid clicks and parameter edit", transport)


def verify_controls(browser, bluetooth):
    # Two instances of one published image. No mode 4/5 or choices allowed.
    image = (WEB/"modules/pedal-effects-v1/KENTAUR.llfx").read_bytes()
    module, crc = struct.unpack_from("<I", image, 12)[0], struct.unpack_from("<I", image, -4)[0]
    reads = []

    class ControlsPedal(MidiPedal):
        def request(self, body):
            if len(body)<7:
                return super().request(body)
            op, slot = body[0], body[5]
            if op in (36, 39):
                assert op == 36 and body[12] == 3 and body[11] == 0
                assert bytes(body[13:19]) == struct.pack("<IBB", module, self.active, self.scene)
                reads.append(slot)
                data = struct.pack("<IIB", crc, self.rev, 4)
                for k in range(4):
                    data += struct.pack("<HHB", self.value+slot+k, 80 if k==1 else 100, 1 if k==3 else 0)
                return [*body[:7], 0, *data]
            reply = super().request(body)
            if op == 9 and slot == 0:
                reply[13] |= 64
            if op == 35 and slot == 8 and len(reply)>8:
                reply[61:69] = struct.pack("<II", module, module)
            return reply

    pedal = ControlsPedal()
    pedal.panel = [1, 2, 1]
    pedal.row = [1, 1, 0, 40, 1, 10, 0, 80, 0]
    page, errors = connect(browser, bluetooth, pedal)
    gain = page.locator('#block [data-control-index="0"] input[type=range]')
    expect(gain).to_have_value("10")
    expect(page.locator("#midi-commands option, #library-online .package-row")).to_have_count(0)
    expect(page.locator('#block [data-control-index="1"] input[type=range]')).to_have_attribute("max", "80")
    assert reads == [0], reads
    if bluetooth:
        page.locator(".close-effect").click()
    page.locator("#tab-settings").click()
    expect(page.get_by_label("Target", exact=True).locator("option:checked")).to_have_text("GAIN")
    assert reads == [0, 1], reads
    assert "MIX" not in page.get_by_label("Target", exact=True).inner_text()
    page.locator("#tab-sound").click()
    page.locator('[data-slot="1"] .tsel').click()
    expect(gain).to_have_value("11")
    if bluetooth:
        page.locator(".close-effect").click()
    page.locator('[data-slot="0"] .tsel').click()
    expect(gain).to_have_value("10")
    assert reads == [0, 1], reads
    for active, scene in [(0, 1), (1, 0)]:
        pedal.active, pedal.scene = active, scene
        pedal.rev += 1
        pedal.value += 10
        pedal.emit(page, bluetooth)
        expect(gain).to_have_value(str(pedal.value))
    assert reads == [0, 1, 0, 0] and not errors, (reads, errors)
    page.close()
    print("PASS published controls, per-slot values, MIDI, scene and recall", "BLE" if bluetooth else "USB")


def verify_midi(browser, bluetooth):
    pedal = MidiPedal()
    page, errors = connect(browser, bluetooth, pedal)
    if bluetooth:
        page.locator(".close-effect").click()
    page.locator("#tab-settings").click()
    expect(page.locator("#midi-global")).to_be_visible()
    for i, name in enumerate(("default-page","live-fsw","recall-scene")):
        page.locator("#"+name).select_option("1")
        expect(page.locator("#"+name)).to_have_value("1")
        assert pedal.panel[i] == 1
    for value in ("2","3"):
        page.locator("#live-fsw").select_option(value)
        expect(page.locator("#live-fsw")).to_have_value(value)
        assert pedal.panel[1] == int(value)
    channel = page.get_by_label("RX Channel", exact=True)
    channel.select_option(label="OMNI")
    expect(channel).to_have_value("16")
    command = page.get_by_label("Scene Next", exact=True)
    assert command.locator('option[value="16"]').evaluate("option=>option.disabled"), pedal.config
    learn = page.locator(".midi-line").filter(has=command).locator("button")
    learn.click()
    expect(learn).to_have_text("Cancel")
    assert pedal.learn == [2,0,3]
    # The pedal captured a controller event on its other transport.
    pedal.config[3], pedal.learn = 21, [0]*3
    pedal.rev += 1
    pedal.emit(page,bluetooth)
    expect(command).to_have_value("21")
    expect(learn).to_have_text("Learn")
    page.get_by_text("+ Assignment",exact=True).click()
    mode = page.get_by_label("Bypass mode",exact=True)
    mode.select_option(value="1")
    expect(mode).to_have_value("1")
    page.get_by_label("Target",exact=True).select_option("0")
    for label, value in (("MIN","80"),("MAX","10")):
        endpoint = page.get_by_label(label,exact=True)
        endpoint.fill(value)
        endpoint.press("Tab")
        page.wait_for_function("(i)=>!document.querySelector('#midi-preset').disabled",arg=label)
        expect(endpoint).to_have_value(value)
    assignment = pedal.row.copy()
    expect(page.locator('.appbar a[href="chocolate.html"]')).to_have_attribute("target", "_blank")
    page.locator("#midi-defaults").click()
    expect(channel).to_have_value("0")
    assert pedal.config == [0,16,20,21,22,23,17,24] and pedal.row == assignment
    assert not page.evaluate('performance.getEntriesByType("resource").some(r=>r.name.includes("chocolate"))')
    page.locator(".midi-map").get_by_text("Delete").click()
    expect(page.locator(".midi-map")).to_have_count(0)
    assert not errors, errors
    page.close()
    print("PASS MIDI settings, pedal Learn, toggle, inverted endpoints and delete", "BLE" if bluetooth else "USB")


def verify_foot_learn(browser, bluetooth):
    class FootPedal(MidiPedal):
        def request(self, body):
            if body[0] == 36:
                if body[12] == 3:
                    data = struct.pack("<IIBHHBHHB", 11, 1, 2, 1, 3, 0, 39, 127, 0)
                else:
                    assert body[12] == 4
                    data = struct.pack("<20sBB", b"Effect A", 2, 0)
                    for name, maximum, value in [(b"FOOT SOURCE", 3, 1), (b"FOOT CC", 127, 39)]:
                        data += struct.pack("<12sHHHHBBBB", name, 0, maximum, 1, value, 0, 0, 255, 0)
                return [*body[:7], 0, *data]
            return super().request(body)

    pedal = FootPedal()
    pedal.panel = [0, 0, 0]
    page, errors = connect(browser, bluetooth, pedal)
    learn = page.locator('#block [data-control-index="1"] .midi-learn')
    expect(learn).to_have_text("Learn")
    learn.click()
    expect(learn).to_have_text("Cancel")
    assert pedal.learn == [3, 0, 1]
    learn.click()
    expect(learn).to_have_text("Learn")
    assert pedal.learn == [0, 0, 0]
    assert not errors, errors
    page.close()
    print("PASS FOOT CC Learn and cancel", "BLE" if bluetooth else "USB")


def verify_routes(browser, bluetooth):
    pedal=MidiPedal()
    pedal.panel=[0,0,0]
    for attempt in range(2):
        page, errors=connect(browser,bluetooth,pedal)
        if bluetooth:
            page.locator(".close-effect").click()
        merge=page.get_by_role("button",name="MERGE",exact=True)
        if attempt==0:
            page.locator(".empty-range").click()
            page.locator("#add-position").select_option("32")
            page.locator(".add-result").filter(has_text="SPLIT").click()
            page.locator("#add-apply").click()
            expect(page.locator('[data-section="B"] .dry')).to_have_text("DRY")
            assert pedal.writes==[[1,0,1,1,50]]
            merge.click()
            page.locator("#route-balance").evaluate("""slider=>{
              for(const n of [51,54,60,67]) {
                slider.value=n;
                slider.dispatchEvent(new Event('input'));
              }
            }""")
            expect(page.locator("#route-balance")).not_to_have_attribute("aria-busy","true")
            assert pedal.writes[-1]==[1,0,1,1,67],pedal.writes
            # A recall between ACK and readback must invalidate queued
            # slider updates, even when both presets have identical IDs.
            pedal.recall_on_ack=True
            page.locator("#route-balance").fill("68")
            expect(page.locator("#live-status")).to_contain_text("Preset 01")
            expect(page.locator("#route-balance")).to_have_count(0)
            if bluetooth:
                page.locator(".close-effect").click()
            merge.click()
            expect(page.locator("#route-level")).to_have_text("A 59% / B 41%")
            assert pedal.writes[-1]==[1,0,1,1,68] and pedal.route[4]==41
            pedal.route=[1,0,1,1,73]
            pedal.rev+=1
            pedal.emit(page,bluetooth)
            expect(page.locator("#route-level")).to_have_text("A 27% / B 73%")
        else:
            merge.click()
            expect(page.locator("#route-level")).to_have_text("A 27% / B 73%")
            page.once("dialog",lambda d:d.accept())
            page.get_by_text("Remove parallel",exact=True).click()
            expect(merge).to_have_count(0)
            assert pedal.writes[-1]==[0]
        assert not errors, errors
        page.close()
    print("PASS route edits, pedal event and fresh session", "BLE" if bluetooth else "USB")


class SyncPedal(EventPedal):
    """Serve the actual choice records with an unrelated slot ID."""
    def __init__(self):
        super().__init__()
        self.value = 0
        # Firmware returns fixed-width labels even for compact LLFX. Use the
        # decoded public index and check labels against the independent source.
        controls = json.loads((WEB / "modules/controls.json").read_bytes())
        params = next(entry["params"] for _, entry in controls.values() if entry["name"] == "GLITSCHMASCHINE")
        self.tables = [b"OFF".ljust(12,b"\0")+b"1/4".ljust(12,b"\0")]
        for k, count in [(3,24), (4,30)]:
            choices = params[k]["choices"]
            assert len(choices) == count
            self.tables.append(b"".join(label.encode().ljust(12,b"\0") for label in choices))

    def request(self, body):
        if body[0] == 39:
            offset = 12*body[12]
            data = self.tables[body[11]][offset:offset+96]
        elif body[0] == 36 and body[12] == 3:
            data = struct.pack("<IIB",11,self.rev,3)
            for value, maximum in [(self.value,1),(0,23),(29,29)]:
                data += struct.pack("<HHB",value,maximum,0)
        elif body[0] == 36:
            data = struct.pack("<20sBB",b"Effect A",3,0)
            for i, name in enumerate([b"CLOCK",b"GRAIN",b"FRAME"]):
                n = len(self.tables[i])//12
                data += struct.pack("<12sHHHHBBBB",name,0,n-1,1,0,6 if not i else 0,n,255,0)
        else:
            return super().request(body)
        return [*body[:7],0,*data]


def verify_sync(browser, bluetooth):
    pedal = SyncPedal()
    page, errors = connect(browser, bluetooth, pedal)
    fields = json.loads((WEB.parent/"modules/pedal-effects/glitschmaschine/module.json").read_text())["parameters"]
    picks = page.locator("#block [data-control-index] select")
    def check(enabled):
        for i in (1,2):
            field = fields[i+2]
            labels = field["sync_choices"] if enabled else [ms+" ms" for ms in field["choices"]]
            expect(picks.nth(i).locator("option")).to_have_text(labels)
            expect(picks.nth(i)).to_have_value("0" if i==1 else "29")
    check(False)
    picks.first.select_option("1")
    check(True)
    expect(page.locator("#block [aria-busy]")).to_have_count(0)
    assert pedal.writes == [1]
    for active, value in [(0,0),(1,1)]:
        pedal.active, pedal.value, pedal.rev = active, value, pedal.rev+1
        pedal.emit(page, bluetooth)
        check(value)
    assert not errors, errors
    page.close()
    print("PASS 54 contextual labels, local edit, external change and recall", "BLE" if bluetooth else "USB")


def verify(browser, bluetooth):
    pedal = EventPedal()
    page, errors = connect(browser, bluetooth, pedal)
    slider = page.get_by_role("slider", name="Gain", exact=True)
    expect(slider).to_have_value("10")
    for _ in range(60):
        if pedal.token:
            break
        page.wait_for_timeout(20)
    assert pedal.token
    slider.focus()
    page.evaluate("window.initialControl=document.activeElement")
    times, wire_bytes = [], 0
    replies_before = pedal.reply_bytes
    sample_window = perf_counter()
    for value in (24, 31, 42, 55, 62):
        pedal.rev, pedal.value = pedal.rev+1, value
        # A second physical movement between ED_STATE and ED_SLOT must not starve reads.
        pedal.move_between_reads = value == 31
        start = perf_counter()
        wire_bytes += pedal.emit(page, bluetooth, skip=int(value == 42))
        page.wait_for_function(f"window.initialControl.value==={str(value + int(value == 31))!r}", timeout=650)
        times.append(1000*(perf_counter()-start))
        page.wait_for_timeout(65 if bluetooth else 35)
    elapsed = perf_counter()-sample_window
    replies = pedal.reply_bytes-replies_before
    assert not pedal.writes
    assert page.evaluate("window.initialControl===document.querySelector('#block input[type=range]')")
    baseline = pedal.ops.count(35)
    pedal.emit(page, bluetooth, sequence=pedal.sequence-1)
    pedal.emit(page, bluetooth, sequence=pedal.sequence+1, token=pedal.token^1)
    page.wait_for_timeout(115)
    assert pedal.ops.count(35) <= baseline+1, pedal.ops
    pedal.active, pedal.rev = 1, pedal.rev+1
    pedal.emit(page, bluetooth)
    expect(page.locator("#live-presets")).to_have_value("1")
    pedal.scene, pedal.mask, pedal.rev = 2, 0, pedal.rev+1
    pedal.emit(page, bluetooth)
    expect(page.locator("#live-scenes button").nth(2)).to_have_attribute("aria-pressed", "true")
    expect(page.locator('[data-slot="0"] .pw')).to_have_text("BYPASS")
    # Edit the very same slider after an in-place scene change.
    slider.press("ArrowRight")
    expect(slider).to_have_value("63")
    page.wait_for_function("!document.querySelector('#block [aria-busy]')")
    assert pedal.writes == [63], pedal.writes
    # Without an event, polling still corrects the editor.
    pedal.value, pedal.rev = 78, pedal.rev+1
    expect(slider).to_have_value("78", timeout=2500)
    # Concurrent writes against a newly changed scene must not hit that scene.
    pedal.scene, pedal.rev = 1, pedal.rev+1
    slider.press("ArrowRight")
    expect(page.locator("#live-scenes button").nth(1)).to_have_attribute("aria-pressed", "true", timeout=2500)
    assert pedal.writes == [63]
    if bluetooth:
        page.locator(".close-effect").tap()
    page.locator("#tab-settings").click()
    expect(page.locator("#sync-timing")).to_contain_text("Missed 1")
    expect(page.locator("#sync-timing")).to_contain_text("Pedal sent")
    old_token=pedal.token
    page.evaluate("window.unplug()")
    expect(page.locator("#live-save")).to_be_disabled()
    if not bluetooth:
        page.evaluate("window.plug()")
    page.locator("#connect").click()
    if bluetooth:
        expect(page.locator("#state")).to_contain_text("Confirm on pedal")
        page.evaluate("window.decide(1)")
    expect(page.locator("#connect")).to_have_text("Disconnect")
    for _ in range(75):
        if pedal.token != old_token:
            break
        page.wait_for_timeout(20)
    assert pedal.token != old_token
    assert not errors, errors
    print(f"{'BLE MTU 23' if bluetooth else 'USB'}: {len(times)/elapsed:.1f} events/s, "
          f"notification-to-control {min(times):.1f}–{max(times):.1f} ms, "
          f"{wire_bytes} notification bytes and {replies} command-reply body bytes for {len(times)} changes")
    page.close()


class MemoryPedal(EventPedal):
    def __init__(self):
        super().__init__()
        self.library_revision = 1
        self.entries = [
            (101, 1, 1, 0, 0, 2, 4972, b"SPEKTRALMASCHINE"),
            (0, 1, 1, 1, 1, 5, 15931, b"Cab A"),
            (0x4e414d32, 1, 1, 0, 0, 4, 13300, b"NAM"),
            (0x30000001, 1, 1, 0, 0, 8, 28000, b"NAM Capture"),
            (1, 1, 1, 2, 0, 1, 200, b""),
        ]
        self.usage_reads, self.removals = [], []
        self.supported, self.bad_page, self.replace_on_remove = True, False, False

    def changed(self):
        self.library_revision += 1
        self.rev += 1

    def request(self, body):
        if len(body) < 7:
            return super().request(body)
        op, _, index = struct.unpack_from("<BIH", bytes(body))
        free = 78 - sum(row[5] for row in self.entries)
        if op == 5 and body[7:] == [2]:
            self.usage_reads.append(index)
            if not self.supported:
                return [*body[:7], 5]
            revision = self.library_revision + int(self.bad_page and index > 0)
            data = struct.pack("<IBBB", revision, 78, free, index+3 if index+3<len(self.entries) else 0)
            data += b"".join(struct.pack("<IIIBBBH20s", *row[:5], 0, row[5]*3840, row[-1]) for row in self.entries[index:index+3])
            return [*body[:7], 0, *data]
        if op in (6, 14):
            key, generation = struct.unpack_from("<II", bytes(body), 7)
            entry = next(row for row in self.entries if row[0]==key and (row[3]==1)==(op==14))
            if self.replace_on_remove:
                self.replace_on_remove = False
                self.changed()
                self.entries[self.entries.index(entry)] = (*entry[:2], self.library_revision, *entry[3:-1], b"Cab Replaced")
                return [*body[:7], 5]
            assert generation == entry[2]
            self.removals.append((op, key, generation))
            self.entries.remove(entry)
            self.changed()
            return [*body[:7], 0]
        if op == 35 and index == 6:
            return [*body[:7], 0, *bytes(16)]
        reply = super().request(body)
        if op in (5, 12):
            rows = [row for row in self.entries if row[3]==(op==12)]
            data = b"".join(struct.pack("<IIIB20s", *row[:3], row[4],
                                        row[-1] + (b"\0DRV" if row[0]==101 else b"")) for row in rows[index:index+4])
            reply = [*body[:7], 0, *data]
        if op == 35 and index == 8 and len(reply) > 8:
            reply[16:24] = struct.pack("<II", self.library_revision, free*3840)
        return reply


def verify_memory(browser, bluetooth):
    pedal, errors = MemoryPedal(), []
    page = browser.new_page(viewport={"width": 320 if bluetooth else 1280, "height": 840},
                            is_mobile=bluetooth, has_touch=bluetooth)
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.route(ORIGIN+"/**", serve)
    page.route("https://raw.githubusercontent.com/**", lambda route: route.fulfill(
        body=(WEB/"modules/catalog.json").read_bytes(), content_type="application/json"))
    if bluetooth:
        page.expose_function("modelRequest", pedal.request)
        page.add_init_script("window.modern=true;("+GATT+")()")
    else:
        page.expose_function("modelWire", pedal.usb)
        page.add_init_script("("+PORTS+")()")
    page.goto(ORIGIN+"/editor.html")
    page.locator("#connect").click()
    if bluetooth:
        expect(page.locator("#state")).to_contain_text("Confirm on pedal")
        page.evaluate("window.decide(1)")
    expect(page.locator('[data-slot="0"] .tsel')).to_be_visible()
    assert not pedal.usage_reads
    page.locator("#tab-memory").click()
    tiles = page.locator("#memory-map > button")
    expect(tiles).to_have_count(6)
    micro = page.locator('#memory-map [data-kind="micro"]')
    expect(micro).to_contain_text("Micro Presets")
    micro.click()
    expect(page.locator("#memory-add")).to_be_hidden()
    expect(page.locator("#memory-remove")).to_be_hidden()
    page.keyboard.press("Escape")
    assert pedal.usage_reads == [0, 3]
    for name, value in [("used", "75.0"), ("free", "213.75")]:
        expect(page.locator("#memory-"+name)).to_have_text(value+" KiB")
    expect(page.locator(".memory-totals dt:visible")).to_have_text(["Available", "Used"])
    expect(page.locator("#memory-reserved")).to_be_hidden()
    expect(page.locator("#memory-legend")).to_have_count(0)
    free = tiles.and_(page.locator('[data-kind="free"]'))
    expect(free).to_have_css("background-color", "rgb(210, 210, 210)")
    expect(free.locator("span")).to_have_css("color", "rgb(41, 41, 41)")
    llfx = tiles.and_(page.locator('[data-kind="llfx"]'))
    expect(llfx.locator(":scope > span")).to_have_css("color", "rgb(241, 243, 245)")
    expect(llfx.locator("small")).to_have_css("color", "rgb(224, 228, 235)")
    assert llfx.evaluate("""async tile => {
      const {categoryColor}=await import('./module-library.js');
      const style=getComputedStyle(tile);
      return style.borderTopColor===categoryColor('Drive').replaceAll(' ', ', ')
        && style.backgroundColor.startsWith('color(srgb ');
    }""")
    label_metrics = llfx.locator(":scope > span").evaluate("""label => {
      const word=document.createRange();
      word.selectNodeContents(label.firstElementChild);
      return {rects:[...word.getClientRects()].map(r=>[r.width,r.height]),
        scrollWidth:label.scrollWidth, clientWidth:label.clientWidth, font:getComputedStyle(label).font,
        wrap:getComputedStyle(label).overflowWrap, space:getComputedStyle(label).whiteSpace,
        breakMode:getComputedStyle(label).wordBreak, label:label.textContent, viewport:innerWidth};
    }""")
    assert len(label_metrics["rects"]) == 1 and label_metrics["scrollWidth"] <= label_metrics["clientWidth"], label_metrics
    expect(tiles.and_(page.locator('[data-kind="nam"]'))).to_have_count(2)
    page.locator('#memory-map [data-kind="ir"]').focus()
    page.keyboard.press("Enter")
    expect(page.locator("#memory-details")).to_be_visible()
    expect(page.locator("#memory-description")).to_contain_text("Slot 0")
    expect(page.locator("#memory-description")).to_contain_text("Damaged")
    page.keyboard.press("Escape")
    expect(page.locator('#memory-map [data-kind="ir"]')).to_be_focused()
    page.locator('#memory-map [data-kind="llfx"]').click()
    page.locator("#memory-add").click()
    expect(page.locator("#add-module")).to_have_value("101")
    page.locator("#add-cancel").click()
    page.evaluate("window.previousMemoryTile=document.querySelector('#memory-map > button')")
    page.locator("#tab-memory").click()
    page.wait_for_function("""document.querySelector('#memory-map > button') &&
                              document.querySelector('#memory-map > button')===window.previousMemoryTile""")
    assert pedal.usage_reads == [0, 3], pedal.usage_reads
    pedal.rev += 1
    pedal.emit(page, bluetooth)
    page.wait_for_timeout(1100)
    assert pedal.usage_reads == [0, 3], pedal.usage_reads

    page.on("dialog", lambda dialog: dialog.accept())
    pedal.replace_on_remove = True
    page.locator('#memory-map [data-kind="ir"]').click()
    page.locator("#memory-remove").click()
    page.locator("#memory-menu").get_by_text("Delete",exact=True).click()
    expect(tiles.get_by_text("Cab Replaced")).to_be_visible()
    assert not pedal.removals
    page.locator('#memory-map [data-kind="ir"]').click()
    page.locator("#memory-remove").click()
    page.locator("#memory-menu").get_by_text("Delete",exact=True).click()
    expect(tiles).to_have_count(5)
    expect(page.locator("#memory-used")).to_have_text("56.25 KiB")
    assert pedal.removals == [(14, 0, 2)]

    if bluetooth:
        pedal.entries = [(100+i,1,1,0,0,1,500,b"Long module name") for i in range(78)]
        pedal.changed()
        pedal.emit(page, bluetooth)
        expect(tiles).to_have_count(78, timeout=15000)
        expect(page.locator("#memory-free")).to_have_text("0.0 KiB")
        assert page.locator("#memory-map").evaluate("""map => {
          const viewport = map.getBoundingClientRect();
          const boxes = [...map.children].map(tile => tile.getBoundingClientRect());
          const overlaps = (a, b) => a.left < b.right && a.right > b.left && a.top < b.bottom && a.bottom > b.top;
          return document.documentElement.scrollWidth === innerWidth && boxes.every((a,i) =>
            a.width >= 108 && a.height >= 68 && a.right <= viewport.right && a.bottom <= viewport.bottom &&
            !boxes.slice(i+1).some(b => overlaps(a,b)));
        }""")
    else:
        pedal.bad_page = True
        pedal.changed()
        pedal.emit(page, bluetooth)
        page.locator("#tab-sound").click()
        page.locator("#tab-memory").click()
        expect(page.locator("#memory-status")).to_contain_text("changed during refresh")
        expect(tiles).to_have_count(0)
        pedal.bad_page = False
        page.locator("#memory-retry").click()
        expect(tiles).to_have_count(5)
    pedal.entries = []
    pedal.changed()
    pedal.emit(page, bluetooth)
    expect(tiles).to_have_count(1)
    expect(page.locator("#memory-used")).to_have_text("0.0 KiB")
    pedal.supported = False
    page.evaluate("window.unplug()")
    expect(tiles).to_have_count(0)
    if not bluetooth:
        page.evaluate("window.plug()")
    page.locator("#connect").click()
    if bluetooth:
        expect(page.locator("#state")).to_contain_text("Confirm on pedal")
        page.evaluate("window.decide(1)")
    expect(page.locator("#memory-status")).to_contain_text("Memory directory unavailable")
    expect(page.locator("#memory-used")).to_have_text("—")
    expect(page.locator("#memory-free")).to_have_text("288.75 KiB")
    assert not errors, errors
    print(f"PASS Memory over {'BLE MTU 23' if bluetooth else 'USB'}")
    page.close()


def verify_preset_export(browser):
    class PresetPedal(EventPedal):
        def __init__(self, name):
            super().__init__()
            self.name = name.encode("ascii")
            self.file = bytearray(struct.pack("<4sI444xI", b"LLP2", 456, 0))
            for i, char in enumerate(self.name):
                self.file[61+24*i] = char
            struct.pack_into("<I", self.file, 452, crc_hqx(self.file[4:452], 0))

        def request(self, body):
            if len(body) >= 7:
                op, slot = body[0], int.from_bytes(body[5:7], "little")
                if op == 37 and slot == 256:
                    return [*body[:7], 0, *struct.pack("<BB17s", 40, 0, self.name)]
                if op == 33:
                    generation, offset = struct.unpack("<IH", bytes(body[7:]))
                    assert (slot, generation) == (0, 1)
                    return [*body[:7], 0, *self.file[offset:offset+128]]
            return super().request(body)

    for name, filename in [("Studio Clean", "Studio Clean.llp"), ("Lead/A:B", "Lead_A_B.llp"),
                           ("CON", "_CON.llp"), ("", "COMPUTE-00.llp")]:
        pedal = PresetPedal(name)
        page, errors = connect(browser, False, pedal)
        if name == "Studio Clean":
            page.set_viewport_size({"width": 390, "height": 850})
            page.get_by_text("Manage presets", exact=True).click()
        page.locator("#live-name").fill("Unsaved name")
        with page.expect_download() as downloaded:
            page.locator("#live-export").click()
        download = downloaded.value
        assert download.suggested_filename == filename, download.suggested_filename
        assert Path(download.path()).read_bytes() == pedal.file
        assert not errors, errors
        page.close()
    print("PASS saved preset names in LLP downloads, safe filenames and unnamed fallback")


def verify_smart_gate(browser, bluetooth):
    from lib6_connection import Pedal
    class GatePedal(Pedal):
        usb_routes = True
        listening = False
        def request(self, body):
            if len(body)>=7 and body[0]==9 and body[5]==3:
                return [*body[:7],0,1,3]
            if len(body)>=7 and body[0]==38 and body[5]==35:
                assert len(body)==11 and int.from_bytes(body[7:],"little")==self.rev
                self.rev+=1
                self.listening=True
                return [*body[:7],0]
            reply=super().request(body)
            if len(body)>=7 and body[0]==35 and body[5]==14 and len(reply)==140 and self.listening:
                reply[8+18]|=32
            return reply

    pedal=GatePedal(False,True,"0.9.8i")  # capability, independent of version suffix
    pedal.gate=[0,2,5,7]
    page,errors=connect(browser,bluetooth,pedal)
    if bluetooth:
        page.locator("#block .close-effect").tap()
    page.get_by_text("Smart Gate",exact=True).click()
    button=page.locator("#gate-learn")
    slider=page.locator("#live-threshold")
    expect(slider).to_have_value("4")
    expect(slider).to_have_attribute("max","73")
    expect(page.locator("#live-attack option")).to_have_text(["AUTO","0.1 ms","0.5 ms","1 ms","2 ms","4 ms","12 ms","30 ms"])
    expect(page.locator("#live-release option")).to_have_text(["AUTO","1 ms","5 ms","15 ms","40 ms","100 ms","250 ms","600 ms"])
    button.click()
    expect(button).to_have_text("LISTENING…")
    expect(button).to_be_disabled()
    pedal.listening=False
    pedal.gate[1]=26
    pedal.rev+=1
    pedal.emit(page,bluetooth)
    expect(button).to_have_text("LEARN")
    expect(slider).to_have_attribute("aria-valuetext","-83 dBFS")
    page.expose_function("gateWritten", lambda: bool(pedal.gate_writes))
    slider.press("ArrowRight")
    expect(slider).to_have_attribute("aria-valuetext","-82 dBFS")
    page.evaluate("""async () => {
        const until=performance.now()+5000;
        while (!await gateWritten() && performance.now()<until) await new Promise(r=>setTimeout(r,16));
    }""")
    expect(page.locator("#live-controls")).to_be_enabled()
    assert pedal.gate_writes==[[0,27,5,7]] and not errors,(pedal.gate_writes,errors)
    page.close()

def verify_gate(browser, bluetooth):
    pedal = EventPedal()
    pedal.gate = [1, 1, 2, 3]
    page, errors = connect(browser, bluetooth, pedal)
    page.expose_function("gateWriteCount", lambda: len(pedal.gate_writes))
    def wait_for_gate_write(count):
        page.evaluate("""async count => {
            const deadline=performance.now()+5000;
            while (await gateWriteCount()<count) {
                if (performance.now()>deadline) throw Error("No gate write");
                await new Promise(resolve=>setTimeout(resolve,16));
            }
        }""", count)
        expect(page.locator("#live-controls")).to_be_enabled()

    if bluetooth:
        page.locator("#block .close-effect").tap()
    page.get_by_text("Smart Gate", exact=True).click()
    expect(page.locator("#gate-learn")).to_be_hidden()
    expect(page.locator("#live-attack option")).to_have_count(5)
    expect(page.locator("#live-release option")).to_have_count(5)
    slider = page.get_by_role("slider", name="Threshold", exact=True)
    readout = page.locator("#live-threshold-value")
    expect(slider).to_have_value("1")
    expect(readout).to_have_text("-84 dBFS")
    slider.scroll_into_view_if_needed()
    box = slider.bounding_box()
    y = box["y"] + box["height"]/2
    if bluetooth:
        slider.tap(position={"x": box["width"] - 2, "y": box["height"]/2})
    else:
        page.mouse.move(box["x"] + box["width"]*0.06, y)
        page.mouse.down()
        page.mouse.move(box["x"] + box["width"] - 2, y, steps=10)
        expect(readout).to_have_text("-12 dBFS")
        assert pedal.gate_writes == []
        page.mouse.up()
    wait_for_gate_write(1)
    assert pedal.gate_writes == [[1, 25, 2, 3]], (
        pedal.gate_writes, pedal.ops[-12:], errors, page.locator("#sound-feedback-text").text_content()
    )
    expect(slider).to_have_attribute("aria-valuetext", "-12 dBFS")
    if bluetooth:
        slider.tap(position={"x": 2, "y": box["height"]/2})
    else:
        slider.press("Home")
    wait_for_gate_write(2)
    assert pedal.gate_writes[-1] == [1, 0, 2, 3], pedal.gate_writes
    expect(readout).to_have_text("AUTO")

    pedal.gate = [1, 2, 2, 3]
    pedal.rev += 1
    pedal.emit(page, bluetooth)
    expect(slider).to_have_value("2")
    expect(readout).to_have_text("-81 dBFS")
    assert len(pedal.gate_writes) == 2 and not errors, (pedal.gate_writes, errors)
    page.close()
    print(f"PASS noise gate slider over {'BLE' if bluetooth else 'USB'}")


def verify_report(browser):
    class Diagnostics(EventPedal):
        reads = 0
        history = False

        def request(self, body):
            if body[0] != 58:
                return super().request(body)
            if body[5:7] == [35, 0]:
                data = bytearray(136)
                data[122] = 8
                data[127] = 8
                return [*body[:7], 0, *data]
            if self.history and body[6] == 0 and 36 <= body[5] <= 43:
                data = bytearray(124)
                struct.pack_into("<I", data, 0, 100 + body[5])
                return [*body[:7], 0, *data]
            assert body[5:7] == [1, 0]
            self.reads += 1
            fields = [0]*34
            fields[4] = 100+self.reads
            if self.reads >= 7:
                fields[14] = 65536 | (131072 if self.history else 0)
            data = b"" if self.reads == 3 else struct.pack("<34I", *fields)
            return [*body[:7], 0, *data]

    pedal = Diagnostics()
    page, errors = connect(browser, False, pedal)
    page.locator("#tab-settings").click()
    page.evaluate("""() => {
      window.copies=[];
      Object.defineProperty(navigator,'clipboard',{value:{async writeText(text) {
        if (window.deny) throw new Error('denied');
        copies.push(text);
      }}});
    }""")
    button, report, message = [page.locator("#"+i) for i in ("copy-bt", "bt-report", "bt-message")]
    for count in (1, 2):
        button.evaluate("b=>{b.click(); b.click()}")
        expect(message).to_contain_text("Report copied. Read at")
        copies = page.evaluate("window.copies")
        assert pedal.reads == len(copies) == count
        assert copies[-1] == report.text_content() and f"operation {100+count}" in copies[-1]
    button.click()
    expect(message).to_contain_text("Read failed")
    expect(report).to_be_empty()
    page.evaluate("window.deny=true")
    button.click()
    expect(message).to_contain_text("Report selected")
    assert page.evaluate("getSelection().toString()") == report.text_content()
    expect(report).to_contain_text("operation 104")
    page.evaluate("""() => {
      const wire=window.modelWire;
      window.modelWire=async frame=>{
        const reply=await wire(frame);
        if (reply.length<140) return reply;
        window.modelWire=wire;
        await new Promise(resolve=>window.releaseReply=resolve);
        return reply;
      };
    }""")
    button.click()
    page.wait_for_function("!!window.releaseReply")
    expect(button).to_be_disabled()
    expect(message).to_contain_text("Reading")
    page.evaluate("window.unplug();window.releaseReply()")
    expect(message).to_contain_text("Reconnect")
    expect(report).to_be_empty()
    assert pedal.reads == 5 and page.evaluate("window.copies") == copies
    page.evaluate("window.plug();window.deny=false")
    page.locator("#connect").click()
    button.click()
    expect(message).to_contain_text("Report copied")
    expect(report).to_contain_text("operation 106")
    assert page.evaluate("window.copies") == copies+[report.text_content()]
    page.locator("#diag-scope").select_option("dma")
    page.locator("#read-bt").click()
    expect(report).to_contain_text("DMA Diagnostics")
    expect(report).to_contain_text("Editor snapshot")
    expect(report).to_contain_text("No saved rise")
    expect(report.get_by_role("region", name="DMA candidates")).to_contain_text("running")
    button.click()
    expect(message).to_contain_text("Report copied")
    copied = page.evaluate("window.copies.at(-1)")
    assert copied == report.text_content() and "Current · DMA8" in copied and "Factory VM" in copied
    assert "Last RF operation" not in copied and "Installed LLFX versions" in copied
    assert "Recent DMA decisions" not in copied
    pedal.history = True
    for scope in ("dma", "full"):
        page.locator("#diag-scope").select_option(scope)
        button.click()
        expect(report).to_contain_text("Recent DMA decisions")
        expect(message).to_contain_text("Report copied")
        copied = page.evaluate("window.copies.at(-1)")
        assert copied == report.text_content()
        assert all(f"#{serial} ·" in copied for serial in range(136, 144))
    assert not errors, errors
    page.close()
    print("PASS fresh diagnostics, double click, failed read, clipboard fallback and late reply on reconnect")


if __name__ == "__main__":
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        verify_preset_export(browser)
        verify_report(browser)
        for transport in ("USB", "BLE", "Demo"):
            verify_momentary(browser, transport)
        for bluetooth in (False, True):
            verify_controls(browser, bluetooth)
            verify_gate(browser, bluetooth)
            verify_smart_gate(browser, bluetooth)
            verify_midi(browser, bluetooth)
            verify_foot_learn(browser, bluetooth)
            verify_routes(browser, bluetooth)
            verify_sync(browser, bluetooth)
            verify(browser, bluetooth)
            verify_memory(browser, bluetooth)
        browser.close()
