# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the real bank controls with the virtual pedal on phone and desktop."""
import shutil

from playwright.sync_api import expect, sync_playwright
from copilot_browser import ORIGIN, WEB, serve


def run(browser, width):
    page = browser.new_page(viewport={"width": width, "height": 844}, has_touch=True)
    page.set_default_timeout(30000)
    errors = []
    page.on("pageerror", lambda exc: errors.append(str(exc)))
    page.route(ORIGIN + "/**", serve)
    # Advertise a reclaimable page in the current route reply on desktop.
    if width == 1280:
        script = (WEB / "demo-pedal.js").read_text().replace("b[18]|=64|", "b[18]|=64|(window.showCache?16:0)|")
        script = script.replace("exchange(header,data) {", """exchange(header,data) {
            if(header[0]===5 && data[0]===2) window.usageReads=(window.usageReads||0)+1;""")
        page.route("**/demo-pedal.js*", lambda r: r.fulfill(body=script, content_type="application/javascript"))
    page.goto(ORIGIN + "/demo.html", timeout=90000)
    expect(page.locator("#state")).to_have_text("DEMO · Virtual pedal connected", timeout=25000)
    choices = page.locator("#bank-list")
    expect(choices).to_have_value("0")
    page.locator("#banks summary").click()
    expect(page.locator("#bank-delete")).to_be_disabled()
    page.on("dialog", lambda d: (errors.append(d.message), d.dismiss()))
    question = page.locator("#demo-question")
    name = question.get_by_role("textbox")
    page.locator("#bank-new").click()
    expect(name).to_have_value("New bank")
    name.fill("default")
    name.press("Enter")
    expect(question.locator(".error")).to_contain_text("already exists")
    name.fill("Concert")
    name.press("Enter")
    expect(choices.locator("option")).to_have_count(2)
    page.locator("#tab-memory").click()
    tiles = page.locator('#memory-map [data-kind="bank"]')
    expect(tiles).to_have_count(1, timeout=6000)
    expect(tiles).to_contain_text("DEFAULT")
    expect(tiles).to_contain_text("3/40")
    expect(tiles).to_contain_text("3.75 KiB")
    expect(page.locator("#memory-empty")).to_contain_text("Concert")
    expect(page.locator("#memory-reserved")).to_have_text("3.75 KiB")
    cache = page.locator('#memory-map [data-kind="cache"]')
    expect(cache).to_have_count(0)
    if width == 1280:
        reads = page.evaluate("window.usageReads")
        assert reads
        free = page.locator("#memory-free").inner_text()
        # The idle write changes only ED_STATE. It does not own any space.
        page.locator("#tab-sound").click()
        page.evaluate("window.showCache=true")
        page.locator("#tab-memory").click()
        expect(cache).to_have_count(1)
        assert page.evaluate("window.usageReads")==reads
        expect(page.locator("#memory-free")).to_have_text(free)
        expect(cache).to_have_attribute("title", "DMA CACHE · 4 KiB NOR · Reclaimable")
        cache.click()
        expect(page.locator("#memory-description")).to_contain_text("3.75 KiB")
        expect(page.locator("#memory-remove")).to_be_hidden()
        expect(page.locator("#memory-library")).to_be_hidden()
        expect(page.locator("#memory-options button")).to_have_count(0)
        page.keyboard.press("Escape")
    used = page.locator("#memory-used").inner_text()
    page.locator("#tab-sound").click()
    choices.select_option("1")
    expect(choices).to_have_value("1")
    page.locator("#bank-rename").click()
    expect(name).to_have_value("Concert")
    name.fill("Home")
    question.get_by_role("button", name="Rename").tap()
    expect(choices).to_contain_text("Home")
    assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
    page.locator("#bank-delete").click()
    page.keyboard.press("Escape")
    expect(choices.locator("option")).to_have_count(2)
    page.locator("#bank-delete").click()
    question.get_by_role("button", name="Delete", exact=True).click()
    expect(choices.locator("option")).to_have_count(1)
    expect(choices).to_have_value("0")
    with page.expect_download() as download:
        page.locator("#bank-export").click()
    assert download.value.suggested_filename == "DEFAULT.llb"
    page.locator("#bank-file").set_input_files(download.value.path())
    name.fill("Copy")
    name.press("Enter")
    expect(choices.locator("option")).to_have_count(2, timeout=16000)
    expect(choices).to_contain_text("Copy")
    expect(choices).to_contain_text("Copy · 3/40 · 3.75 KiB")
    page.locator("#tab-memory").click()
    expect(tiles).to_have_count(2)
    expect(page.locator("#memory-empty")).to_be_hidden()
    assert float(page.locator("#memory-used").inner_text().split()[0]) == float(used.split()[0]) + 3.75
    copy = tiles.filter(has_text="Copy")
    copy.click()
    expect(page.locator("#memory-description")).to_contain_text("3/40")
    expect(page.locator("#memory-remove")).to_be_hidden()
    expect(page.locator("#memory-add")).to_be_hidden()
    page.get_by_role("button", name="Open Presets").click()
    expect(choices).to_be_visible()
    expect(choices).to_have_value("0")
    assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
    assert not errors, errors
    page.close()
    print("PASS PRESET BANK", width)


if __name__ == "__main__":
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        for size in (1280, 390):
            run(browser, size)
        browser.close()
