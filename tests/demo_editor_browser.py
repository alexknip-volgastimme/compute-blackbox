"""Demo editor regression: genuine LLFX metadata, zero hardware access."""
from pathlib import Path
import json
import shutil
from urllib.parse import parse_qs, urlencode, urlparse
from playwright.sync_api import expect, sync_playwright
from copilot_browser import ORIGIN, WEB, serve

def check_dsp_limit(page):
    latency, limit = page.locator("#live-latency"), page.locator("#live-limit")
    override, apply = page.locator("#latency-override"), page.locator("#live-set-latency")

    def set_override(value):
        page.locator("#tab-settings").click()
        override.select_option(value)
        expect(override).to_have_value(value)
        page.locator("#tab-sound").click()

    page.get_by_text("Base latency", exact=True).click()
    expect(latency).to_have_value("0")
    expect(limit).to_be_disabled()
    latency.select_option("1")
    expect(limit).to_be_enabled()
    limit.fill("73")
    apply.click()
    expect(apply).to_be_enabled()
    set_override("1")  # AUTO SAFE overrides a fixed preset.
    expect(limit).to_be_disabled()
    expect(limit).to_have_value("73")
    latency.select_option("2")
    expect(limit).to_be_disabled()
    set_override("0")
    expect(limit).to_be_enabled()
    limit.fill("95")  # An invalid pending FIXED edit must not block MINIMAL.
    latency.select_option("0")
    expect(limit).to_be_disabled()
    expect(limit).to_have_value("73")
    apply.click()
    expect(apply).to_be_enabled()
    set_override("2")  # Global FIXED overrides MINIMAL.
    expect(latency).to_have_value("0")
    expect(limit).to_be_enabled()
    expect(limit).to_have_value("73")


def check_scene_colors(browser):
    page = browser.new_page(viewport={"width":1280, "height":900}, has_touch=True)
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.on("dialog", lambda d: (errors.append(d.message), d.dismiss()))
    page.route("**/*", lambda route: serve(route) if route.request.url.startswith(ORIGIN+"/") else route.abort())
    page.goto(ORIGIN+"/demo.html")
    scenes = page.locator("#live-scenes button")
    popup = page.locator("#demo-colors")
    status = page.locator("#live-status")
    chip = page.locator("#demo-preset-color")
    expect(status).to_contain_text("Clean Space")
    expect(chip).to_have_attribute("title", "Preset color · Yellow")
    expect(popup).to_be_hidden()
    scenes.nth(1).click()
    expect(scenes.nth(1)).to_have_attribute("aria-pressed","true")
    expect(popup).to_be_hidden()
    scenes.nth(1).click()
    expect(popup.locator("button:visible")).to_have_count(16)
    page.keyboard.press("Escape")
    expect(popup).to_be_hidden()
    expect(status).not_to_contain_text("*")
    values = []
    for i, color in enumerate(["Mint","Pink","Silver","Coral"]):
        if i==2:
            page.set_viewport_size({"width":320,"height":800})
        scene = scenes.nth(i)
        scene.tap()
        expect(scene).to_have_attribute("aria-pressed","true")
        scene.tap()
        expect(popup.locator("button:visible")).to_have_count(16)
        assert popup.locator("button").evaluate_all("bs=>new Set(bs.map(b=>b.offsetTop)).size")==2
        swatch = popup.get_by_role("button", name=color, exact=True)
        values.append(swatch.evaluate("b=>getComputedStyle(b).backgroundColor"))
        swatch.tap()
        expect(popup).to_be_hidden()
        expect(scene).to_have_css("background-color",values[i])
        expect(status).to_contain_text("*")
    expect(chip).to_have_attribute("title","Preset color · Yellow")
    page.locator("#live-presets").select_option("1")
    question = page.locator("#demo-question")
    expect(question).to_contain_text("Discard unsaved changes")
    question.get_by_text("Cancel").tap()
    expect(page.locator("#live-presets")).to_have_value("0")
    page.locator("#live-save").tap()
    expect(status).not_to_contain_text("*")
    page.locator("#live-presets").select_option("1")
    expect(status).to_contain_text("Drive")
    page.locator("#live-presets").select_option("0")
    expect(status).to_contain_text("Clean Space")
    for i, value in enumerate(values):
        expect(scenes.nth(i)).to_have_css("border-bottom-color",value)
    page.goto(ORIGIN+"/editor.html")
    expect(page.locator("#demo-preset-color")).to_have_count(0)
    expect(page.locator("#preset-color")).not_to_have_attribute("hidden","")
    assert not errors, errors
    page.close()
    print("PASS scene and preset colors, two rows of eight, dismiss, dirty guard, save and recall")


