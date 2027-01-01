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
import { defaultVersion, loadBuild } from "../web/catalog.js";
import { makeBackup, parseBackup, checkRefresh, clear } from "../web/storage.js";
import { verifyPackage, ufwEntries } from "../web/pxpkg.js";
import { readFirmwareInfo } from "../web/firmware-info.js";
import { selectedLink, pinnedUpdater } from "../web/stock-midi.js";
import { installUnified, servicePaths, modernHint, factorySource } from "../web/stock.js";
import { lib6Writers, migrationServices, serviceImage, lib6Identity } from "../web/stock-plan.js";

globalThis.crypto ??= webcrypto;                             // Node 18 has no global; the page's browser does

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const USAGE = `usage: node tools/flash.mjs --dry-run [--package FILE] [--manifest FILE]
       node tools/flash.mjs --confirm-flash [--package FILE] [--manifest FILE]
       node tools/flash.mjs --rescue --confirm-flash [--timeout SECONDS] [--package FILE] [--manifest FILE]
       node tools/flash.mjs --confirm-flash --clean-install --backup-dir DIR [--manifest FILE]
  --clean-install  erase the module library, LLP presets, IRs, NAM captures and Micro Presets
  --backup-dir DIR existing private folder for migration, the device safety copy and Resume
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
  if (!Array.isArray(man.packages) || !man.packages.length || man.version==="0.9.5")
    throw refuse("Empty or withdrawn firmware manifest.");
  return man.packages.map(entry=>({...entry,version:man.version,build:man.build,llfxAbi:man.llfxAbi}));
}

function manifestEntry(manifestPath, {file,model,profile}) {
  const matches=manifestPackages(manifestPath).filter(entry=>{
    if (file) return entry.file===basename(file);
    if (entry.model!==model) return false;
    return !profile || (entry.profile??"Legacy")===profile;
  });
  if (matches.length!==1) throw refuse(file ? "Unlisted or ambiguous package: "+file :
    "Expected one compatible package for "+model+" "+(profile??""));
  return matches[0];
}

export async function loadPackage(manifestPath, selection) {
  const entry=manifestEntry(manifestPath,selection);
  const path=selection.file || resolve(dirname(manifestPath),entry.file);
  try {
    const bytes=new Uint8Array(readFileSync(path));
    const verified=await verifyPackage(bytes,entry);
    const {profile,version,build,llfxAbi,appStart,protocolId,sha256}=entry;
    if (verified.layout==="LIB6" && (!version || !/^[a-f0-9]{12,40}$/.test(build) || !["1.4","1.5","1.6"].includes(llfxAbi)))
      throw Error("Incomplete LIB6 manifest identity");
    if (verified.layout==="LIB6") {
      const app=ufwEntries(verified.image).find(e=>e.type===0);
      const info=lib6Identity(verified.image.subarray(app.off,app.off+app.len));
      if (info.version!==version || info.build!==build || info.abi!==llfxAbi || info.profile!==profile)
        throw Error("LIB6 manifest differs from application identity.");
    }
    return {...verified,path,profile,version,build,llfxAbi,appStart,protocolId,sha256,displayLabel:entry.file};
  } catch (e) { throw refuse(basename(path)+": "+e.message); }
}

const profileOf=modern=>modern?"Modern":"Legacy";
function nativePackage(args,modern) {
  return loadPackage(args.manifest,{model:"BlackBox",profile:profileOf(modern)});
}

// A stock MIDI identity cannot choose the package. Verify available files
// before staging and require one exact match once nativeStart is known.
export async function factoryBuild(args,given) {
  const pairs=given ? [given] : await Promise.all(manifestPackages(args.manifest)
    .filter(p=>p.model==="BlackBox").map(p=>loadPackage(args.manifest,{file:resolve(dirname(args.manifest),p.file)})));
  if (!pairs.length || !["LIB4","LIB5","LIB6"].includes(pairs[0].layout) ||
      pairs.some(p=>p.layout!==pairs[0].layout) || new Set(pairs.map(p=>p.profile)).size!==pairs.length)
    throw refuse("Choose an unambiguous native COMPUTE release.");
  const {layout,version,build,llfxAbi}=pairs[0];
  return {layout,version,build,llfxAbi,packageFor(modern) {
    const pkg=pairs.find(p=>p.product==="BlackBox_"+((layout==="LIB6"?976:974)+Number(modern)));
    if (!pkg) throw refuse("No package for the physical "+profileOf(modern)+" profile. Return to stock.");
    return pkg;
  }};
}

// the one pedal on the bus, or an error that says why not. Each MIDI input is asked alone (read-only identity query).
async function scan(access, timing) {
  const found = [];
  const outputs = access.outputs;
  for (const input of [...access.inputs.values()]) {
    if (input.state === "disconnected") continue;
    const probe = new Updater({ inputs: new Map([[input.name, input]]), outputs }, null, timing);
    const d = await probe.identify();
    if (d && (MODELS.includes(d.id.model) || IS_OTA(d.id)))
      found.push({...d,input,output:[...outputs.values()].find(port=>port.id===d.outputId)});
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
      name,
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
  if (!/^BlackBox_97[4567]$/.test(device.id.text)) return null;
  const link=await selectedLink(device);
  try {
    const info=await readFirmwareInfo(link,undefined,true);
    if (info && info.profile!==profileOf(modernHint(device.id))) throw refuse("Conflicting hardware profile.");
    if (/97[67]$/.test(device.id.text) && info?.layout!=="LIB6") throw refuse("Cannot confirm LIB6 firmware identity.");
    device.firmwareInfo=info;
    return info?.layout??null;
  } finally { link.close(); }
}

function needsClean(layout,pkg) {
  return ["LIB5","LIB6"].some(generation=>(layout===generation)!==(pkg.layout===generation));
}

async function cleanBackup(dev,folder,say) {
  const link=await selectedLink(dev);
  try {
    await checkRefresh(link);
    const blob=await makeBackup(link,say);
    const file=await folder.getFileHandle("COMPUTE-"+crypto.randomUUID()+".compute-backup");
    const writer=await file.createWritable();
    try { await writer.write(new Uint8Array(await blob.arrayBuffer())); await writer.close(); }
    catch (error) { await writer.abort().catch(()=>{}); throw error; }
    const saved=await file.getFile();
    if (!Buffer.from(await blob.arrayBuffer()).equals(Buffer.from(await saved.arrayBuffer())))
      throw refuse("Library backup readback failed.");
    await parseBackup(saved);
    say("Verified "+file.name);
  } finally { link.close(); }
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
  if (given) pkgs[given.protocolId ?? given.model] = given;
  else for (const entry of manifestPackages(args.manifest)) {
    if (!MODELS.includes(entry.model)) continue;
    const pkg = await loadPackage(args.manifest, {file:resolve(dirname(args.manifest),entry.file)});
    const key=entry.protocolId??entry.model;
    if (pkgs[key]) throw refuse("Ambiguous rescue package for "+key);
    pkgs[key]=pkg;
  }
  const pick = (model, protocolId) => {
    const pkg=pkgs[protocolId] ?? pkgs[model];
    return pkg && m6SourceOK({text:protocolId},pkg.product) ? pkg : null;
  };
  if (!Object.keys(pkgs).length) throw refuse(`${args.manifest} lists no package for ${MODELS.join(" or ")}`);
  if (!given) for (const p of Object.values(pkgs)) say(`package ${describe(p)}`);
  say("Rescue: waiting for a single compatible pedal. Ctrl-C stops.");
  const end=Date.now()+args.timeout*1000;
  let previous=given,route,sourceId;
  do {
    const {found}=await scan(access,t);
    if (found.length>1) throw refuse("Multiple pedals answered. Connect only one.");
    if (found.length) {
      const dev=found[0], loader=IS_OTA(dev.id);
      if (route && (route.inputId!==dev.inputId || route.outputId!==dev.outputId))
        throw refuse("USB MIDI route changed. Reconnect and verify the pedal before retrying rescue.");
      if (!loader) {
        if (sourceId && sourceId!==dev.id.text) throw refuse("Pedal identity changed during rescue. Verify the device before retrying.");
        sourceId=dev.id.text;
      }
      route=dev;
      const pkg=loader ? previous : pick(dev.id.model,dev.id.text);
      if (!pkg || (loader && !matchingLoader(dev.id,pkg.product)))
        throw refuse("Rescue requires the original matching package and OTA loader.");
      if (!loader && !pkg.layout && NEW_LAYOUT(dev.id)) throw refuse("Unsupported BlackBox factory V22+ flash layout.");
      if (!loader && pkg.layout) {
        const layout=await liveLayout(dev);
        if (needsClean(layout,pkg) || layout==="LIB6" && dev.firmwareInfo.abi!==pkg.llfxAbi)
          throw refuse("Rescue cannot migrate storage or change LIB6 ABI. Use the installer with a backup.");
      }
      if (args.dryRun) {
        say("dry run ok: rescue "+dev.id.text+" → "+pkg.product+". Nothing was written.");
        return 0;
      }
      previous=pkg;
      const updater=pinnedUpdater(new Updater(access,null,t),dev);
      const step=(name,n)=>{ if (!n || n%250===0) say(name+" "+(n??"")); };
      try {
        if (loader) {
          if (!await updater.resume(pkg.image,pkg.product,step)) throw refuse("Loader disconnected.");
        } else await updater.installOn(await updater.find(),pkg.image,pkg.product,step);
        say("done: the pedal reports "+pkg.product);
        return 0;
      } catch (error) {
        if (!["lost","stopped","noloader"].includes(error.code)) throw error;
        say("Interrupted. Waiting for the same package and USB MIDI route.");
      }
    }
    await new Promise(resolve=>setTimeout(resolve,t.rescuePoll));
  } while (Date.now()<end);
  throw Object.assign(new Error("No matching USB MIDI pedal answered within "+args.timeout+" s."),{code:"timeout"});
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
    if (pkg && args.rescue) say(`package ${describe(pkg)}`);

    if (!access) {
      const midi = await import("@julusian/midi").then((m) => m.default || m, () => { throw refuse("the MIDI library is not installed: run `npm ci --prefix tools` once (README.md)."); });
      node = (await import("./midi-node.mjs")).nodeMidiAccess(midi);
      access = node;
    }
    const t = { ...TIMING, ...timing };
    if (args.rescue) return await rescue(args, pkg, access, t, say);
    const dev = await detect(access, t);
    say(`pedal: ${dev.id.text} on "${dev.name}"`);
    const service=migrationServices.includes(dev.id.text);
    if (IS_OTA(dev.id) && !(service && args.backupDir))
      throw refuse("Use --backup-dir for migration Resume or --rescue with the original --package for an OTA loader.");
    const factory=factorySource(dev.id);
    const modern=modernHint(dev.id);
    if (factory && args.clean) pkg=await factoryBuild(args,pkg);
    else {
      pkg??=await nativePackage(args,modern);
      if (pkg.profile && pkg.profile!==profileOf(modern)) throw refuse("Package does not match the hardware profile.");
      say("package "+describe(pkg));
    }
    const layout=await liveLayout(dev);
    const abi=dev.firmwareInfo?.abi;
    if (abi==="1.6" && pkg.llfxAbi!=="1.6") throw refuse("Unsupported LLFX ABI downgrade.");
    const reset6=args.clean && layout==="LIB6" && pkg.layout==="LIB6";
    if (args.clean && pkg.layout==="LIB6" && !factory && !["LIB5","LIB6"].includes(layout))
      throw refuse("Unsupported source for direct LIB6 installation. No firmware written.");
    const transition=lib6Writers.includes(dev.id.text) ||
      layout==="LIB5" && pkg.layout==="LIB6" || layout==="LIB6" && pkg.layout==="LIB5" ||
      !reset6 && layout==="LIB6" && pkg.layout==="LIB6" && pkg.llfxAbi==="1.6" && abi!=="1.6";
    if (factory && !args.clean && pkg.layout) throw refuse("Factory installation requires --clean-install --backup-dir DIR.");
    if (!args.clean && !transition && needsClean(layout,pkg)) throw refuse("Storage generation mismatch. Use a supported migration.");
    if (transition && args.clean) throw refuse("Use --backup-dir without --clean-install for a library migration.");
    let folder;
    if (args.clean || transition || service) {
      if (!args.backupDir || !(await stat(args.backupDir)).isDirectory()) throw refuse("Select an existing --backup-dir for verified backup and Resume.");
      folder=backupFolder(args.backupDir);
      if (!["LIB4","LIB5","LIB6"].includes(pkg.layout)) throw refuse("Choose a native COMPUTE release for Clean Install.");
      if (args.dryRun) {
        say(factory ? "Verified factory inputs. Physical profile and transaction checks require the staged service. Nothing written." :
          "Verified migration inputs. No backup or Flash write performed.");
        return 0;
      }
    }
    if (transition || args.clean && !reset6) {
      // The shared browser planner uses relative catalog URLs to check
      // source applications and pinned historical targets. Keep it offline.
      const original=globalThis.fetch;
      globalThis.fetch=async url=>{
        if (!/^\.\/firmware\/[\w.+-]+\/[\w.+-]+$/.test(url) || url.includes("..")) throw Error("Invalid local firmware path");
        return new Response(await readFile(resolve(ROOT,"web",url)));
      };
      try {
        const result=await installUnified(new Updater(access,null,{...t,perRequest:0}),dev,pkg,folder,
          (value,label)=>{ if (value===null || value===1 || value>=96) say(label); },args.clean,say,{
            serviceFor:async id=>serviceImage(await readFile(resolve(ROOT,"web",servicePaths[id])),id),
            buildFor:async (version,modern,revision=0)=>{
              if (!revision && version===pkg.version) return pkg.packageFor ? pkg.packageFor(modern) : pkg;
              if (args.package) throw refuse("Resume requires the original explicitly selected package.");
              return loadBuild(version,modern,revision);
            },
            allowArchived:!args.package,
            confirmPartial:async (_,warning)=>{
              say(warning);
              if (!args.package) throw refuse("Specify the original --package to confirm this incomplete Factory_014 pin.");
              return true;
            },
            confirmClean:async (_,warning)=>{ say(warning); return true; }
          });
        say("done: "+result.id.text+", verified safety copy in "+args.backupDir);
        return 0;
      } finally { globalThis.fetch=original; }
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
    if (reset6) await cleanBackup(dev,folder,say);
    const updater=pinnedUpdater(new Updater(access,null,t),dev);
    const selected=await updater.find();
    if (layout==="LIB6" && !reset6) {
      try { await checkRefresh(selected.link); } catch (error) { selected.link.close(); throw error; }
    }
    const reported=await updater.installOn(selected,pkg.image,pkg.product,step);
    if (layout==="LIB6") {
      const back=await updater.find();
      try {
        const info=await readFirmwareInfo(back.link,undefined,true);
        if (info?.build!==pkg.build || info.version!==pkg.version || info.profile!==pkg.profile ||
            info.layout!==pkg.layout || info.abi!==pkg.llfxAbi) throw Error("Unexpected firmware after reboot. Reset cancelled.");
        if (reset6) await clear(back.link,say);
      } finally { back.link.close(); }
    }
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
