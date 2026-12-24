# SPDX-License-Identifier: GPL-3.0-only
"""The M6 firmware model can identify itself but cannot start an editor session."""
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
from threading import Thread

from playwright.sync_api import sync_playwright, expect


def main():
    model = subprocess.Popen([sys.executable, "-u", "tests/m5_pedal.py"],
                             env={**os.environ, "PEDAL_MODEL": "build/host/m6-pedal.so"},
                             stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

    def command(line):
        model.stdin.write(line + "\n")
        model.stdin.flush()
        return json.loads(model.stdout.readline())

    server = ThreadingHTTPServer(("127.0.0.1", 0), partial(SimpleHTTPRequestHandler, directory="web"))
    Thread(target=server.serve_forever, daemon=True).start()
    try:
        with sync_playwright() as pw:
            browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
            page = browser.new_page()
            page.expose_function("modelWire", lambda wire: command("wire " + wire))
            page.add_init_script("""Object.defineProperty(navigator, 'requestMIDIAccess', {value: async () => {
              const input = {id:'in',name:'USB-Midi',state:'connected',async open(){}};
              const output = {id:'out',name:'USB-Midi',state:'connected',async open(){}, async send(frame) {
                const hex = Array.from(frame, x => x.toString(16).padStart(2,'0')).join('');
                const reply = await modelWire(hex);
                input.onmidimessage?.({data:Uint8Array.from(reply.match(/../g) || [], x => parseInt(x,16))});
              }};
              return {inputs:new Map([['in',input]]), outputs:new Map([['out',output]])};
            }});""")
            page.route("https://raw.githubusercontent.com/**", lambda route: route.abort())
            page.goto(f"http://127.0.0.1:{server.server_port}/editor.html")
            connect = page.get_by_role("button", name="Connect", exact=True)
            connect.click()
            expect(page.locator("#state")).to_contain_text("Install COMPUTE 0.8.0-alpha")
            expect(page.locator("#live-new")).to_be_disabled()
            expect(page.locator("#legacy-manager")).to_have_count(0)
            assert command("cold") == 0
            browser.close()
        print("PASS Chromium refused the M6 session before library access")
    finally:
        model.stdin.close()
        model.wait(timeout=10)
        server.shutdown()
        server.server_close()


if __name__ == "__main__":
    main()
