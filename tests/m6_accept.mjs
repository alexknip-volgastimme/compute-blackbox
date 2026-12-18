// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {crc32} from "node:zlib";
import {spawn} from "node:child_process";
import {createInterface} from "node:readline";
import {upload, installedEffects, removeEffect, activateEffect} from "../web/llfx.js";
import {unpack7} from "../web/pxota.js";

const model = spawn("python3", ["-u", "tests/m5_pedal.py"], {stdio: ["pipe", "pipe", "inherit"]});
const lines = createInterface({input:model.stdout})[Symbol.asyncIterator]();
async function command(line) {
  model.stdin.write(line+"\n");
  const reply = await lines.next();
  assert(!reply.done);
  return JSON.parse(reply.value);
}
const lost = new Set([4,6]);
let response;
const link = {
  send(frame) {
    const op = unpack7(frame.slice(1,-1))[6];
    response = command("wire "+Buffer.from(frame).toString("hex")).then(hex =>
      lost.delete(op) ? null : Buffer.from(hex, "hex"));
    return true;
  },
  read() { return response; }
};
try {
  const file = readFileSync("web/modules/pedal-effects-v1/KENTAUR.llfx");
  assert.deepEqual(await installedEffects(link), []);
  const probe = readFileSync("build/modules/probe.llfx");
  await upload(link,probe,1,false,true);
  const [previous] = await installedEffects(link);
  assert.equal(previous.version, probe.readUInt32LE(16));
  await upload(link,file,1,false,true);
  const upgraded = await installedEffects(link);
  assert.equal(upgraded.length, 1);
  assert.equal(upgraded[0].id, previous.id);
  assert.equal(upgraded[0].generation, previous.generation + 1);
  assert.equal(await command("cold"), 1);
  assert(await command("coldplay"));
  const [item] = await installedEffects(link);
  assert.equal(item.name, "KENTAUR");
  assert.equal(item.version, file.readUInt32LE(16));
  const corrupt = Buffer.from(file);
  corrupt[123] ^= 1;
  await assert.rejects(upload(link,corrupt,1,false,true), /CRC/);
  assert.deepEqual(await installedEffects(link), [item]);
  await upload(link,file); // RAM-only upload leaves the catalog intact.
  await command("damage");
  assert.equal(await command("cold"), 0);
  assert(await command("raw"));
  assert((await installedEffects(link))[0].damaged);
  await upload(link,file,1,false,true);
  await assert.rejects(removeEffect(link,item), /unexpected transaction/);
  await command("readfail 1");
  assert.equal(await command("cold"), 0);
  assert(await command("raw"));
  await assert.rejects(installedEffects(link), /storage I.O/);
  await upload(link,file); // Recovery over USB also works with a storage read error.
  await command("readfail 0");
  await upload(link,file,1,false,true);
  const [repaired] = await installedEffects(link);
  assert(!repaired.damaged);
  lost.add(6);
  await removeEffect(link,repaired);
  assert.deepEqual(await installedEffects(link), []);
  assert.equal(await command("cold"), 0);
  assert(await command("raw"));
  const muff = readFileSync("archive/llfx/muff-pro/MUFF-PRO-v4.llfx");
  assert(muff.length > 4096);
  await upload(link, file, 1, false, true);
  await upload(link, muff, 1, false, true);
  assert.equal(await command("cold"), 1);
  assert(await command("coldplay"));
  const pair = await installedEffects(link);
  assert.deepEqual(pair.map(e => e.name), ["KENTAUR","MUFF PRO"]);
  lost.add(7);
  await activateEffect(link, pair[1]);
  assert(await command("muff"));
  await removeEffect(link, pair[0]);
  assert.equal(await command("cold"), 1);
  assert(await command("muff"));
  await removeEffect(link, pair[1]);
  for (let i = 1; i <= 6; ++i) {
    const copy = Buffer.from(probe);
    copy.writeUInt32LE(i, 12);
    copy.writeUInt32LE(crc32(copy.subarray(0,-4)), copy.length-4);
    await upload(link, copy, 1, false, true);
  }
  assert.deepEqual((await installedEffects(link)).map(entry => entry.id), [1,2,3,4,5,6]);
  console.log("PASS: browser protocol, lost install/remove replies, cold native KENTAUR, defaults, PARA, foot bypass, tuner and empty RAW THRU");
} finally { model.stdin.end(); }
