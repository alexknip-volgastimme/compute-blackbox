// SPDX-License-Identifier: GPL-3.0-only
// One registration per HTML path. Never claim the site or installer scope.
const root=new URL(".",self.location);
const page=new URL(self.registration.scope).pathname.slice(root.pathname.length);
const app=page==="chocolate.html" ? "chocolate" : "editor";
const groups=app==="editor" ? ["editor","chocolate","library"] : ["chocolate"];
const namespace="compute-editors-v1:"+root.pathname;
const url=path=>new URL(path,root).href;
const key=name=>url(".offline/"+name);
const blob=hash=>key("sha256/"+hash);
const openCache=()=>caches.open(namespace);
const openPins=()=>caches.open(namespace+":tabs");
const locked=(name,fn)=>navigator.locks.request(namespace+name,fn);
const meta=async (cache,name)=>(await cache.match(key(name)))?.json();
const save=(cache,name,value)=>cache.put(key(name),Response.json(value));
const libraryPath=path=>/^(modules|compat|basic)\//.test(path);
const validHash=s=>/^[a-f0-9]{64}$/.test(s);
self.addEventListener("activate",event=>event.waitUntil(clients.claim()));

async function download(path,hash) {
  const request=new URL(path,root);
  request.searchParams.set("offline",hash);
  const response=await fetch(request,{cache:"no-store",redirect:"error",signal:AbortSignal.timeout(30000)});
  if (!response.ok) throw Error(path+" HTTP "+response.status);
  const bytes=await response.arrayBuffer();
  const digest=new Uint8Array(await crypto.subtle.digest("SHA-256",bytes));
  if (Array.from(digest,n=>n.toString(16).padStart(2,"0")).join("")!==hash)
    throw Error(path+" checksum mismatch");
  // Strip network URL and encoding. Relative imports must resolve against
  // the original page/module request, not the content-addressed key.
  return new Response(bytes,{headers:{"Content-Type":response.headers.get("Content-Type") || "application/octet-stream"}});
}

// Keep a durable pin for lazy imports, including after worker termination.
// This short lock never spans a network request or the background download.
const sessions=new Map();
async function snapshot(cache,id,refresh,group=app) {
  if (!id) return meta(cache,group);
  if (group==="library") id+="/library";
  if (!refresh && sessions.has(id)) return sessions.get(id);
  const pins=await openPins();
  const current=await locked("pins",async()=>{
    if (!refresh) {
      const pin=await meta(pins,id);
      if (pin) return pin;
    }
    const active=await meta(cache,group);
    // Quota exhaustion must not prevent reading a working copy.
    if (active) await save(pins,id,{...active,created:Date.now()}).catch(()=>{});
    return active;
  });
  if (current) sessions.set(id,current);
  return current;
}

async function serve(event,path,requestURL) {
  const navigation=event.request.mode==="navigate";
  const cache=await openCache();
  const requested=requestURL.searchParams.get("sha256");
  let hash;
  if (!libraryPath(path) || (!requested && path.endsWith("/NAM-DUAL.llfx"))) {
    const active=await snapshot(cache,navigation ? event.resultingClientId : event.clientId,navigation);
    hash=active?.files[path];
  }
  if (!hash && app==="editor" && libraryPath(path)) {
    // Update All reads sequentially. Keep its catalog and images together
    // until the tab asks for the new catalog after the transaction.
    const library=path.endsWith("/controls.json") ? await meta(cache,"library") :
      await snapshot(cache,event.clientId,path.endsWith("/catalog.json"),"library");
    if (library) {
      hash=library.files[path];
      // A stale row in a transaction may never silently resolve to a new
      // image, including on the explicit Reinstall path.
      if (!hash || (requested && requested!==hash)) return Response.error();
    }
  }
  if (!hash) return fetch(event.request);
  const hit=await cache.match(blob(hash));
  if (hit) return hit;
  const client=event.clientId && await clients.get(event.clientId);
  if (client) client.postMessage({offline:"incomplete"});
  try {
    const repaired=await download(path,hash);
    await cache.put(blob(hash),repaired.clone()).catch(()=>{});
    return repaired;
  } catch (error) {
    // A missing bootstrap file may no longer exist on Pages. Recover even
    // when the page cannot run the update code. Only a fresh navigation
    // may switch to the new HTML and its complete dependency graph.
    if (!navigation && path!=="editor-offline.js") throw error;
    await locked("update",async()=>{
      const index=await latest();
      await stage(cache,new Set((await cache.keys()).map(r=>r.url)),app,index[app]);
    });
    if (!navigation) throw error;
    const active=await snapshot(cache,event.resultingClientId,true);
    return cache.match(blob(active.files[path]));
  }
}
self.addEventListener("fetch",event=>{
  const request=event.request, target=new URL(request.url);
  if (request.method!=="GET" || target.origin!==root.origin || !target.pathname.startsWith(root.pathname)) return;
  const path=target.pathname.slice(root.pathname.length);
  if (request.mode==="navigate" ? path!==page :
      !/\.(js|css|svg|ico|png|woff2|ttf|webmanifest)$/.test(path) && !libraryPath(path)) return;
  event.respondWith(serve(event,path,target));
});

