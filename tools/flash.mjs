// SPDX-License-Identifier: GPL-3.0-only
// node tools/flash.mjs: write a built OpenPocket package to a connected pedal over USB MIDI, with no browser.
// The protocol is docs/pxota.js and the package checks are docs/pxpkg.js, the very modules the installer page runs;
// this file only adds the command line: arguments, the checks that come first, and the report.
//   flash [--dry-run | --confirm-flash] [--rescue [--timeout SECONDS]] [--package FILE] [--manifest FILE]
import { readFileSync } from "node:fs";
import { open, readFile, readdir, stat } from "node:fs/promises";
import { webcrypto } from "node:crypto";
import { basename, dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { Updater, IS_OTA, matchingLoader, m6SourceOK, MODELS, TIMING, NEW_LAYOUT } from "../web/pxota.js";
import { defaultVersion } from "../web/catalog.js";
import { verifyPackage } from "../web/pxpkg.js";
import { readFirmwareInfo } from "../web/firmware-info.js";
import { selectedLink } from "../web/stock-midi.js";
import { installUnified, servicePaths, modernHint } from "../web/stock.js";
import { migrationServices, serviceImage } from "../web/stock-plan.js";

globalThis.crypto ??= webcrypto;                             // Node 18 has no global; the page's browser does

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const USAGE = `usage: node tools/flash.mjs --dry-run [--package FILE] [--manifest FILE]
       node tools/flash.mjs --confirm-flash [--package FILE] [--manifest FILE]
       node tools/flash.mjs --rescue --confirm-flash [--timeout SECONDS] [--package FILE] [--manifest FILE]
       node tools/flash.mjs --confirm-flash --clean-install --backup-dir DIR [--manifest FILE]
  --clean-install  erase the module library, LLP presets, IRs, NAM captures and Micro Presets
  --backup-dir DIR existing private folder for the device safety copy and Resume
  --dry-run        find the pedal and check the package; write nothing
  --confirm-flash  really write the package to the pedal (required: there is no default)
  --package FILE   the .fwsc to write (default: the manifest's package for the pedal's model)
  --rescue         for a pedal that restarts in a loop: wait for it to answer (plug it in, or let it restart), stop its
                   sound processing the moment it does, and install. Only a pedal whose firmware answers the MIDI
                   identity query for a moment is caught; the chip's own boot loader (WL80UBOOT) is not reachable.
  --timeout SECONDS  how long --rescue waits for the pedal (default 180); an install that has started is never cut short
  --manifest FILE  the manifest that lists the package and its SHA-256 (default: latest public COMPUTE manifest)`;
const RECOVERY = "Recovery: reconnect and resume with the matching package and manifest. See README.md.";

class Refusal extends Error {}                               // a check that came first: nothing was sent to the pedal
const refuse = (msg) => new Refusal(msg);

function parse(argv) {
  const a = { dryRun: false, confirm: false, rescue: false, timeout: 180, package: null, clean: false, backupDir: null, manifest: resolve(ROOT, "web/firmware", defaultVersion, "manifest.json") };
  for (let i = 0; i < argv.length; i++) {
    const v = argv[i];
    if (v === "--dry-run") a.dryRun = true;
    else if (v === "--confirm-flash") a.confirm = true;
    else if (v === "--rescue") a.rescue = true;
    else if (v === "--clean-install") a.clean = true;
    else if (v === "--backup-dir") {
      if (i + 1 >= argv.length) throw refuse("--backup-dir needs an existing folder");
      a.backupDir = resolve(argv[++i]);
    } else if (v === "--timeout") {
      const n = Number(argv[++i]);
      if (!(n > 0)) throw refuse("--timeout needs a number of seconds above 0");
      a.timeout = n;
    } else if (v === "--package" || v === "--manifest") {
      if (i + 1 >= argv.length) throw refuse(`${v} needs a file`);
      a[v.slice(2)] = resolve(argv[++i]);
    } else throw refuse(`unknown argument ${v}`);
  }
  if (a.clean && (!a.backupDir || a.rescue)) throw refuse("Use --clean-install with --backup-dir for installation or Resume.");
  return a;
}

// the manifest entry for a package file (by its name) or for a model
function manifestPackages(manifestPath) {
  let man;
  try { man = JSON.parse(readFileSync(manifestPath, "utf8")); } catch (e) { throw refuse(`cannot read the manifest ${manifestPath}: ${e.message}`); }
  return man.packages || [];
}

function manifestEntry(manifestPath, { file, model, protocolId }) {
  const packages = manifestPackages(manifestPath);
  const exact = !file && protocolId && packages.find(p => p.model === model && p.protocolId === protocolId);
  const entry = exact || packages.find(p => file ? p.file === file : p.model === model);
  if (!entry) throw refuse(file ? `${file} is not listed in ${manifestPath}: refusing an unlisted package` : `${manifestPath} has no package for ${model}`);
  return entry;
}

async function loadPackage(manifestPath, { file, model, protocolId }) {
  const entry = manifestEntry(manifestPath, { file: file && basename(file), model, protocolId });
  const path = file || resolve(dirname(manifestPath), entry.file);
  let bytes;
  try { bytes = new Uint8Array(readFileSync(path)); } catch (e) { throw refuse(`cannot read the package ${path}: ${e.message}`); }
  try { return { ...(await verifyPackage(bytes, entry)), path, profile:entry.profile, sha256:entry.sha256, displayLabel:entry.file }; } catch (e) { throw refuse(`${basename(path)}: ${e.message}`); }
}

// the one pedal on the bus, or an error that says why not. Each MIDI input is asked alone (read-only identity query).
async function scan(access, timing) {
  const found = [];
  const outputs = access.outputs;
  for (const input of [...access.inputs.values()]) {
    if (input.state === "disconnected") continue;
    const probe = new Updater({ inputs: new Map([[input.name, input]]), outputs }, null, timing);
    const d = await probe.identify();
    if (d && (MODELS.includes(d.id.model) || IS_OTA(d.id))) found.push(d);
  }
  return { found, seen: new Updater(access, null, timing).seen() };
}

async function detect(access, timing) {
  const { found, seen } = await scan(access, timing);
  if (!found.length) throw refuse(`no OpenPocket-compatible pedal found${seen}. Plug the pedal in over USB, close the browser installer and any MIDI program, and try again.`);
  if (found.length > 1) throw refuse(`${found.length} pedals answered (${found.map((d) => `${d.id.text} on "${d.name}"`).join(", ")}). Connect only one.`);
  return found[0];
}

function backupFolder(folder) {
  function handle(name) {
    const path=resolve(folder,name);
    return {
      async getFile() {
        const [bytes,details]=await Promise.all([readFile(path),stat(path)]);
        return new File([bytes],name,{lastModified:details.mtimeMs});
      },
      async createWritable() {
        const file=await open(path,"wx",0o600);
        return {
          write:bytes=>file.writeFile(bytes),
          close:async()=>{ await file.sync(); await file.close(); },
          abort:()=>file.close()
        };
      }
    };
  }
  return {
    getFileHandle:handle,
    async *entries() {
      for (const entry of await readdir(folder,{withFileTypes:true}))
        if (entry.isFile()) yield [entry.name,{kind:"file",...handle(entry.name)}];
    }
  };
}

async function liveLayout(device) {
  if (!["BlackBox_974","BlackBox_975"].includes(device.id.text)) return null;
  const link=await selectedLink(device);
  try { return (await readFirmwareInfo(link,undefined,true))?.layout ?? null; }
  finally { link.close(); }
}

function needsClean(layout,pkg) {
  return pkg.layout==="LIB5" ? layout!=="LIB5" : layout==="LIB5";
}

const WHY = {
  notfound: "the pedal was not found", model: "wrong model", stopped: "the transfer stopped", noloader: "the update loader did not appear",
  lost: "the pedal was disconnected", noreturn: "the pedal did not come back", mismatch: "the pedal reports another version",
  timeout: "the pedal never answered", pkg: "no package for this pedal",
  badreq: "the pedal asked for data outside the package", foreign: "the pedal is in another firmware's update mode",
};

const describe = (p) => `${basename(p.path)}: ${p.product}, SHA-256 ${p.sha256.slice(0, 16)}… matches the manifest`;

// --rescue: the pedal restarts in a loop, so it is waited for (the installer page's rescue mode, Updater.rescueWithin):
// the moment it answers the identity query its sound processing is stopped and the package of its model is installed.
// The states reached are the page's: the running firmware's MIDI port, and an OpenPocket update loader left half-done.
async function rescue(args, given, access, t, say) {
  const pkgs = {};
  if (given) pkgs[given.model] = given;
  else for (const entry of manifestPackages(args.manifest)) {
    if (!MODELS.includes(entry.model)) continue;
    const pkg = await loadPackage(args.manifest, {model: entry.model, protocolId: entry.protocolId});
    pkgs[entry.protocolId ?? entry.model] = pkg;
  }
  const pick = (model, protocolId) => pkgs[protocolId] ?? pkgs[model];
  if (!Object.keys(pkgs).length) throw refuse(`${args.manifest} lists no package for ${MODELS.join(" or ")}`);
  if (!given) for (const p of Object.values(pkgs)) say(`package ${describe(p)}`);
  const secs = (ms) => Math.ceil(ms / 1000);
  say(`rescue: waiting up to ${args.timeout} s for the pedal to answer; plug it in over USB or let it restart. Ctrl-C stops.`);
  const end = Date.now() + args.timeout * 1000;

  if (args.dryRun) {                                         // read-only: wait until one pedal answers, then check the model
    for (;;) {
      const { found } = await scan(access, t);
      if (found.length > 1) throw refuse(`${found.length} pedals answered. Connect only one.`);
      if (found.length) {
        const dev = found[0];
        say(`pedal answered: ${dev.id.text} on "${dev.name}"`);
        if (NEW_LAYOUT(dev.id)) throw refuse("Unsupported BlackBox factory V22+ flash layout.");
        const want = pick(dev.id.model, dev.id.text);
        if (IS_OTA(dev.id)) {
          if (!given) throw refuse(`the pedal is in update mode (${dev.id.text}), which does not tell its model: add --package FILE to finish the update. Nothing was sent.`);
          if (!matchingLoader(dev.id, given.product)) throw refuse(`the pedal is in the update mode of another firmware (${dev.id.text}); a rescue only finishes an OpenPocket update. Nothing was sent.`);
          say(`it is in update mode (${dev.id.text}); a real rescue would finish the update with ${given.product}.`);
        } else if (want && !m6SourceOK(dev.id, want.product)) throw refuse("Install M5 DMA16 before M6 on this pedal.");
        else if (!want) throw refuse(`wrong model: the pedal is a ${dev.id.text}, no package given for it. Nothing was sent.`);
        say(`dry run ok: a rescue would install ${want ? want.product : given.product} on ${dev.id.text}. Nothing was written.`);
        return 0;
      }
      if (Date.now() >= end) throw Object.assign(new Error(`no pedal answered in ${args.timeout} s`), { code: "timeout" });
      await new Promise((r) => setTimeout(r, t.rescuePoll));
    }
  }

  let lastLeft = 0;
  const step = (s, n) => {
    if (s === "start") say(`pedal answered: ${n}: stopping its sound processing and installing; do not unplug the pedal`);
    else if (s === "verify" || s === "write") { if (n % 250 === 0) say(`  ${s}: ${n} requests`); }
    else say(`  ${s}`);
  };
  const onEvent = (kind, x) => {
    if (kind === "retry") say(`  the pedal went away before the update was complete (${x.message}); waiting for it again`);
    else if (lastLeft - x >= 5000 || lastLeft === 0) { lastLeft = x; say(`  still waiting for the pedal: ${secs(x)} s left`); }
  };
  let reported;
  try {
    reported = await new Updater(access, null, t).rescueWithin(pick,
      step, { timeoutMs: Math.max(0, end - Date.now()), onEvent, loader: given ? { image: given.image, product: given.product } : null });
  } catch (e) {
    if (e.code === "pkg") throw refuse(`wrong model: the pedal is a ${e.detail}, the package is ${Object.values(pkgs).map((p) => p.product).join(", ")}. Nothing was sent.`);
    throw e;
  }
  if (reported === null) throw Object.assign(new Error(`no pedal answered in ${args.timeout} s. A pedal that never answers the MIDI identity query (a crash before USB is up, or the chip's boot loader WL80UBOOT) cannot be reached this way. A pedal left in update mode by an interrupted install is only finished when --package names its file`), { code: "timeout" });
  const want = Object.values(pkgs).map((p) => p.product);
  if (!want.includes(reported)) throw new Error(`the pedal reports ${reported}, expected ${want.join(" or ")}`);
  say(`done: the pedal reports ${reported}.`);
  return 0;
}

// main(argv, { access, say, timing }): the exit code. access defaults to the real USB MIDI ports.
export async function main(argv, { access, say = console.log, timing } = {}) {
  let node = null;
  try {
    const args = parse(argv);
    if (!args.dryRun && !args.confirm) throw refuse(`this writes to the pedal; add --confirm-flash to do it, or --dry-run to only check.\n${USAGE}`);
    const mode = args.dryRun ? "dry run: nothing will be written" : args.rescue ? "FLASH, rescue mode" : "FLASH";
    say(`flash (${mode})`);

    // the package first, when named: a damaged one never reaches the pedal, not even a query
    let pkg = args.package ? await loadPackage(args.manifest, { file: args.package }) : null;
    if (pkg) say(`package ${describe(pkg)}`);

    if (!access) {
      const midi = await import("@julusian/midi").then((m) => m.default || m, () => { throw refuse("the MIDI library is not installed: run `npm ci --prefix tools` once (README.md)."); });
      node = (await import("./midi-node.mjs")).nodeMidiAccess(midi);
      access = node;
    }
    const t = { ...TIMING, ...timing };
    if (args.rescue) return await rescue(args, pkg, access, t, say);
    const dev = await detect(access, t);
    dev.input=[...access.inputs.values()].find(port=>port.id===dev.inputId);
    dev.output=[...access.outputs.values()].find(port=>port.id===dev.outputId);
    say(`pedal: ${dev.id.text} on "${dev.name}"`);
    const service=migrationServices.includes(dev.id.text);
    if (IS_OTA(dev.id) && !(args.clean && service)) throw refuse(`the pedal is in update mode (${dev.id.text}), not running firmware. Power-cycle it, then try again; the installer page can also finish an interrupted update.`);

    if (!pkg) {
      pkg=await loadPackage(args.manifest,{model:"BlackBox",protocolId:modernHint(dev.id) ? "BlackBox_975" : "BlackBox_974"});
      say(`package ${describe(pkg)}`);
    }
    const layout=await liveLayout(dev);
    if (!args.clean && needsClean(layout,pkg)) throw refuse("Switching the LIB storage generation requires --clean-install --backup-dir DIR. This deletes all user data.");
    if (args.clean) {
      if (!["LIB4","LIB5"].includes(pkg.layout)) throw refuse("Choose a native COMPUTE release for Clean Install.");
      const folder=await stat(args.backupDir);
      if (!folder.isDirectory()) throw refuse("--backup-dir must be an existing folder.");
      if (args.dryRun) { say("Dry run checked the clean installation inputs. Flash was unchanged."); return 0; }
      const result=await installUnified(new Updater(access,null,{...t,perRequest:0}),dev,pkg,backupFolder(args.backupDir),
        (value,label)=>{ if (value===null || value===1 || value>=96) say(label); },true,say,{
          serviceFor:async id=>serviceImage(await readFile(resolve(ROOT,"web",servicePaths[id])),id),
          buildFor:(_,modern)=>loadPackage(args.manifest,{model:"BlackBox",protocolId:modern ? "BlackBox_975" : "BlackBox_974"}),
          confirmClean:async (_,warning)=>{ say(warning); return true; }
        });
      say(`done: the pedal reports ${result.id.text}, verified safety copy in ${args.backupDir}`);
      return 0;
    }
    if (pkg.model !== dev.id.model) throw refuse(`wrong model: the pedal is a ${dev.id.text}, the package is ${pkg.product}. Nothing was sent.`);

    if (NEW_LAYOUT(dev.id)) throw refuse("Unsupported BlackBox factory V22+ flash layout.");
    if (!m6SourceOK(dev.id, pkg.product)) throw refuse("Install M5 DMA16 before M6 on this pedal.");
    if (args.dryRun) { say(`dry run ok: would update ${dev.id.text} -> ${pkg.product}. Nothing was written.`); return 0; }

    say(`updating ${dev.id.text} -> ${pkg.product}: do not unplug the pedal`);
    const step = (s, n) => {
      if (s === "verify" || s === "write") { if (n % 250 === 0) say(`  ${s}: ${n} requests`); }
      else say(`  ${s}`);
    };
    const link=await selectedLink(dev);
    const reported = await new Updater(access,null,t).installOn({...dev,link},pkg.image,pkg.product,step);
    if (reported !== pkg.product) throw new Error(`the pedal reports ${reported}, expected ${pkg.product}`);
    say(`done: the pedal reports ${reported}.`);
    return 0;
  } catch (e) {
    if (e instanceof Refusal) { say(`REFUSED: ${e.message}`); return 2; }
    say(`FAILED: ${WHY[e.code] || "error"}: ${e.message}${e.detail ? ` [${e.detail}]` : ""}`);
    say(RECOVERY);
    return 1;
  } finally {
    if (node) node.close();
  }
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  process.exitCode = await main(process.argv.slice(2));
}
