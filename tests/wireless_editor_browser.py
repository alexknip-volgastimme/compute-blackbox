"""Exercise the real Chromium editor/Copilot entry points with an MTU-23 GATT peer."""
import shutil
import struct

import os
from pathlib import Path
from playwright.sync_api import expect, sync_playwright
from copilot_browser import EDITOR_CAPS, EDITOR_INFO, MIDI_SETTINGS, ORIGIN, Pedal, serve

GATT = """() => {
  const pedal=new EventTarget(), io=new EventTarget();
  pedal.id="test";pedal.name="COMPUTE-0123";
  Object.defineProperty(navigator,"requestMIDIAccess",{value:undefined});
  Object.defineProperty(navigator,"bluetooth",{value:{requestDevice:async options=>{
    if (!navigator.userActivation.isActive || options.filters[0].namePrefix!=="COMPUTE-") throw Error("chooser");
    window.choosers=(window.choosers||0)+1;
    if(window.cancelChooser) throw new DOMException("cancelled","NotFoundError");
    return pedal;
  }}});
  window.gattAttempts=0;
  const listeners=new Set();
  for (const [target,type] of [[pedal,"gattserverdisconnected"],[io,"characteristicvaluechanged"]]) {
    const add=target.addEventListener.bind(target), remove=target.removeEventListener.bind(target);
    target.addEventListener=(name,fn)=>{if (name===type) listeners.add(fn);add(name,fn);};
    target.removeEventListener=(name,fn)=>{if (name===type) listeners.delete(fn);remove(name,fn);};
  }
  window.listenerCount=()=>listeners.size;
  pedal.gatt={connected:false,async connect(){
    window.gattAttempts++;
    if (window.holdConnect) await new Promise(resolve=>window.finishConnect=resolve);
    if(window.competitor) throw new DOMException("busy","NetworkError");
    if (window.dropBeforeService) {
      window.dropBeforeService=false;
      // After connect resolves, before the service lookup starts.
      queueMicrotask(()=>queueMicrotask(()=>queueMicrotask(()=>this.disconnect())));
    }
    this.connected=true;window.readBeforeSubscribe=false;decision=serial=0;cached=null;return this;
  },
    async getPrimaryService(uuid){
      if(window.dropDiscovery) {window.dropDiscovery--;this.disconnect();return new Promise(()=>{});}
      if(window.holdDiscovery) await new Promise(resolve=>window.finishDiscovery=resolve);
      if(window.failDiscovery) {window.failDiscovery=false;throw new DOMException("Windows GATT service unavailable","NetworkError");}
      if(uuid!=="77cc0001-b177-4cb0-9e45-e681bd6a9c01") throw Error("service");
      return {getCharacteristic:async id=>{
        if(id!=="77cc0002-b177-4cb0-9e45-e681bd6a9c01") throw Error("characteristic");
        return io;
      }};
    },
    disconnect(){
      this.connected=false;
      const send=()=>pedal.dispatchEvent(new Event("gattserverdisconnected"));
      if (window.delayDisconnect) window.finishDisconnect=send;
      else send();
    }
  };
  window.unplug=()=>pedal.gatt.disconnect();
  window.pushEditorEvent=body=>{
    io.value=new DataView(Uint8Array.from([0,0,0,0,0,body.length,...body]).buffer);
    io.dispatchEvent(new Event("characteristicvaluechanged"));
  };
  let body=[], decision=0, serial=0, cached=null;
  if (window.modern) {
    io.properties={read:true};
    io.readValue=async()=>{
      if (window.refusePair) throw new DOMException("Pairing cancelled by user","NetworkError");
      if (window.holdRead) await new Promise(resolve=>window.finishRead=resolve);
      window.readBeforeSubscribe=true;
      const v=new DataView(new ArrayBuffer(6));
      v.setUint8(0,2);v.setUint8(1,window.protectedDeny ? 2 : decision);v.setUint32(2,serial,true);
      return v;
    };
    window.decide=n=>decision=n;
  }
  io.startNotifications=async()=>{
    if (window.modern && !window.readBeforeSubscribe) throw new DOMException("authentication required","NetworkError");
    if (window.failSubscribe) throw new DOMException("CCCD write rejected","NetworkError");
    return io;
  };
  io.writeValueWithResponse=async frame=>{
    if(frame.length>20) throw Error("MTU exceeded");
    const header=frame.slice(0,6);
    if(!header[4]) body=[];
    if(header[4]!==body.length) throw Error("offset");
    body.push(...frame.slice(6));
    if(body.length!==header[5]) return;
    const next=new DataView(header.buffer,header.byteOffset).getUint32(0,true);
    if (window.modern) await new Promise(resolve=>setTimeout(resolve,25));
    if (serial!==next) {cached=window.modern && body.length===1 && body[0]===1 ? [2,decision,next&255,next>>8&255,next>>16&255,next>>>24] : await modelRequest(body);serial=next;}
    if (window.dropStartup && body[0]===37) {
      window.dropStartup=false;window.retrySerial=next;return;
    }
    if (window.dropIdentity && body[0]===0) {
      window.dropIdentity=false;window.retrySerial=next;return;
    }
    if (window.retrySerial) {
      if (next!==window.retrySerial) throw Error("changed replay serial");
      window.retrySerial=0;
    }
    if (window.dropEdit && (body[0]===38 || body[0]===42)) {
      window.droppedEdits=(window.droppedEdits||0)+1;
      return;
    }
    const reply=cached;
    for(let i=0;i<reply.length;i+=14){
      header[4]=i;header[5]=reply.length;
      io.value=new DataView(Uint8Array.from([...header,...reply.slice(i,i+14)]).buffer);
      io.dispatchEvent(new Event("characteristicvaluechanged"));
    }
  };
}"""


