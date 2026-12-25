"""Use the register model's ED_SLOT and ED_CHOICES with the real web clients."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
from time import monotonic
from playwright.sync_api import sync_playwright, expect
from editor_events_browser import connect, EventPedal


class MenuPedal(EventPedal):
    def __init__(self, path):
        super().__init__()
        self.process = subprocess.Popen([os.environ.get("MENU_MODEL", "build/host/spl2"), "--effect-menu", path],
                                        env=dict(os.environ, LLFX_WIRE="1"),
                                        stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def request(self, body):
        if body[0] not in (36, 39, 38):
            return super().request(body)
        self.process.stdin.write(bytes([len(body), *body]))
        self.process.stdin.flush()
        length, = self.process.stdout.read(1)
        data = self.process.stdout.read(length)
        if body[0] == 38:
            self.rev += 1
        return [*body[:7], 0, *data]


def test(browser, path, mobile):
    pedal = MenuPedal(path)
    try:
        page, errors = connect(browser, mobile, pedal, scale=1)
        page.set_default_timeout(20000)
        block = page.locator("#block")
        expect(block.locator(".instance-setup")).to_be_visible(timeout=20000)
        assert block.locator(".params > :last-child legend").inner_text() == "SETUP"
        assert not block.locator("details [data-control-index]").count()
        assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
        assert block.evaluate("(el)=>el.scrollWidth <= el.clientWidth")
        def wait_for_write(widget, revision):
            deadline=monotonic()+10
            while pedal.rev==revision and monotonic()<deadline:
                page.wait_for_timeout(20)
            assert pedal.rev>revision, "missing editor write"
            page.wait_for_function("!document.querySelector('#block [aria-busy=true]')")
            expect(widget).to_be_enabled()

        def select(widget, value):
            revision=pedal.rev
            widget.select_option(value)
            wait_for_write(widget,revision)

        if Path(path).stem.lower() in {"elady", "phaser", "flanger", "ring-mod", "chorus-bbd", "chorus-ensemble", "poly24"}:
            data=Path(path).read_bytes()
            labels=[data[68+24*i:80+24*i].rstrip(b"\0").decode() for i in range(data[32])]
            rate="LFO RATE" if "LFO RATE" in labels else "RATE"
            def control(i):
                return block.locator(f'[data-control-index="{i}"]')
            if rate=="LFO RATE":
                select(control(labels.index("FILTER")).locator("select"),"1")
            free=control(labels.index(rate)).locator("input[type=range]")
            division=control(len(labels)-1).locator("select")
            sync=control(labels.index("SYNC")).locator("select")
            assert labels[-1]==rate
            assert sync.locator("option").all_text_contents()==["OFF","ON"]
            expect(free).to_be_visible()
            revision=pedal.rev
            free.press("ArrowRight")
            wait_for_write(free,revision)
            value=free.input_value()
            select(sync,"1")
            expect(division).to_be_visible()
            assert division.locator("option").all_text_contents()==[
                f"1/{n}{suffix}" for suffix in ("", "T", "D") for n in (1, 2, 4, 8, 16, 32)]
            select(division,"4")
            for _ in range(2):
                select(sync,"0")
                expect(free).to_have_value(value)
                expect(division).to_be_hidden()
                select(sync,"1")
                expect(division).to_have_value("4")
                expect(free).to_be_hidden()
        if Path(path).stem.lower() in ("xtc", "xtc-amp"):
            assert block.locator("legend").all_text_contents()==["SETUP"]
            assert block.locator(".params > [data-control-index]").evaluate_all(
                "controls=>controls.map(control=>Number(control.dataset.controlIndex))")==list(range(8))
            for i,name in enumerate(("GAIN", "VOLUME", "BASS", "MIDDLE", "TREBLE", "PRESENCE", "RESONANCE", "BOOST")):
                expect(block.locator(f'[data-control-index="{i}"]')).to_contain_text(name)
        if "optical-vibe" in path.lower():
            visible = block.locator(".params [data-control-index]:visible")
            def indices():
                return visible.evaluate_all("els=>els.map(e=>Number(e.dataset.controlIndex))")
            assert indices()[:8] == [0,1,2,3,4,5,6,7], indices()
            sync = block.locator('[data-control-index="10"] select')
            select(sync,"1")
            expect(block.locator('[data-control-index="8"] select')).to_be_visible()
            assert indices()[:8] == [8,1,2,3,4,5,9,7], indices()
            div = block.locator('[data-control-index="9"] select')
            assert div.input_value() == "9"
            select(div,"7")
            select(sync,"0")
            expect(block.locator('[data-control-index="6"] input')).to_be_visible()
            assert block.locator('[data-control-index="6"] input').input_value() == "86"
            select(sync,"1")
            expect(div).to_have_value("7")
        if "chorus-ensemble" in path.lower():
            assert block.locator("legend").all_text_contents() == ["PRIMARY", "ADVANCED", "SETUP"]
            mode = block.locator('[data-control-index="9"] select')
            width = block.get_by_role("slider", name="WIDTH", exact=True)
            expect(width).to_be_visible()
            if not mobile:
                mode.evaluate("el=>window.modeNode=el")
                mode.select_option("1")
                expect(width).not_to_be_visible()
                assert mode.evaluate("el=>window.modeNode===el")
                mode.select_option("0")
                expect(width).to_be_visible()
        if "pitschmaschine" in path.lower():
            expect(block.locator(".pitch-step:visible").first).to_be_visible()
        filename = "build/host/"+Path(path).stem
        page.evaluate("document.fonts.ready")
        if "ritmik-amp" in path.lower():
            assert "EQ" in block.locator("legend").all_text_contents()
        if "glitschmaschine" in path.lower() or "pitschmaschine" in path.lower():
            for width in ([350, 390] if mobile else [820, 1280]):
                page.set_viewport_size({"width":width, "height":844})
                page.evaluate("new Promise(r=>requestAnimationFrame(()=>requestAnimationFrame(()=>r())))")
                title = page.locator("#live-chain article .tl").first
                assert title.evaluate("el=>el.scrollWidth<=el.clientWidth && parseFloat(getComputedStyle(el).fontSize)>=14"), title.evaluate("el=>[el.innerText,el.scrollWidth,el.clientWidth]")
                assert block.evaluate("(el)=>el.scrollWidth <= el.clientWidth")
                if "pitschmaschine" in path.lower():
                    row = block.locator(".pitch-steps.bipolar")
                    columns = row.evaluate("el=>getComputedStyle(el).gridTemplateColumns.split(' ').length")
                    assert columns == (4 if mobile else 8 if width==820 else 16), (width,columns)
                    assert row.locator("input[type=range]").first.bounding_box()["height"] == 84
            if not mobile:
                page.locator("#live-chain").screenshot(path=filename+"-chain.png")
        if not mobile:
            page.set_viewport_size({"width":1280, "height":max(1200, block.evaluate("b=>b.scrollHeight")+500)})
            block.evaluate("b=>window.scrollTo(0,window.scrollY+b.getBoundingClientRect().top-80)")
        block.screenshot(path=filename+("-mobile" if mobile else "-desktop")+".png",animations="disabled")
        if mobile:
            block.evaluate("b=>b.scrollTop=b.scrollHeight")
            block.screenshot(path=filename+"-setup.png", animations="disabled")
            height = block.evaluate("b=>{b.scrollTop=0;return b.scrollHeight}")
            page.set_viewport_size({"width":390, "height":height})
            block.screenshot(path=filename+"-scroll.png", animations="disabled")
        assert not errors, errors
        print("PASS",path,"BLE" if mobile else "USB",flush=True)
        page.close()
    finally:
        pedal.process.stdin.close()
        pedal.process.wait(timeout=3)


if __name__ == "__main__":
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        for path in sys.argv[1:]:
            for mobile in (False, True):
                test(browser,path,mobile)
