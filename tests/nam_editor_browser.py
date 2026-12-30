"""Exercise TONE3000 from an existing NAM and from the Add FX picker."""
import json
import shutil
import struct
from urllib.parse import parse_qs, urlencode, urlparse

from playwright.sync_api import expect, sync_playwright
from copilot_browser import ORIGIN, PORTS, WEB, serve
from editor_events_browser import EventPedal


class NamPedal(EventPedal):
    def __init__(self):
        super().__init__()
        self.image=(WEB/"modules/pedal-effects-v1/NAM-DUAL.llfx").read_bytes()
        self.id=struct.unpack_from("<I",self.image,12)[0]
        self.bank=self.id
        self.added={}
        self.enabled=1
        self.images={self.id:self.image}
        self.library=1
        self.dma=8
        self.uploads=0
        self.switches=0
        self.stale=0
        self.race=False

    def request(self,body):
        if len(body)<7:
            return super().request(body)
        op, _, arg=struct.unpack_from("<BIH",bytes(body))
        data=b""
        if op==9 and arg==2:
            data=bytes([1,143])
        elif op==9 or (op==35 and arg==11):
            return super().request(body)
        elif op==5:
            rows=list(self.images.items())[arg:arg+4]
            data=b"".join(struct.pack("<IIIB20s",i,struct.unpack_from("<I",b,16)[0],1,0,b[40:60]) for i,b in rows)
        elif op==35 and arg==6:
            data=bytes(16)
        elif op==35 and arg==7:
            data=b"Second NAM active"
        elif op==35:
            known=int.from_bytes(body[7:11],"little")
            if len(body)==7 or known!=self.rev or body[11]!=self.dma:
                data=bytearray(132)
                data[18],data[23],data[24],data[52]=128,8,16,50
                struct.pack_into("<III",data,0,self.rev,1,self.library)
                data[16]=self.active
                data[25]=self.dma
                struct.pack_into("<H",data,26,self.enabled)
                struct.pack_into("<I",data,53,self.bank)
                for slot,bank in self.added.items():
                    struct.pack_into("<I",data,53+4*slot,bank)
        elif op==66:
            assert int.from_bytes(body[7:],"little")==self.library
            data=b"".join(struct.pack("<IB12s",i,0,b[212:224]) for i,b in list(self.images.items())[arg:])
        elif op in (1,2,4):
            if op==1:
                self.staged=bytearray()
            elif op==2:
                assert arg==len(self.staged)
                self.staged.extend(body[7:])
            else:
                assert arg==len(self.staged)
                assert struct.unpack_from("<I",self.staged,16)[0]==5
                self.images[struct.unpack_from("<I",self.staged,12)[0]]=bytes(self.staged)
                self.library+=1
                self.rev+=1
                self.uploads+=1
        elif op==38 and arg==5:
            revision,bank,generation,slot=struct.unpack_from("<IIIB",bytes(body),7)
            assert revision==self.rev and bank in self.images and generation==1
            assert slot and slot not in self.added
            if self.enabled:
                return [*body[:7],6]
            self.added[slot]=bank
            self.enabled=1<<slot
            self.rev+=1
        elif op==38:
            assert arg==28 and int.from_bytes(body[7:11],"little")==self.rev
            assert body[11]==0 and body[16]==0
            self.bank=struct.unpack_from("<I",bytes(body),12)[0]
            assert self.bank in self.images
            self.rev+=1
            self.switches+=1
            self.race=self.switches==1
        elif op in (36,39):
            image=self.images[self.bank if arg==0 else self.added[arg]]
            at=body[11]
            desc=68+24*at
            if op==36 and body[12]==3:
                values=[0,50,50,12,12,12]
                data=struct.pack("<IIB",struct.unpack_from("<I",image,len(image)-4)[0],self.rev,6)
                data+=b"".join(struct.pack("<HHB",val,maximum,0)
                               for val,maximum in zip(values,[0,100,100,24,24,24]))
            else:
                if self.race:
                    self.race=False
                    self.rev+=1
                    self.dma=16
                if int.from_bytes(body[7:11],"little")!=self.rev:
                    self.stale+=1
                    return [*body[:7],5]
                if op==36:
                    assert body[12]==4
                    data=struct.pack("<20sBB",image[40:60],6,4)
                    for i in range(at,min(6,at+4)):
                        p=68+24*i
                        low,hi,value,step=struct.unpack_from("<HHHB",image,p+12)
                        count=hi-low+1 if image[p+22] or image[p+23] else 0
                        data+=struct.pack("<12sHHHHBBBB",image[p:p+12],low,hi,step,value,0,count,255,0)
                else:
                    offset=212+struct.unpack_from("<H",image,desc+22)[0]-1
                    count=struct.unpack_from("<H",image,desc+14)[0]+1-body[12]
                    start=offset+12*body[12]
                    data=image[start:start+12*min(8,count)]
        else:
            return super().request(body)
        return [*body[:7],0,*data]


