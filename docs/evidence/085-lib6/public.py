#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Verify the Pages snapshot for the original 0.8.5 publication. No device writes."""

import hashlib
import json
import shutil
import urllib.request
from pathlib import Path

from playwright.sync_api import expect, sync_playwright

root = "https://alexknip-volgastimme.github.io/compute-blackbox/"
web = Path(__file__).resolve().parents[3] / "web"


def read(path):
    with urllib.request.urlopen(root + path, timeout=25) as r:
        return r.read()


def sha(b):
    return hashlib.sha256(b).hexdigest()


catalog = read("catalog.js")
assert catalog == (web / "catalog.js").read_bytes()
for version in ("0.8.5-lib6-proxy", "0.8.4-dma", "0.8.3-fix"):
    directory = "firmware/" + version + "/"
    body = read(directory + "manifest.json")
    assert body == (web / directory / "manifest.json").read_bytes() and sha(body).encode() in catalog
    manifest = json.loads(body)
    print(version, manifest["build"], sha(body))
    for entry in manifest["packages"]:
        binary = read(directory + entry["file"])
        assert len(binary) == entry["size"] and sha(binary) == entry["sha256"]
        assert binary == (web / directory / entry["file"]).read_bytes()
        print(entry["profile"], len(binary), sha(binary))
assets = [
    "installer.js",
    "stock.js",
    "index.html",
    "editor.html",
    "editor-entry.js",
    "editor-page.js",
    "llfx.js",
    "bluetooth-report.js",
    "dma-report.js",
    "basic/manifest.json",
    "modules/catalog.json",
    "modules/pedal-effects-v1/CAB2.llfx",
]
for asset in assets:
    assert read(asset) == (web / asset).read_bytes(), asset
with sync_playwright() as pw:
    with pw.chromium.launch(executable_path=shutil.which("chromium")) as browser:
        page = browser.new_page()
        errors = []
        urls = []
        page.on("pageerror", lambda e: errors.append(str(e)))
        page.on("response", lambda r: urls.append((r.url, r.status)))
        for query, version in [
            ("", "0.8.3-fix"),
            ("?version=0.8.5-lib6-proxy", "0.8.5-lib6-proxy"),
            ("?version=0.8.4-dma", "0.8.4-dma"),
            ("?version=0.8.3-fix", "0.8.3-fix"),
            ("?version=0.8.5-lib6-proxy", "0.8.5-lib6-proxy"),
        ]:
            page.goto(root + query)
            expect(page.locator("#pkgver")).to_have_text("COMPUTE " + version, timeout=15000)
            expect(page.locator("#firmware-version")).to_have_value(version)
            expect(page.locator("#firmware-version option")).to_have_text(
                ["0.8.3-fix · Recommended", "0.8.5-lib6-proxy · Experimental", "0.8.4-dma · Experimental"]
            )
            for option in ["clean-install", "basic-modules"] if query else ["clean-install"]:
                expect(page.locator("#" + option)).not_to_be_checked()
        for file in ["installer.js", "catalog.js", "stock.js"]:
            assert any(url.startswith(root + file + "?v=") and code in [200, 304] for url, code in urls), (
                file,
                urls,
            )
        page.goto(root + "editor.html")
        expect(page.locator("#connect")).to_be_visible(timeout=15000)
        page.wait_for_load_state("networkidle", timeout=30000)
        for route in ["editor-entry.js?v=dma-085", "editor-page.js?v=dma-085", "llfx.js?v=dma-085"]:
            assert any(url == root + route and status in [200, 304] for url, status in urls), (route, urls)
        assert not errors, errors
    print("PASS public defaults, version links, cache tokens, editor, manifests and six packages.")
