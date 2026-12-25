// SPDX-License-Identifier: GPL-3.0-only
// Chrome supplies a single-use prompt when this page can be installed.
const button = document.getElementById("install-web-app");
const standalone = matchMedia("(display-mode: standalone)");
let pending;

function clearPrompt() {
  pending = null;
  button.hidden = true;
}

window.addEventListener("beforeinstallprompt", event => {
  if (standalone.matches || typeof event.prompt !== "function") return;
  event.preventDefault();
  pending = event;
  button.hidden = false;
});

button.addEventListener("click", async () => {
  if (!pending) return;
  const event = pending;
  clearPrompt();
  try {
    await event.prompt();
  } catch (error) {
    console.warn("Web app install prompt unavailable", error);
  }
});

window.addEventListener("appinstalled", clearPrompt);
standalone.addEventListener("change", () => {
  if (standalone.matches) clearPrompt();
});
