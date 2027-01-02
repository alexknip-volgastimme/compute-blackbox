// SPDX-License-Identifier: GPL-3.0-only
const origin="https://www.tone3000.com";
const endpoint=origin+"/api/v1/";
const redirect=new URL("tone3000-callback.html",import.meta.url).href;
const base64=b=>btoa(String.fromCharCode(...new Uint8Array(b))).replaceAll("+","-").replaceAll("/","_").replace(/=+$/,"");
let signedIn=false, busy=false;

async function checked(response) {
  if(!response.ok) throw Error(response.status===429 ? "TONE3000 rate limit reached. Try again later." :
    "TONE3000 request failed ("+response.status+").");
  return response;
}
async function authorize(format,signal,dialogs) {
  const client=document.querySelector('meta[name="tone3000-client-id"]').content.trim();
  if(!client) throw Error("Set the COMPUTE publishable client ID in editor.html to enable TONE3000.");
  if(!signedIn) {
    const message="Sign in to TONE3000 to import community amp captures and cabinet impulses into COMPUTE.";
    if (!(dialogs ? await dialogs.confirm(message,"TONE3000","Sign in") : confirm(message))) return;
  }
  const {availWidth,availHeight,availLeft=0,availTop=0}=window.screen;
  const width=Math.min(1000,availWidth), height=Math.min(800,availHeight);
  const left=Math.round(Math.max(availLeft,Math.min(window.screenX+(window.outerWidth-width)/2,availLeft+availWidth-width)));
  const top=Math.round(Math.max(availTop,Math.min(window.screenY+(window.outerHeight-height)/2,availTop+availHeight-height)));
  const popup=window.open("about:blank","computeToneSelect",`popup,width=${width},height=${height},left=${left},top=${top}`);
  if(!popup) throw Error("Allow the TONE3000 popup to continue.");
  const state=crypto.randomUUID(), verifier=base64(crypto.getRandomValues(new Uint8Array(32)));
  try {
    const challenge=base64(await crypto.subtle.digest("SHA-256",new TextEncoder().encode(verifier)));
    const query=new URLSearchParams({client_id:client,redirect_uri:redirect,response_type:"code",
      state,code_challenge:challenge,code_challenge_method:"S256",prompt:"select_tone",format,
      ...(format==="nam"?{architecture:"2"}:{gears:"cab"})});
    const result=await new Promise((resolve)=>{
      function finish(value) {
        clearInterval(timer);
        window.removeEventListener("message",receive);
        signal?.removeEventListener("abort",cancel);
        resolve(value);
      }
      const cancel=()=>finish(null);
      function receive(e) {
        if(e.origin!==location.origin || e.source!==popup || e.data?.type!=="compute-tone3000") return;
        const p=new URLSearchParams(e.data.params);
        if(p.get("state")!==state) {finish(null);return;}
        finish(p);
      }
      const timer=setInterval(()=>{if(popup.closed) finish(null);},500);
      if (signal?.aborted) {cancel();return;}
      signal?.addEventListener("abort",cancel,{once:true});
      window.addEventListener("message",receive);
      popup.location.href=endpoint+"oauth/authorize?"+query;
    });
    if(!result || result.get("canceled")==="true" || result.get("error")==="access_denied") return;
    if(!result.get("code") || !/^\d+$/.test(result.get("tone_id"))) throw Error("TONE3000 did not return a selected tone.");
    const response=await checked(await fetch(endpoint+"oauth/token",{method:"POST",signal,body:new URLSearchParams({
      grant_type:"authorization_code",code:result.get("code"),client_id:client,code_verifier:verifier,redirect_uri:redirect})}));
    const {access_token}=await response.json();
    if(!access_token) throw Error("TONE3000 authorization failed.");
    signedIn=true;
    return {token:access_token,id:result.get("tone_id")};
  } finally {popup.close();}
}

function choose(tone,models,destination,signal) {
  if (signal?.aborted) return;
  const d=document.getElementById("tone-import");
  d.querySelector("h3").textContent=tone.title;
  const link=d.querySelector("a");
  link.href=sourceURL(tone.url); link.textContent="@"+tone.user.username+" · "+tone.gear+" · "+tone.format+" · "+tone.license;
  d.querySelector("p").textContent=tone.description||"";
  for(const [id,url] of [["tone-photo",tone.images?.[0]],["tone-avatar",tone.user.avatar_url]]) {
    const img=document.getElementById(id); img.hidden=!url;
    if(url) img.src=sourceURL(url); else img.removeAttribute("src");
  }
  d.querySelector("output").textContent=destination;
  const select=d.querySelector("select");
  select.replaceChildren(...models.map((m,i)=>new Option(m.name,String(i))));
  d.returnValue=""; d.showModal();
  return new Promise(resolve=>{
    const cancel=()=>d.close();
    signal?.addEventListener("abort",cancel,{once:true});
    d.addEventListener("close",()=>{
      signal?.removeEventListener("abort",cancel);
      resolve(d.returnValue==="import"?models[Number(select.value)]:null);
    },{once:true});
  });
}
function sourceURL(raw) {
  const url=new URL(raw,origin);
  if(url.protocol!=="https:") throw Error("Invalid TONE3000 link.");
  return url.href;
}

export async function selectTone(format,destination,signal,{cacheFiles=true,dialogs}={}) {
  if (navigator.onLine===false) throw Error("TONE3000 requires an internet connection.");
  if(busy) return;
  busy=true;
  try {
    const auth=await authorize(format,signal,dialogs);
    if(!auth) return;
    async function get(url) {
      if(new URL(url).origin!==origin) throw Error("Unexpected TONE3000 API origin.");
      return checked(await fetch(url,{headers:{Authorization:"Bearer "+auth.token},cache:"no-store",signal}));
    }
    const filter=format==="nam"?"&architecture=2":"";
    const tone=await (await get(endpoint+"tones/"+auth.id+(filter?"?architecture=2":""))).json();
    if(tone.format!==format) throw Error("The selected tone has the wrong format.");
    const models=[];
    for(let page=1;;page++) {
      const result=await (await get(endpoint+"models?tone_id="+auth.id+filter+"&page_size=100&page="+page)).json();
      models.push(...result.data);
      if(page>=result.total_pages || !result.data.length) break;
    }
    tone.url=sourceURL(tone.url);
    if(!models.length) throw Error("No compatible files in the selected tone.");
    const model=await choose(tone,models,destination,signal);
    if(!model) return;
    const user=await (await get(endpoint+"user")).json();
    const key=new URL("tone-cache/"+encodeURIComponent(user.id)+"/"+model.id+"/"+encodeURIComponent(model.updated_at),redirect);
    const cache=cacheFiles ? await window.caches?.open("compute-tone3000-files-v1").catch(()=>null) : null;
    const cached=await cache?.match(key);
    const blob=cached ? await cached.blob() : await (await get(new URL(model.model_url,origin).href)).blob();
    if(cache && !cached) await cache.put(key,new Response(blob)).catch(()=>{});
    const ext=format==="ir"?"wav":"nam";
    return {file:new File([blob],model.name.replace(/\.(nam|wav)$/i,"")+"."+ext),tone};
  } catch(error) {
    if (!signal?.aborted) throw error;
  } finally {busy=false;}
}
