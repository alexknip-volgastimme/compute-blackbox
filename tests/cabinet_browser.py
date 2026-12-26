# SPDX-License-Identifier: GPL-3.0-only
"""Load the published CABINET into the demo pedal and verify its actual editor."""
import shutil

from playwright.sync_api import expect, sync_playwright
from editor_events_browser import ORIGIN, WEB, serve


def check(browser, width):
    page = browser.new_page(viewport={"width": width, "height": 900})
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.route(ORIGIN+"/**", serve)
    hook = """
const image = new Uint8Array(await (await fetch("./modules/pedal-effects-v1/CABINET.llfx")).arrayBuffer());
const seed = DemoPedal.prototype.seed;
DemoPedal.prototype.seed = function() {
  seed.call(this,[this.install(image)]);
  window.testPedal = this;
};
"""
    page.route("**/demo-pedal.js?*", lambda route: route.fulfill(
        body=(WEB/"demo-pedal.js").read_text()+hook, content_type="text/javascript"))
    page.goto(ORIGIN+"/demo.html")
    if width < 500:
        page.locator(".tile.sel .tsel").click()
    cut = page.locator('#block input[type=range][aria-label="LOW CUT Hz"]')
    expect(cut).to_be_visible(timeout=15000)
    expect(cut).to_have_value("0")
    cut.press("End")
    page.wait_for_function("window.testPedal.working.slots[0].values[12]===250")
    for cab in [*range(1,11),0]:
        count = 7 if cab==2 else 6 if cab<8 else 3
        page.locator('#block select[aria-label="CAB"]').select_option(index=cab)
        page.wait_for_function("(i)=>window.testPedal.working.slots[0].values[0]===i", arg=cab)
        mic = page.locator('#block select[aria-label="MIC"]:visible')
        expect(mic).to_have_count(1)
        expect(mic.locator("option")).to_have_count(count)
        if cab >= 8:
            assert mic.locator("option").all_text_contents() == ["1","2","3"]
            mic.select_option(index=cab%3)
            page.wait_for_function("(i)=>window.testPedal.working.slots[0].values[11]===i", arg=cab%3)
        expect(cut).to_have_value("250")
    cut.press("Home")
    page.wait_for_function("window.testPedal.working.slots[0].values[12]===0")
    assert not errors, errors
    page.close()
    print("PASS CABINET v5",width,"LOW CUT 0/250/0 and all 11 MIC menus")


if __name__ == "__main__":
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        for width in (1280,390):
            check(browser, width)
        browser.close()
