// SPDX-License-Identifier: GPL-3.0-only
// Page 35 is one frozen transaction, in TIMER4 ticks at 24 MHz.
// Rows are ascending. Firmware masks instead use the hardware mode index.
const frames=[8,16,32,64,128], modes=[6,5,4,3,7];
const sizes=mask=>frames.filter((_,i)=>mask&(1<<modes[i])).join("/") || "none";
const hex=n=>"0x"+n.toString(16).padStart(8,"0");
const reasons=["not tested","no scratch RAM","resources / busy","start failed","DMA fault","timeout",
  "measured over budget","passed","no valid window","NAM miss","no NAM job","history veto",
  "temporary floor","LLFX minimum","pinned size","worker maximum","USB admission","estimate over limit",
  "direct start","cold start fault","worker / FFT failure","retry cooldown","resource conflict"];
function estimateSources(bits) {
  return [bits&32 && "LLFX cost cache",bits&64 && "live slot peak",bits&128 && "worker allowance"]
    .filter(Boolean);
}
function admissionMasks(p) {
  const allowed=[],direct=[],probes=[],measured=[];
  for (const [i,n] of frames.entries()) {
    const o=28+12*i, flags=p[o+9];
    if (flags&4) measured.push(n);
    if (!(p[25] & (1<<modes[i])) && !(flags&2)) continue;
    allowed.push(n);
    if (!(flags&2)) direct.push(n);
    if (p[25] & (1<<modes[i])) probes.push(n);
  }
  const range=allowed.length ? allowed[0]+"–"+allowed.at(-1) : "none";
  return "  Allowed DMA "+range+" · compatible before history "+(allowed.join("/") || "none")+
    " · without veto "+(direct.join("/") || "none")+" · probe candidates before guards "+(probes.join("/") || "none")+
    (p[10]&28 ? " · probe blocked by USB / REAMP" : p[26]===21 ? " · probe blocked by cooldown" : "")+
    " · measured sizes "+measured.length;
}
const triggers=["edit","hold","toggle","topology","pressure","services","recheck","recovery"];
const overrides=["preset","safe ≥16","fixed 32","fixed 64","fixed 128"];
const recovery=["none","downshift","USB / service change","busy","no measured peak","high load (>85%)",
  "load unchanged","admission failed","no smaller DMA","cancelled","topology downshift",
  "topology admission failed","topology unchanged"];
const services=mask=>"USB "+([mask&4 && "IN",mask&8 && "OUT"].filter(Boolean).join("+") || "idle")+" · services "+hex(mask);
const slots=mask=>Array.from({length:16},(_,i)=>i+1).filter(n=>mask&(1<<(n-1))).join(",") || "none";
const load=(ticks,size)=>ticks && size ? Math.floor(100*ticks/(500*size))+"% ("+ticks+" ticks)" : "unavailable";
const capped=(value,max)=>value===max ? "≥"+value : String(value);

// Page 35 carries the stored preference and per-candidate limits, but no
// live strike threshold. Only infer it for a known policy and settled key.
function limitLine(version,size,pending,setting,services,limit) {
  const override=setting&15, fixed=setting>>4;
  const saved="Preset DSP limit "+limit+"%";
  if (fixed) return saved+" · FIXED budget "+limit+"%";
  const adaptive=saved+" (inactive) · ";
  if (!["0.9.8h","0.9.8i","0.9.8j","0.9.9-alpha"].includes(version) || !frames.includes(size) || pending&4 || override>1)
    return adaptive+"running threshold unavailable";
  // Match adaptive_observe, including USB and REAMP restrictions.
  const relaxed=!(services&12) && (size<=16 || (!override && !(services&16)));
  return adaptive+version+" inferred base forecast 90% · running "+(relaxed ? 98 : 90)+"%";
}

function chainLines(chain) {
  if (!chain) return ["Editor chain unavailable"];
  const lines=["Editor snapshot · rev "+chain.rev+" · "+(chain.name || "Untitled")+" · scene "+("ABCD"[chain.scene] ?? "?")+
    " · "+(chain.parallel ? "parallel" : "serial")+" · preset "+(chain.latency ? "FIXED "+frames[chain.latency-1] : "MINIMAL"),
    "Installed LLFX versions at read time (loaded instances may differ)"];
  chain.ids.forEach((id,i)=>{
    if (!id) return;
    const entry=chain.modules[i];
    lines.push("  "+(i+1)+"  "+(entry ? entry.name+" v"+entry.version : "unknown version")+"  "+hex(id)+
      (chain.missing&(1<<i) ? " missing" : ""));
  });
  return lines;
}

const status=["OK","format","ABI","bounds","CRC","order","DMA / mode","Flash full","I/O","damaged",
  "state RAM","code RAM","instances","slot used","parallel","not installed","audio busy","update pending"];