def run():
    model = Pedal()
    authorized = False
    unchanged = []
    def request(body):
        if body == [1]:
            return [1]
        if body == [0]:
            return [0, 20, *b"BlackBox_974"]
        op, index = body[0], int.from_bytes(body[5:7], "little")
        assert op in (5, 9, 12, 35, 37, 38, 40, 42, 59), op
        status, data = 0, b""
        if op == 9:
            data = EDITOR_INFO if index else EDITOR_CAPS
        elif op == 59:
            data = bytes(12) if index else b""
        elif op == 35 and index == 11:
            data = MIDI_SETTINGS
        elif op == 35:
            assert index == 8
            if len(body) == 12:
                unchanged.append(op)
            else:
                state = bytearray(132)
                state[18], state[23], state[24], state[52], state[118] = 128, 8, 16, 50, 10
                data = state
        elif op == 37 and index == 40:
            data = bytes(56)
        elif op == 37:
            data = bytes([40])
        elif op in (40, 42):
            if op == 42 and not authorized:
                status = 18
            else:
                if op == 42:
                    model.tuner = (index & 255) == 2
                data = struct.pack("<BBbH", 2, 69, -2, 442) if model.tuner else bytes(40)
                if op == 40 and len(body) == 11:
                    checksum = 2166136261
                    for value in data:
                        checksum = ((checksum ^ value)*16777619) & 0xffffffff
                    if checksum == int.from_bytes(body[7:], "little"):
                        unchanged.append(op)
                        data = b""
        elif op == 38:
            assert index == 27 and body[11:] == [2, 1]
            status = 18
        return [*body[:7], status, *data]

    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        page = browser.new_page(viewport={"width": 360, "height": 740}, is_mobile=True, has_touch=True)
        page.route(ORIGIN+"/**", serve)
        page.route("https://raw.githubusercontent.com/**", lambda route: route.abort())
        page.expose_function("modelRequest", request)
        page.add_init_script("window.modern=true;window.dropStartup=true;("+GATT+")()")
        page.goto(ORIGIN+"/editor.html")
        expect(page.locator("#transport")).to_have_value("Bluetooth")
        page.locator("#connect").tap()
        expect(page.locator("#state")).to_have_text("Confirm on pedal")
        page.evaluate("window.decide(1)")
        expect(page.locator("#d-port")).to_have_text("COMPUTE-0123")
        assert page.evaluate("[choosers,gattAttempts,listenerCount(),retrySerial]")==[1,1,2,0]
        expect(page.locator("#live-clock")).to_have_value("1")
        expect(page.locator("#live-thru")).to_be_checked()
        expect(page.locator("#live-export")).to_be_disabled()
        page.locator("#tab-library").tap()
        expect(page.locator("#ir-install")).to_be_enabled()
        page.locator("#tab-settings").tap()
        page.wait_for_timeout(1200)
        assert 35 in unchanged
        page.locator('a[href="#copilot"]').tap()
        expect(page.locator("#cp-status")).to_contain_text("Ready · Bluetooth · COMPUTE-0123")
        page.locator("#cp-tuner").tap()
        expect(page.locator("#cp-status")).to_contain_text("Disconnected — Reconnect")
        authorized = True
        page.locator("#cp-connect").tap()
        expect(page.locator("#cp-status")).to_contain_text("Confirm on pedal")
        page.evaluate("window.decide(1)")
        expect(page.locator("#cp-status")).to_contain_text("Ready · Bluetooth")
        page.locator("#cp-tuner").tap()
        expect(page.locator("#cp-note")).to_have_text("A")
        model.tuner = False
        expect(page.locator("#cp-play")).to_be_visible()
        page.wait_for_timeout(500)
        assert 40 in unchanged
        page.evaluate("window.unplug()")
        expect(page.locator("#cp-status")).to_contain_text("Disconnected — Reconnect")
        assert page.evaluate("listenerCount()")==0
        browser.close()
    print("PASS wireless editor and Copilot without Web MIDI, authorization, state sync, tuner and disconnect")


