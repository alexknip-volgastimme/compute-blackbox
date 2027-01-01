// SPDX-License-Identifier: GPL-3.0-only
// Run from the repository root. Without --publish this only verifies and previews.
import {execFileSync} from "node:child_process";
import {readFileSync} from "node:fs";
import {setTimeout as delay} from "node:timers/promises";
import assert from "node:assert/strict";
import {recommendedVersion, loadBuild} from "../web/catalog.js";

const repo = "alexknip-volgastimme/compute-blackbox";
const site = "https://alexknip-volgastimme.github.io/";
const installer = site + "compute-blackbox/";
const git = (...args) => execFileSync("git", args, {encoding:"utf8"}).trim();
const inputs = ["firmware", "sdk/llfx/*.h", "third_party", "tools/gains.py",
  "tools/hwdsp_sine.py", "tools/usb_filter.py", ":(exclude)firmware/loader"];

export function identity() {
  const version = recommendedVersion;
  assert.match(version, /^\d+\.\d+\.\d+(?:-[\w.-]+)?$/);
  const path = `web/firmware/${version}/manifest.json`;
  const meta = JSON.parse(readFileSync(path));
  assert.equal(meta.version, version);
  assert.match(meta.build, /^[a-f0-9]{12,40}$/);
  // tools/build.sh uses the last application input, not the packaging commit.
  const source = git("rev-parse", "--verify", meta.build + "^{commit}");
  const staged = git("log", "-1", "--format=%H", "--", path);
  git("merge-base", "--is-ancestor", source, staged);
  git("diff", "--quiet", source, staged, "--", ...inputs);
  const header = git("show", source + ":firmware/core/version.h");
  assert.equal(header.match(/#define COMPUTE_VERSION "([^"]+)"/)?.[1], version);
  assert.equal(header.match(/#define COMPUTE_LLFX_ABI "([^"]+)"/)?.[1], meta.llfxAbi);
  assert.equal(git("log", "-1", "--format=%H", source, "--", ...inputs), source);
  return {...meta, source, staged};
}

export function selectTag({version, source, build}, tags) {
  const base = "v" + version;
  if (!tags.has(base) || tags.get(base) === source) return base;
  const revision = base + "-build." + build;
  assert(!tags.has(revision) || tags.get(revision) === source, "Build tag conflict");
  return revision;
}

function download(path) {
  return execFileSync("curl", ["-fsS", "--max-time", "25", installer + path]);
}

// Follow the public entry point and cache keys. Only execute the checked-out
// loader, which checks the manifest pin, lengths, SHA-256, CRCs and profiles.
export async function verifyLive(meta, get = download) {
  function checked(path) {
    const bytes = get(path);
    assert(bytes.equals(readFileSync("web/" + path.split("?")[0])), "Pages mismatch: " + path);
    return bytes;
  }
  const entry = checked("index.html").toString().match(/src="(installer\.js[^"]*)"/);
  const catalog = checked(entry[1]).toString().match(/from "\.\/(catalog\.js[^"]*)"/);
  checked(catalog[1]);
  const original = globalThis.fetch;
  try {
    globalThis.fetch = async path => new Response(checked(path.replace(/^\.\//, "")));
    for (const modern of [false, true]) {
      const pkg = await loadBuild(meta.version, modern);
      assert.equal(pkg.build, meta.build);
      assert.equal(pkg.profile, modern ? "Modern" : "Legacy");
      console.log(pkg.profile, pkg.sha256);
    }
  } finally {
    globalThis.fetch = original;
  }
}

export function changelogNotes(markdown, {version, staged}) {
  const section = markdown.split(/^## +/m).slice(1)
    .find(text => text.split(/\s/, 1)[0] === version);
  if (!section) return [];
  return section.split("\n").filter(line => /^- /.test(line) && !/\.fwsc/i.test(line))
    .slice(0, 4).map(line => line.slice(2).replace(/\]\((docs\/[^)]+)\)/g,
      `](https://github.com/${repo}/blob/${staged}/$1)`));
}

function changes(meta, rebuild) {
  // Pin user-facing notes to the published pair. Rebuilds need their own delta.
  if (!rebuild) {
    const notes = changelogNotes(git("show", meta.staged + ":CHANGELOG.md"), meta);
    if (notes.length) return notes;
  }
  if (meta.build === "e15353f4ad16") return [
    "Preset recall repacks verified LLFX and resumes after split processing without waiting for the panel timer.",
    "USB MIDI now paces incoming editor messages and keeps packet handling out of the timer polling path."
  ];
  // Use only public firmware changes since the preceding staged application.
  const previous = git("log", "-1", "--format=%H", meta.staged + "^", "--", "web/firmware/*/manifest.json");
  if (!previous) return [git("show", "-s", "--format=%s", meta.source)];
  const baseline = git("log", "-1", "--format=%H", previous, "--", ...inputs);
  const subjects = git("log", "--no-merges", "-5", "--format=%s", baseline + ".." + meta.source, "--", ...inputs);
  return subjects ? subjects.split("\n") : [git("show", "-s", "--format=%s", meta.source)];
}

export function release(meta, tag) {
  const {version, source, build, llfxAbi} = meta;
  const name = "COMPUTE " + version + (tag === "v" + version ? "" : " · Build " + build);
  const body = [
    `Recommended COMPUTE ${version} · Build ID [\`${build}\`](https://github.com/${repo}/commit/${source}) · LLFX ABI ${llfxAbi}`,
    changes(meta, tag !== "v" + version).map(line => "- " + line).join("\n"),
    "Development preview for compatible M-VAVE Black Box pedals (AC791N, 1 MiB NOR). Back up first. Use the installer over USB for automatic Legacy or Modern selection. Installing from stock replaces factory sounds and settings.",
    `[Installer](${installer}) · [Sound Editor](${installer}editor.html) · [Documentation](https://github.com/${repo}/blob/main/docs/LLP.md) · [Product page](${site}compute.html)`
  ].join("\n\n");
  return {tag_name:tag, target_commitish:source, name, body};
}

async function main(publish) {
  const meta = identity();
  const tags = new Map(git("tag", "-l", "v" + meta.version + "*").split("\n")
    .filter(Boolean).map(tag => [tag, git("rev-parse", "refs/tags/" + tag + "^{commit}")]));
  const tag = selectTag(meta, tags);
  if (publish && tags.has(tag)) {
    const existing = execFileSync("gh", ["api", "--paginate", `repos/${repo}/releases?per_page=100`, "--jq", ".[].tag_name"], {encoding:"utf8"});
    if (existing.split("\n").includes(tag)) return console.log("Already released", tag);
  }
  for (let attempt = 0; ; attempt++) {
    try { await verifyLive(meta); break; }
    catch (error) {
      if (!publish || attempt >= 14) throw error;
      console.log("Waiting for Pages:", error.message);
      await delay(20000);
    }
  }
  const payload = release(meta, tag);
  console.log(payload);
  if (!publish) return;
  // An unrelated README or editor update during Pages deployment must not
  // strand a release. Stop if another firmware pair superseded this one.
  git("fetch", "--quiet", "origin", "main");
  git("diff", "--quiet", "HEAD", "FETCH_HEAD", "--", "web/catalog.js", "web/firmware/" + meta.version);
  execFileSync("gh", ["api", "--method", "POST", `repos/${repo}/releases`, "--input", "-", "--jq", ".html_url"],
    {input:JSON.stringify(payload), stdio:["pipe","inherit","inherit"]});
}

if (process.argv[1] === import.meta.filename) await main(process.argv.includes("--publish"));
