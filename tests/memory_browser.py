# SPDX-License-Identifier: GPL-3.0-only
"""Shared editor layout, real file pickers and IndexedDB across reloads."""
import json
import shutil
import zipfile
from pathlib import Path
from playwright.sync_api import expect, sync_playwright
from copilot_browser import ORIGIN, WEB, serve


def check(page):
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.route(ORIGIN+"/**", serve)
    page.route("**/demo-page.js?*", lambda r:r.fulfill(
        body=(WEB/"demo-page.js").read_text()+"\nwindow.peer=pedal;", content_type="text/javascript"))
    page.goto(ORIGIN+"/demo.html")
    expect(page.locator(".tile.on")).to_have_count(3,timeout=15000)
    page.evaluate("document.fonts.ready")
    fonts=page.evaluate("""performance.getEntriesByType("resource")
      .filter(e=>e.name.includes("/fonts/")).map(e=>[e.name.split('/').pop(),e.decodedBodySize])""")
    assert len(fonts)==3 and 0<sum(size for _,size in fonts)<160000, fonts
    page.evaluate("""()=>{
      const send=peer.exchange.bind(peer);
      window.requests=[];
      // The pedal is persisted as data. Keep the probe non-enumerable.
      Object.defineProperty(peer,"exchange",{configurable:true,value:(header,data)=>{
        requests.push(header[0]);return send(header,data);
      }});
    }""")
    page.locator("#tab-memory").click()
    expect(page.locator("#memory-view")).to_have_accessible_name("Memory")
    expect(page.locator("#memory-view")).not_to_contain_text("USERSPACE")
    tiles=page.locator("#memory-map button")
    bank=tiles.filter(has_text="DEFAULT")
    expect(bank).to_contain_text("3/40")
    # One state probe for DMA cache and directory pages, no bank scans.
    assert page.evaluate("requests.includes(5) && requests.every(op=>op===5 || op===35)")
    page.locator("#tab-sound").click()
    page.set_viewport_size({"width":390,"height":844})
    # Check before the first resize callback as well as after layout.
    assert page.evaluate("""()=>{
      requests.length=0;
      document.getElementById("tab-memory").click();
      return document.documentElement.scrollWidth<=innerWidth;
    }""")
    expect(bank).to_be_visible()
    page.wait_for_function("document.getElementById('memory-map').scrollWidth<=innerWidth")
    picker=page.locator("#memory-categories")
    groups=page.locator("#memory-groups")
    picker.click()
    names=[c["name"] for c in json.loads((WEB.parent/"sdk/llfx/categories.json").read_bytes())]
    assert groups.locator("input").evaluate_all("boxes=>boxes.map(b=>b.ariaLabel)")==names
    expect(groups.get_by_role("checkbox",name="Other",exact=True)).to_be_disabled()
    assert groups.evaluate("el=>el.scrollWidth<=el.clientWidth && el.getBoundingClientRect().right<=innerWidth")
    page.keyboard.press("Escape")
    expect(picker).to_be_focused()
    page.set_viewport_size({"width":1280,"height":900})
    assert page.evaluate("requests")==[35]
    page.evaluate("delete peer.exchange")
    tiles.filter(has_text="Free space").click()
    expect(page.locator("#memory-menu")).to_contain_text("From Computer")
    page.keyboard.press("Escape")
    bank.click()
    with page.expect_download() as save:
        page.get_by_text("Export with effects",exact=True).click()
    pack=save.value
    with zipfile.ZipFile(pack.path()) as z:
        assert not z.testzip()
        entries=json.loads(z.read("manifest.json"))["entries"]
        assert len(entries)==9, entries
    files=[WEB/"basic"/f for f in ("orange-squeezer.llfx","opto-comp.llfx")]
    page.locator("#memory-files").set_input_files(files)
    menu=page.locator("#memory-menu")
    expect(menu).to_contain_text("2 effects")
    menu.get_by_text("Install",exact=True).click()
    expect(page.locator("#memory-progress")).to_contain_text("Installed 2")
    for f in files:
        tiles.filter(has_text=f.stem.split("-")[0].upper()).click()
        with page.expect_download() as download:
            page.locator("#memory-options").get_by_text("Download").click()
        assert download.value.path().read_bytes()==f.read_bytes()
    tiles.filter(has_text="FET COMP").click()
    page.get_by_text("Used by",exact=True).click()
    expect(menu).to_contain_text("DEFAULT · 00 — Clean Space")
    page.keyboard.press("Escape")
    unused=page.locator("#memory-unused")
    unused.click()
    expect(unused).to_have_attribute("aria-pressed","true")
    expect(bank).to_be_visible()
    expect(bank).to_have_attribute("aria-pressed","false")
    expect(tiles.filter(has_text="FET COMP")).to_have_attribute("aria-pressed","false")
    expect(tiles.filter(has_text="OPTO COMP")).to_have_attribute("aria-pressed","true")
    unused.click()
    geometry=tiles.evaluate_all("tiles=>tiles.map(t=>[t.offsetLeft,t.offsetTop,t.offsetWidth,t.offsetHeight])")
    picker.click()
    comp=groups.get_by_role("checkbox",name="Comp",exact=True)
    reverb=groups.get_by_role("checkbox",name="Reverb",exact=True)
    comp.check()
    reverb.check()
    expect(page.locator("#memory-count")).to_have_text("4 selected")
    reverb.uncheck()
    page.keyboard.press("Escape")
    expect(page.locator("#memory-count")).to_have_text("3 selected")
    tiles.filter(has_text="FET COMP").click()
    picker.click()
    assert comp.evaluate("el=>el.indeterminate")
    comp.click()
    expect(comp).to_be_checked()
    unused.click()
    expect(groups).to_be_hidden()
    expect(page.locator("#memory-count")).to_have_text("2 selected")
    assert geometry==tiles.evaluate_all("tiles=>tiles.map(t=>[t.offsetLeft,t.offsetTop,t.offsetWidth,t.offsetHeight])")
    after=page.locator("#memory-free").inner_text().split("→")[1].strip()
    with page.expect_download() as selected:
        page.locator("#memory-download").click()
    archive=selected.value.path().read_bytes()
    page.locator("#memory-delete").click()
    menu.get_by_text("Delete",exact=True).click()
    expect(page.locator("#memory-progress")).to_contain_text("Deleted 2")
    expect(page.locator("#memory-free")).to_have_text(after)
    page.locator("#memory-view").evaluate("""(el,bytes)=>{
      const dataTransfer=new DataTransfer();
      dataTransfer.items.add(new File([Uint8Array.from(bytes)],'test.compute-pack'));
      el.dispatchEvent(new DragEvent('drop',{dataTransfer,bubbles:true,cancelable:true}));
    }""",list(archive))
    menu.get_by_text("Install",exact=True).click()
    expect(page.locator("#memory-progress")).to_contain_text("Installed 2")
    # Two conflicts, one confirmation. Keeping a version must leave its bytes untouched.
    rockman = WEB.parent / "archive/llfx/rockman-dist/rockman-dist-v1.llfx"
    current = rockman.with_name("rockman-dist-v6.llfx")
    page.locator("#memory-files").set_input_files(rockman)
    menu.get_by_text("Install",exact=True).click()
    expect(page.locator("#memory-progress")).to_contain_text("Installed 1")
    page.locator("#memory-files").set_input_files([current, WEB / "compat/abi14/fet-comp.llfx"])
    expect(menu).to_contain_text("Version conflicts")
    boxes = menu.get_by_role("checkbox")
    expect(boxes).to_have_count(2)
    for box in boxes.all():
        expect(box).to_be_checked()
    install = menu.get_by_role("button", name="Install", exact=True)
    expect(menu).to_contain_text("2 to write")
    expect(menu).to_contain_text("KiB required")
    expect(menu).to_contain_text("affected presets")
    menu.get_by_role("checkbox", name="FET COMP").uncheck()
    expect(menu).to_contain_text("1 to write")
    expect(menu).not_to_contain_text("affected presets")
    rock = menu.get_by_role("checkbox", name="ROCKMAN DIST")
    rock.uncheck()
    expect(install).to_be_disabled()
    rock.check()
    install.click()
    expect(menu).to_be_hidden()
    expect(page.locator("#memory-progress")).to_contain_text("Installed 1")
    page.locator("#memory-files").set_input_files([current, WEB / "basic/fet-comp.llfx"])
    expect(page.locator("#memory-progress")).to_contain_text("2 already installed")
    page.locator("#memory-files").set_input_files(rockman)
    expect(menu.get_by_role("checkbox")).to_be_checked()
    menu.get_by_role("button", name="Cancel", exact=True).click()
    expect(page.locator("#memory-import")).to_be_enabled()
    page.locator("#memory-files").set_input_files(current)
    expect(page.locator("#memory-progress")).to_contain_text("1 already installed")
    page.locator("#memory-files").set_input_files(dict(name="bad.compute-pack",mimeType="application/zip",buffer=archive[:-1]))
    expect(page.locator("#memory-progress")).to_contain_text("damaged")
    page.reload()
    expect(page.locator(".tile.on")).to_have_count(3)
    # A directory change without a notification must force reconciliation.
    page.evaluate("""bytes=>peer.install(Uint8Array.from(bytes)).id""",
                  list((WEB/"basic"/"orange-squeezer.llfx").read_bytes()))
    page.locator("#tab-memory").click()
    expect(tiles.filter(has_text="ORANGE SQZR")).to_be_visible()
    page.locator("#memory-files").set_input_files(dict(name=pack.suggested_filename,mimeType="application/zip",buffer=pack.path().read_bytes()))
    expect(page.locator("#memory-progress")).to_contain_text("9 already installed")
    page.locator("#tab-sound").click()
    assert not errors,errors


