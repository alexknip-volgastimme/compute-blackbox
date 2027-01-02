// SPDX-License-Identifier: GPL-3.0-only
const toggle=document.getElementById("tools-toggle");
const tools=document.getElementById("editor-tools");
const toolsOpen=()=>toggle.getAttribute("aria-expanded")==="true";
function closeTools() {
  if (toolsOpen()) toggle.setAttribute("aria-expanded","false");
}
toggle.onclick=()=>toggle.setAttribute("aria-expanded",!toolsOpen());
document.addEventListener("click",event=>{
  if (!toggle.contains(event.target)) closeTools();
});
document.addEventListener("focusin",event=>{
  if (event.target!==toggle && !tools.contains(event.target)) closeTools();
});
document.addEventListener("keydown",event=>{
  if (event.key==="Escape" && toolsOpen()) {
    closeTools();
    toggle.focus();
  }
});
const mobile=globalThis.matchMedia?.("(max-width:700px)");
if (mobile) {
  const install=document.getElementById("install-web-app");
  const footer=install.parentElement;
  function placeInstall() {
    closeTools();
    (mobile.matches ? tools : footer).append(install);
  }
  placeInstall();
  mobile.addEventListener("change",placeInstall);
}

if(new URLSearchParams(location.search).get("demo")==="1")
  await import("./demo-page.js?v=lib6-1");
else await import("./editor-page.js?v=lib6-1");
