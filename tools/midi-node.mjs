// SPDX-License-Identifier: GPL-3.0-only
// The Node side of the flasher's MIDI transport: a Web MIDI shaped access ({ inputs, outputs }, the shape docs/pxota.js's
// Updater takes) over @julusian/midi (RtMidi: CoreMIDI, ALSA, WinMM). Ports are listed afresh on every values() call,
// because the pedal re-enumerates under another name when it enters its update loader.

export function nodeMidiAccess(midi, platform=process.platform) {
  const probes = { in: new midi.Input(), out: new midi.Output() };
  const live = { in: new Map(), out: new Map() };            // key -> port, for the ports open now

  const names = (probe) => Array.from({ length: probe.getPortCount() }, (_, i) => probe.getPortName(i));

  // A name alone cannot identify a device among duplicates. Keep them
  // visible to handoff(), but never bind a reopened handle by ordinal.
  function keyed(list) {
    const seen = new Map();
    return list.map((name) => { const n = seen.get(name) || 0; seen.set(name, n + 1); return { name, key: JSON.stringify([name,n]) }; });
  }

  function makePort(kind, name, key) {
    const present = () => keyed(names(probes[kind])).some((p) => p.key === key);
    const index = () => keyed(names(probes[kind])).findIndex((p) => p.key === key);
    let dev = null, openedAt=-1;
    const port = {
      id:key,
      name,
      get connection() { return dev ? "open" : "closed"; },
      get state() { return present() ? "connected" : "disconnected"; },
      async open() {
        if (names(probes[kind]).filter(label=>label===name).length>1)
          throw new Error("Ambiguous USB MIDI port. Connect only one pedal.");
        if (dev) return;
        const i = index();
        if (i < 0) throw new Error(`MIDI port ${name} is gone`);
        const handle=kind==="in" ? new midi.Input() : new midi.Output();
        try {
          if (kind==="in") {
            handle.ignoreTypes(false,true,true);
            handle.on("message",(_dt,msg)=>{
              if (dev===handle) port.onmidimessage?.({data:Uint8Array.from(msg)});
            });
          }
          handle.openPort(i);
          if (index()!==i) throw Error("USB MIDI ports changed during open.");
          dev=handle;
          openedAt=i;
        } catch (error) {
          try { handle.closePort(); } catch { /* failed before open */ }
          throw error;
        }
      },
      idleRefresh(i) {
        // WinMM can retain a dead handle even if name and index both
        // stayed visible throughout the reboot. Keep the JS port object.
        if (platform==="win32" || i!==openedAt) port.dispose();
      },
      send: (bytes) => dev.sendMessage(Array.from(bytes)),
      dispose() {
        const handle=dev;
        dev=null;
        try { handle?.closePort(); } catch { /* already gone */ }
      },
    };
    if (kind === "in") port.onmidimessage = null;
    return port;
  }

  function refresh(kind) {
    const now = keyed(names(probes[kind]));
    const map = live[kind];
    // A Link owns both directions until its input listener is detached.
    const active=[...live.in.values()].some(input=>input.onmidimessage);
    for (const [key,port] of map) {
      const i=now.findIndex(p=>p.key===key);
      if (i<0) { port.dispose(); map.delete(key); }
      else if (!active) port.idleRefresh(i);
    }
    for (const p of now) if (!map.has(p.key)) map.set(p.key, makePort(kind, p.name, p.key));
    return map;
  }

  return {
    inputs: { values: () => refresh("in").values() },
    outputs: { values: () => refresh("out").values() },
    close() { for (const kind of ["in", "out"]) for (const p of live[kind].values()) p.dispose(); },
  };
}
