// SPDX-License-Identifier: GPL-3.0-only
(()=>{
  const state=document.getElementById("offline-state");
  if (!navigator.serviceWorker || !navigator.locks || !window.caches) {
    state.textContent="Offline access unavailable";
    return;
  }
  const sound=location.pathname.endsWith("/editor.html");
  const pages=sound ? ["editor.html","demo.html","chocolate.html"] : ["chocolate.html"];
  let ready=false, lastCheck=0, hiddenAt=Date.now(), persisted=false;
  const show=()=>{state.textContent=ready ? (navigator.onLine ? "Available offline" : "Offline") : "Offline access incomplete";};
  navigator.serviceWorker.addEventListener("message",({data})=>{
    if (data?.offline==="library") {
      window.dispatchEvent(new Event("compute-library-updated"));
      return;
    }
    if (data?.offline==="progress" || data?.offline==="preparing") {
      if (data.offline==="preparing") ready=false;
      if (!ready) state.textContent="Preparing offline access…"+(data.done ? " "+data.done+"/"+data.total : "");
      return;
    }
    if (!["ready","previous","incomplete"].includes(data?.offline)) return;
    ready=data.offline!=="incomplete";
    state.title=data.offline==="previous" ? "Update unavailable. Using the last verified copy." : "";
    show();
    if (data.offline==="previous") state.textContent="Offline copy · Update pending";
    if (ready && !persisted) {
      persisted=true;
      navigator.storage?.persist?.().catch(()=>{});
    }
  });
  async function register(page) {
    const scope=new URL(page,location.href).href;
    let reg=await navigator.serviceWorker.getRegistration(scope);
    if (reg?.scope!==scope || reg.active?.scriptURL!==new URL("editor-worker.js",location.href).href)
      reg=await navigator.serviceWorker.register("editor-worker.js",{scope,updateViaCache:"none"});
    const worker=reg.active || reg.installing || reg.waiting;
    if (worker.state!=="activated") await new Promise((resolve,reject)=>{
      worker.addEventListener("statechange",()=>{
        if (worker.state==="activated") resolve();
        if (worker.state==="redundant") reject(Error("Offline worker unavailable"));
      });
    });
    return worker;
  }
  async function check(reason) {
    if (reason==="resume" && Date.now()-lastCheck<300000) return;
    if (reason==="start" && Date.now()-lastCheck<1000) return;
    lastCheck=Date.now();
    if (!ready) state.textContent="Preparing offline access…";
    try {
      const [worker]=await Promise.all(pages.map(register));
      worker.postMessage({offline:"check",reason:navigator.onLine ? reason : "offline"});
    } catch { ready=false; show(); }
  }
  window.addEventListener("online",()=>check("online"));
  window.addEventListener("offline",show);
  document.addEventListener("visibilitychange",()=>{
    if (document.hidden) hiddenAt=Date.now();
    else if (Date.now()-hiddenAt>=300000) check("resume");
  });
  document.getElementById("library-refresh")?.addEventListener("click",()=>check("manual"));
  window.addEventListener("load",()=>check("start"),{once:true});
})();