def layout(page):
    page.wait_for_function("window.peer!==undefined")
    fixture=Path("build/host/fixtures/UI4.llfx")
    if fixture.exists():
        page.evaluate("image=>window.ui=peer.install(Uint8Array.from(image)).id",list(fixture.read_bytes()))
    page.evaluate("document.fonts.ready")
    for count,parallel in [(3,0),(5,0),(8,0),(16,0),(3,1),(5,1),(8,1),(14,1),(0,0)]:
        page.evaluate("""([count,parallel])=>{
          if (!count) return document.getElementById("live-new").click();
          const mods=[...peer.modules.values()], comp=mods.find(m=>m.name==="FET COMP");
          peer.working.slots.fill(null);
          peer.seed(Array.from({length:count},(_,i)=>i===1 && window.ui?peer.modules.get(ui):comp));
          Object.assign(peer.working,{parallel,pre:0,mid:Math.ceil(count/2),end:count});
          document.dispatchEvent(new Event('visibilitychange'));
        }""",[count,parallel])
        expect(page.locator("article.tile")).to_have_count(count)
        expect(page.locator(".junction")).to_have_count(2*parallel)
        for width in [890,1280,1920,2560,3840,390]:
            page.set_viewport_size({"width":width,"height":920})
            result=page.evaluate("""()=>{
              const el=s=>document.querySelector(s), rect=s=>el(s).getBoundingClientRect();
              const sound=rect('.sound'),chain=el('#live-chain'), box=rect('#block'), area=rect('#live-controls');
              const css=s=>getComputedStyle(el(s));
              const edge=rect('.presets').right+parseFloat(css('.sound').paddingLeft);
              const aligned=s=>Math.abs(rect(s).left-edge)<=1;
              const right=rect('#live-chain').right,left=rect('#live-chain').left;
              chain.scrollLeft=0;
              const start=chain.querySelector('.io')?.getBoundingClientRect().left;
              chain.scrollLeft=chain.scrollWidth;
              const end=[...chain.querySelectorAll('.io')].at(-1)?.getBoundingClientRect().right;
              chain.scrollLeft=0;
              return [document.documentElement.scrollWidth<=innerWidth,box.width<=1024,
                Math.abs(area.left-rect('#live-editor').left)<=2 && rect('.presets').left===area.left, left>=sound.left+1,right<=sound.right-1,
                innerWidth<=700 || ['.preset-head','.performance-row','.chain-wrap','.sound-tools'].every(aligned) && (!box.width || aligned('#block')),
                innerWidth<=700 || (start===undefined ? aligned(".cap-io") && rect(".cap-io:last-child").right<=sound.right : start>=left-1 && end<=right+1),
                css('.sound').backgroundColor==='rgb(12, 17, 27)',css('#block').backgroundColor==='rgb(16, 23, 34)',
                css('.presets').backgroundColor==='rgb(7, 11, 19)',css('.sound').borderLeftWidth==='0px',
                ['borderTopWidth','borderBottomWidth'].every(k=>css('.chain-wrap')[k]===(innerWidth>700?'1px':'0px'))]
            }""")
            assert all(result),(count,parallel,width,result)
            if count and width>700 and fixture.exists():
                axis=page.locator("#block").bounding_box()["x"]
                page.locator('[data-slot="1"] .tsel').click()
                expect(page.locator(".ui4")).to_be_visible()
                assert abs(page.locator("#block").bounding_box()["x"]-axis)<1
                assert page.locator(".ui4-dial").first.evaluate("d=>d.offsetWidth>=34 && d.offsetWidth<=40")
                page.locator('[data-slot="0"] .tsel').click()
                expect(page.locator("#block h2")).to_have_text("FET COMP")
        page.set_viewport_size({"width":1280,"height":900})


if __name__=="__main__":
    with sync_playwright() as pw:
        browser=pw.chromium.launch(executable_path=shutil.which("chromium"))
        page=browser.new_page()
        page.set_default_timeout(7000)
        check(page)
        layout(page)
        browser.close()
        print("PASS Memory operations, ZIP, persistence, serial and parallel desktop/mobile workspace")
