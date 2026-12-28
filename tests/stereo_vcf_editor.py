"""Check the staged STEREO VCF through the Sound Editor's demo device."""
import mimetypes
from urllib.parse import urlparse

from copilot_browser import ORIGIN, WEB, serve
from playwright.sync_api import expect, sync_playwright


def main():
    mimetypes.add_type("application/javascript", ".js")
    with sync_playwright() as pw:
        browser = pw.chromium.launch()
        page = browser.new_page(viewport={"width": 1280, "height": 920})
        errors = []
        page.on("pageerror", lambda error: errors.append(str(error)))

        def route(request):
            if not request.request.url.startswith(ORIGIN + "/"):
                return request.abort()
            if urlparse(request.request.url).path == "/demo-page.js":
                source = (WEB / "demo-page.js").read_text(encoding="utf-8")
                start = source.index("    const names=")
                end = source.index("} catch", start)
                seed = ('    const vcf = catalog.find(row => row.name === "STEREO VCF");\n'
                        '    pedal.seed([pedal.install(await downloadModule(vcf))]);\n')
                return request.fulfill(body=source[:start] + seed + source[end:],
                                       content_type="application/javascript")
            return serve(request)

        page.route("**/*", route)
        page.goto(ORIGIN + "/demo.html")
        slot = page.locator('article[data-slot="0"] .tsel')
        slot.click()
        grid = page.locator(".ui4")
        sync = page.get_by_label("SYNC", exact=True)
        division = grid.locator('select[aria-label="LFO RATE"]')
        expect(grid).to_contain_text("0.63 Hz")
        sync.select_option("1")
        expect(division).to_be_visible()
        expect(division).to_have_value("3")
        division.select_option("12")
        sync.select_option("0")
        expect(division).to_be_hidden()
        expect(grid).to_contain_text("0.63 Hz")
        sync.select_option("1")
        expect(division).to_have_value("12")

        for width in (1280, 390):
            page.set_viewport_size({"width": width, "height": 880})
            if not grid.is_visible():
                slot.click()
            fields = grid.locator("[data-control-index]:visible")
            expect(fields).to_have_count(10)
            assert fields.evaluate_all("els => els.map(el => Number(el.dataset.controlIndex))") == [
                0, 1, 2, 3, 4, 11, 6, 7, 8, 9
            ]
            assert page.evaluate("document.documentElement.scrollWidth") <= width
        assert not errors, errors
        print("PASS STEREO VCF controls at 1280/390 px and independent free-rate/division recall")
        browser.close()


if __name__ == "__main__":
    main()