const slotName=n=>n===255 ? "working" : n || "–";
function historyLines(history) {
  if (!history) return [];
  const lines=["Recent DMA decisions · oldest first · TIMER4 ticks at 24 MHz"];
  for (const p of history) {
    const view=new DataView(p.buffer,p.byteOffset,p.byteLength);
    const word=i=>view.getUint32(i,true), half=i=>view.getUint16(i,true);
    const [qualified,failed,budget,faults,worker,state,from,to,result,stage,back,retry]=p.subarray(112);
    const [kind,previous,requested,chosen,actual,declared,floor,effective,override,radio,eq,eligible,trial,flags]=p.subarray(14);
    const cause=[to && "preset "+slotName(from)+" → "+to,word(4) && triggers[kind],
      flags&2 && "budget pressure",flags&4 && "DMA fault",flags&8 && "startup fault"].filter(Boolean);
    lines.push("#"+word(0)+" · "+word(88)+" ms · "+cause.join(" + ")+" · "+(status[result] ?? result),
      "  Graph "+(word(92) ? hex(word(92)) : "–")+" → "+(word(4) ? hex(word(4)) : "unplanned")+
      " · DMA previous / requested / chosen / actual "+[previous,requested,chosen,actual].map(n=>n || "–").join(" / "));
    if (stage || back || retry) lines.push("  "+["","park/read","stage","admission/cursor"][stage&3]+
      " · initial "+(status[stage>>2] ?? (stage>>2))+" · "+(["no rollback","original resumed","cold retry succeeded",
      "original reconstructed","RAW THRU","audio offline"][back] ?? back)+(retry ? " · retry "+(status[retry] ?? retry) : ""));
    if (word(4)) lines.push("  "+half(12)+" MHz · "+services(half(10))+" · BLE "+radio+" · enabled slots "+slots(half(8))+
      " · EQ "+eq+" · override "+overrides[override],
      "  LLFX minimum / floor / effective "+[declared,floor,effective].join(" / ")+" · eligible "+sizes(eligible)+
      " · trial "+(reasons[trial] ?? trial)+" · qualified "+sizes(qualified)+" · failed "+sizes(failed)+
      " · budget veto "+sizes(budget)+" · fault veto "+sizes(faults),admissionMasks(p));
    const workers=["busy","wet","SPL2","NAM","sync tail"].filter((_,i)=>worker&(2<<i));
    lines.push("  CPU1 "+(worker&1 ? "online" : "offline")+(workers.length ? " · "+workers.join(", ") : "")+
      " · recovery "+(state&1)+" · topology "+((state>>1)&1)+" · backoff "+(state>>2),
      "  Prior IRQ peak "+capped(half(104),65535)+" · minimum free ticks "+half(106)+" · cumulative misses "+word(96)+
      " · faults "+capped(half(110),65535)+" · ALNK underruns "+word(100)+" · USB underruns "+capped(half(108),65535));
    for (const [i,n] of frames.entries()) {
      const o=28+12*i,[reason,bits,limit,count]=p.subarray(o+8,o+12);
      if (!reason && !bits && !word(o)) continue;
      const tags=[reasons[reason] ?? reason,...estimateSources(bits),word(o) && !(bits&225) && "profile / reservation",
        bits&1 && "measured",bits&2 && "veto",bits&16 && "bank failure",
        bits&4 && !(bits&8) && "no pair"].filter(Boolean);
      lines.push("  DMA"+n+" · "+tags.join(" · ")+" · estimate "+(word(o) || "–")+" · "+
        (bits&4 ? "trial" : kind===4 && n===previous ? "prior pair" : "forecast")+
        " "+(half(o+4) ? capped(half(o+4),65535) : "–")+"/"+(half(o+6) || "–")+
        (limit ? " · limit "+limit+"%" : "")+(count ? " · faults "+capped(count,255) : ""));
    }
    lines.push("");
  }
  if (!history.length) lines.push("No events since boot.");
  return lines;
}

