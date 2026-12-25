"""Run firmware installation and resume in Chromium without touching a pedal or D1."""
import shutil
from urllib.parse import urlsplit

from playwright.sync_api import expect, sync_playwright

from copilot_browser import ORIGIN, packed, serve


def run(browser):
    page = browser.new_page()
    page.route(ORIGIN + "/**", serve)
    delivered = []
    attempts = []
    reachable = False

    def telemetry(route):
        assert route.request.method == "POST", "Statistics should not use preflight"
        assert route.request.headers["content-type"] == "text/plain;charset=UTF-8"
        event = route.request.post_data_json
        attempts.append(event)
        if not reachable:
            route.abort("connectionclosed")
            return
        delivered.append(event)
        route.fulfill(status=204, headers={"Access-Control-Allow-Origin": ORIGIN})

    page.route("https://compute-telemetry.kraftknip-dde.workers.dev/**", telemetry)
    def identity(name):
        body = name.encode().ljust(27, b"\0")
        return packed(bytes([0, 89, 17, 27, 0, 0]) + body + bytes([~sum(body) & 255]))

    handshake = [240, 0, 50, 69, 0, 0, 0, 64, 127, 247]
    with page.expect_request(lambda request: urlsplit(request.url).path == "/pxota.js") as pxota:
        page.goto(ORIGIN + "/index.html")
    page.evaluate("""async ([url, handshake, app, loader]) => {
        const {Updater, pack7, unpack7} = await import(url);
        const input = {id: 'in', name: 'Test pedal', state: 'connected', connection: 'open', async open() {}};
        const output = {...input, id: 'out', send(frame) {
            if (frame.join() === handshake.join()) {
                input.onmidimessage({data: window.inLoader ? loader : app});
            } else {
                const header = unpack7(frame.slice(1, -1)).slice(6, 13);
                if (header[0] !== 9) throw Error('Unexpected MIDI command');
                const info = header[5] === 1
                    ? new TextEncoder().encode('COMPUTE|0.8.1|Legacy|LIB5|1.4|5d80b381524c')
                    : [16, 255, 1, 255, 255, 255, 128];
                const body = [...header, 0, ...info];
                input.onmidimessage({data: [
                    240, ...pack7([0, 89, 73, body.length, 0, 0, ...body,
                        ~body.reduce((a, b) => a + b, 0) & 255]), 247,
                ]});
            }
        }};
        const access = {inputs: new Map([[input.id, input]]), outputs: new Map([[output.id, output]])};
        Object.defineProperty(navigator, 'requestMIDIAccess', {value: async () => access});
        Updater.prototype.installOn = async function (device) {
            if (device.id.text !== 'BlackBox_974') throw Error('Wrong install target');
            device.link.close();
        };
        Updater.prototype.resume = async function () {
            const device = await this.find(id => id.text === 'ota-OpenPocket_904');
            if (!device) return false;
            device.link.close();
            return true;
        };
    }""", [pxota.value.url, handshake, identity("BlackBox_974"), identity("ota-OpenPocket_904")])
    version = page.locator("#firmware-version").input_value()
    page.locator("#basic-modules").uncheck()
    page.locator("#connect").click()
    expect(page.locator("#state")).to_have_text("Connected")
    with page.expect_console_message(predicate=lambda msg: "[COMPUTE statistics]" in msg.text):
        page.locator("#install").click()
        expect(page.locator("#msg")).to_contain_text("Completed · Package sent")
    assert len(attempts) == 3 and attempts == [attempts[0]] * 3 and not delivered

    page.evaluate("window.inLoader = true")
    page.locator("#connect").click()
    expect(page.locator("#state")).to_have_text("Connected")
    with page.expect_console_message(predicate=lambda msg: "[COMPUTE statistics]" in msg.text):
        page.locator("#resume").click()
        expect(page.locator("#msg")).to_contain_text("Completed · Package sent")
    assert len(attempts) == 6 and attempts[3:] == [attempts[3]] * 3 and not delivered

    reachable = True
    page.reload()
    page.wait_for_function("!localStorage.getItem('compute.installation-statistics.pending')")
    assert delivered == [attempts[0], attempts[3]]
    for event in delivered:
        assert set(event) == {"id", "type", "version", "module"}
        assert event["type"] == "firmware_install" and event["module"] is None
        assert event["version"] == version
    assert delivered[0]["id"] != delivered[1]["id"]
    page.close()


if __name__ == "__main__":
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        run(browser)
        print("PASS Chromium install and resume, connection closed, diagnostics and replay after reload")
