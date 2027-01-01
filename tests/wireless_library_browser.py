"""Exercise the published Library UI over the production Web Bluetooth client."""
import json
import shutil
import struct
from time import perf_counter, sleep

from playwright.sync_api import expect, sync_playwright
from copilot_browser import ORIGIN, WEB, serve
from editor_events_browser import EventPedal
from wireless_editor_browser import GATT


class LibraryPedal(EventPedal):
    def __init__(self):
        super().__init__()
        self.supported = True
        self.pending = None
        self.delay_write = False
        self.modules, self.ir = {}, {}
        self.completed = []
        self.maintenance_caps = 0
        self.maintenance_token = None
        self.maintenance_commands = []

    def request(self, body):
        if len(body) < 7:
            return super().request(body)
        op, token, arg = struct.unpack_from("<BIH", bytes(body))
        data = b""
        if op == 9 and arg == 2:
            # Advertise LLFX UI 2 and the NAM EQ execution profile.
            data = bytes([1, 132 if self.supported else 0])
        elif op == 9 and arg == 3:
            data = bytes([1, self.maintenance_caps])
        elif op == 69:
            assert self.maintenance_caps & 4 and len(body) == 7
            self.maintenance_commands.append(arg)
            if arg == 0:
                assert self.maintenance_token is None
                self.maintenance_token = token
            else:
                assert arg == 1 and self.maintenance_token == token
                self.maintenance_token = None
        elif op == 9:
            reply = super().request(body)
            if arg == 0 and not self.supported:
                reply[14] &= ~4
            return reply
        elif op in (5, 12):
            table = self.modules if op == 5 else self.ir
            data = b"".join(struct.pack("<IIIB20s", key, ver, gen, 0, name)
                            for key, (ver, gen, name) in list(table.items())[arg:arg+4])
        elif op in (1, 2, 4, 6, 11, 14, 60):
            assert self.supported
            if op == 1:
                assert self.pending is None and body[7:] == [0, 0]
                self.pending = (token, arg, bytearray(), perf_counter())
            elif op == 60:
                self.pending = None
            elif op in (6, 14):
                key, generation = struct.unpack_from("<II", bytes(body), 7)
                table = self.modules if op == 6 else self.ir
                assert table[key][1] == generation
                del table[key]
                self.rev += 1
            else:
                owner, length, staged, start = self.pending
                assert owner == token
                if op == 2:
                    if self.delay_write:
                        sleep(0.015)
                    assert arg == len(staged) and 0 < len(body)-7 <= 63
                    staged.extend(body[7:])
                else:
                    assert len(staged) == length == arg
                    self.completed.append((len(staged), perf_counter()-start))
                    self.rev += 1
                    if op == 4:
                        key, version = struct.unpack_from("<II", staged, 12)
                        self.modules[key] = (version, self.rev, staged[40:60])
                    else:
                        key, = struct.unpack_from("<H", staged, 6)
                        self.ir[key] = (1, self.rev, staged[20:40])
                    self.pending = None
        else:
            assert self.pending is None or op in (35, 36, 37, 39)
            result = super().request(body)
            if op == 35 and arg == 8 and len(result) > 16:
                result[16:20] = struct.pack("<I", self.rev)
            return result
        return [*body[:7], 0, *data]


