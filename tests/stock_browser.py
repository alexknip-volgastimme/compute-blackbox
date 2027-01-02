# SPDX-License-Identifier: GPL-3.0-only
"""Run after stock.mjs. Local originals, fake Web MIDI, no external traffic."""
from pathlib import Path
import io
import zipfile as archives
import shutil
import sys
from playwright.sync_api import sync_playwright, expect
from copilot_browser import ORIGIN, serve
from lib6_connection import CURRENT


def run(browser, fw=None, zipfile=None, mode=None):
    direct = mode == "--direct"
    bench = direct or mode in ("--layout","--reverse")
    src,dst = (23,20) if mode == "--reverse" else (20,23)
    work = Path("build/stock-test")
    page = browser.new_page(viewport={"width": 390, "height": 850})
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.route("**/*", lambda route: route.abort())
    page.route(ORIGIN + "/**", serve)
    if not fw:
        work = Path("build/usb-test")
    if bench:
        page.route("https://web.archive.org/**/BlackBox.fwsc", lambda r: r.fulfill(path=fw, headers=headers))
        with archives.ZipFile(zipfile) as archive, io.BytesIO() as data:
            with archives.ZipFile(data, "w", archives.ZIP_DEFLATED) as small:
                for name in archive.namelist():
                    if name.endswith(("blackbox_am4_ampCab.bin","blackbox_am4_preset.bin")):
                        small.writestr(name,archive.read(name))
            sounds = data.getvalue()
        headers = {"Access-Control-Allow-Origin": ORIGIN}
        page.route("https://*.aliyuncs.com/**/BlackBox.fwsc", lambda r: r.fulfill(path=fw, headers=headers))
        page.route("https://*.aliyuncs.com/**/M-EFCS.zip", lambda r: r.fulfill(body=sounds, headers=headers))
    for name in ("direct20","direct20stage","direct20service","direct20plan","lay23","lay23.tr","lay20","lay20.tr","layout-ufw","input","service","service-stage","transfer","reader-stage","reader","source.compute-device", "usb-test-stage", "usb", "usb-tr", "usb-backup", "backup", "current-usb", "current-stage", "current-tr", "current-backup"):
        page.route(ORIGIN + "/test-" + name,
                   lambda route: route.fulfill(body=(work/route.request.url.split("/test-",1)[1]).read_bytes()))
    page.add_init_script("""window.midi={inputs:new Map(),outputs:new Map()};
      Object.defineProperty(navigator,'requestMIDIAccess',{value:async()=>midi})""")
    page.goto(ORIGIN + ("/index.html?recovery=advanced" if direct else "/index.html"))
    expect(page.locator("#migration-tool-title")).to_have_text("Restore Stock")
    for element in ("#stock-card","#action-stock","#installCard","#install"):
        expect(page.locator(element)).to_be_visible()
    if not direct:
        expect(page.locator("#advanced")).to_be_hidden()
    expect(page.locator("#stock-go")).to_be_hidden()
    expect(page.locator("#stock-local")).to_be_hidden()
    expect(page.locator("#stock-go")).to_be_disabled()
    assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
    page.evaluate("""async ([isBackup,bench,src,dst,direct]) => {
      const standard=await import("./pxota.js?v=ota-1");
      const {crc32}=await import("./stock-assets.js?v=native-5");
      const {Updater,pack7,unpack7,TIMING}=standard;
      TIMING.afterUpgrade=TIMING.afterStep1=TIMING.afterWrite=0;
      const load=async path=>new Uint8Array(await (await fetch("./test-"+path)).arrayBuffer());
      const [source,raw,service,transfer,backup,original]=await Promise.all((direct?["direct20","direct20stage","direct20service","direct20plan"]:bench?["input","lay"+src,"layout-ufw","lay"+src+".tr"]:isBackup?["input","service-stage","service","transfer","reader-stage","source.compute-device"]:["input","current-stage","current-usb","current-tr","current-backup","backup"]).map(load));
      const same=(a,b)=>a.length===b.length && a.every((v,i)=>v===b[i]);
      const check=(v,msg)=>{if(!v) throw Error(msg)};
      window.model={id:"BlackBox_972",captures:0,upgrades:0,reads:0,interrupt:true};
      const m=model;
      if (bench) Object.assign(m,{id:"BlackBox_0"+src,interrupt:false});
      if (direct) Object.assign(m,{id:"BlackBox_974",direct:true});
      if (!isBackup) m.clearScratch=()=>source.fill(255,0xe0000,0xe5000);
      const {currentService,readerID,writerID}=await import("./stock-plan.js?v=backup-089-pono");
      const writer=currentService(writerID), reader=direct?"ota-COMPUTE-Legacy_008":bench?"ota-COMPUTE-Factory_009":currentService(readerID);
      const inService=()=>m.id===writer || m.id===reader;
      const readService=isBackup && await load("reader");
      const port=(id,name)=>({id,name,state:"connected",open:async()=>{}});
      const input=port("in","A very strange instrument"),output=port("out","No label");
      midi.inputs.set("wrong",port("wrong",""));
      midi.outputs.set("foreign",{...port("foreign","Controller"),send(f){if(f[1]===34)m.foreign=true;}});
      midi.inputs.set(input.id,input);
      midi.outputs.set(output.id,output);
      const send=data=>input.onmidimessage?.({data:Uint8Array.from(data)});
      const reply=(cmd,body)=>send([240,...pack7([0,89,cmd,body.length&255,body.length>>8,0,...body,
        (~body.reduce((a,b)=>a+b,0)&255)^(m.badChecksum?1:0)]),247]);
      const text=s=>[...new TextEncoder().encode(s)];
      output.send=frame=>{
          if(frame.join()==="240,0,50,69,0,0,0,64,127,247") {
            const b=new Uint8Array(27); b.set(text(m.id)); reply(17,[...b]); return;
          }
          if(frame.join()==="240,34,36,53,127,247"){
            if(inService() || (m.direct && !m.norBusy)) check(m.saved && m.captures>=1,"write before verified NOR");
            m.upgrades++; return;
          }
          if(frame[1]===125){
            if(!m.op) return;
            if(frame[4]===1) send([240,125,79,80,1,m.op,86,0,...text(m.id),0,12,5,52,13,...(m.op>=12?[5,6,7]:[]),247]);
            else {
              check(frame[4]===13,"unexpected editor write");
              send([240,125,79,80,13,frame[5],1,...Array(98).fill(0),...Array.from({length:12},(_,i)=>i),...(m.op>=9?[48,9]:[]),247]);
            }
            return;
          }
          const msg=unpack7(frame.slice(1,-1)), h=msg.slice(6,13), i=h[5]+256*h[6];
          let body=[...h,0],cmd=73;
          if(h[0]===43 || h[0]===9) m.storageRead=true;
          if(msg[2]===35) {
            cmd=35;
            const addr=new DataView(Uint8Array.from(h).buffer).getUint32(1,true);
            const offset=h[0]===5 ? addr-0x70000000+0xbf000 : addr+0xfb000;
            body.push(...transfer.slice(offset,offset+i)); m.reads++;
            if(m.badSound) body[8]^=1;
          } else if(!inService() && (/^BlackBox_0[0-9]{2}$/.test(m.id) || m.op || m.unconfirmed)) body[7]=1;
          else if(h[0]===9) body.push(16,0,inService()?0:1,0,0,0,(m.direct || inService())?64:0);
          else if(m.budget && h[0]===43) body[7]=6;
          else if(m.budget && h[0]===35) body.push(...text("Estimated DSP budget"));
          else if(m.budget && h[0]===5) body.push(0,0,0,0,78,78,0);
          else if(h[0]===43) body.push(120,86,52,18,0,0,0,0,78,...new TextEncoder().encode("custom-test-build"),0);
          else if(h[0]===32) body.push(0,0,0,0,40,0,0,0,0,0,255,0);
          else if(h[0]===61 && !inService() && m.norBusy && i===65535) {body[7]=6; m.parkFailed=true;}
          else if(h[0]===61){
            const image=inService()?(isBackup && m.id===reader ? backup : raw):source;
            if(i===65535) {
              body.push(20,96,133,0,0,0,16,0,...(inService()?[4]:[]));
              m.captures++;m.page=0;
            } else if(i!==65534) {
              if(inService() && i>=2048) {
                const offset=(i-2048)*4096;
                body.push(...new Uint8Array(new Uint32Array([crc32(image.subarray(offset,offset+4096))]).buffer));
              } else {
                const n=inService()?512:128, offset=(i*n)%image.length;
                if(!inService()) check(i===m.page++,"page order");
                else m.pages=(m.pages||0)+1;
                body.push(...image.subarray(offset,offset+n));
                if(m.badIdentity && offset===0xbe000) body[12]^=1;
              }
            }
          } else if(h[0]===62) {m.id="BlackBox_972";m.returned=true;}
          else check([5,12].includes(h[0]),"unexpected USB operation "+h[0]);
          reply(cmd,body);
      };
      window.showDirectoryPicker=async()=>{
        check(!m.folderChosen,"duplicate folder request");m.folderChosen=true;
        check(document.querySelector("#stock-message").textContent.includes("Select a folder"),"missing folder instruction");
        return {getFileHandle:async name=>({name,
        createWritable:async()=>({write:async data=>{
          m.file=new Blob([data]);
          if ((bench || isBackup) && name.endsWith(".bin")) m.bin=same(inService()?(bench?raw:backup):source,data);
          if ((bench || isBackup) && name.endsWith(".sha256")) m.hash=new TextDecoder().decode(data);
          if(name.endsWith("compute-device")) m.saved=same(inService()?raw:source,data.slice(12,-32));
          else if(name.endsWith("op-presets.json")) m.opSaved=JSON.parse(new TextDecoder().decode(data)).slots.length===52;
          else if(name.endsWith("compute-backup")) {
            const {content}=JSON.parse(await m.file.text());
            m.user=content.prefs===0xffffffff && content.sourcePrefs===0x12345678;
          }
        },close:async()=>{}}),getFile:async()=>m.file
      })}};
      Updater.prototype.serve=async(_,bytes,finish)=>{
        if(finish===0xe0000000) {
          if(isBackup && same(bytes,readService)) m.id=reader;
          else {check(same(bytes,service),"unexpected first stage"); m.id=isBackup?writer:reader;}
        } else {
          check(same(bytes,transfer),"unexpected second stage");
          if(m.interrupt) return {finished:false};
          m.id=bench?"BlackBox_0"+dst:isBackup?"BlackBox_970":"BlackBox_020";
        }
        return {finished:true};
      };
    }""", [not fw,bench,src,dst,direct])
    go = page.locator("#stock-go")
    message = page.locator("#stock-message")
    ports = page.locator("#stock-ports")
    expect(ports).to_be_hidden()
    if bench:
        dialogs = []
        page.on("dialog", lambda d: (dialogs.append(d.message), d.dismiss() if len(dialogs)==1 else d.accept()))
        if direct:
            page.locator("#advanced > details > summary").click()
            original = page.locator("#layout-original")
            original.set_input_files(work/"retired.compute-device")
            diag = page.locator("#layout-diagnostics")
            expect(diag).to_contain_text("retired OTA loader at 0xBB000")
            expect(diag).to_contain_text("RF journal: 0xBD000")
            expect(diag).to_contain_text("key_mac: empty")
            assert not page.evaluate("model.captures || model.upgrades")
            original.set_input_files([])
            page.locator("#advanced-options > summary").click()
        page.locator("#connect").click()
        target = page.locator("#stock-version")
        expect(target).to_be_visible()
        assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
        expect(target).to_have_value(str(src))
        if not direct:
            expect(page.locator("#d-fw")).to_have_text("Stock V"+str(src))
        target.select_option(str(dst))
        page.locator("#action-stock").click()
        expect(message).to_contain_text("Cancelled",timeout=60000)
        assert len(dialogs)==1 and not page.evaluate("model.upgrades")
        if not direct:
            page.evaluate("model.interrupt=true")
        page.locator("#action-stock").click()
        if not direct:
            expect(message).to_contain_text("Transfer stopped",timeout=60000)
            expect(go).to_have_text("Resume restore")
            assert not page.locator("#stock-backup").is_visible()
            page.evaluate("model.interrupt=false")
            go.click()
        expect(message).to_contain_text("Completed.",timeout=60000)
        expect(message).to_contain_text("V"+str(dst))
        assert len(dialogs)==2 and dialogs[0]==dialogs[1] and "may replace the bootloader" in dialogs[0], dialogs
        expect(page.locator("#stock-local")).to_be_hidden()
        assert page.evaluate("model.saved && model.upgrades==="+str(2 if direct else 3)+" && model.reads===560")
        if direct:
            expect(diag).to_contain_text("BTIF: valid")
            assert page.evaluate("model.bin && model.hash && model.captures===2")
        else:
            assert page.evaluate("model.bin && model.hash && model.captures===1")
        assert not errors, errors
        page.close()
        return
    # Extra MIDI ports must not force a picker for one responding pair.
    page.evaluate("""midi.inputs.get('in').name='MIDIIN2 (Unknown pedal)';
        midi.outputs.get('out').name='MIDIOUT2 (Unknown pedal)';
        midi.outputs.set('blocked',{...midi.outputs.get('out'),id:'blocked',
            open(){ model.blocked=true; return new Promise(()=>{}); }})""")
    page.locator("#connect").click()
    expect(go).to_be_enabled(timeout=2000)
    assert page.evaluate("model.blocked && midi.outputs.delete('blocked')")
    expect(ports).to_be_hidden()
    assert page.evaluate("!model.storageRead && !model.foreign && !model.upgrades")
    expect(page.locator("#state")).to_have_text("Connected")
    expect(page.locator("#d-fw")).to_have_text("COMPUTE · Version unknown")
    expect(page.locator("#stock-local")).to_be_hidden()
    expect(page.locator("#stock-version-field")).to_be_visible()
    # A second MIDI controller can speak identity but lack backup support.
    page.evaluate("""midi.outputs.set('other',{...midi.outputs.get('out'),id:'other',send(frame) {
        const original=model.id;
        model.id='PocketX_960';
        try { midi.outputs.get('out').send(frame); } finally { model.id=original; }
    }})""")
    page.locator("#connect").click()
    expect(go).to_be_enabled()
    expect(ports).to_be_hidden()
    page.evaluate("midi.outputs.delete('other')")
    # Two responding outputs are ambiguous, even with identical identities.
    page.evaluate("""midi.outputs.set('second',{...midi.outputs.get('out'),id:'second'})""")
    page.locator("#connect").click()
    expect(page.locator("#stock-pair")).to_be_visible()
    page.evaluate("""midi.outputs.delete('second');
        midi.inputs.get('in').name='A very strange instrument';
        midi.outputs.get('out').name='No label'""")
    expect(go).to_be_disabled()
    expect(page.locator("#stock-version")).to_be_hidden()
    page.select_option("#stock-in", "in")
    page.select_option("#stock-out", "out")
    pair = page.locator("#stock-pair")
    page.evaluate("model.badChecksum=true")
    pair.click()
    expect(page.locator("#state")).to_have_text("Choose MIDI ports")
    expect(go).to_be_disabled()
    page.evaluate("model.badChecksum=false;model.unconfirmed=true")
    pair.click()
    expect(page.locator("#state")).to_have_text("Connected")
    expect(page.locator("#d-fw")).to_have_text("COMPUTE · Version unknown")
    expect(go).to_be_enabled()
    assert page.evaluate("!model.storageRead")
    # BlackBox_972 has no direct route to LIB6. Stock recovery remains available.
    expect(page.locator("#install")).to_be_disabled()
    page.locator("#action-stock").click()
    expect(message).to_contain_text("No compatible editor")
    expect(go).to_be_enabled()
    page.evaluate("model.id='BlackBox_023';model.unconfirmed=false")
    page.locator("#connect").click()
    expect(page.locator("#stock-verify")).to_be_visible()
    expect(page.locator("#pkgver")).to_have_text("COMPUTE " + CURRENT)
    expect(page.locator("#install")).to_be_enabled()
    expect(go).to_be_enabled()
    page.evaluate("model.id='BlackBox_972'")
    expect(page.locator("#stock-ports")).to_be_hidden()
    page.locator("#connect").click()
    expect(go).to_be_enabled()
    expect(page.locator("#stock-ports")).to_be_hidden()
    assert page.evaluate("!model.foreign && !model.upgrades")
    assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
    if not fw:
        check_backup(page, work, go, message)
        assert not errors, errors
        page.close()
        return
    page.locator("#action-stock").click()
    expect(message).to_contain_text("automatic download failed")
    expect(page.locator("#stock-fw")).to_be_visible()
    page.locator("#stock-fw").set_input_files(dict(name="bad.fwsc", mimeType="application/octet-stream", buffer=b"bad"))
    page.locator("#action-stock").click()
    expect(message).to_contain_text("original V20 FWSC")
    assert page.evaluate("!model.upgrades && !model.captures")
    page.locator("#stock-fw").set_input_files(fw)
    page.locator("#stock-am4").set_input_files(zipfile)
    dialogs = []
    page.on("dialog", lambda d: (dialogs.append(d.message), d.accept()))
    page.evaluate("model.budget=true;model.badIdentity=true")
    page.locator("#action-stock").click()
    expect(message).to_contain_text("original firmware restarted", timeout=60000)
    assert page.evaluate("model.returned && model.upgrades===1 && !model.user")
    page.evaluate("Object.assign(model,{budget:false,badIdentity:false,captures:0,upgrades:0})")
    dialogs.clear()
    page.locator("#action-stock").click()
    expect(message).to_contain_text("Transfer stopped", timeout=60000)
    expect(go).to_have_text("Resume restore")
    assert len(dialogs) == 1 and page.evaluate("model.saved && model.upgrades===2")
    page.locator("#stock-backup").set_input_files(work/"current-backup")
    expect(page.locator("#stock-leave")).to_be_visible()
    page.evaluate("model.interrupt=false")
    go.click()
    expect(message).to_contain_text("All 120", timeout=30000)
    expect(page.locator("#stock-verify")).to_be_visible()
    assert len(dialogs)==1, dialogs
    assert page.evaluate("[model.captures,model.reads]")==[2,560], page.evaluate("[model.captures,model.reads]")
    page.evaluate("model.badSound=true")
    page.locator("#stock-verify").click()
    expect(message).to_contain_text("differs")
    page.evaluate("""midi.inputs.delete('wrong');midi.outputs.delete('foreign');
       Object.assign(model,{badSound:false,id:'BlackBox_963',op:15,user:false,saved:false,captures:0})""")
    page.locator("#connect").click()
    expect(page.locator("#state")).to_have_text("Connected")
    expect(page.locator("#d-fw")).to_have_text("Version unknown")
    page.locator("#action-stock").click()
    expect(message).to_contain_text("All 120", timeout=60000)
    expect(page.locator("#stock-verify")).to_be_visible()
    assert page.evaluate("model.saved && model.upgrades===5")
    page.evaluate("""Object.assign(model,{op:false,direct:true,id:'Unlabelled synth',saved:false,captures:0})""")
    page.locator("#connect").click()
    expect(page.locator("#state")).to_have_text("Connected")
    expect(page.locator("#stock-ports")).to_be_hidden()
    page.locator("#action-stock").click()
    expect(message).to_contain_text("OTA scratch area is occupied", timeout=60000)
    assert page.evaluate("model.upgrades===5")
    page.evaluate("model.clearScratch()")
    page.locator("#action-stock").click()
    expect(page.locator("#stock-verify")).to_be_visible(timeout=60000)
    expect(message).to_contain_text("All 120")
    assert page.evaluate("model.saved && model.upgrades===7 && !model.foreign")
    page.evaluate("Object.assign(model,{op:8,direct:false,id:'PocketX_963'})")
    page.locator("#connect").click()
    expect(page.locator("#stock-pair")).to_be_visible()
    expect(go).to_be_disabled()
    page.evaluate("model.id='BlackBox_963'")
    page.locator("#connect").click()
    expect(page.locator("#state")).to_have_text("Connected")
    expect(page.locator("#d-fw")).to_have_text("Version unknown")
    expect(page.locator("#stock-target")).to_contain_text("V20")
    assert page.evaluate("model.upgrades===7 && !model.foreign")
    assert not errors, errors
    page.close()