async function stage(cache,known,group,revision,source) {
  if (!validHash(revision)) throw Error("Invalid offline index");
  const current=await meta(cache,group);
  const files=current?.revision===revision ? current.files :
    await (await download("offline-"+group+".json",revision)).json();
  const required={editor:"editor.html",chocolate:"chocolate.html",library:"modules/catalog.json"};
  if (!files[required[group]]) throw Error("Incomplete manifest");
  const queue=new Map();
  for (const [path,hash] of Object.entries(files)) {
    if (!validHash(hash) || !/^[\w./-]+$/.test(path) || path.includes("..") || path.startsWith("/"))
      throw Error("Invalid offline resource "+path);
    if (!known.has(blob(hash)) && !queue.has(hash)) queue.set(hash,path);
  }
  const total=queue.size, entries=queue.entries();
  let done=0, failure;
  async function pump() {
    for (const [hash,path] of entries) {
      if (failure) break;
      try {
        await cache.put(blob(hash),await download(path,hash));
        known.add(blob(hash));
        if (++done%12===0) source?.postMessage({offline:"progress",group,done,total});
      } catch (error) { failure=error; }
    }
  }
  await Promise.all(Array.from({length:4},pump));
  if (failure) throw failure;
  if (current?.revision===revision) return;
  // This single put commits the whole group. Old content remains reachable
  // until all pages still using it have closed.
  await save(cache,group,{revision,files});
  if (source && group===app) await snapshot(cache,source.id,false);
  if (group==="library") {
    for (const client of await clients.matchAll({type:"window"}))
      client.postMessage({offline:"library"});
  }
}

async function collect(cache,known) {
  await locked("pins",async()=>{
    const pins=await openPins();
    const windows=await clients.matchAll({type:"window",includeUncontrolled:true});
    const live=new Set(windows.filter(c=>[url("editor.html"),url("chocolate.html")].includes(c.url.split(/[?#]/)[0])).map(c=>c.id));
    const keep=new Set();
    const pinned=new Set();
    for (const id of sessions.keys()) if (!live.has(id.split("/")[0])) sessions.delete(id);
    for (const request of await pins.keys()) {
      const id=request.url.slice(key("").length);
      const pin=await meta(pins,id);
      // A new navigation may not yet be visible to matchAll.
      pinned.add(id);
      if (!live.has(id.split("/")[0]) && Date.now()-pin.created>60000) await pins.delete(request);
      else for (const hash of Object.values(pin.files)) keep.add(blob(hash));
    }
    // A tab may have an in-memory pin only (quota exceeded).
    if ([...live].some(id=>!pinned.has(id))) return;
    for (const name of ["editor","chocolate","library"]) {
      const active=await meta(cache,name);
      if (active) for (const hash of Object.values(active.files)) keep.add(blob(hash));
    }
    for (const item of known) if (item.startsWith(blob("")) && !keep.has(item)) await cache.delete(item);
  });
}

async function latest() {
  const response=await fetch(url("offline-index.json?check="+Date.now()),{cache:"no-store",signal:AbortSignal.timeout(15000)});
  if (!response.ok) throw Error("Offline index unavailable");
  return response.json();
}

async function check(source,reason,requestedAt) {
  const cache=await openCache();
  await snapshot(cache,source.id,false);
  const known=new Set((await cache.keys()).map(r=>r.url));
  async function complete() {
    for (const name of groups) {
      const active=await meta(cache,name);
      if (!active || Object.values(active.files).some(hash=>!known.has(blob(hash)))) return false;
    }
    return true;
  }
  const ready=await complete();
  // A manual retry must not clear "Update pending" for the previous
  // snapshot until the new catalog and every referenced file are verified.
  if (!ready || reason!=="manual") source.postMessage({offline:ready ? "ready" : "preparing"});
  if (reason==="offline") {
    if (!ready) source.postMessage({offline:"incomplete"});
    return;
  }
  const last=await meta(cache,"last-"+app);
  if (ready && reason!=="manual" && (requestedAt<=last ||
      (Date.now()-last<30000 && (await clients.matchAll()).length>1 && reason==="start"))) return;
  let failed=false;
  try {
    const index=await latest();
    for (const group of groups) {
      try { await stage(cache,known,group,index[group],source); }
      catch (error) { failed=true; console.warn("Offline "+group,error); }
    }
    if (!failed) await save(cache,"last-"+app,Date.now());
  } catch (error) { failed=true; console.warn("Offline update",error); }
  // Retain already verified downloads across a broken connection. The
  // next successful check also discards abandoned staging objects.
  if (!failed) await collect(cache,known);
  source.postMessage({offline:await complete() ? (failed ? "previous" : "ready") : "incomplete"});
}
self.addEventListener("message",event=>{
  if (event.data?.offline!=="check" || !event.source?.url.startsWith(self.registration.scope)) return;
  const requestedAt=Date.now();
  event.waitUntil(locked("update",()=>check(event.source,event.data.reason,requestedAt)).catch(error=>{
    console.warn("Offline storage",error);
    event.source.postMessage({offline:"incomplete"});
  }));
});
