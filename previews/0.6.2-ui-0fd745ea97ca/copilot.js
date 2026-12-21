// SPDX-License-Identifier: GPL-3.0-only
import {copilotState,copilotAction,performanceAction as act,presetNumber} from "./llfx.js?v=m9-ble-editor-02";
import {usePedal} from "./pedal-session.js?v=m9-ble-editor-01";

const $=id=>document.getElementById("cp-"+id);
const scenes=Array.from({length:4},(_,i)=>$("scene-"+i));
const pitches=["C","C♯","D","D♯","E","F","F♯","G","G♯","A","A♯","B"];
function tileColor(rgb) {
  const channels=[(rgb>>11)/31,((rgb>>5)&63)/63,(rgb&31)/31];
  const [r,g,b]=channels.map(v=>v<=0.04045 ? v/12.92 : ((v+.055)/1.055)**2.4);
  return {css:"rgb("+channels.map(v=>Math.round(255*v)).join(",")+")",luma:.2126*r+.7152*g+.0722*b};
}

export function startCopilot({connect,disconnect,openLink,onStage=()=>{}}) {
  const root=document.getElementById("copilot");
  let visible=false, device=null, blocked=false, context=null, timer, wake=null, wakePending=false;
  let state=null, operating=false, pending=Promise.resolve();
  let connection="",notice="",noticeUntil=0,sceneWorking=false,queuedScene=null;
  let activeControl=null, nextGesture=null;
  const supported=!!(navigator.requestMIDIAccess || navigator.bluetooth?.requestDevice);
  function report(message) {notice=message;noticeUntil=Date.now()+4000;}
  function draw() {
    const play=state?.mode==="play", tuner=!!state && !play;
    const ready=!!context && !!state && (!operating || device.transport==="Bluetooth");
    $("play").hidden=tuner;
    $("tuning").hidden=!tuner;
    $("connect").hidden=!!device?.copilot;
    $("connect-pedal").hidden=$("connect").hidden;
    $("name").hidden=!$("connect-pedal").hidden;
    $("connect-pedal").disabled=$("connect").disabled=blocked || !supported;
    $("update").hidden=!device || !!device.copilot;
    $("tuner").disabled=!ready;
    $("tuner").textContent=tuner ? "Exit tuner" : "Tuner";
    $("prev").disabled=$("next").disabled=!ready || !play || !state.slots.some(i=>i!==state.slot);
    if (!tuner) {
      const slot=play && state.slot!==255;
      $("number").textContent=slot ? presetNumber(state.slot)+(state.dirty ? "*" : "") : "--";
      $("number").style.color=play ? tileColor(state.color).css : "";
      const name=play ? state.name || (state.slot===254 ? "Unsaved" : slot ? "Untitled" : "Live chain") : "Copilot";
      $("name").textContent=name;
      $("name").style.setProperty("--chars",name.length);
      for (const [i,button] of scenes.entries()) {
        const active=slot && state.scene===i;
        button.disabled=(!ready && !sceneWorking) || !slot;
        if (active) {
          const {css,luma}=tileColor(state.colors[i]);
          button.style.setProperty("--tile",css);
          button.style.setProperty("--on",luma>.18 ? "#000" : "#fff");
        } else button.removeAttribute("style");
        button.setAttribute("aria-pressed",String(!!active));
      }
    } else {
      const active=state.mode==="tuner", pitched=active && state.note!==null;
      const accurate=pitched && Math.abs(state.cents)<5;
      $("tuning").dataset.accurate=String(accurate);
      $("note").textContent=pitched ? pitches[state.note%12] : "––";
      $("pitch").style.setProperty("--note-width",$("note").textContent.length===1 ? "68cqw" : "46cqw");
      $("octave").textContent=pitched ? String(Math.floor(state.note/12)-1) : "";
      $("muted").textContent=active ? "MUTED" : "UNAVAILABLE";
      $("a4").textContent=active ? "A4 "+state.a4+" Hz" : "";
      $("cents").textContent=!active ? "Mode or load limit" : !pitched ? "Listening…" :
        (accurate ? "In tune · " : "")+(state.cents>0 ? "+" : "")+state.cents+" cents";
      $("needle").hidden=!pitched;
      if (pitched) $("needle").style.left=Math.max(0,Math.min(100,state.cents+50))+"%";
    }
    const problem=Date.now()<noticeUntil ? notice : "";
    const status=!supported ? "Web Bluetooth or USB MIDI required. See Editor Settings for connection help." :
      device && !device.copilot && !blocked ? "Install Copilot firmware." :
      problem || (state ? (device.transport==="Bluetooth" ? "Ready · Bluetooth" : "USB connected")+" · "+device.name : connection || "Waiting for USB");
    if ($("status").textContent!==status) $("status").textContent=status;
    $("status").dataset.kind=problem || !supported || (device && !device.copilot && !blocked) ? "error" : state ? "ok" : "";
  }
  function accept(s) {
    const first=!state;
    state=s;
    if (first) onStage(device,"Ready");
    draw();
  }
  function schedule(delay) {
    clearTimeout(timer);
    if (context) timer=setTimeout(poll,delay);
  }
  // One request in flight. A gesture waits only for this tab's current read,
  // and is rejected immediately if another tab owns the pedal.
  async function borrow(ctx,fn) {
    return usePedal(async()=>{
      if (ctx!==context) return;
      const link=openLink(ctx.device);
      try {return await fn(link);} finally {link.close();}
    },true);
  }
  function busy() {
    state=null;
    connection=(device?.transport || "USB")+" busy · waiting";
    draw();
  }
  function poll() {
    const ctx=context;
    if (!ctx || operating) return;
    pending=borrow(ctx,link=>copilotState(link,!!ctx.device.presetMidi,state)).then(s=>{
      if (ctx!==context) return;
      if (s) accept(s); else busy();
    }).catch(error=>{
      if (ctx!==context) return;
      if (device.transport==="Bluetooth") {
        state=null; report(error.message); onStage(device,"Synchronizing"); draw();
      } else disconnect(error.message);
    }).finally(()=>{
      if (ctx===context && !operating) schedule(state?.mode==="tuner" ? 60 : 300);
    });
  }
  function gesture(control,run) {
    if (device?.transport!=="Bluetooth") return run();
    if (!context || !state) return;
    if (operating) {
      nextGesture={control,run,context,epoch:state.epoch,mode:state.mode};
      return;
    }
    activeControl=control;
    control.setAttribute("aria-busy","true");
    run();
    if (!operating) {control.removeAttribute("aria-busy");activeControl=null;}
  }
  async function perform(fn) {
    const ctx=context;
    if (!ctx || !state || operating) return;
    operating=true;
    clearTimeout(timer);
    draw();
    try {
      await pending;
      if (ctx!==context) return;
      noticeUntil=0;
      const result=await borrow(ctx,fn);
      if (ctx!==context) return;
      if (!result) busy();
      else state=result;
    } catch (error) {
      if (ctx!==context) return;
      if (!error.pedalStatus && device.transport!=="Bluetooth") {disconnect(error.message);return;}
      report(error.pedalStatus===5 ? "Pedal changed. Select again." : error.message);
      state=null; onStage(device,"Synchronizing");
    } finally {
      if (ctx===context) {
        operating=false;
        activeControl?.removeAttribute("aria-busy");activeControl=null;
        draw();schedule(0);
        const next=nextGesture;
        nextGesture=null;
        if (next && state && next.epoch===state.epoch && next.mode===state.mode)
          setTimeout(()=>{if (ctx===context && next.epoch===state?.epoch) gesture(next.control,next.run);},0);
      }
    }
  }
  function changePreset(direction) {
    if (state?.mode!=="play") return;
    const {slots,slot,epoch}=state;
    const next=direction>0 ? slots.find(i=>i>slot) ?? slots[0] : slots.findLast(i=>i<slot) ?? slots.at(-1);
    if (next!==undefined && next!==slot) perform(link=>copilotAction(link,act.load,epoch,next,!!device.presetMidi));
  }
  $("prev").onclick=()=>gesture($("prev"),()=>changePreset(-1));
  $("next").onclick=()=>gesture($("next"),()=>changePreset(1));
  async function selectScene(i) {
    if (state?.mode!=="play") return;
    if (sceneWorking) {queuedScene=i;return;}
    const ctx=context, epoch=state.epoch;
    sceneWorking=true;
    await perform(link=>copilotAction(link,act.scene,epoch,i,!!ctx.device.presetMidi));
    if (context!==ctx) return;
    sceneWorking=false;
    const next=queuedScene;
    queuedScene=null;
    if (next!==null && state?.epoch===epoch) selectScene(next);
    else draw();
  }
  scenes.forEach((button,i)=>button.onclick=()=>gesture(button,()=>selectScene(i)));
  $("tuner").onclick=()=>gesture($("tuner"),()=>{
    const cmd=state?.mode==="play" ? act.tunerOn : act.tunerOff;
    perform(link=>copilotAction(link,cmd,undefined,undefined,!!device.presetMidi));
  });
  $("connect-pedal").onclick=$("connect").onclick=connect;
  $("full").hidden=!document.fullscreenEnabled;
  $("full").onclick=async()=>{
    try {
      if (document.fullscreenElement) await document.exitFullscreen();
      else await root.requestFullscreen();
    } catch {report("Fullscreen unavailable");draw();}
  };
  document.addEventListener("fullscreenchange",()=>{
    $("full").setAttribute("aria-label",document.fullscreenElement ? "Exit fullscreen" : "Enter fullscreen");
  });
  async function keepAwake() {
    if (wake || wakePending || !visible || document.hidden || !navigator.wakeLock) return;
    wakePending=true;
    try {
      const lock=await navigator.wakeLock.request("screen");
      if (!visible || document.hidden) {await lock.release();return;}
      wake=lock;
      lock.addEventListener("release",()=>{if (wake===lock) wake=null;});
    } catch { /* OS policy can suspend screen wake locks. */ }
    finally {wakePending=false;}
  }
  function refresh() {
    context=visible && !document.hidden && !blocked && supported && device?.copilot ? {device} : null;
    activeControl?.removeAttribute("aria-busy");activeControl=nextGesture=null;
    state=null;operating=sceneWorking=false;queuedScene=null;noticeUntil=0;
    if (!visible && document.fullscreenElement===root) document.exitFullscreen().catch(()=>{});
    clearTimeout(timer);
    if (visible && !document.hidden) keepAwake();
    else if (wake) {wake.release().catch(()=>{});wake=null;}
    draw();schedule(0);
  }
  document.addEventListener("visibilitychange",refresh);
  window.addEventListener("pagehide",()=>{context=null;clearTimeout(timer);});
  window.addEventListener("pageshow",refresh);
  return {update(open,selected,waiting,message) {
    const changed=open!==visible || selected!==device || waiting!==blocked;
    visible=open;device=selected;blocked=waiting;connection=message;
    if (changed) refresh(); else draw();
  }};
}
