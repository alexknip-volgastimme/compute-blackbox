// SPDX-License-Identifier: GPL-3.0-only
import test from "node:test";
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {changelogNotes, identity, selectTag, release, verifyLive} from "../tools/recommended-release.mjs";

import {installerChoices} from "../web/catalog.js";

const meta = identity();
const base = "v" + meta.version;
const read = path => readFileSync("web/" + path.split("?")[0]);

test("the Current Dev build does not replace the recommended GitHub release", () => {
  assert.equal(meta.version, installerChoices.previous);
  assert.notEqual(meta.version, installerChoices.current);
});

test("one immutable tag per application, including same-version rebuilds", () => {
  const tags = new Map();
  assert.equal(selectTag(meta, tags), base);
  tags.set(base, meta.source);
  assert.equal(selectTag(meta, tags), base);
  const next = {...meta, source:"another commit", build:"123456abcdef"};
  const tag = selectTag(next, tags);
  assert.equal(tag, base + "-build." + next.build);
  tags.set(tag, next.source);
  assert.equal(selectTag(next, tags), tag);
  assert.throws(() => selectTag({...next, source:"collision"}, tags));
  const payload = release(meta, base);
  assert.equal(payload.target_commitish, meta.source);
  assert(payload.body.includes(meta.build) && !payload.body.includes(".fwsc"));
});

test("incomplete or stale Pages deployment cannot pass verification", async () => {
  await verifyLive(meta, read);
  for (const suffix of ["index.html", "catalog.js", "manifest.json", ...meta.packages.map(p => p.file)]) {
    await assert.rejects(verifyLive(meta, path =>
      path.split("?")[0].endsWith(suffix) ? Buffer.from("stale") : read(path)), /Pages mismatch/);
  }
  await assert.rejects(verifyLive(meta, () => { throw Error("offline"); }), /offline/);
});

test("notes match the exact release and link to immutable documentation", () => {
  const log = "## 1.0.10\n- Other version\n## 1.0.1 · Update\n- [Guide](docs/LLP.md)\n- package.fwsc\n## 1.0.0\n- Old";
  const notes = changelogNotes(log, {version:"1.0.1", staged:"abc"});
  assert.equal(notes.length, 1);
  assert.match(notes[0], /blob\/abc\/docs\/LLP.md/);
  assert.deepEqual(changelogNotes(log, {version:"1.0.2"}), []);
});
