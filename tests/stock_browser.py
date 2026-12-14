# SPDX-License-Identifier: GPL-3.0-only
"""Run after stock.mjs. Local originals, fake Web MIDI, no external traffic."""
from pathlib import Path
import shutil
import sys
from playwright.sync_api import sync_playwright, expect
from copilot_browser import ORIGIN, serve


def run(browser, fw, zipfile):
    work = Path("build/stock-test")
    page = browser.new_page(viewport={"width": 390, "height": 850})
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.route("**/*", lambda route: route.abort())
    page.route(ORIGIN + "/**", serve)
    for name in ("input", "service", "transfer", "backup"):
        page.route(ORIGIN + "/test-" + name,
                   lambda route: route.fulfill(body=(work/route.request.url.split("test-")[-1]).read_bytes()))
    page.add_init_script("""Object.defineProperty(navigator,'requestMIDIAccess',{value:async()=>({
      inputs:new Map([[1,{name:"COMPUTE"}]]),outputs:new Map([[1,{name:"COMPUTE"}]])})})""")
    page.goto(ORIGIN + "/index.html")
    expect(page.locator("#stock-card")).to_be_hidden()
    page.goto(ORIGIN + "/index.html?restore=experimental")
    expect(page.locator("#stock-go")).to_be_visible()
    expect(page.locator("#stock-go")).to_be_disabled()
    assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
    page.evaluate("""async () => {
      const {Updater,pack7,unpack7,identityFromText}=await import("./pxota.js?v=recovery-01");
      const load=async path=>new Uint8Array(await (await fetch("./test-"+path)).arrayBuffer());
      const [raw,service,transfer,backup]=await Promise.all(["input","service","transfer","backup"].map(load));
      const same=(a,b)=>a.length===b.length && a.every((v,i)=>v===b[i]);
      const check=(v,msg)=>{if(!v) throw Error(msg)};
      let reply;
      window.model={id:"BlackBox_972",captures:0,prepared:0,upgrades:0,reads:0,interrupt:true};
      const m=model;
      const link={input:{id:"in"},output:{id:"out"},close(){},drain(){},
        send(frame) {
          if(frame.join()==="240,34,36,53,127,247"){
            check(m.saved && m.captures===2,"update before verified backup"); m.upgrades++; return true;
          }
          const msg=unpack7(frame.slice(1,-1)), h=msg.slice(6,13), i=h[5]+256*h[6];
          let body=[...h,0],cmd=73;
          if(msg[2]===35) {
            cmd=35;
            const addr=new DataView(Uint8Array.from(h).buffer).getUint32(1,true);
            const offset=h[0]===5 ? addr-0x70000000+0xbf000 : addr+0xfb000;
            body.push(...transfer.slice(offset,offset+i)); m.reads++;
            if(m.badSound) body[8]^=1;
          } else if(h[0]===9) body.push(16,0,0,0,0,0,m.prepared?64:0);
          else if(h[0]===43) body.push(255,255,255,255,0,0,0,0,78,...new TextEncoder().encode("0.2.2 m12-dma-live-03"),0);
          else if(h[0]===32) body.push(0,0,0,0,40,0,0,0,0,0,255,0);
          else if(h[0]===61){
            if(i===65535) {body.push(20,96,133,0,0,0,16,0); m.captures++;m.page=0;}
            else if(i!==65534) {
              check(i===m.page++,"page order");
              const offset=(128*i)%raw.length;
              body.push(...raw.subarray(offset,offset+128));
            }
          } else check([5,12].includes(h[0]),"unexpected USB operation "+h[0]);
          reply=[240,...pack7([0,89,cmd,body.length&255,body.length>>8,0,...body,~body.reduce((a,b)=>a+b,0)&255]),247];
          return true;
        }, async read(){return reply;}
      };
      window.showDirectoryPicker=async()=>({getFileHandle:async name=>({
        createWritable:async()=>({write:async data=>{
          m.file=new Blob([data]);
          if(name.endsWith("compute-device")) m.saved=same(backup,data);
          else m.user=name.endsWith("compute-backup");
        },close:async()=>{}}),getFile:async()=>m.file
      })});
      Updater.prototype.find=async function(filter) {
        this.t.afterUpgrade=this.t.afterStep1=this.t.afterWrite=0;
        const id=identityFromText(m.id);
        return filter(id)?{id,link,name:"model"}:null;
      };
      Updater.prototype.installOn=async(_,image,product,step)=>{
        check(m.user && image.length && product===m.id,"preparation without user backup");
        step("done"); m.prepared++;
      };
      Updater.prototype.serve=async(_,bytes,finish)=>{
        if(finish===0xe0000000) {
          check(same(bytes,service),"unexpected first stage"); m.id="ota-COMPUTE-Stock_020";
        } else {
          check(same(bytes,transfer),"unexpected second stage");
          if(m.interrupt) return {finished:false};
          m.id="BlackBox_020";
        }
        return {finished:true};
      };
    }""")
    go = page.locator("#stock-go")
    message = page.locator("#stock-message")
    page.locator("#connect").click()
    expect(go).to_be_enabled()
    page.locator("#stock-fw").set_input_files(dict(name="bad.fwsc", mimeType="application/octet-stream", buffer=b"bad"))
    go.click()
    expect(message).to_contain_text("too short")
    assert page.evaluate("!model.upgrades && !model.captures")
    page.locator("#stock-fw").set_input_files(fw)
    page.locator("#stock-am4").set_input_files(zipfile)
    dialogs = []
    page.on("dialog", lambda d: (dialogs.append(d.message), d.accept()))
    go.click()
    expect(message).to_contain_text("Transfer stopped", timeout=60000)
    expect(go).to_have_text("Resume Restore Stock")
    assert len(dialogs) == 2 and page.evaluate("model.prepared===1 && model.saved && model.upgrades===2")
    page.locator("#stock-backup").set_input_files(work/"backup")
    page.evaluate("model.interrupt=false")
    go.click()
    expect(message).to_contain_text("All 120", timeout=30000)
    expect(go).to_have_text("Verify Stock")
    assert page.evaluate("model.captures===2 && model.reads===560")
    page.evaluate("model.badSound=true")
    go.click()
    expect(message).to_contain_text("differs")
    assert not errors, errors
    page.close()


if __name__ == "__main__":
    with sync_playwright() as pw:
        run(pw.chromium.launch(executable_path=shutil.which("chromium")), *sys.argv[1:])
    print("PASS Chromium preparation, verified backups, OTA interruption, resume and MIDI bank checks")