def check_preset_management(browser):
    page = browser.new_page(viewport={"width": 1280, "height": 900}, has_touch=True)
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    page.route("**/*", lambda route: serve(route) if route.request.url.startswith(ORIGIN+"/") else route.abort())
    page.goto(ORIGIN+"/demo.html")
    expect(page.locator("#live-status")).to_contain_text("Clean Space")

    name = page.locator("#live-name")
    search = page.locator("#preset-search")
    names = page.locator("#live-preset-list")
    expect(name).to_have_value("Clean Space")
    expect(page.locator("#live-rename")).to_have_count(0)
    order = ["#banks summary", "#open-manage-presets", "#live-name",
             "#live-preset-list", "#preset-save", "#live-export", "#preset-search"]
    positions = [page.locator(selector).bounding_box()["y"] for selector in order]
    assert all(a < b for a,b in zip(positions, positions[1:]))
    search.fill("Drive")
    expect(names.get_by_role("button")).to_have_count(1)
    search.clear()
    empty = names.get_by_text("13 · Empty")
    empty.click()
    empty.hover()
    expect(empty).to_have_css("background-color", page.locator("#preset-save").evaluate(
        "b => getComputedStyle(b).backgroundColor"))
    names.get_by_text("00 · Clean Space").press("Enter")
    expect(page.locator("#live-presets")).to_have_value("0")

    # Renaming another row does not recall it or discard the live sound.
    bpm = page.locator("#live-bpm")
    bpm.fill("147")
    bpm.press("Tab")
    expect(page.locator("#live-status")).to_contain_text("*")
    other = names.get_by_role("button").nth(1)
    other.dblclick()
    textbox = page.get_by_role("textbox", name="Preset name")
    names.get_by_text("02 · Spectral Fork").dblclick()
    expect(textbox).to_have_value("Spectral Fork")
    expect(page.get_by_role("button", name="Save preset name")).to_have_count(0)
    textbox.fill("Cancelled")
    textbox.press("Escape")
    expect(textbox).to_have_count(0)
    expect(page.locator("#live-presets")).to_have_value("0")
    expect(names.get_by_text("02 · Spectral Fork")).to_be_visible()
    other.dblclick()
    textbox.fill("Alternate")
    textbox.press("Enter")
    expect(names.get_by_text("01 · Alternate")).to_be_visible()
    expect(page.locator("#live-status")).to_contain_text("Preset 00*")
    expect(bpm).to_have_value("147")

    page.set_viewport_size({"width": 390, "height": 844})
    expect(name).to_be_visible()
    name.fill("Rejected")
    name.press("Escape")
    expect(name).to_have_value("Clean Space")
    name.fill("Lead")
    name.press("Enter")
    expect(page.locator("#live-status")).to_contain_text("Lead")
    expect(names.get_by_text("00 · Lead")).to_have_count(1)
    page.get_by_role("button", name="Rename current preset").tap()
    textbox.fill("Main")
    page.locator(".presets h2").tap()
    expect(name).to_have_value("Main")
    expect(textbox).to_have_count(0)
    expect(page.locator("#live-status")).to_contain_text("Main")
    expect(page.locator("#live-status")).to_contain_text("*")
    expect(bpm).to_have_value("147")
    manage = page.locator("#open-manage-presets")
    dialog = page.locator("#manage-presets")
    slots = dialog.locator(".manage-preset-slot")
    target = dialog.get_by_role("combobox", name="Move to slot")
    apply = dialog.get_by_role("button", name="Apply", exact=True)
    cancel = dialog.get_by_role("button", name="Cancel", exact=True)
    manage.tap()
    expect(slots).to_have_count(40)
    slots.nth(0).get_by_role("checkbox").check()
    target.select_option("39")
    apply.tap()
    expect(dialog.get_by_role("status")).to_contain_text("Save or discard")
    cancel.tap()
    expect(names.get_by_text("00 · Main")).to_have_count(1)
    page.locator("#live-save").tap()
    expect(page.locator("#live-status")).not_to_contain_text("*")

    # Touch-only destination, rename, duplicate and multi-delete. Cancel
    # discards all operations before a second session applies changes.
    manage.tap()
    expect(slots).to_have_count(40)
    slots.nth(1).get_by_role("checkbox").check()
    dialog.get_by_role("button", name="Rename", exact=True).tap()
    textbox.fill("Local only")
    textbox.press("Enter")
    expect(slots.nth(1)).to_contain_text("Local only")
    dialog.get_by_role("button", name="Duplicate", exact=True).tap()
    expect(slots.filter(has_text="Local only")).to_have_count(2)
    slots.nth(1).get_by_role("checkbox").check()
    dialog.get_by_role("button", name="Delete selected").tap()
    expect(slots.filter(has_text="Local only")).to_have_count(0)
    cancel.tap()

    page.set_viewport_size({"width": 1280, "height": 900})
    page.locator("#live-scenes").get_by_role("button", name="C", exact=True).click()
    expect(page.locator("#live-scenes").get_by_role("button", name="C", exact=True)).to_have_attribute("aria-pressed", "true")
    manage.click()
    expect(slots.nth(1)).to_contain_text("Alternate")
    first = slots.nth(0).get_by_role("button")
    first.drag_to(slots.nth(1), target_position={"x": 150, "y": 12})
    expect(slots.nth(0)).to_contain_text("Alternate")
    expect(slots.nth(1)).to_contain_text("Main")
    slots.nth(1).get_by_role("checkbox").check()
    target.select_option("39")
    expect(slots.nth(39)).to_contain_text("Main")
    dialog.get_by_role("button", name="Compact").click()
    occupied = slots.filter(has_not_text="Empty")
    expect(occupied.last).to_contain_text("Main")
    moved_slot = occupied.last.get_attribute("data-slot")
    apply.click()
    expect(dialog).to_be_hidden()
    expect(page.locator("#live-status")).to_contain_text(f"Preset {int(moved_slot):02d} · Main")
    expect(page.locator("#live-scenes").get_by_role("button", name="C", exact=True)).to_have_attribute("aria-pressed", "true")

    # Simulate a lost acknowledgement after a real demo write. Reopen
    # the manager and use its format-checked .llb to recover in place.
    page.evaluate("""async () => {
        const {DemoPedal} = await import('./demo-pedal.js?v=lib6-1');
        const exchange = DemoPedal.prototype.exchange;
        DemoPedal.prototype.exchange = function(header,data) {
            const reply = exchange.call(this,header,data);
            if (header[0]===52 && !window.interruptedBankWrite) {
                window.interruptedBankWrite=true;
                throw Error('Connection interrupted');
            }
            return reply;
        };
    }""")
    manage.click()
    expect(slots.nth(0)).to_contain_text("Alternate")
    slots.nth(0).get_by_role("checkbox").check()
    target.select_option("39")
    apply.click()
    expect(dialog.get_by_role("status")).to_contain_text("Connection interrupted")
    cancel.click()
    manage.click()
    expect(dialog.get_by_role("status")).to_contain_text("may be incomplete")
    with page.expect_download() as downloaded:
        dialog.get_by_role("button", name="Download original .llb").click()
    saved = json.loads(Path(downloaded.value.path()).read_text())
    assert saved["bank"]["record"] == "LLP6-1248" and len(saved["bank"]["positions"]) == 40
    dialog.get_by_role("button", name="Restore original bank").click()
    expect(dialog).to_be_hidden()
    expect(names.get_by_text("00 · Alternate")).to_be_visible()
    assert not errors, errors
    page.goto(ORIGIN+"/editor.html")
    expect(page.locator("#live-rename")).to_be_attached()
    expect(page.locator("#gate-export")).to_be_attached()
    expect(page.locator("#open-manage-presets")).to_have_count(0)
    expect(page.locator('link[href*="demo-presets.css"]')).to_have_count(0)
    page.close()
    print("PASS demo-only preset rename, desktop drag, touch management, dirty guard, apply/cancel and interrupted-write recovery")


