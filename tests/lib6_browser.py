# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the real bank controls with the virtual pedal on phone and desktop."""
import shutil

from playwright.sync_api import expect, sync_playwright
from copilot_browser import ORIGIN, serve


def run(browser, width):
    page = browser.new_page(viewport={"width": width, "height": 844}, has_touch=True)
    page.set_default_timeout(30000)
    errors = []
    page.on("pageerror", lambda exc: errors.append(str(exc)))
    page.route(ORIGIN + "/**", serve)
    page.goto(ORIGIN + "/demo.html", timeout=90000)
    expect(page.locator("#state")).to_have_text("DEMO · Virtual pedal connected", timeout=25000)
    choices = page.locator("#bank-list")
    expect(choices).to_have_value("0")
    page.locator("#banks summary").click()
    expect(page.locator("#bank-delete")).to_be_disabled()
    names = iter(["Concert", "Home", "Copy"])
    page.on("dialog", lambda d: d.accept(next(names)) if d.type == "prompt" else d.accept())
    page.locator("#bank-new").click()
    expect(choices.locator("option")).to_have_count(2)
    choices.select_option("1")
    expect(choices).to_have_value("1")
    page.locator("#bank-rename").click()
    expect(choices).to_contain_text("Home")
    assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
    page.locator("#bank-delete").click()
    expect(choices.locator("option")).to_have_count(1)
    expect(choices).to_have_value("0")
    with page.expect_download() as download:
        page.locator("#bank-export").click()
    assert download.value.suggested_filename == "DEFAULT.llb"
    page.locator("#bank-file").set_input_files(download.value.path())
    expect(choices.locator("option")).to_have_count(2, timeout=16000)
    expect(choices).to_contain_text("Copy")
    assert not errors, errors
    page.close()
    print("PASS PRESET BANK", width)


if __name__ == "__main__":
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        for size in (1280, 390):
            run(browser, size)
        browser.close()
