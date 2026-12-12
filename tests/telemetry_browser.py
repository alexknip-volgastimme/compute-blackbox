"""Run firmware installation and resume in Chromium without touching a pedal or D1."""
import shutil

from playwright.sync_api import expect, sync_playwright

from copilot_browser import ORIGIN, serve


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
    page.add_init_script('Object.defineProperty(navigator, "requestMIDIAccess", {value: async () => ({})});')
    page.on("dialog", lambda dialog: dialog.accept())
    url = ORIGIN + "/index.html?version=m12-nor-dump-01"
    page.goto(url)
    page.evaluate("""async () => {
        const {Updater} = await import('./pxota.js?v=web-recovery-1');
        const input = {id: 'in'}, output = {id: 'out'};
        window.pedal = {id: {text: 'BlackBox_972', model: 'BlackBox'},
            inputId: input.id, outputId: output.id, name: 'Test pedal'};
        Updater.prototype.identify = async () => window.pedal;
        Updater.prototype.find = async () => ({id: window.pedal.id, link: {input, output, close(){}}});
        Updater.prototype.installOn = async () => {};
        Updater.prototype.resume = async () => true;
    }""")
    page.locator("#connect").click()
    with page.expect_console_message(predicate=lambda msg: "[COMPUTE statistics]" in msg.text):
        page.locator("#install").click()
        expect(page.locator("#msg")).to_contain_text("Installed COMPUTE")
    assert len(attempts) == 3 and attempts == [attempts[0]] * 3 and not delivered

    page.evaluate("window.pedal.id = {text: 'ota-OpenPocket_902', model: 'ota-OpenPocket'}")
    page.locator("#connect").click()
    with page.expect_console_message(predicate=lambda msg: "[COMPUTE statistics]" in msg.text):
        page.locator("#resume").click()
        expect(page.locator("#msg")).to_contain_text("Installed COMPUTE")
    assert len(attempts) == 6 and attempts[3:] == [attempts[3]] * 3 and not delivered

    reachable = True
    page.reload()
    page.wait_for_function("!localStorage.getItem('compute.installation-statistics.pending')")
    assert delivered == [attempts[0], attempts[3]]
    for event in delivered:
        assert set(event) == {"id", "type", "version", "module"}
        assert event["type"] == "firmware_install" and event["module"] is None
        assert event["version"] == "m12-nor-dump-01"
    assert delivered[0]["id"] != delivered[1]["id"]
    page.close()


if __name__ == "__main__":
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        run(browser)
        print("PASS Chromium install and resume, connection closed, diagnostics and replay after reload")
