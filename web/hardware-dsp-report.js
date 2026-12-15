// SPDX-License-Identifier: GPL-3.0-only
import {firmwareDetails} from "./firmware-info.js?v=identity-1";

const tests=["","FFT","Vector Core","EQ","SRC","ALL","Concurrent FFT + EQ + SRC"];
const statuses=["OK","unsupported configuration","timeout","engine disabled","numerical or DMA mismatch"];
const stopReasons=["Complete","Audio mode or clock changed during the test","Could not resume audio","Run expired or cancelled"];
const vectorOps=["Real multiply","Complex multiply","Complex MAC","Dot product","Scale","Spectral energy","Window multiply"];
const srcRates=["48000→44100","44100→48000","48000→24000","24000→48000"];
const time=ticks=>(ticks/24).toFixed(2);
const percent=(part,whole)=>whole ? (100*part/whole).toFixed(2)+"%" : "—";

function audioWindow(label,window) {
  const [span,irq,peak,slack,worker,jobs,faults,blocks,capture,playback,usbFaults,workerFaults]=window;
  if (!span) return label+" · unavailable";
  return label+" · "+(span/24000).toFixed(1)+" ms · "+blocks+" blocks · IRQ peak "+time(peak)+
    " µs · observed slack "+(slack===0xffffffff ? "—" : time(slack)+" µs")+
    " · CPU0 audio IRQ "+percent(irq,span)+" · CPU1 job time "+percent(worker,span)+" ("+jobs+" jobs)"+
    " · DMA faults "+faults+" · CPU1 faults "+workerFaults+" · USB IN/OUT packets "+capture+"/"+playback+
    " · USB XRUN "+usbFaults;
}

export function formatHardwareDsp(report,device) {
  const {test,isolated,status,baseline,load,rows}=report;
  const [,,count,stop,frames,rate,mhz,usb,sram,failed,actual]=status;
  const lines=[
    "COMPUTE Hardware DSP · "+tests[test]+" · "+(isolated ? "isolated" : "with audio"),
    firmwareDetails(device),
    "TIMER4 24 MHz · "+rate+" Hz · DMA"+frames+" · "+mhz+" MHz nominal"+
      (actual ? " / "+actual+" MHz measured" : "")+" · USB Audio "+["off","capture","playback","duplex"][usb],
    "Diagnostic workspace "+sram+" bytes · "+count+" cases · "+(stopReasons[stop] || "Unknown run status"),
  ];
  if (!isolated) lines.push(audioWindow("Before",baseline));
  lines.push(audioWindow(isolated ? "Isolated" : "During",load));
  if (failed) lines.push("Timeout. The diagnostic has quarantined its SRAM until the pedal is power-cycled.");
  lines.push("", "Times in µs · prep/submit CPU | accelerator observed | polling CPU | software kernel",
    "Accelerator time includes contention and completion observation. Polling is charged to CPU0.");
  for (const [family,n,variant,rc,prep,hw,poll,sw,result,detail,extra,aux,first,second] of rows) {
    let name, numbers;
    switch (family) {
    case 1:
      name="FFT/IFFT "+(variant ? "real " : "complex ")+n;
      numbers="FFT/IFFT "+time(first)+"/"+time(second)+" µs · FFT error "+result+
        " LSB · round-trip "+detail+" LSB · overflow DC "+extra+" · data "+aux+" B";
      break;
    case 2:
      name="Vector "+vectorOps[variant]+" × "+n;
      numbers="error "+result+" LSB · data/descriptor "+aux+" B";
      break;
    case 3:
      name="EQ "+["mono s16, 1 section","stereo s32, 3 sections","stereo f32, 3 sections"][variant]+" × "+n;
      numbers="four blocks · error "+(result/1000).toFixed(3)+" · first-sample edit delta "+detail+
        " · silent-channel peak "+extra+" · EQ RAM "+aux+" B";
      break;
    case 4:
      name="SRC "+srcRates[variant>>2]+" stereo × "+n;
      numbers=result+"/"+first+" output frames · phase "+second+" · split/whole error "+detail+" LSB · "+((variant&3)===3 ?
        "passband/upper-tone peak "+extra+"/"+aux : "impulse peak at output "+extra+" · low-level peak "+aux);
      break;
    case 6:
      name=tests[family];
      numbers="completion from each start "+[result,detail,extra].map(time).join("/")+" µs · pending mask "+aux;
      break;
    default: name="Unknown test"; numbers="";
    }
    const timing=[prep,hw,poll,sw].map(time).join(" | ");
    const disposition=statuses[rc] || "unknown result";
    lines.push(name+" · "+(rc ? disposition+" · " : "")+timing+" · "+numbers);
  }
  return lines.join("\n");
}