def incremental():
    requests, writes = [], []
    rev, mask, value, scene = 1, 3, 10, 0
    slots = [101, 102]
    tuning = False

    def request(body):
        nonlocal rev, mask, value, scene, tuning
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
            if index == 6:
                data = bytes(16)
            elif len(body) == 7 or int.from_bytes(body[7:11], "little") != rev:
                data = bytearray(132)
                data[18], data[23], data[24], data[52] = 128, 8, 16, 50
                struct.pack_into("<III", data, 0, rev, 1, 1)
                data[17] = scene
                struct.pack_into("<H", data, 26 + 2 * scene, mask)
                struct.pack_into("<II", data, 53, *slots)
        elif op == 5:
            data = b"".join(struct.pack("<IIIB20s", n, 1, 1, 0, name)
                            for n, name in [(101, b"Effect A"), (102, b"Effect B")])
        elif op == 37:
            data = bytes(56) if index == 40 else struct.pack("<BB17s", 40, 0, b"Current")
        elif op == 36:
            if body[12] == 3:
                if len(body) == 19 or int.from_bytes(body[19:23], "little") != value:
                    data = struct.pack("<IIBHHB", index + 10, value, 1, value, 99, 0)
            else:
                assert body[12] == 4
                data = struct.pack("<20sBB12sHHHHBBBB", b"Effect A", 1, 0, b"Gain", 0, 99, 1, value, 0, 0, 255, 0)
        elif op == 38:
            assert int.from_bytes(body[7:11], "little") == rev
            arg = index & 0x7fff
            writes.append((arg, body[-2] if arg == 1 else body[-1]))
            rev += 1
            if arg == 2:
                mask = (mask & ~(1 << body[11])) | (body[12] << body[11])
            elif arg == 1:
                value = int.from_bytes(body[-2:], "little")
            elif arg == 4:
                assert index == 4
                slots[body[11]] = 0
                mask &= ~(1 << body[11])
                return [*body[:7], 0]
            else:
                assert arg == 7
                scene = body[-1]
            return [0, *struct.pack("<IHB", rev, mask, scene | 128), *(struct.pack("<H", value) if arg == 1 else b"")]
        elif op in (40, 42):
            if op == 42:
                tuning = (index & 255) == 2
            data = struct.pack("<BBbH", 2, 69, -2, 442) if tuning else bytes(40)
        else:
            assert op == 12, op
        return [*body[:7], 0, *data]

    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        page = browser.new_page(has_touch=True)
        errors = []
        page.on("pageerror", lambda e: errors.append(str(e)))
        page.route(ORIGIN+"/**", serve)
        catalog=(Path(__file__).resolve().parents[1]/"web/modules/catalog.json").read_bytes()
        page.route("https://raw.githubusercontent.com/**", lambda route: route.fulfill(body=catalog,content_type="application/json"))
        page.expose_function("modelRequest", request)
        page.add_init_script("window.modern=true;("+GATT+")()")
        page.goto(ORIGIN+"/editor.html")
        page.evaluate("window.cancelChooser=true")
        page.locator("#connect").click()
        expect(page.locator("#state")).to_contain_text("NotFoundError")
        assert page.evaluate("[choosers,gattAttempts,listenerCount()]")==[1,0,0]
        page.evaluate("window.cancelChooser=false;window.protectedDeny=true")
        page.locator("#connect").click()
        expect(page.locator("#state")).to_contain_text("Editor access denied on pedal")
        assert page.evaluate("[gattAttempts,listenerCount()]")==[1,0]
        page.evaluate("window.protectedDeny=false;window.refusePair=true;window.delayDisconnect=true")
        page.locator("#connect").click()
        expect(page.locator("#state")).to_contain_text("Pairing cancelled by user")
        assert page.evaluate("gattAttempts")==2
        page.evaluate("window.refusePair=false;window.delayDisconnect=false;window.holdRead=true")
        page.locator("#connect").click()
        expect(page.locator("#state")).to_contain_text("Finishing previous")
        assert page.evaluate("gattAttempts")==2
        page.evaluate("finishDisconnect()")
        page.wait_for_function("!!window.finishRead")
        page.evaluate("unplug()")
        expect(page.locator("#state")).to_contain_text("Disconnected")
        page.evaluate("window.holdRead=false;window.holdConnect=true")
        page.locator("#connect").click()
        expect(page.locator("#state")).to_contain_text("Finishing previous")
        assert page.evaluate("gattAttempts")==3
        page.evaluate("finishRead()")
        page.wait_for_function("!!window.finishConnect")
        page.evaluate("unplug()")
        expect(page.locator("#state")).to_contain_text("Disconnected")
        page.evaluate("window.finishDisconnect=null;window.delayDisconnect=true;window.holdConnect=false")
        page.locator("#connect").click()
        expect(page.locator("#state")).to_contain_text("Finishing previous")
        page.evaluate("finishConnect()")
        page.wait_for_function("!!window.finishDisconnect")
        assert page.evaluate("gattAttempts")==4
        page.evaluate("window.competitor=true;window.delayDisconnect=false;finishDisconnect()")
        expect(page.locator("#state")).to_contain_text("Connecting — NetworkError · busy")
        page.evaluate("window.competitor=false;window.failSubscribe=true")
        page.locator("#connect").click()
        expect(page.locator("#state")).to_contain_text("Subscribing to notifications — NetworkError · CCCD write rejected")
        page.evaluate("window.failSubscribe=false;window.failDiscovery=true;window.dropIdentity=true")
        page.locator("#connect").click()
        expect(page.locator("#state")).to_have_text("Confirm on pedal")
        attempts=page.evaluate("gattAttempts")
        assert attempts==7 and page.evaluate("retrySerial")==0
        page.evaluate("decide(2)")
        expect(page.locator("#state")).to_contain_text("denied")
        assert page.evaluate("[gattAttempts,listenerCount()]")==[attempts,0]
        page.locator("#connect").click()
        expect(page.locator("#state")).to_have_text("Confirm on pedal")
        page.evaluate("decide(1)")
        expect(page.locator("#state")).to_contain_text("Ready · Bluetooth")
        page.locator("#tab-settings").click()
        page.locator("#connection-log summary").click()
        text=page.locator("#connection-text").input_value()
        for item in ["#1 ", "Pairing cancelled by user", "NetworkError", "GATT service unavailable",
                     "replay op 0 serial 1", "Authorization · allowed", "Synchronizing ·", "Connected"]:
            assert item in text, item
        page.evaluate("Object.defineProperty(navigator,'clipboard',{value:{writeText:async t=>window.copied=t}})")
        page.locator("#copy-connection").click()
        assert page.evaluate("window.copied")==text
        page.locator("#tab-sound").click()
        knob = page.get_by_role("spinbutton", name="Gain value")
        expect(knob).to_have_value("10")
        expect(page.locator(".package-row")).to_have_count(0)
        # On desktop the action strip is always open and its summary is hidden.
        expect(page.locator("#live-copy")).to_be_visible()
        desktop = page.viewport_size
        page.set_viewport_size({"width":390, "height":844})
        expect(page.locator("#live-copy")).to_be_hidden()
        page.locator("#preset-actions > summary").click()
        page.locator("#live-copy").click()
        expect(page.locator("#save-as-target option")).to_have_count(39)
        page.locator("#save-as-target").select_option("3")
        expect(page.locator("#save-as-write")).to_have_text("Save")
        page.locator("#save-as-cancel").click()
        page.locator("#preset-actions > summary").click()
        expect(page.locator("#live-copy")).to_be_hidden()
        page.set_viewport_size(desktop)
        page.locator("#tab-library").click()
        page.locator("#library-search").fill("KENTAUR")
        expect(page.locator(".package-row:visible")).to_have_count(1)
        page.locator("#library-search").fill("")
        page.locator("#tab-sound").click()
        page.get_by_text("+ ADD FX",exact=True).click()
        page.wait_for_timeout(300)
        assert page.locator("#add-dialog").evaluate("el=>el.open"), page.locator("#library-status").inner_text()
        assert not errors, errors
        expect(page.locator("#add-results .add-result")).to_have_count(3)
        expect(page.locator("#add-results .add-result").filter(has_text="SPLIT")).to_have_count(1)
        expect(page.locator("#add-apply")).to_be_disabled()
        page.locator("#add-search").fill("Effect B")
        expect(page.locator("#add-results .add-result")).to_have_count(1)
        expect(page.locator("#add-apply")).to_be_disabled()
        page.locator("#add-results .add-result").click()
        expect(page.locator("#add-apply")).to_be_enabled()
        page.keyboard.press("Escape")
        expect(page.locator("#add-dialog")).to_be_hidden()
        page.get_by_text("+ ADD FX",exact=True).click()
        expect(page.locator("#add-apply")).to_be_disabled()
        page.locator("#add-cancel").click()
        output=os.environ.get("COMPUTE_SCREENSHOTS")
        for width,height in [(1920,1080),(1366,768),(1024,768),(768,1024),(390,844),(360,800),(844,390)]:
            page.set_viewport_size({"width":width,"height":height})
            assert page.evaluate("document.documentElement.scrollWidth <= document.documentElement.clientWidth"), (width,height,"sound")
            if output and width in (1920,390):
                page.screenshot(path=str(Path(output)/f"sound-{width}.png"),full_page=True)
            if width == 390:
                page.locator(".tile.sel .tsel").click()
                expect(page.locator("body")).to_have_class("inspecting")
                if output:
                    page.screenshot(path=str(Path(output)/"sound-mobile-effect.png"))
                actions=page.locator(".effect-actions-toggle")
                expect(page.locator(".block-actions")).to_be_hidden()
                actions.click()
                expect(page.locator(".block-actions")).to_be_visible()
                expect(page.locator(".block-actions").get_by_role("button", name="Remove", exact=True)).to_be_visible()
                actions.click()
                page.locator(".close-effect").click()
                assert "inspecting" not in page.locator("body").get_attribute("class")
            page.locator("#tab-library").click()
            assert page.evaluate("document.documentElement.scrollWidth <= document.documentElement.clientWidth"), (width,height,"library")
            if output and width in (1920,390):
                page.screenshot(path=str(Path(output)/f"library-{width}.png"),full_page=True)
            page.locator("#tab-sound").click()
        page.set_viewport_size({"width":1280,"height":720})
        assert all(i == 0 for op, i, mode in requests if op == 36)
        requests.clear()
        power = page.locator('[data-slot="0"] .pw')
        power.click()
        expect(power).to_have_text("BYPASS")
        expect(page.locator("#edit-timing")).to_contain_text("Total")
        print("Chromium MTU 23 bypass:", page.locator("#edit-timing").inner_text())
        page.wait_for_timeout(450)
        assert not any(op in (5, 12, 36, 37) for op, _, _ in requests), requests
        knob.evaluate("""el=>{for(let n=11;n<=16;n++){el.value=n;el.dispatchEvent(new Event('change'));}}""")
        page.wait_for_function("document.querySelector('#block [aria-busy]')===null")
        expect(knob).to_have_value("16")
        assert [v for op, v in writes if op == 1] == [16], writes
        writes.clear()
        page.evaluate("""async () => {
          const slider=document.querySelector('#block input[type=range]');
          window.testRange=slider;
          slider.dispatchEvent(new PointerEvent('pointerdown', {bubbles:true}));
          for(let n=20;n<=60;n++) {
            slider.value=n; slider.dispatchEvent(new Event('input',{bubbles:true}));
            await new Promise(resolve=>setTimeout(resolve,8));
          }
        }""")
        before_release=[v for op,v in writes if op == 1]
        assert len(before_release)>=2 and len(before_release)<41, before_release
        assert page.evaluate("window.testRange===document.querySelector('#block input[type=range]')")
        assert page.evaluate("window.testRange.value") == "60"
        page.evaluate("window.testRange.dispatchEvent(new Event('change',{bubbles:true}))")
        page.wait_for_function("document.querySelector('#block [aria-busy]')===null")
        assert [v for op,v in writes if op == 1][-1] == 60, writes
        print("Continuous mock edits before release:", len(before_release), "of 41 inputs; final value confirmed")
        rev += 1
        value = 24
        expect(knob).to_have_value("24")
        assert all(mode != 4 for op, _, mode in requests if op == 36)
        page.locator("#live-scenes button").nth(2).click()
        expect(page.locator("#live-scenes button").nth(2)).to_have_attribute("aria-pressed", "true")
        page.evaluate("window.dropEdit=true")
        power.click()
        expect(page.locator("#library-status")).to_contain_text("timed out")
        expect(power).to_have_text("ON")
        assert sum(op == 2 for op, _ in writes) == 1
        assert page.evaluate("droppedEdits")==1
        page.evaluate("window.dropEdit=false")
        page.evaluate("unplug()")
        expect(page.locator("#state")).to_have_text("Disconnected — Reconnect")
        requests.clear()
        selections = page.evaluate("window.choosers")
        attempts = page.evaluate("gattAttempts")
        page.evaluate("window.dropBeforeService=true;window.dropDiscovery=1")
        page.locator("#connect").click()
        expect(page.locator("#state")).to_contain_text("Discovering services — Disconnected")
        assert page.evaluate("[gattAttempts,listenerCount()]")==[attempts+2,0]
        page.evaluate("window.holdDiscovery=true;window.delayDisconnect=true")
        page.locator("#connect").click()
        expect(page.locator("#state")).to_contain_text("Editor service discovery timed out",timeout=13000)
        page.evaluate("window.holdDiscovery=false;window.dropDiscovery=1;window.delayDisconnect=false")
        page.locator("#connect").click()
        expect(page.locator("#state")).to_contain_text("Finishing previous")
        assert page.evaluate("gattAttempts")==attempts+3
        page.evaluate("finishDisconnect()")
        expect(page.locator("#state")).to_have_text("Confirm on pedal")
        assert page.evaluate("[gattAttempts,listenerCount()]")==[attempts+5,2]
        page.evaluate("finishDiscovery()")
        assert page.evaluate("listenerCount()")==2
        page.evaluate("decide(1)")
        expect(knob).to_have_value("24")
        assert page.evaluate("window.choosers") == selections
        assert not any(op in (5, 12, 37) or (op == 36 and mode == 4) for op, _, mode in requests)
        page.get_by_role("link", name="Copilot", exact=True).click()
        expect(page.locator("#cp-status")).to_contain_text("Ready · Bluetooth")
        page.locator('#copilot a[href="#sound"]').click()
        expect(page.locator("#connect")).to_have_text("Disconnect")
        page.locator("#connect").click()
        expect(page.locator("#connect")).to_have_text("Connect")
        page.locator("#connect").click()
        expect(page.locator("#state")).to_have_text("Confirm on pedal")
        page.evaluate("decide(1)")
        expect(page.locator("#state")).to_contain_text("Ready · Bluetooth")
        page.set_viewport_size({"width": 360, "height": 800})
        remove = page.get_by_role("button", name="Remove Effect B from slot 2")
        bounds = remove.bounding_box()
        assert bounds["width"] >= 44 and bounds["height"] >= 44, bounds
        power_b = page.locator('[data-slot="1"] .pw').bounding_box()
        assert power_b["x"] + power_b["width"] <= bounds["x"]
        remove.tap()
        expect(remove).to_have_count(0)
        expect(page.get_by_role("button", name="Remove Effect A from slot 1")).to_be_visible()
        assert writes.count((4, 1)) == 1
        page.get_by_text("+ ADD FX", exact=True).tap()
        expect(page.locator("#add-results")).to_contain_text("EFFECT B")
        page.locator("#add-cancel").tap()
        page.get_by_role("link", name="Copilot", exact=True).click()
        expect(page.locator("#cp-status")).to_contain_text("Ready · Bluetooth")
        page.evaluate("window.dropEdit=true")
        page.locator("#cp-tuner").click()
        expect(page.locator("#cp-note")).to_have_text("A")
        assert sum(op == 42 for op, _, _ in requests) == 1
        assert page.evaluate("droppedEdits")==2
        page.evaluate("unplug()")
        expect(page.locator("#cp-status")).to_have_text("Disconnected — Reconnect")
        assert not errors, errors
        browser.close()
    print("PASS Allow/Deny, local edits, parameter coalescing, physical changes, lost ACK, replay and reconnect")


if __name__ == "__main__":
    run()
    incremental()