def run():
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        check_scene_colors(browser)
        check_preset_management(browser)
        page = browser.new_page(has_touch=True, viewport={"width": 1280, "height": 900})
        errors, external = [], []
        tone_id = 0
        def tone_route(route, url):
            nonlocal tone_id
            path = url.path.removeprefix("/api/v1/")
            headers = {"Access-Control-Allow-Origin": "*", "Access-Control-Allow-Headers": "Authorization, Content-Type",
                       "Access-Control-Allow-Methods": "GET, POST, OPTIONS"}
            if route.request.method == "OPTIONS":
                return route.fulfill(status=204, headers=headers)
            if path == "oauth/authorize":
                query = parse_qs(url.query)
                assert query["format"] == ["nam"] and query["architecture"] == ["2"]
                assert query["redirect_uri"] == [ORIGIN + "/tone3000-callback.html"]
                tone_id += 1
                callback = query["redirect_uri"][0] + "?" + urlencode({
                    "state": query["state"][0], "code": "demo-code", "tone_id": tone_id})
                # A redirect can skip the test route for the next URL. Start a
                # fresh navigation so the popup loads the real local callback.
                return route.fulfill(content_type="text/html",
                                     body=f"<script>location.replace({json.dumps(callback)})</script>")
            name = "Demo A" if tone_id == 1 else "Demo B"
            if path == "oauth/token":
                data = {"access_token": "demo-token"}
            elif path.startswith("tones/"):
                data = {"title": name, "format": "nam", "gear": "amp", "license": "test",
                        "url": "/tones/" + str(tone_id), "user": {"username": "demo-test"}}
            elif path == "models":
                data = {"data": [{"name": name, "id": tone_id, "updated_at": "test",
                                  "model_url": "/api/v1/model-file"}], "total_pages": 1}
            elif path == "user":
                data = {"id": 123}
            elif path == "model-file":
                group = [1, 3, 7, 17, 41, 101, 239]
                dilation = group + group + [1, 13] + group
                data = {"architecture": "WaveNet", "sample_rate": 48000, "metadata": {"name": name},
                        "config": {"layers": [{"channels": 3, "input_size": 1, "condition_size": 1,
                                               "dilations": dilation,
                                               "kernel_sizes": [15 if i in (14, 15) else 6 for i in range(23)],
                                               "head": {"kernel_size": 16, "out_channels": 1, "bias": True},
                                               "activation": "LeakyReLU"}]}, "weights": [0]*1871}
            else:
                raise AssertionError("Unexpected TONE3000 request: " + path)
            return route.fulfill(body=json.dumps(data), content_type="application/json", headers=headers)
        page.on("pageerror", lambda error: errors.append(str(error)))
        def route(request):
            url = urlparse(request.request.url)
            if request.request.url.startswith(ORIGIN+"/"):
                return serve(request)
            if url.hostname == "www.tone3000.com":
                return tone_route(request, url)
            if url.hostname == "raw.githubusercontent.com" and "/web/modules/" in url.path and request.request.method == "GET":
                path = WEB / "modules" / url.path.split("/web/modules/", 1)[1]
                if path.is_file():
                    return request.fulfill(body=path.read_bytes(), headers={"Access-Control-Allow-Origin": "*"}, content_type="application/json" if path.suffix==".json" else "application/octet-stream")
            external.append(request.request.url)
            request.abort()
        page.context.route("**/*",route)
        page.add_init_script("""window.hardwareCalls=0;
            Object.defineProperty(navigator,'requestMIDIAccess',{value:()=>{hardwareCalls++;throw Error('MIDI forbidden')}});
            Object.defineProperty(navigator,'bluetooth',{value:{requestDevice(){hardwareCalls++;throw Error('BLE forbidden')}}});
        """)
        page.goto(ORIGIN+"/demo.html")
        expect(page.locator("#state")).to_have_text("DEMO · Virtual pedal connected")
        expect(page.locator(".tile.on")).to_have_count(3)
        expect(page.locator("#connect")).to_be_hidden()
        status=page.locator("#live-status")
        expect(status).to_contain_text("DEMO")
        assert " ms" not in status.inner_text() and "DMA" not in status.inner_text()
        assert page.locator("#live-latency option").all_text_contents()==[
            "MINIMAL","0.8 ms","1.1 ms","1.8 ms","3.1 ms","5.8 ms"]
        assert page.locator("#latency-override option").all_text_contents()==[
            "PRESET","AUTO SAFE","1.8 ms","3.1 ms","5.8 ms"]
        expect(page.get_by_text("Additional effect latency may apply.")).to_have_count(1)
        check_dsp_limit(page)
        actions = page.locator("#preset-actions > summary")
        chip = page.locator("#demo-preset-color")
        colors = page.locator("#demo-colors")
        expect(chip).to_be_visible()
        expect(page.locator("#preset-swatches")).to_be_hidden()
        page.set_viewport_size({"width":390, "height":900})
        expect(page.locator("#preset-actions")).not_to_have_attribute("open", "")
        actions.click()
        page.set_viewport_size({"width":320, "height":900})
        chip.tap()
        swatches = colors.locator("div button")
        expect(swatches).to_have_count(16)
        assert swatches.evaluate_all("els=>new Set(els.map(e=>e.offsetTop)).size") == 2
        assert colors.evaluate("el=>el.getBoundingClientRect().right<=innerWidth")
        colors.get_by_role("button", name="Coral").tap()
        expect(chip).to_have_attribute("title", "Preset color · Coral")
        expect(colors).to_be_hidden()
        page.locator("#live-copy").click()
        expect(page.locator("#save-as-color")).to_have_value("15")
        page.locator("#save-as-dialog .demo-color-chip").tap()
        page.keyboard.press("Escape")
        expect(page.locator("#save-as-dialog")).to_be_visible()
        expect(colors).to_be_hidden()
        page.locator("#save-as-dialog .demo-color-chip").tap()
        colors.get_by_role("button", name="Mint").tap()
        expect(page.locator("#save-as-color")).to_have_value("10")
        expect(chip).to_have_attribute("title", "Preset color · Coral")
        page.locator("#save-as-cancel").click()
        actions.click()
        page.set_viewport_size({"width":1280, "height":900})
        def add_amp():
            page.locator(".empty-range").first.click()
            page.locator(".add-result").filter(has_text="JVM AMP").first.click()
            page.locator("#add-apply").click()
        prompt = page.locator("#cabinet-dialog")
        add_amp()
        expect(prompt).to_be_visible()
        prompt.get_by_text("No", exact=True).click()
        expect(page.locator(".tile.on")).to_have_count(4)
        page.locator("#sound-undo").click()
        expect(page.locator(".tile.on")).to_have_count(3)
        add_amp()
        prompt.get_by_text("Yes", exact=True).click()
        expect(page.locator(".tile.on .tl").nth(1)).to_have_text("JVM AMP")
        expect(page.locator(".tile.on .tl").nth(2)).to_have_text("CABINET")
        page.locator("#sound-undo").click()
        expect(page.locator(".tile.on")).to_have_count(4)
        expect(page.locator(".tile.on .tl").nth(1)).to_have_text("JVM AMP")
        page.locator("#sound-undo").click()
        expect(page.locator(".tile.on .tl").nth(2)).to_have_text("CABINET")
        page.get_by_role("button",name="Reset demo").click()
        page.locator("#demo-question button[type=submit]").click()
        page.wait_for_load_state()
        expect(page.locator(".tile.on")).to_have_count(3)
        page.reload()
        expect(page.locator(".tile.on")).to_have_count(3)
        page.locator("#tab-settings").click()
        send, ret = page.locator("#usb-send"), page.locator("#usb-return")
        expect(send).to_be_visible()
        send.select_option("2")
        expect(ret).to_be_enabled()
        ret.select_option("1")
        expect(ret).to_be_enabled()
        expect(send).to_have_value("2")
        page.locator("#tab-sound").click()
        page.locator("#sound-undo").click()
        page.locator("#tab-settings").click()
        expect(ret).to_have_value("0")
        expect(send).to_have_value("2")
        page.reload()
        expect(page.locator(".tile.on")).to_have_count(3)
        page.locator('article[data-slot="1"] .tsel').click()
        chorus=page.locator("#block")
        expect(chorus.locator("h2")).to_have_text("CHORUS ENSEMBLE")
        free=chorus.locator('[data-control-index="0"] input[type=range]')
        sync=chorus.locator('[data-control-index="11"] select')
        division=chorus.locator('[data-control-index="14"] select')
        expect(free).to_be_visible()
        original_rate=free.input_value()
        history = page.locator("#sound-undo")
        undo = page.get_by_role("button", name="Undo", exact=True)
        redo = page.get_by_role("button", name="Redo", exact=True)
        expect(history).to_be_disabled()
        expect(redo).to_have_count(0)
        free.evaluate("""el=>{
            el.dispatchEvent(new Event('pointerdown'));
            for(const v of [10,23,26]){
                el.value=v;
                el.dispatchEvent(new Event('input'));
            }
            el.dispatchEvent(new Event('change'));
        }""")
        expect(undo).to_be_enabled()
        page.keyboard.press("Control+z")
        expect(redo).to_be_enabled()
        expect(free).to_have_value(original_rate)
        page.keyboard.press("Control+z")
        expect(undo).to_be_enabled()
        expect(free).to_have_value("26")
        # A new edit replaces the gesture. Repeated Ctrl+Z alternates only that edit.
        page.locator('article[data-slot="1"] .chain-remove').evaluate("el=>el.click()")
        page.keyboard.press("Control+z")
        expect(redo).to_be_enabled()
        expect(undo).to_have_count(0)
        expect(free).to_have_value("26")
        page.keyboard.press("Control+z")
        expect(undo).to_be_enabled()
        expect(page.locator('article[data-slot="1"]')).to_have_count(0)
        history.click()
        expect(redo).to_be_enabled()
        expect(free).to_have_value("26")
        history.click()
        expect(undo).to_be_enabled()
        expect(page.locator('article[data-slot="1"]')).to_have_count(0)
        page.keyboard.press("Control+z")
        expect(redo).to_be_enabled()
        expect(free).to_have_value("26")
        free.evaluate("""(el,value)=>{
            el.value=value;
            el.dispatchEvent(new Event('change'));
        }""", original_rate)
        expect(redo).to_have_count(0)
        expect(undo).to_be_enabled()
        sync.select_option("1")
        expect(division).to_be_visible()
        division.select_option("10")
        expect(division).to_have_value("10")
        page.wait_for_function("!document.querySelector('#block [aria-busy=true]')")
        sync.select_option("0")
        expect(free).to_have_value(original_rate)
        sync.select_option("1")
        expect(division).to_have_value("10")
        page.locator(".empty-range").first.click()
        page.get_by_role("button",name="Available",exact=True).click()
        page.locator("#add-search").fill("ROTOVIBE")
        page.locator(".add-result").filter(has_text="ROTOVIBE").first.click()
        page.locator("#add-apply").click()
        setup = page.locator("#block .instance-setup")
        expect(setup).to_contain_text("FOOT SOURCE")
        expect(setup).to_contain_text("FOOT CC")
        expect(setup.get_by_role("button",name="Learn")).to_be_disabled()
        page.get_by_role("button",name="Reset demo").click()
        page.locator("#demo-question button[type=submit]").click()
        page.wait_for_load_state()
        expect(page.locator(".tile.on")).to_have_count(3)
        page.locator(".empty-range").first.click()
        page.get_by_role("button",name="Available",exact=True).click()
        page.locator("#add-search").fill("QUADRAMASCHINE")
        page.locator(".add-result").filter(has_text="QUADRAMASCHINE").first.click()
        page.locator("#add-apply").click()
        expect(page.locator('#block [aria-label="DRIVE"]')).to_have_count(1)
        voices = page.locator("#block .voice-columns fieldset")
        expect(voices).to_have_count(4)
        for k, voice in enumerate("ABCD"):
            expect(voices.nth(k).locator(".prm > span")).to_have_text(
                ["VOICE " + voice, voice + " VOL", voice + " PAN"])
        expect(page.locator("#block fieldset").filter(has_text="DISTORTION").locator(".prm > span")).to_have_text(
            ["DRIVE", "FOLD", "SHAPE"])
        # Keep each readout nearer its slider than the next control label.
        page.evaluate("document.fonts.ready")
        for width, columns in [(2048, 4), (920, 2), (1280, 4)]:
            page.set_viewport_size({"width":width, "height":900})
            assert voices.evaluate_all("els=>new Set(els.map(e=>e.offsetLeft)).size") == columns
            assert page.locator("#block .params").evaluate("""root=>{
              const rect=e=>e.getBoundingClientRect();
              const sliders=[...root.querySelectorAll('.prm:not([hidden])')];
              return root.scrollWidth<=root.clientWidth && sliders.every(el=>{
                const range=rect(el.querySelector('input[type=range]')), value=rect(el.lastElementChild);
                return value.left>=range.right && sliders.every(other=>{
                  const label=rect(other.firstElementChild);
                  return Math.abs(label.top-value.top)>12 || label.left<range.left ||
                    label.left-value.right>value.left-range.right;
                });
              });
            }""")
        for mode, interval in [("0","+7ST"), ("1","+4D"), ("0","+7ST")]:
            page.locator('#block [aria-label="MODE"]').select_option(mode)
            expect(page.locator('#block [aria-label="GLIDE"]:visible')).to_have_count(int(mode))
            expect(page.locator('#block [aria-label="VOICE A"]')).to_have_attribute("aria-valuetext",interval)
            expect(page.locator('#block [aria-label="VOICE B"]')).to_have_attribute("aria-valuetext","OFF")
        page.get_by_role("button",name="Reset demo").click()
        page.locator("#demo-question button[type=submit]").click()
        page.wait_for_load_state()
        expect(page.locator(".tile.on")).to_have_count(3)
        page.locator(".empty-range").first.click()
        page.locator("#add-position").select_option("32")
        page.locator(".add-result").filter(has_text="SPLIT").click()
        page.locator("#add-apply").click()
        expect(page.locator('[data-section="A"] article')).to_have_count(1)
        expect(page.locator('[data-section="B"] article')).to_have_count(1)
        merge=page.get_by_role("button",name="MERGE",exact=True)
        page.get_by_role("button",name="SPLIT",exact=True).click()
        expect(page.get_by_label("Split mode")).to_have_value("1")
        merge.click()
        expect(page.get_by_role("slider",name="PAN B",exact=True)).to_have_value("100")
        page.locator("#route-balance").press("ArrowRight")
        expect(page.get_by_role("slider",name="VOL A",exact=True)).to_have_value("51")
        page.locator('[data-section="B"] article').drag_to(page.locator('[data-section="A"] .append'))
        expect(page.locator('[data-section="B"] .dry')).to_have_text("DRY")
        page.locator('article[data-slot="1"]').drag_to(page.locator('[data-section="B"] .append'))
        expect(page.locator('[data-section="B"] article[data-slot="1"]')).to_have_count(1)
        page.locator('article[data-slot="1"] .tsel').click()
        merge.press("ArrowRight")
        expect(page.locator('[data-section="B"] article.sel[data-slot="2"]')).to_have_count(1)
        page.get_by_role("button",name="SPLIT",exact=True).press("ArrowRight")
        expect(page.locator('[data-section="PRE"] article')).to_have_count(1)
        page.get_by_role("button",name="SPLIT",exact=True).press("ArrowLeft")
        expect(page.locator('[data-section="A"] article')).to_have_count(2)
        merge.press("ArrowLeft")
        expect(page.locator('[data-section="B"] article[data-slot="1"]')).to_have_count(1)
        for width in (390,768,1366,1920):
            page.set_viewport_size({"width":width,"height":844})
            expect(page.locator(".junction")).to_have_count(2)
            assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
            if width > 700:
                # The routed input stays beside Presets, including on wide screens.
                assert page.locator("#live-chain").evaluate("""chain=>{
                  const [input,output]=chain.querySelectorAll(".io");
                  const rect=e=>e.getBoundingClientRect();
                  chain.scrollLeft=0;
                  const start=Math.abs(rect(input).left-rect(chain).left-parseFloat(getComputedStyle(chain).paddingLeft))<=1;
                  chain.scrollLeft=chain.scrollWidth;
                  const end=rect(output).right<=rect(chain).right+1;
                  chain.scrollLeft=0;
                  return start && end;
                }""")
        page.set_viewport_size({"width":390,"height":844})
        page.locator('[data-section="B"] .append').click()
        expect(page.locator("#add-position")).to_have_value("20")
        page.locator("#add-cancel").click()
        page.set_viewport_size({"width":1280,"height":900})
        merge.click()
        expect(page.get_by_role("slider",name="VOL A",exact=True)).to_have_value("51")
        page.get_by_text("Remove parallel", exact=True).click()
        page.locator("#demo-question button[type=submit]").click()
        expect(page.locator(".junction")).to_have_count(0)
        page.locator('[data-slot="0"] .tsel').click()
        comp=page.get_by_role("slider",name="COMP",exact=True)
        expect(comp).to_be_visible()
        value=int(comp.input_value())+int(comp.get_attribute("step"))
        comp.press("ArrowRight")
        expect(comp).to_have_value(str(value))
        page.wait_for_function("!document.querySelector('#block [aria-busy]')")
        power=page.locator('[data-slot="0"] .pw')
        power.click()
        expect(power).to_have_text("BYPASS")
        page.locator("#live-scenes button").nth(1).click()
        expect(power).to_have_text("ON")
        page.locator('[data-slot="1"] .chain-remove').click()
        expect(page.locator(".tile.on")).to_have_count(2)
        page.get_by_text("+ ADD FX",exact=True).first.click()
        dialog=page.locator("#add-dialog")
        dialog.get_by_role("button",name="Available").click()
        dialog.locator(".add-result").filter(has_text="OPTO COMP").click()
        page.locator("#add-apply").click()
        expect(page.locator(".tile.on").filter(has_text="OPTO COMP")).to_have_count(1)
        page.locator('[data-slot="0"] .tsel').click()
        expect(comp).to_have_value(str(value))
        page.locator("#tab-memory").click()
        expect(page.locator("#memory-map > button").first).to_be_visible()
        expect(page.locator("#memory-map")).not_to_contain_text("Transaction reserve")
        expect(page.locator("#memory-map")).not_to_contain_text("Shared page slack")
        expect(page.locator("#memory-legend")).to_have_count(0)
        assert page.locator('#memory-map [data-kind="llfx"]').evaluate_all("""tiles =>
          new Set(tiles.map(tile => tile.style.getPropertyValue('--memory-color'))).size >= 3
        """)
        page.locator("#tab-library").click()
        library = page.locator("#library-online")
        expect(library).to_contain_text("SCHWARZLOCH")
        inventory = page.locator("#library-filter")
        expect(inventory.locator('[value="legacy"]')).to_have_count(0)
        categories = library.locator("h3").all_text_contents()
        inventory.select_option("new")
        catalog = json.loads((WEB / "modules/catalog.json").read_bytes())["modules"]
        dates = [row["addedAt"] for row in catalog]
        by_name = {row["name"]: row["addedAt"] for row in catalog}
        names = library.locator(".package-name strong").all_text_contents()
        assert [by_name[name] for name in names] == sorted(dates, reverse=True)
        assert library.locator("h3").all_text_contents() == sorted({d[:10] for d in dates}, reverse=True)
        page.locator("#library-search").fill("rockman")
        expect(library.locator(".package-row:visible strong")).to_have_text("ROCKMAN AMP")
        page.locator("#library-search").fill("")
        inventory.select_option("compute")
        assert library.locator("h3").all_text_contents() == categories
        page.locator("#tab-sound").click()
        page.locator("#preset-save").click()
        expect(page.locator("#live-status")).not_to_contain_text("*")
        # Exercise the actual popup, callback, import dialog, converter and demo storage
        # using a synthetic API response, not real TONE3000 credentials or models.
        page.get_by_text("+ ADD FX",exact=True).first.click()
        expect(page.locator("#add-nam")).to_be_visible()
        page.locator("#add-nam").click()
        page.locator("#demo-question button[type=submit]").click()
        expect(page.locator("#tone-import h3")).to_have_text("Demo A")
        page.get_by_role("button",name="Import to demo").click()
        expect(page.locator(".tile.on").filter(has_text="NAM Demo A")).to_have_count(1)
        browse=page.get_by_role("button",name="Browse TONE3000")
        expect(browse).to_be_visible()
        browse.click()
        expect(page.locator("#tone-import h3")).to_have_text("Demo B")
        page.get_by_role("button",name="Import to demo").click()
        expect(page.locator(".tile.on").filter(has_text="NAM Demo B")).to_have_count(1)
        model=page.get_by_role("combobox",name="Model")
        expect(model.locator("option").filter(has_text="Demo A")).to_have_count(1)
        expect(model.locator("option").filter(has_text="Demo B")).to_have_count(1)
        model.select_option(label="Demo A")
        expect(page.locator(".tile.on").filter(has_text="NAM Demo A")).to_have_count(1)
        assert page.evaluate("Object.keys(localStorage).every(k=>!k.startsWith('compute-tone-source/'))")
        assert page.evaluate("caches.keys().then(keys=>!keys.includes('compute-tone3000-files-v1'))")
        assert page.evaluate("hardwareCalls")==0 and not errors and not external,(errors,external)
        page.get_by_role("button",name="Reset demo").click()
        page.locator("#demo-question button[type=submit]").click()
        page.wait_for_load_state()
        expect(page.locator("#state")).to_have_text("DEMO · Virtual pedal connected")
        expect(page.locator(".tile.on").filter(has_text="OPTO COMP")).to_have_count(0)
        expect(page.locator(".tile.on").filter(has_text="NAM Demo A")).to_have_count(0)
        expect(page.locator(".tile.on")).to_have_count(3)
        # Move the second default effect back into POST to recreate the
        # original one-effect fork, then move MERGE across CHORUS.
        def add_to(target, name, position=None):
            page.locator(target).first.tap()
            if position is not None:
                page.locator("#add-position").select_option(str(position))
            page.locator("#add-search").fill(name)
            page.locator(".add-result").filter(has_text=name).first.tap()
            page.locator("#add-apply").tap()
        add_to(".empty-range","SPLIT",32)
        page.locator('[data-section="B"] article').drag_to(page.locator('[data-section="A"] .append'))
        expect(page.locator('[data-section="A"] article')).to_have_count(2)
        merge.press("ArrowLeft")
        expect(page.locator('[data-section="POST"] article')).to_have_count(2)
        add_to('[data-section="B"] button.append',"KENTAUR")
        expect(page.locator('article.sel[data-slot="1"] .tl')).to_have_text("KENTAUR")
        gain=page.locator('#block input[type="range"]').first
        old=gain.input_value()
        gain.press("ArrowRight")
        expect(gain).not_to_have_value(old)
        value=gain.input_value()
        page.wait_for_function("!document.querySelector('#block [aria-busy]')")
        merge.press("ArrowRight")
        expect(page.locator('article.sel[data-slot="2"] .tl')).to_have_text("KENTAUR")
        expect(page.locator('#block h2')).to_have_text("KENTAUR")
        expect(gain).to_have_value(value)
        add_to('[data-section="B"] button.append',"KENTAUR")
        expect(page.locator('article.sel[data-slot="3"] .tl')).to_have_text("KENTAUR")
        expect(gain).to_have_value(old)
        merge.press("ArrowRight")
        expect(page.locator('article.sel[data-slot="4"] .tl')).to_have_text("KENTAUR")
        expect(gain).to_have_value(old)
        page.locator('article[data-slot="3"] .tsel').click()
        expect(gain).to_have_value(value)
        page.set_viewport_size({"width":390,"height":844})
        add_to('[data-section="POST"] button.append',"FET COMP")
        expect(page.locator('article.sel[data-slot="5"] .tl')).to_have_text("FET COMP")
        merge.tap()
        expect(page.locator('#route-balance')).to_be_visible()
        page.locator("#block .close-effect").tap()
        assert page.evaluate("hardwareCalls")==0 and not errors and not external,(errors,external)
        browser.close()
        print("PASS demo page: genuine controls, scene/bypass, virtual install, removal, memory, save, reset, no USB/BLE/telemetry")

if __name__=="__main__":
    run()
