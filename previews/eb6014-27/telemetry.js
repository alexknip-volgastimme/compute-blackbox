// SPDX-License-Identifier: GPL-3.0-only
const endpoints = [
  // Put the Worker's custom HTTPS domain here first if workers.dev is blocked.
  "https://compute-telemetry.kraftknip-dde.workers.dev/event"
];
const preference = "compute.installation-statistics";
const outbox = preference + ".pending";
const retentionMs = 7 * 24 * 60 * 60 * 1000;
const inFlight = new Set();
let listening = false;

function enabled() {
  try { return localStorage.getItem(preference) !== "off"; }
  catch { return false; }
}

function pending() {
  try {
    const now = Date.now();
    return JSON.parse(localStorage.getItem(outbox) || "[]")
      .filter(event => event.expires > now && typeof event.body === "string");
  } catch { return []; }
}

function savePending(events) {
  try {
    if (events.length) localStorage.setItem(outbox, JSON.stringify(events.slice(-64)));
    else localStorage.removeItem(outbox);
  } catch { /* Delivery can still proceed from memory. */ }
}

function replay() {
  if (!enabled()) return;
  const events = pending();
  savePending(events);
  for (const event of events) schedule(event);
}

export function bindTelemetryPreference(checkbox) {
  if (!checkbox) return;
  const sync = () => { checkbox.checked = enabled(); };
  sync();
  checkbox.onchange = () => {
    try { localStorage.setItem(preference, checkbox.checked ? "on" : "off"); }
    catch { /* Storage can be unavailable in private or embedded contexts. */ }
    sync();
    if (!enabled()) savePending([]);
  };
  window.addEventListener("storage", event => { if (!event.key || event.key === preference) sync(); });
  if (!listening) {
    listening = true;
    window.addEventListener("online", replay);
    replay();
  }
}

function schedule(event) {
  if (inFlight.has(event.id)) return;
  inFlight.add(event.id);
  setTimeout(() => send(event), 0);
}

function finish(event, remove) {
  inFlight.delete(event.id);
  if (remove) savePending(pending().filter(entry => entry.id !== event.id));
}

async function send(event, attempt = 0) {
  if (!enabled() || event.expires <= Date.now()) {
    finish(event, true);
    return;
  }
  const endpoint = endpoints[attempt % endpoints.length];
  let reason;
  let retryable = true;
  try {
    const response = await fetch(endpoint, {
      method: "POST",
      // The Worker parses the JSON body regardless of MIME type. This avoids
      // a CORS preflight while still requiring a readable response.
      headers: {"Content-Type": "text/plain;charset=UTF-8"},
      body: event.body,
      credentials: "omit",
      referrerPolicy: "no-referrer",
      redirect: "error",
      keepalive: true,
      signal: AbortSignal.timeout(4000)
    });
    if (response.ok) {
      finish(event, true);
      return;
    }
    reason = "HTTP " + response.status;
    retryable = response.status >= 500 || [408, 425, 429].includes(response.status);
  } catch (error) {
    reason = error.name === "TimeoutError" ? "request timed out" :
      "network or CORS error (see the request in DevTools Network)";
  }
  if (retryable && attempt < 2) {
    setTimeout(() => send(event, attempt + 1), 1000 * (attempt + 1));
    return;
  }
  finish(event, !retryable);
  console.warn("[COMPUTE statistics]", event.type, new URL(endpoint).hostname, reason);
}

function record(type, version, module) {
  if (!enabled()) return;
  try {
    const id = crypto.randomUUID();
    const body = JSON.stringify({id, type, version: String(version), module});
    const event = {id, type, body, expires: Date.now() + retentionMs};
    savePending([...pending(), event]);
    schedule(event);
  } catch { /* Statistics never affect the installation. */ }
}

export function firmwareInstalled(version) {
  if (version) record("firmware_install", version, null);
}

export function moduleInstalled(file, installed = []) {
  if (!enabled() || file.length < 64 || file[0] !== 76 || file[1] !== 76 || file[2] !== 70 || file[3] !== 88) return;
  const header = new DataView(file.buffer, file.byteOffset, file.byteLength);
  const id = header.getUint32(12, true);
  // User NAM captures have content-derived IDs and are stored as LLFX containers.
  const userNam = ((id >>> 28) === 3 || (id >>> 31) === 1) &&
    file[40] === 78 && file[41] === 65 && file[42] === 77 && file[43] === 32;
  if (userNam) return;
  const type = installed.some(entry => entry.id === id) ? "llfx_update" : "llfx_install";
  record(type, header.getUint32(16, true), "0x" + id.toString(16).padStart(8, "0"));
}