def run(browser, supported):
    pedal = LibraryPedal()
    pedal.supported = supported
    errors = []
    page = browser.new_page()
    page.on("pageerror", lambda error: errors.append(str(error)))
    page.route(ORIGIN+"/**", serve)
    events = []
    def telemetry(route):
        assert route.request.method == "POST", "Statistics should not use preflight"
        assert route.request.headers["content-type"] == "text/plain;charset=UTF-8"
        events.append(route.request.post_data_json)
        route.fulfill(status=204, headers={"Access-Control-Allow-Origin": ORIGIN})
    page.route("https://compute-telemetry.kraftknip-dde.workers.dev/**", telemetry)
    catalog = (WEB/"compat/abi14/catalog.json").read_bytes()
    kentaur = next(row for row in json.loads(catalog)["modules"] if row["name"]=="KENTAUR")
    def github(route):
        if route.request.url.split("?")[0].endswith(kentaur["file"]):
            route.fulfill(body=(WEB/"modules"/kentaur["file"]).read_bytes())
        else:
            route.fulfill(body=catalog, content_type="application/json")
    page.route("https://raw.githubusercontent.com/**", github)
    page.expose_function("modelRequest", pedal.request)
    page.add_init_script("window.modern=true;("+GATT+")()")
    page.goto(ORIGIN+"/editor.html")
    page.locator("#transport").select_option("Bluetooth")
    page.locator("#connect").click()
    expect(page.locator("#state")).to_contain_text("Confirm on pedal")
    page.evaluate("window.decide(1)")
    expect(page.locator("#state")).to_contain_text("Ready")
    page.locator("#tab-library").click()
    if not supported:
        expect(page.locator("#library-local")).to_be_disabled()
        expect(page.locator("#library-update-all")).to_be_disabled()
        expect(page.locator("#ir-install")).to_be_disabled()
        page.close()
        return
    page.get_by_text("Import LLFX / NAM", exact=True).click()
    page.locator("#library-file").set_input_files(WEB/"modules/pedal-effects-v1/NAM-DUAL.llfx")
    page.locator("#library-local").click()
    page.wait_for_function("document.querySelector('#library-local').disabled")
    expect(page.locator("#library-local")).to_be_enabled(timeout=20000)
    nam, = pedal.modules
    current = pedal.modules[nam]
    nam_row = next(row for row in json.loads(catalog)["modules"] if row["name"]=="NAM")
    assert (nam, current[0]) == (nam_row["id"], nam_row["version"])
    # Replacing an old bank in place would break its Micro Preset CRCs.
    pedal.modules[nam] = (2, *current[1:])
    pedal.rev += 1
    expect(page.locator("#library-update-all")).to_have_text("Update all (1)")
    warnings = []
    def cancel(dialog):
        warnings.append(dialog.message)
        dialog.dismiss()
    page.once("dialog", cancel)
    page.locator("#library-file").set_input_files(WEB/"modules/pedal-effects-v1/NAM-DUAL.llfx")
    page.locator("#library-local").click()
    expect(page.locator("#library-status")).to_contain_text("NAM replacement cancelled")
    assert "Micro Presets" in warnings[0] and pedal.modules[nam][0] == 2 and pedal.pending is None
    pedal.modules[nam] = current
    pedal.rev += 1
    expect(page.locator("#library-update-all")).not_to_have_text("Update all (1)")
    page.locator("#library-search").fill("KENTAUR")
    row=page.locator(".package-row:visible").filter(has_text="KENTAUR")
    row.get_by_role("button", name="Install", exact=True).click()
    expect(page.locator("#library-status")).to_contain_text("KENTAUR installed")
    key=kentaur["id"]
    version, generation, name=pedal.modules[key]
    pedal.modules[key]=(version-1,generation,name)
    pedal.rev+=1
    expect(page.locator("#library-update-all")).to_have_text("Update all (1)")
    page.locator("#library-update-all").click()
    expect(page.locator("#library-status")).to_contain_text("Updated 1 of 1 modules.")
    status = page.locator("#library-status")
    assert status.inner_text().splitlines() == ["Updated 1 of 1 modules.", f"• KENTAUR v{version}"]
    assert pedal.modules[key][0]==version
    prompts = []
    def accept(dialog):
        prompts.append(dialog.message)
        dialog.accept()
    page.on("dialog", accept)
    row.get_by_text("Details", exact=True).click()
    row.get_by_role("button",name="Uninstall",exact=True).click()
    expect(page.locator("#library-status")).to_contain_text("KENTAUR uninstalled")
    assert key not in pedal.modules
    page.locator("#ir-source").locator("xpath=ancestor::details/summary").click()
    page.locator("#ir-source").select_option("local")
    page.locator("#ir-file").set_input_files(WEB/"modules/pedal-effects-v1/ir/1960A.llir")
    pedal.delay_write = True
    page.locator("#ir-install").click()
    expect(page.locator("#library-status")).to_contain_text("Transferring")
    page.locator("#library-cancel").click()
    expect(page.locator("#library-status")).to_contain_text("Transfer cancelled")
    expect(page.locator("#ir-install")).to_be_enabled()
    assert pedal.pending is None and not pedal.ir
    pedal.delay_write = False
    page.locator("#ir-install").click()
    expect(page.locator("#library-status")).to_contain_text("IR installed", timeout=25000)
    assert len(pedal.ir)==1
    page.locator("#ir-remove").click()
    expect(page.locator("#ir-empty")).to_be_visible()
    page.locator("#ir-source").select_option("Atlanta")
    expect(page.locator("#ir-wav-slot")).to_be_visible()
    expect(page.locator("#ir-length")).to_be_hidden()
    page.locator("#ir-wav-slot").select_option("7")
    page.locator("#ir-install").click()
    expect(page.locator("#library-status")).to_contain_text("IR installed in slot 7", timeout=25000)
    assert set(pedal.ir) == {7}
    page.locator("#ir-source").select_option("212modern")
    assert page.locator("#ir-wav-slot").input_value() == "7"
    page.locator("#ir-install").click()
    expect(page.locator("#ir-install")).to_be_enabled(timeout=25000)
    expect(page.locator("#library-status")).to_contain_text("IR installed in slot 7", timeout=25000)
    assert prompts[-1].startswith("Replace ATLANTA in IR slot 7?")
    assert set(pedal.ir) == {7} and pedal.ir[7][2].startswith(b"212modern")
    page.locator("#ir-remove").click()
    expect(page.locator("#ir-empty")).to_be_visible()
    assert not pedal.ir and not errors, errors
    assert [event["type"] for event in events] == ["llfx_install", "llfx_install", "llfx_update"]
    assert {(e["module"], e["version"]) for e in events[1:]} == {(f"0x{key:08x}", str(version))}
    assert len({e["id"] for e in events}) == 3
    for size, seconds in pedal.completed:
        print(f"MTU 23 mock: {size} bytes, {seconds:.2f} s, {size/seconds/1024:.1f} KiB/s")
    page.close()


