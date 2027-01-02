# SPDX-License-Identifier: GPL-3.0-only
"""Exercise real service workers at a Pages subpath with persistent Chromium profiles."""
import hashlib
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import threading
from urllib.parse import urlsplit
import zlib

from playwright.sync_api import expect, sync_playwright

ROOT = Path(__file__).resolve().parents[1]
READY = "Available offline"
PENDING = "Offline copy · Update pending"


def run(pw, folder):
    site = folder / "compute-blackbox"
    shutil.copytree(ROOT / "web", site, ignore=shutil.ignore_patterns("firmware", "*.bin", "audio"))
    traffic = []
    blocked = set()

    class Pages(SimpleHTTPRequestHandler):
        def __init__(self, *args):
            super().__init__(*args, directory=folder)

        def log_message(self, *args):
            pass

        def do_GET(self):
            path = urlsplit(self.path).path.removeprefix("/compute-blackbox/")
            traffic.append(path)
            if path in blocked or "*" in blocked:
                self.close_connection = True
                return
            super().do_GET()

    server = ThreadingHTTPServer(("127.0.0.1", 0), Pages)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    base = f"http://127.0.0.1:{server.server_port}/compute-blackbox/"

    def publish():
        subprocess.run(["node", ROOT / "tools/editor-offline.mjs", site], check=True)

    def launch(profile, offline=False):
        return pw.chromium.launch_persistent_context(folder / profile, executable_path=shutil.which("chromium"),
                                                     offline=offline, viewport={"width": 390, "height": 844})

    offline_sessions = []

    def status(page, text):
        if text == "Offline":
            # Chromium can reset the network state reported by the renderer
            # on navigation, even with an offline persistent context. Keep all
            # HTTP requests blocked and reapply the browser's network state.
            if page.evaluate("navigator.onLine"):
                # Wait until this navigation's worker check releases the
                # update lock before switching the renderer offline.
                page.wait_for_function("""states => states.includes(
                    document.getElementById("offline-state")?.textContent)""",
                    arg=[READY, PENDING, "Offline"])
                page.evaluate("""() => navigator.locks.request(
                    "compute-editors-v1:/compute-blackbox/update",()=>{})""")
                session = page.context.new_cdp_session(page)
                session.send("Network.overrideNetworkState", dict(
                    offline=True, latency=0, downloadThroughput=-1, uploadThroughput=-1))
                offline_sessions.append(session)
            assert not page.evaluate("navigator.onLine")
        expect(page.locator("#offline-state")).to_have_text(text, timeout=30000)

    publish()
    chocolate = launch("solo")
    page = chocolate.pages[0]
    page.goto(base+"chocolate.html")
    status(page, READY)
    assert not any(path.startswith(("modules/", "compat/", "basic/", "offline-library", "editor.html", "demo")) for path in traffic)
    chocolate.close()

    browser = launch("profile")
    page = browser.pages[0]
    missing = "modules/pedal-effects-v1/ir/Atlanta.llir"
    blocked.add(missing)
    page.goto(base+"editor.html")
    status(page, "Offline access incomplete")
    saved = {path for path in traffic if path.endswith(".llfx")}
    blocked.clear()
    traffic.clear()
    page.locator("#tab-library").click()
    page.locator("#library-refresh").click()
    status(page, READY)
    assert missing in traffic and saved and saved.isdisjoint(traffic), traffic
    browser.close()

    # Don't rely solely on DevTools network emulation for worker requests.
    blocked.add("*")
    browser = launch("profile", True)
    page = browser.pages[0]
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    assert page.goto(base+"editor.html").from_service_worker
    status(page, "Offline")
    expect(page.locator("#connect")).to_be_enabled()
    assert page.evaluate("""async()=>!(await navigator.serviceWorker.getRegistration('index.html'))""")
    files = json.loads((site / "offline-library.json").read_bytes())
    page.evaluate("""async files=>{
      for (const [path,hash] of Object.entries(files)) {
        const response=await fetch(path+'?refresh='+crypto.randomUUID(),{cache:'no-store'});
        const bytes=await response.arrayBuffer();
        const actual=Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256',bytes)),
          b=>b.toString(16).padStart(2,'0')).join('');
        if (!response.ok || actual!==hash) throw Error(path);
      }
      for (const path of ['memory-transfer','cab-wav','nam','hardware-dsp-report','bluetooth-report'])
        await import('./'+path+'.js');
    }""", files)
    page.locator("#open-demo").click()
    expect(page.locator(".tile.on")).to_have_count(3)
    page.locator("#tab-library").click()
    page.locator("#library-filter").select_option("new")
    page.locator("#library-search").fill("rockman")
    row = page.locator(".package-row").filter(has_text="ROCKMAN AMP")
    row.get_by_role("button", name="Install", exact=True).click()
    row.get_by_role("button", name="Add", exact=True).click()
    page.locator("#add-apply").click()
    page.locator("#cabinet-dialog").get_by_role("button", name="No", exact=True).click()
    page.locator("article.sel .tsel").click()
    expect(page.locator("#block h2")).to_have_text("ROCKMAN AMP")
    expect(page.locator("#block .choice select option:checked")).to_have_text(["CLN1", "ON"])
    expect(page.locator("#block .instance-scene")).to_have_text("SCENE A · ON")
    assert page.locator("#block .prm input[type=range]").evaluate_all(
        "sliders=>sliders.map(s=>s.value)") == ["50", "50", "50", "30"]
    chorus = page.get_by_role("slider", name="CHORUS")
    expect(chorus).to_have_attribute("aria-valuetext", "50%")
    number = page.get_by_role("spinbutton", name="CHORUS value")
    expect(number).to_have_value("50")
    number.fill("62")
    number.press("Enter")
    expect(chorus).to_have_value("62")
    chorus.fill("37")
    expect(number).to_have_value("37")
    expect(chorus).to_have_attribute("aria-valuetext", "37%")
    mode = page.locator('#block select[aria-label="MODE"]')
    expect(mode.locator("option")).to_have_text(["DIST", "EDGE", "CLN1", "CLN2"])
    mode.select_option("3")
    expect(mode).to_have_value("3")
    page.locator("#block summary").filter(has_text="Micro Preset").click()
    expect(page.locator('#block select[aria-label="Micro Preset"] option:checked')).to_have_text("Factory Default")
    page.locator("#block").get_by_role("button", name="Load", exact=True).click()
    expect(mode).to_have_value("2")
    expect(number).to_have_value("50")
    expect(chorus).to_have_attribute("aria-valuetext", "50%")
    page.locator("#block .close-effect").click()
    page.locator("#tab-memory").click()
    bank = page.locator("#memory-map button").filter(has_text="DEFAULT")
    expect(bank).to_contain_text("3/40")
    bank.click()
    with page.expect_download() as pack:
        page.get_by_text("Export with effects", exact=True).click()
    assert pack.value.path().stat().st_size > 1000
    page.keyboard.press("Escape")
    page.get_by_role("button", name="Other tools").click()
    with page.expect_popup() as popup:
        page.locator('a[href="chocolate.html"]').click()
    controller = popup.value
    status(controller, "Offline")
    controller.get_by_role("button", name="Presets", exact=True).click()
    expect(controller.locator("#switches")).to_contain_text("Tuner")
    controller.locator('a[href="editor.html"]').click()
    status(controller, "Offline")
    assert not errors

    # Synthetic publication in the temporary tree only.
    catalog = site / "modules/catalog.json"
    data = json.loads(catalog.read_bytes())
    template = next(m for m in data["modules"] if m["name"] == "COMPUTRESSOR")
    image = bytearray((site / "modules" / template["file"]).read_bytes())
    image[40:60] = b"OFFLINE TEST\0CMP".ljust(20, b"\0")
    row = dict(template, name="OFFLINE TEST", id=0x53575431, file="prebuilt/53575431.llfx",
               distribution="prebuilt", license="GPL-3.0-only", licenseText="Local test. See LICENSE.",
               abi=f"{image[5]}.{image[6]}", parameterCount=image[32])
    data["modules"].append(row)
    resource = "modules/" + row["file"]
    binary = site / resource
    binary.parent.mkdir(exist_ok=True)

    def release(version):
        struct.pack_into("<II", image, 12, row["id"], version)
        struct.pack_into("<I", image, len(image)-4, zlib.crc32(image[:-4]))
        row.update(version=version, sha256=hashlib.sha256(image).hexdigest())
        binary.write_bytes(image)
        catalog.write_text(json.dumps(data))
        publish()

    def version():
        return page.evaluate("""async()=> (await (await fetch('modules/catalog.json')).json()).modules.at(-1).version""")

    release(1)
    page.locator("#tab-library").click()
    result = page.locator("#library-online").get_by_text("OFFLINE TEST", exact=True)
    expect(result).to_have_count(0)
    for session in offline_sessions:
        session.detach()
    blocked.clear()
    browser.set_offline(False)
    expect(result).to_have_count(1, timeout=15000)
    assert version() == 1
    page.evaluate("""() => navigator.locks.request("compute-editors-v1:/compute-blackbox/update",()=>{})""")
    traffic.clear()
    release(2)
    blocked.add(resource)
    page.locator("#library-refresh").click()
    status(page, PENDING)
    assert version() == 1
    blocked.clear()
    binary.write_bytes(b"partial")
    page.evaluate("""() => {
      window.failedUpdates=0;
      navigator.serviceWorker.addEventListener("message",e=>{
        if(e.data.offline==="previous") ++failedUpdates;
      });
    }""")
    page.locator("#library-refresh").click()
    page.wait_for_function("failedUpdates===1")
    assert version() == 1
    binary.write_bytes(image)
    traffic.clear()
    page.locator("#library-refresh").click()
    # Wait for the worker to finish the retry before sampling the HTTP log.
    status(page, READY)
    assert version() == 2
    assert [p for p in traffic if p.endswith(".llfx")] == [resource], traffic
    assert page.evaluate("""async()=> {
      const library=await import('./module-library.js');
      return (await library.downloadModule((await library.moduleCatalog()).at(-1))).length;
    }""") == len(image)

    # The next navigation gets the updated app. Older tabs keep lazy imports.
    html = site / "editor.html"
    html.write_text(html.read_text().replace("<body>", '<body data-updated="yes">'))
    lazy = site / "cab-wav.js"
    lazy.write_text(lazy.read_text()+"\nexport const updated=true;\n")
    data["modules"].pop()
    catalog.write_text(json.dumps(data))
    binary.unlink()
    publish()
    page.locator("#library-refresh").click()
    expect(result).to_have_count(0, timeout=15000)
    assert not controller.evaluate("async()=>!!(await import('./cab-wav.js?lazy')).updated")
    assert not controller.locator("body").get_attribute("data-updated")
    browser.set_offline(True)
    blocked.add("*")
    controller.reload()
    expect(controller.locator("body")).to_have_attribute("data-updated", "yes")
    assert controller.evaluate("async()=>!!(await import('./cab-wav.js?lazy')).updated")
    blocked.clear()
    browser.set_offline(False)
    status(controller, READY)
    # Removal of one cached file must not lose Demo data or require a
    # fresh copy of the complete library.
    page.evaluate("""async hash=>{
      const cache=await caches.open("compute-editors-v1:"+new URL(".",location.href).pathname);
      if (!await cache.delete(new URL(".offline/sha256/"+hash,location.href))) throw Error("not cached");
    }""", files[missing])
    browser.set_offline(True)
    page.locator("#library-refresh").click()
    status(page, "Offline access incomplete")
    traffic.clear()
    browser.set_offline(False)
    status(page, READY)
    assert missing in traffic and not any(p.endswith(".llfx") for p in traffic)
    assert not controller.goto(base+"index.html").from_service_worker
    assert controller.evaluate("navigator.serviceWorker.controller===null")
    assert not errors
    browser.close()
    server.shutdown()
    server.server_close()
    print("PASS offline cold start, scopes, all", len(files), "resources, Demo Memory, Chocolate, retry, live library and pinned tabs")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp, sync_playwright() as pw:
        run(pw, Path(temp))
