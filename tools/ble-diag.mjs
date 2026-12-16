// SPDX-License-Identifier: GPL-3.0-only
import midi from "@julusian/midi";
import { Updater } from "../web/pxota.js";
import { bluetoothDiagnostic } from "../web/llfx.js";
import { nodeMidiAccess } from "./midi-node.mjs";

const access = nodeMidiAccess(midi);
try {
  const device = await new Updater(access).find(id => /^BlackBox_97[2-5]$/.test(id.text));
  if (!device) throw new Error("COMPUTE Black Box not found on USB MIDI");
  try {
    console.log(JSON.stringify(await bluetoothDiagnostic(device.link), null, 2));
  } finally { device.link.close(); }
} catch (error) {
  console.error(error.message);
  process.exitCode = 1;
} finally { access.close(); }