def maintenance(browser):
    pedal = LibraryPedal()
    page = browser.new_page()
    page.route(ORIGIN+"/**", serve)
    page.expose_function("modelRequest", pedal.request)
    page.add_init_script("window.modern=true;("+GATT+")()")
    page.goto(ORIGIN+"/editor.html")
    for capable in [False, True]:
        pedal.maintenance_caps = 4 if capable else 0
        result = page.evaluate("""async () => {
          const {connectBluetooth}=await import("./bluetooth-editor.js?v=lib6-1");
          const {editorExtensions,withMaintenanceMute}=await import("./llfx.js?v=lib6-1");
          const session=await connectBluetooth(()=>{},stage=>{
            if(stage==="Confirm on pedal")window.decide(1);
          });
          try {
            const flags=await editorExtensions(session.link);
            return await withMaintenanceMute(session.link,flags&4,async ()=>{
              if(flags&4) throw Error("Cancelled during Bluetooth read");
              return "legacy";
            }).catch(error=>error.message);
          } finally {session.disconnect();}
        }""")
        assert result == ("Cancelled during Bluetooth read" if capable else "legacy"), result
        assert pedal.maintenance_token is None
        assert pedal.maintenance_commands == ([0, 1] if capable else [])
    page.close()
    print("PASS maintenance capability and BEGIN/END through fragmented Web Bluetooth after cancellation")


if __name__=="__main__":
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        maintenance(browser)
        run(browser, False)
        run(browser, True)
        browser.close()
        print("PASS BLE Library UI enables transfers with the capability and keeps restricted connections read-only")
