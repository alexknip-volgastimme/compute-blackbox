// SPDX-License-Identifier: GPL-3.0-only
import {firmwareDetails} from "./firmware-info.js?v=editor-081";
import {dmaLines} from "./dma-report.js?v=dma-095-fix";
const errors = ["OK", "Missing factory trims", "VM read failed", "VM187 CRC mismatch", "RF clock gate",
  "BBP timeout", "RF SPI timeout", "RF opcode", "DMA memory or guards", "PLL pointer", "BB BASE",
  "BB END", "BB enable", "Reset during BLE session or transition", "Audio transition", "Radio stalled", "Calibration timer"];
const hex = n => "0x"+n.toString(16).toUpperCase().padStart(8,"0");

const retirement=["none","mailbox misread","job timeout","retained BAR","CPU exception","startup timeout"];
const phase=["idle","pausing audio","CPU1 SRAM handshake before RF","RF setup","CPU1 handshake","restoring audio","radio running","stopping radio","starting Baseband after audio"];
const rejection=["none","512 probes","60 ms deadline","timer stopped","both comparator bits asserted","flat coarse sweep",
  "top bank below 46","descending threshold","missing comparator polarity","first threshold ≥ 121","last threshold ≤ 121"];

function cpuLines(c) {
  return ["CPU1 "+(c.online ? "online" : "offline")+" · retirement "+(retirement[c.retirement] ?? c.retirement)+" · BAR "+c.barred,
    "Mailbox request / complete "+c.request+" / "+c.complete+" · rejected "+c.rejected,
    "CPU1 exceptions "+c.faults+" · taking core "+c.faultCpu+" · PC "+hex(c.pc)+" · SP "+hex(c.sp)+" · DBG "+hex(c.dbg)+" · EMU "+hex(c.emu),
    "Fatal exception count at capture "+c.fatal+" · PC "+hex(c.fatalPc)+" · SP "+hex(c.fatalSp)+" · DBG "+hex(c.fatalDbg)+" · EMU "+hex(c.fatalEmu),
    "Audio phase "+(phase[c.phase] ?? c.phase)+" · DMA frames "+c.frames+" · before transition "+c.original];
}

function traceLines(t,compact) {
  return ["Link "+(["off","advertising","connected","scanning","initiating"][t.state] ?? t.state)+" · connected "+t.connected+" · MIDI ready "+t.ready,
    "In-flight IRQ "+(t.irq&255)+(t.irq&256 ? " before ACK" : t.irq ? " after ACK" : "")+" · IRQ45 while connected "+t.connIrq+" · longest IRQ "+t.maxTicks+" TIMER4 ticks (24 MHz)",
    "Last sampled pending flags "+hex(t.pending)+" / group 2 "+hex(t.groupPending)+" · stop "+hex(t.stop)+" · group substep "+t.substep,
    "Last valid guard sample #"+t.goodGuards+(t.goodGuards ? " · 0x94BDE712 / 0x94BDE712 / 0x6B4218ED" : ""),
    ...compact ? [] : ["VCO bank "+t.bank+" · divider "+t.divider+" · last raw comparator "+hex(t.comparator)+" · rejection "+(rejection[t.reject] ?? t.reject)]];
}