export function dmaLines(page,chain,table=[],history) {
  const lines=["DMA Diagnostics"];
  if (!page) return [...lines,"Adaptive DMA evidence unavailable with this firmware."];
  const v=new DataView(page.buffer,page.byteOffset,page.byteLength);
  const u32=i=>v.getUint32(i,true), u16=i=>v.getUint16(i,true);
  const [size,request,pending,backoff,setting,minimum,limit,eq,qualified,failed,budget,faults,cpu,stable]=page.subarray(122);
  const fixed=frames[modes.indexOf((setting>>4)-1)];
  const waiting=pending&3;
  lines.push("Current · DMA"+size+" · requested "+(request || "–")+" · stable "+stable+" · LLFX minimum "+minimum+
      " · "+(fixed ? "FIXED "+fixed : (setting&15)===1 ? "AUTO SAFE" : "MINIMAL")+" · override "+overrides[setting&15],
    limitLine(chain?.firmwareVersion,size,pending,setting,u16(118),limit),
    "Graph "+hex(u32(100))+(pending&4 ? " (refresh pending)" : "")+" · enabled slots "+slots(u16(116)),
    u16(120)+" MHz · CPU0 "+(cpu===255 ? "unavailable" : cpu+"%")+" · Master EQ "+(eq || "off")+" · "+services(u16(118)),
    "Qualified "+sizes(qualified)+" · failed trial "+sizes(failed)+" · budget veto "+sizes(budget)+" · fault veto "+sizes(faults),
    "Deadline misses "+u32(108)+" · recovery pending "+(pending&1)+" · topology pending "+((pending>>1)&1)+
      " · strikes "+(pending&8 ? "active" : "none")+" · pressure bits "+(pending>>4),
    "Backoff "+backoff+" · next check "+(waiting ? "eligible in "+Math.ceil(u32(112)/24000)+" ms, subject to guards" : "inactive")+
      " · recovery window peak "+load(u32(104),size));
  const result=page[98], peak=u32(92);
  if (result) lines.push("Checks since last rise / boot "+capped(u16(96),65535)+" · last check "+hex(u32(88))+" DMA"+page[99]+
    " · "+(result===4 && peak ? "load rounded to 0%" : recovery[result])+
    (result<10 ? " · decision load "+load(peak,page[99]) : ""));
  lines.push(...chainLines(chain),"",...historyLines(history));
  if (!u32(0)) {
    lines.push("No saved rise or admission trial since boot.");
    table.push("DMA  Current history");
    frames.forEach((n,i)=>{
      const bit=1<<modes[i];
      const tags=[size===n && "running",n<minimum && "LLFX minimum",fixed && fixed!==n && "fixed",
        (setting&15)===1 && n<16 && "safe floor",qualified&bit && "qualified",failed&bit && "failed trial",
        budget&bit && "budget veto",faults&bit && "fault veto"];
      table.push(String(n).padStart(3)+"  "+(tags.filter(Boolean).join(" · ") || "no recorded decision"));
    });
    return [...lines,...table];
  }
  const flags=page[27];
  const cause=[triggers[page[14]],flags&2 && "budget pressure",flags&4 && "DMA fault",flags&8 && "startup fault"].filter(Boolean);
  lines.push("Saved "+(flags&1 ? "DMA rise" : "admission trial")+" #"+u32(0)+" · "+cause.join(" + "),
    "Event graph "+hex(u32(4))+" · enabled slots "+slots(u16(8))+" · "+u16(12)+" MHz · "+services(u16(10))+
      " · BLE "+(["off","device","host"][page[23]] ?? page[23]),
    "Previous / requested / chosen / actual "+[...page.slice(15,19)].map(n=>n || "–").join(" / ")+
      " · LLFX minimum "+page[19]+" · initial floor "+page[20]+" · effective floor "+page[21]+" · override "+overrides[page[22]]);
  const rows=frames.map((size,i)=>{
    const p=28+12*i, [reason,bits,limit,faults]=page.subarray(p+8,p+12);
    const tested=!!(bits&4), valid=!!(bits&8);
    const tags=[...estimateSources(bits),bits&1 && "measured input",bits&2 && "veto",bits&16 && "bank failure"].filter(Boolean);
    return {size,tested,fields:[size,u32(p) || "–",tested ? capped(u16(p+4),65535) : "–",u16(p+6) || "–",
      limit ? limit+"%" : "–",tested ? (page[24] ? 24*(2+2*size) : 0) : "–",tested ? (valid ? "yes" : "no") : "–",
      tested ? capped(faults,255) : "–", [reasons[reason] ?? reason,...tags].join(" · ")]};
  });
  lines.push("Eligible "+sizes(page[25])+" · tested "+(rows.filter(r=>r.tested).map(r=>r.size).join("/") || "none")+
    " · trial "+(page[26]===6 ? "rejected (see rows)" : page[26] ? reasons[page[26]] : "none")+" · EQ reserved "+(page[24] ? "yes" : "no"),
    "TIMER4 ticks · 24 per µs · window is the forecast basis unless tested");
  table.push("DMA  Estimate   Peak Window Limit    EQ Valid Faults  Decision");
  for (const {fields} of rows)
    table.push(fields.map((value,i)=>String(value).padStart([3,9,6,6,5,5,5,6,0][i])).join(" "));
  lines.push(...table,"EQ reserve applies once to a measured trial. Forecasts already include EQ.",
    "Unpinned adaptive starts on DMA8/16 can use a 120% provisional forecast.");
  return lines;
}
