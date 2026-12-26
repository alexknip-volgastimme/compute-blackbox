# SPDX-License-Identifier: GPL-3.0-only
"""Offline verification of the delivered report, including both wear surveys."""

import csv
import hashlib
import json
import shutil
from pathlib import Path

from playwright.sync_api import sync_playwright

root = Path(__file__).resolve().parents[1]
base = root / "docs/evidence/086-lib6"
folder = root / "web/firmware/0.8.6-lib6"
firmware = json.loads((folder / "manifest.json").read_bytes())
old = json.loads((folder / "manifest-4b63ff3348ca.json").read_bytes())
data = json.loads((base / "memory.json").read_bytes())
for pkg in old["packages"]:
    row = data["E-" + pkg["profile"]]
    assert pkg["sha256"] == row["digest"] and old["build"] == row["build"]

with (base / "revision.csv").open() as fp:
    current = {r["profile"]: r for r in csv.DictReader(fp) if r["stage"] == "D"}
assert set(current) == {"Legacy", "Modern"}
assert current["Legacy"]["appSHA"] == current["Modern"]["appSHA"]
for pkg in firmware["packages"]:
    row = current[pkg["profile"]]
    assert pkg["sha256"] == row["fwSHA"] and firmware["build"] == row["build"]
    assert hashlib.sha256((folder / pkg["file"]).read_bytes()).hexdigest() == row["fwSHA"]
    assert int(row["slotBytes"]) == int(row["appBytes"]) + int(row["paddingBytes"])
    assert int(row["ram"]) >= 4096 and int(row["noinit"]) >= 1008

with sync_playwright() as pw:
    browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
    for width in (390, 1280):
        page = browser.new_page(viewport={"width": width, "height": 900}, offline=True)
        errors = []
        page.on("pageerror", lambda exc, errors=errors: errors.append(str(exc)))
        page.on("request", lambda req, errors=errors: errors.append(req.url))
        page.set_content((base / "report.html").read_text())
        assert firmware["build"] in page.locator("header").inner_text()
        assert old["build"] in page.locator("#archive").inner_text()
        assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
        rows = page.locator("#timing-data tbody tr:visible")
        assert rows.count() == 4 and "109,375" in rows.last.inner_text()
        page.select_option("#timing-profile", "Modern")
        page.select_option("#timing-case", "usb")
        assert rows.count() == 3 and "D · Modern" in rows.last.inner_text()
        assert "usb" in rows.last.inner_text()
        page.locator("#timing details summary").click()
        assert page.locator("#timing details tbody tr:visible").count() == 36
        assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
        grid = page.locator("#grid button")
        info = page.locator("#detail")
        assert grid.count() == 256
        grid.nth(4).click()
        owner = info.locator("p").first
        assert "Приложение" in owner.inner_text()
        legacy = info.inner_text()
        page.select_option("#profile", "Modern")
        assert "SPL + config" in owner.inner_text() and legacy != info.inner_text()
        page.select_option("#layer", index=1)
        page.select_option("#pick", index=85)
        assert "128" in info.inner_text()
        page.select_option("#layer", index=2)
        grid.nth(191).click()
        assert "1528" in info.inner_text()
        output = page.locator("#amount")
        assert "153,75" in output.text_content()
        page.evaluate("more.value=7;calc()")
        assert "56,25" in output.text_content()
        assert "Не хватает" in output.text_content()
        assert "llp_cache/ota_fread" in page.locator("#audio").inner_text()
        assert not errors, errors
        page.close()
        print("PASS offline map, wear surveys and capacity", width)
    browser.close()