const resetLines=c=>"Reset source P33 "+hex(c.p33)+(c.p33&4 ? " (watchdog)" : "")+" · SoC "+hex(c.soc)+" · boot WDT control "+hex(c.watchdog);
export function formatBluetoothReport(d, device,scope="full",table) {
  const compact=(d.samples&65536) && !(d.samples&64);
  const dma=scope==="dma" || (scope==="full" && d.adaptive) ? dmaLines(d.adaptive,d.chain,table,d.history) : [];
  if (scope==="dma") return [firmwareDetails(device),...d.buildId ? ["Build ID "+d.buildId] : [],...dma].join("\n");
  const mode=["OFF","Device","Host"][d.mode] ?? "Unknown";
  const lines=[
    dma.length ? "COMPUTE Diagnostics" : "COMPUTE Bluetooth diagnostic", firmwareDetails(device)+"\nPort: "+device.name,
    "Mode "+d.mode+" ("+mode+")",
    "Error E"+String(d.error).padStart(2,"0")+" · "+(errors[d.error] ?? "Unknown"),
    ...compact ? ["Stage "+d.stage] : ["Stage "+d.stage+" · RF group "+d.rfGroup+" · operation "+d.operation,
    "Last RF operation address/code "+hex(d.address)],
    "Factory VM "+hex(d.vmBase)+" · trim mask "+hex(d.trimMask),
    "Failure expected "+hex(d.expected)+" · observed "+hex(d.observed),
    ...d.rf ? [] : ["Fixed-divider VCO steps "+d.vcoSteps+" · found "+d.vcoFound+" · last band "+d.vcoBand,
    "Comparator [0x00011978] "+hex(d.comparator)]
  ];
  if (d.rf) {
    const r=d.rf, reason=["not run","dynamic","VCO scan","RC filter","TX LO","TX IQ / DC","RX DC",
      "weak, flat or saturated signal","time limit","hardware I/O"][r.status] ?? "unknown";
    const source=r.status===9 ? "aborted" : r.status>1 ? "factory VM187 fallback · "+reason : reason;
    lines.push("RF calibration · "+source+(compact ? "" : " · trim "+r.us+" µs · "+r.reads+" estimates"));
    if (!compact && r.status && r.status!==9) {
      const signed=(x,bits)=>x<<(32-bits)>>(32-bits);
      const rx=x=>(x&512 ? 1 : -1)*(x&511);
      lines.push("RC filter / TX LO / TX IQ + DC / RX DC · "+[r.filterUs,r.loUs,r.iqUs,r.rxUs].join(" / ")+" µs",
        "Filter codes 6 / 10 / 20 MHz · "+[8,16,24].map(s=>r.filter>>>s&255).join(" / ")+
        " · TX LO I / Q "+(r.lo&127)+" / "+(r.lo>>>8&127),
        "RX DC I / Q (gain step 4) · "+rx(r.rx)+" / "+rx(r.rx>>>16));
      if (r.iq) lines.push("TX gain I / Q "+(r.iq&255)+" / "+(r.iq>>>8&255)+" · phase "+signed(r.iq>>>16,8)+
        " · DC I / Q "+signed(r.dc,10)+" / "+signed(r.dc>>>10,10),
        "Modem C08 / C10 · "+hex(r.dc)+" / "+hex(r.iq)+(r.neutral ? " · neutral TX defaults" : ""));
    }
  }
  const byte=n=>"0x"+n.toString(16).padStart(2,"0");
  if (d.recall) {
    const r=d.recall, slot=n=>n<0 ? "working preset" : String(n+1);
    const recovery=["none","original resumed","retry succeeded","original reconstructed","RAW THRU","audio offline"];
    if (r.stage) lines.push("Last preset recall fault · "+slot(r.from)+" → "+slot(r.to)+
      " · "+["","park/read","stage","admission/cursor"][r.stage]+" · status "+r.status+
      (r.requested ? " · request "+r.requested+" · largest "+r.largest+(r.status===12 ? " instances" : " B") : "")+
      " · "+(recovery[r.recovery] ?? r.recovery)+(r.retryStatus ? " · retry status "+r.retryStatus : ""));
    lines.push("Audio snapshot · DMA "+r.frames+" · amp "+["off","warming","ready"][r.amp]+
      " · Master "+r.master+" / target "+r.target+" / gain "+r.gain+" · tuner mute "+r.tuner+
      " · RX / TX / pairs "+[r.rx,r.tx,r.pairs].join(" / ")+
      " · PCM pre-DSP / output "+(r.sampled ? r.input+" / "+r.output : "unavailable")+
      (r.resume>=0 ? " · resume mode "+r.resume : ""));
  }
  d.links?.forEach((s,i)=>{
    if (!s.session) return;
    lines.push((i ? "Previous" : "Latest")+" peripheral link #"+s.session+" · disconnect "+(s.reason ? byte(s.reason) : "not recorded"),
      "First protected ATT "+(s.op ? byte(s.op)+" handle "+s.handle : "none")+" · 0x05 requested "+s.auth+" deferred "+s.deferred+" queued "+s.admitted+" · last drained to driver "+s.drained,
      "SMP pairing "+s.pairing+" peer failure "+byte(s.failed)+" · encrypted "+s.encrypted+
      " · bond new "+s.newBond+" reused "+s.reused+" key missing "+s.missing+" · CCCD enabled "+s.subscribed+" restored "+s.restored);
  });
  if (d.discovery?.session) {
    const t=d.discovery, control=n=>n===255 ? "none" : byte(n);
    const origin=["no disconnect recorded","peer LL_TERMINATE_IND","local disconnect","link loss / stack error","local radio stop","radio fault"];
    const stage=["CONNECT_IND","LL control","L2CAP start","L2CAP continuation","L2CAP complete","ATT request"];
    const procedure=["none","feature","length","terminate","connection update","PHY","encryption","version"];
    for (const p of d.procedures ?? []) {
      if (!p.session) continue;
      lines.push("LL link #"+p.session+" · "+(p.elapsed10===65535 ? "≥" : "")+p.elapsed10*10+" ms · "+
        origin[p.origin]+(p.reason ? " "+byte(p.reason) : "")+" · ATT "+(p.att ? "seen" : "none"),
        "Control RX / TX "+control(p.rx)+" / "+control(p.tx)+" · pending local / remote "+
        procedure[p.local]+" / "+procedure[p.remote]+" · queue head "+control(p.queued),
        "Driver / ACK (mod 256) "+p.handed+" / "+p.acked+" · via IRQ45 "+p.eventTx);
    }
    const w=d.rxWindow;
    if (w?.session===t.session) {
      const ppm=[500,250,150,100,75,50,30,20][w.sca];
      lines.push("Initial interval "+w.interval*1.25+" ms · SCA "+w.sca+" (≤"+ppm+" ppm) · supervision timeout "+
        w.timeout*10+" ms · first post-sync RX window "+(w.us ? w.us+" µs" : "not set"));
    }
    const c=d.controller;
    if (c?.session===t.session) {
      const sample=s=>"TXTOG "+(s&1)+" · free "+(s>>1&1)+"/"+(s>>2&1)+" · recorded "+(s>>3&1)+"/"+(s>>4&1);
      const end=["no release observed","first recorded buffer released","sample limit"];
      lines.push("Controller · link #"+c.session+" · "+end[c.stopped],
        "Events "+c.events+" · RX buffer / EVTCOUNT only "+c.rxSeen+" / "+c.evtOnly+
        " · repeats / errors "+c.repeats+" / "+c.errors+" · last RX header / status "+byte(c.rxHeader)+" / "+byte(c.rxStatus),
        "TX service calls "+c.calls+" · via IRQ45 "+c.irq45+" · both busy "+c.busy+
        " · both busy with data pending "+c.blocked+" · TXTOG changes "+c.toggles);
      if (c.first&128) lines.push("Early LL_VERSION_IND · "+
        (c.first&96 ? "loaded in TX"+(c.first>>6&1) : "queued only"));
      else if (c.first&32) lines.push("Early LL_VERSION_IND · skipped, TX busy or changing");
      if (c.calls) lines.push("Before TX service (buffer 0/1) · first "+sample(c.first),
        "Last "+sample(c.last)+" · header lengths "+c.len0+"/"+c.len1);
    }
    lines.push("Discovery · link #"+t.session+" · "+origin[t.origin]+(t.reason ? " "+byte(t.reason) : ""),
      "Last stage "+stage[t.stage]+" · LL control RX / TX "+control(t.llRx)+" / "+control(t.llTx)+
      " · interval "+t.interval*1.25+" ms · TX / RX octets "+t.txOctets+" / "+t.rxOctets,
      "LL driver / ACK (mod 256) "+t.handed+" / "+t.acked+" · L2CAP CID "+byte(t.cid)+" · partial "+t.have+"/"+t.need,
      "ATT MTU "+t.mtu+" · rejected "+t.rejected+" · lost before driver "+t.lost+
      (t.requests.length ? " · oldest first" : " · no requests"));
    const names={2:"MTU",4:"Find Information",6:"Find By Type Value",8:"Read By Type",10:"Read",12:"Read Blob",16:"Read By Group Type",18:"Write"};
    for (const r of t.requests) {
      const range=[4,6,8,16].includes(r.op);
      lines.push("ATT "+byte(r.op)+" "+(names[r.op] ?? "request")+
        (range ? " "+r.first+"–"+r.last : r.first ? " handle "+r.first : "")+" ("+r.size+" B) → "+
        (r.length ? byte(r.reply)+" ("+r.length+" B)" : "no response")+(r.error ? " error "+byte(r.error) : "")+
        " · queued "+(r.flags&1)+" driver "+(r.flags>>1&1)+(r.flags&4 ? " TX busy" : "")+(r.flags&8 ? " lost" : ""));
    }
  } else if (d.discovery) lines.push("No peripheral connection since boot.");
  if (d.vcoSteps && !d.vcoFound) lines.push("Warning · VCO fixed-divider search did not find an in-range band.");
  for (let i=0;i<Math.min(d.vcoSteps,7);++i) {
    const band=((i<4 ? d.bands0 : d.bands1) >>> (8*(i%4))) & 255;
    const result=d["probe"+i];
    const flags=["in range","low","high","low and high"][(result>>>17)&3];
    lines.push("Probe "+(i+1)+" · band "+band+" · "+hex(result)+" ("+flags+")");
  }
  if (d.samples&1) {
    lines.push("BB END [0x0002FCBC] target "+hex(d.endTarget)+" · after write "+hex(d.endWritten));
    if (d.endWritten!==d.endTarget) lines.push("Warning · immediate BB END readback differs from target.");
  } else lines.push("Immediate BB END sample unavailable.");
  if (d.samples&2) {
    lines.push("Before link start (target / readback)",
      "T34 [0x00028034] "+hex(d.t34Final),
      "PLL [0x0002FC88] "+hex(d.pllTarget)+" / "+hex(d.pllFinal),
      "BB BASE [0x0002FC84] "+hex(d.baseTarget)+" / "+hex(d.baseFinal),
      "BB END [0x0002FCBC] "+hex(d.endTarget)+" / "+hex(d.endFinal),
      "DMA guard head "+hex(d.guardHead)+" · tail "+hex(d.guardTail));
  } else if (!compact) lines.push("Pre-start register and guard samples unavailable.");
  if (d.zeroEnd!==undefined) {
    if (d.zeroEnd) lines.push("Warning · experimental start allowed with zero BB END readback.");
    let adv="no start issued";
    if (d.advStarts) {
      adv=d.advEvents ? "event IRQ observed" : "start issued, no event IRQ observed";
      if (!d.mode || d.radioFault) adv+=" (radio stopped)";
    }
    lines.push("Advertising · "+adv+" · starts "+d.advStarts+" · event IRQs while advertising "+d.advEvents,
      "IRQ45 "+d.eventIrq+" · IRQ29 "+d.rxIrq+" · connection events "+d.connEvents,
      "Radio fault "+d.radioFault+" · "+(errors[d.radioFault] ?? "Unknown"));
    if (d.guardSamples) lines.push("Last DMA guard sample · head "+hex(d.liveHead)+" · middle "+hex(d.liveMiddle)+" · tail "+hex(d.liveTail));
    else lines.push("Runtime DMA guard sample unavailable.");
    const cal=["not run","valid","flat coarse response","invalid bank table or comparator","probe/time budget exhausted","timer stopped"];
    lines.push("Hardware VCO calibration · "+(cal[d.calibration] ?? "unknown")+" · "+d.calProbes+" probes"+
      (compact ? "" : " · "+d.calUs+" µs · coarse top bank "+d.coarseBank)+" · completed banks "+d.calRows);
    if (!compact && d.calRows) lines.push("Divider thresholds "+d.thresholds.join(" "));
    if (d.calibration===1) lines.push("Operating divider "+d.divider+" · measured bank "+d.calBank);
    lines.push("RF LUT · "+(["not completed","captured","calibrated"][d.lutSource] ?? "unknown")+" · calibrated bank fields "+d.lutWords+"/128");
    if (d.lutSource===1 && d.calibration!==1) lines.push("Warning · using captured channel banks.");
  }
  if (dma.length) lines.splice(2,0,...dma,"");
  if (!d.cpu) return (scope==="cpu" ? ["CPU1 Diagnostics unavailable with this firmware."] : lines).join("\n");
  lines.splice(dma.length ? 3+dma.length : 2,0,"Bluetooth Diagnostics · "+(d.mode ? "live session" : "radio OFF / last session"));
  if (d.buildId) lines.splice(2,0,"Build ID "+d.buildId);
  lines.push(...traceLines(d.trace,compact));
  if (d.timing) {
    const t=d.timing, us=ticks=>(ticks/24).toFixed(1)+" µs";
    const keys=["lateRx","lateTx","repeatRx","repeatTx","unpaired","expired","address","active","slice","reclaimed","service","irq"];
    const causes=["late RX","late TX","repeated RX","repeated TX","missing partner","expired pair",
      "buffer address/length","active bank","slice rejected","TX reclaimed","service deadline","audio IRQ deadline"];
    const counts=keys.flatMap((k,i)=>t[k] ? [causes[i]+" "+t[k]] : []);
    if (t.wall) lines.push("Longest BLE IRQ "+t.vector+" ("+["off","advertising","connected","scanning","initiating"][t.state]+") · wall "+us(t.wall)+
      " = BLE "+us(t.wall-t.audio-t.timer)+" + ALNK "+us(t.audio)+" + TIMER5 "+us(t.timer),
      "Maximum BLE own time · "+us(t.ownMax));
    lines.push("Audio DMA faults since boot · "+(counts.join(", ") || "none"));
    if (t.last) lines.push("Last fault · "+causes[t.last-1]+" · DMA"+t.frames+" · "+["playback","start/resume","drain"][t.phase]+
      (t.interrupted ? " · during BLE IRQ "+t.interrupted : "")+" · faults during transitions "+t.transition);
  }
  if (d.dma?.boot) {
    const a=d.dma;
    const reasons=["none","arena geometry","SDK half or length","pending pair","transfer entry","slice cursor or length","wet room"];
    lines.push("", "Audio DMA · boot "+a.boot+" · completed blocks "+a.completed,
      "First rejection · "+(reasons[a.reason] ?? a.reason)+" · bank descriptor "+hex(a.window));
    if (a.reason) lines.push("RX "+hex(a.rx)+" · TX "+hex(a.tx)+" · count "+a.count+
      (a.reason<=2 ? " bytes" : " words")+" · offset "+a.offset+" words · room/step "+a.room);
    if (a.inSlice) lines.push("Last dispatched slice started at word "+(a.inSlice-1));
    lines.push("Untouched stack bytes (USP / SSP) · CPU0 "+a.c0User+" / "+a.c0Irq+
      " · CPU1 "+a.c1User+" / "+a.c1Irq);
  }
  if (d.scale) {
    const s=d.scale;
    const source=["Last session sample","First CPU0 exception","Warm reset"][s.reason] ?? "Unknown capture";
    lines.push("", "CPU0 scale return · "+source+" · boot "+s.boot);
    if (s.reason===1) lines.push("Exception PC "+hex(s.pc));
    if (s.stage===1 || s.stage===2) {
      lines.push("Stack slot "+hex(s.slot)+" · expected RETS "+hex(s.expected),
        "After push "+hex(s.entry)+" · "+(s.entry===s.expected ? "match" : "MISMATCH"));
      lines.push(s.stage===2 ? "Before pop "+hex(s.leaving)+" · "+(s.leaving===s.expected ? "match" : "MISMATCH")
                             : "Before pop not captured.");
    } else lines.push("No complete entry sample.");
  }
  if (scope==="bluetooth") return lines.join("\n");
  if (scope==="cpu") lines.splice(0,lines.length,firmwareDetails(device));
  if (scope==="cpu" && d.buildId) lines.push("Build ID "+d.buildId);
  lines.push("","CPU1 Diagnostics · live",...cpuLines(d.cpu),resetLines(d.cpu));
  const c=d.crash;
  if (!c.valid) lines.push("","No retained BLE crash snapshot.");
  else {
    lines.push("","Retained crash snapshot · "+(errors[c.reason] ?? c.reason),
      compact ? "Stage "+c.stage+" · ownership "+c.owned : "Stage "+c.stage+" · RF group "+c.group+" · operation "+c.op+" · address "+hex(c.address)+" · ownership "+c.owned,
      "Advertising starts / events "+c.starts+" / "+c.adv+" · IRQ45 / IRQ29 "+c.eventIrq+" / "+c.rxIrq+" · connection events "+c.events,
      "Last pre-fault guard sample #"+c.guards+" · "+[c.head,c.middle,c.tail].map(hex).join(" / "),
      "BB samples "+hex(c.samples)+" · zero END warning "+c.zeroEnd+" · fault "+c.fault+" · LUT "+(["incomplete","captured","calibrated"][c.lut] ?? c.lut)+" · rows / probes "+c.rows+" / "+c.probes,
      "Factory VM "+hex(c.vmBase)+" · trims "+hex(c.vmMask)+" · failure expected / observed "+hex(c.expected)+" / "+hex(c.observed));
    if (c.samples&1) lines.push("BB END after write "+hex(c.written));
    if (c.samples&2) lines.push("Pre-link target / readback · PLL "+hex(c.pllTarget)+" / "+hex(c.pll)+" · BASE "+hex(c.baseTarget)+" / "+hex(c.base)+" · END "+hex(c.endTarget)+" / "+hex(c.end)+" · T34 "+hex(c.t34));
    lines.push(...traceLines(d.priorTrace,compact),...cpuLines(d.priorCpu));
    if (d.rollback.valid) {
      const b=d.rollback;
      if (b.valid===1) lines.push("","Warm boot before rollback",resetLines(d.priorCpu),"Ownership "+b.ownership+" · DMA words "+[b.bootHead,b.bootMiddle,b.bootTail].map(hex).join(" / "));
      lines.push("After rollback","Ownership "+b.afterOwnership+" · DMA words "+[b.afterHead,b.afterMiddle,b.afterTail].map(hex).join(" / "));
    }
  }
  if (scope==="full") {
    lines.push("", "Retained CPU exception journal");
    if (!d.exceptions) lines.push("This firmware exports summary pages only. Raw exception registers are unavailable over USB.");
    else {
      if (!d.exceptions.length) lines.push("No exception entry recorded.");
      for (const e of d.exceptions) {
        const concurrent=d.exceptions.some(other=>other!==e && other.order===e.order);
        lines.push("Capture "+e.order+" · CPU"+e.core+(concurrent ? " · concurrent entries, order unresolved" : ""));
        if (e.stage<3) lines.push("Capture interrupted · completed stage "+e.stage+"/3");
        if (e.stage>=1) lines.push("Boot "+e.boot+" · TIMER4 "+hex(e.ticks)+" · vector "+e.vector+" · DBG "+hex(e.dbg)+" · EMU "+hex(e.emu));
        if (e.stage>=2) {
          const names=["RETI/PC","RETE","RETX","stub return","PSR","ICFG","USP","SSP","SP after stub push","RETS"];
          for (let i=0;i<16;i+=4) lines.push(e.frame.slice(i,i+4).map((v,j)=>"r"+(i+j)+" "+hex(v)).join(" · "));
          lines.push(...names.map((name,i)=>name+" "+hex(e.frame[16+i])), "ETM PC0–3 "+e.etm.map(hex).join(" / "));
        }
        if (e.stage===3) {
          const names=["C0_WR_LIMIT_ERR_NUM","C1_WR_LIMIT_ERR_NUM","PRP_WR_LIMIT_ERR_NUM","PRP_WR_LIMIT_ID",
            "AXI_RD_INV_ID","AXI_WR_INV_ID","PRP_MMU_ERR_WID","PRP_MMU_ERR_RID"];
          lines.push(...names.map((name,i)=>name+" ["+hex(0x01eee360+4*i)+"] "+hex(e.bus[i])));
        }
        if (e.peer) {
          lines.push("Peer CPU"+(1-e.core)+" debug mirror · sampled without halting");
          for (let i=0;i<16;i+=4) lines.push(e.peer.slice(i,i+4).map((v,j)=>"r"+(i+j)+" "+hex(v)).join(" · "));
          const names=["RETI","RETS","PSR","ICFG","USP","SSP","SP","PC"];
          lines.push(...names.map((name,i)=>name+" "+hex(e.peer[16+i])), "Peer ETM PC0–3 "+e.peer.slice(24).map(hex).join(" / "));
        }
      }
      const old=d.bspCrash;
      if (old[0]) {
        lines.push("", "BSP fatal record · originating build unknown · count "+old[0]+" · vector "+old[1],
          "PC "+hex(old[2])+" · RETS "+hex(old[3])+" · DBG "+hex(old[4])+" · EMU "+hex(old[5]),
          "SP "+hex(old[6])+" · PSR "+hex(old[7])+" · ICFG "+hex(old[8])+" · uptime "+old[9]+" ms",
          "ETM PC0–3 "+old.slice(10,14).map(hex).join(" / "));
        if (old[32]) {
          for (let i=0;i<16;i+=4) lines.push(old.slice(14+i,18+i).map((v,j)=>"r"+(i+j)+" "+hex(v)).join(" · "));
          lines.push("USP "+hex(old[30])+" · SSP "+hex(old[31]));
        } else lines.push("Matching register frame unavailable.");
      }
      d.overflow.forEach((value,i)=>{if (value) lines.push("CPU"+i+" journal full · later exceptions omitted.");});
    }
  }
  return lines.join("\n");
}