def run(browser):
    context=browser.new_context()
    context.route(ORIGIN+"/**",serve)
    context.route("https://raw.githubusercontent.com/**",lambda route:
        route.fulfill(body=(WEB/"modules/catalog.json").read_bytes(),content_type="application/json"))
    context.route("https://compute-telemetry.kraftknip-dde.workers.dev/**",lambda route:
        route.fulfill(status=204,headers={"Access-Control-Allow-Origin":ORIGIN}))
    d=[1,3,7,17,41,101,239]
    capture={"architecture":"WaveNet","sample_rate":48000,"config":{"layers":[{
        "input_size":1,"condition_size":1,"channels":3,"bottleneck":3,
        "head":{"kernel_size":16,"out_channels":1,"bias":True},"dilations":d+d+[1,13]+d,
        "kernel_sizes":[15 if i in (14,15) else 6 for i in range(23)],
        "activation":{"type":"LeakyReLU","negative_slope":.01}}]},"weights":[0]*1870+[1]}

    def tone(route):
        path=urlparse(route.request.url)
        if path.path.endswith("/authorize"):
            q=parse_qs(path.query)
            route.fulfill(status=302,headers={"Location":q["redirect_uri"][0]+"?"+urlencode(
                {"state":q["state"][0],"code":"test","tone_id":"1"})})
            return
        data={"token":{"access_token":"test"},"1":{"format":"nam","title":"Test capture","url":"/tones/1",
               "gear":"amp","license":"CC0","user":{"username":"test"}},
              "models":{"data":[{"name":name,"id":i,"updated_at":"1","model_url":"/capture.nam"}
                                for i,name in enumerate(["Test","Other"],1)],"total_pages":1},
              "user":{"id":1},"capture.nam":capture}[path.path.split("/")[-1]]
        route.fulfill(json=data,headers={"Access-Control-Allow-Origin":ORIGIN})
    context.route("https://www.tone3000.com/**",tone)
    pedal=NamPedal()
    page=context.new_page()
    errors=[]
    page.on("pageerror",lambda e: errors.append(str(e)))
    page.on("dialog",lambda d:d.accept())
    page.expose_function("modelWire",pedal.usb)
    page.add_init_script("("+PORTS+")()")
    page.goto(ORIGIN+"/editor.html")
    page.locator("#connect").click()
    page.get_by_role("button",name="Browse TONE3000").click()
    page.get_by_role("button",name="Import to pedal").click()
    expect(page.locator("#sound-feedback-text")).to_contain_text("Loaded Test.nam")
    expect(page.locator("#sound-feedback-text")).not_to_contain_text("Editor sync")
    expect(page.locator("#live-status")).to_contain_text("1.1 ms")
    model=page.locator("#block").get_by_role("combobox",name="Model")
    expect(model.locator("option")).to_have_count(2)
    expect(model).to_have_value(f"{pedal.bank}/0")
    assert pedal.stale==pedal.uploads==pedal.switches==1,(pedal.stale,pedal.uploads,pedal.switches)
    model.select_option(f"{pedal.id}/0")
    expect(model).to_have_value(f"{pedal.id}/0")
    # A model edit on the pedal updates the same selector through an event.
    pedal.bank=next(key for key in pedal.images if key!=pedal.id)
    pedal.rev+=1
    pedal.emit(page,False)
    expect(model).to_have_value(f"{pedal.bank}/0")
    assert pedal.switches==2 and pedal.uploads==1 and not errors

    def open_tone(slot):
        page.get_by_text("+ ADD FX",exact=True).first.click()
        page.locator("#add-position").select_option(str(slot))
        expect(page.locator("#add-apply")).to_be_disabled()
        page.get_by_role("button",name="ADD NAM",exact=True).click()
        expect(page.locator("#tone-import")).to_be_visible()
        expect(page.locator("#tone-import output")).to_contain_text(f"slot {slot+1}")

    open_tone(2)
    page.locator("#tone-import").get_by_role("button",name="Cancel").click()
    expect(page.locator("#add-dialog")).to_be_visible()
    expect(page.locator("#add-position")).to_have_value("2")
    assert pedal.uploads==1 and not pedal.added
    page.get_by_role("button",name="ADD NAM",exact=True).click()
    page.locator("#tone-import select").select_option(label="Other")
    page.get_by_role("button",name="Import to pedal").click()
    expect(page.locator("#add-status")).to_have_text("Second NAM active")
    assert pedal.uploads==2 and not pedal.added
    pedal.enabled=0
    pedal.rev+=1
    page.get_by_role("button",name="ADD NAM",exact=True).click()
    page.locator("#tone-import select").select_option(label="Other")
    page.get_by_role("button",name="Import to pedal").click()
    expect(page.locator("#add-dialog")).not_to_be_visible()
    expect(page.locator("#sound-feedback-text")).to_contain_text("Loaded Other.nam")
    expect(page.locator("#block a[href='https://www.tone3000.com/tones/1']")).to_contain_text("@test · CC0")
    expect(model).to_have_value(f"{pedal.added[2]}/0")
    assert pedal.uploads==2 and pedal.switches==2 and list(pedal.added)==[2]

    pedal.enabled=0
    pedal.rev+=1
    open_tone(4)
    page.get_by_role("button",name="Import to pedal").click()
    expect(page.locator("#sound-feedback-text")).to_contain_text("Loaded Test.nam")
    expect(model).to_have_value(f"{pedal.bank}/0")
    assert pedal.added[4]==pedal.bank and pedal.uploads==2 and pedal.switches==2 and not errors
    context.close()


if __name__=="__main__":
    with sync_playwright() as pw:
        browser=pw.chromium.launch(executable_path=shutil.which("chromium"))
        run(browser)
        print("PASS TONE3000 Browse, stale DMA revision, flat Model selection, and ADD NAM install, cancel and reuse")