def check_backup(page, work, go, message):
    page.on("dialog", lambda d: d.accept())
    page.evaluate("""midi.inputs.delete('wrong');midi.outputs.delete('foreign')""")
    action = page.locator("#device-action")
    page.evaluate("Object.assign(model,{direct:true,norBusy:true})")
    page.locator("#connect").click()
    expect(go).to_be_enabled()
    page.locator("#action-full").click()
    expect(page.locator("#stock-files")).to_be_hidden()
    expect(message).to_contain_text("Staged backup verified", timeout=60000)
    assert page.evaluate("model.pages===2048")
    assert page.evaluate("model.parkFailed && model.bin && model.hash.includes('.staged.bin') && model.upgrades===1")
    page.evaluate("Object.assign(model,{direct:true,norBusy:false,id:'BlackBox_555'})")
    page.locator("#connect").click()
    expect(go).to_be_enabled()
    page.evaluate("Object.assign(model,{id:'Unlabelled synth',bin:false,hash:''})")
    page.locator("#connect").click()
    expect(page.locator("#stock-ports")).to_be_hidden()
    expect(go).to_be_enabled()
    page.locator("#action-full").click()
    expect(message).to_contain_text("Flash was unchanged", timeout=60000)
    assert page.evaluate("model.saved && model.bin && model.hash.length>64 && model.upgrades===1")
    page.locator("#action-backup").click()
    image = page.locator("#image-file")
    image.set_input_files(work/"target")
    go.click()
    expect(message).to_contain_text(".sha256")
    assert page.evaluate("model.upgrades===1")
    image.set_input_files(work/"target.compute-device")
    go.click()
    expect(message).to_contain_text("Restore interrupted", timeout=60000)
    expect(action).to_be_disabled()
    page.evaluate("model.interrupt=false")
    go.click()
    expect(message).to_contain_text("pedal answered", timeout=60000)
    assert page.evaluate("model.upgrades===4 && model.saved && !model.foreign"), page.evaluate("model.upgrades")


if __name__ == "__main__":
    with sync_playwright() as pw:
        run(pw.chromium.launch(executable_path=shutil.which("chromium") or shutil.which("google-chrome")), *sys.argv[1:])
    if sys.argv[-1] in ("--layout","--reverse","--direct"):
        print("PASS Chromium production installer migration, automatic assets, verified backup, 120 sounds")
        sys.exit(0)
    print("PASS Chromium automatic/manual MIDI, capabilities, verified backups, interruption and resume",
          "with stock sounds" if sys.argv[1:] else "with an own-device backup")
