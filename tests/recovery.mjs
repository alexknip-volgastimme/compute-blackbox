// SPDX-License-Identifier: GPL-3.0-only
// Offline integration check with the COMPUTE host and NOR model.
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { mkdtempSync, readFileSync, writeFileSync, rmSync } from "node:fs";
import { join, resolve } from "node:path";
import { tmpdir } from "node:os";
import { createHash } from "node:crypto";

import {main} from "../tools/flash.mjs";
import {logicalImage, ufwEntries} from "../web/pxpkg.js";

// An optional archived reference checkout retains the historical LL 964 comparison.
const workingBaseline = process.argv[2] === "--working-baseline";
const reference = workingBaseline ? resolve("web/firmware/0.2.2") : process.argv[2]
    ? resolve(process.argv[2], "docs/firmware/low-latency")
    : resolve("web/firmware/0.1.0");
const [rollback] = JSON.parse(readFileSync(join(reference, "manifest.json"))).packages;
assert.equal(createHash("sha256").update(readFileSync(join(reference, rollback.file))).digest("hex"),
    workingBaseline ? "8f5c1504bef7712d5514a37bcb70467083f70e64783e8f9bb08473d94f98e784" :
    process.argv[2] ? "48ba23679abeb5127e5f56aa035c173a75e54d5ffb749a0582ef5c6434d9f7bc"
                    : "b422740cc092ecd6314977663f52ac5b3a2b2eeb872eb8337643f465d68ef2b1");
function crc16(bytes) {
    let crc = 0;
    for (const byte of bytes) {
        crc ^= byte << 8;
        for (let bit=0; bit<8; ++bit) crc = (crc << 1 ^ (crc & 0x8000 ? 0x1021 : 0)) & 65535;
    }
    return crc;
}

function toggleEntryCipher(entry) {
    let key = 0xffff;
    for (let i=0; i<entry.length; ++i) {
        entry[i] ^= key & 255;
        key = (key << 1 ^ (key & 0x8000 ? 0x1021 : 0)) & 65535;
    }
}

const tmp = mkdtempSync(join(tmpdir(), "compute-nor-"));
try {
    process.env.DEVSIM = join(tmp, "devsim");
    execFileSync(process.env.CC || "cc", ["-O2", "tests/devsim.c", "-o", process.env.DEVSIM], {stdio:"inherit"});
    const {simAccess} = await import("./simpedal.mjs");
    const original = Buffer.alloc(0x100000, 0xff);
    function flashBytes(dir, file) {
        const img = logicalImage(readFileSync(join(dir, file)));
        const e = ufwEntries(img).find(e => e.name === "flash.bin" && e.crcOk);
        return img.slice(e.off, e.off + e.len);
    }
    const ll = flashBytes(reference, rollback.file);
    original.set(ll);
    for (let i = 0xa3000; i < original.length; ++i)
        if (i < 0xe0000 || i >= 0xe5000) original[i] = (i * 7) & 255;
    let input = join(tmp, "initial");
    writeFileSync(input, original);
    const timing = {afterUpgrade:50, afterStep1:50, loaderWait:5000, step1Idle:3000,
        step2Idle:5000, afterWrite:50, backWait:5000, perRequest:0, poll:50};
    const dirM2 = resolve(process.argv[3] || "build");
    const pkgM2 = JSON.parse(readFileSync(join(dirM2, "manifest.json"))).packages[0];
    const m6 = pkgM2.product === "BlackBox_972";
    const m6Sim = join(tmp, "devsim-m6");
    if (m6) {
        execFileSync(process.env.CC || "cc", ["-O2","-DCOMPUTE_M6=1","tests/devsim.c","-o",m6Sim]);
        const m5 = resolve("web/firmware/m5-dma16-01");
        original.set(flashBytes(m5, JSON.parse(readFileSync(join(m5,"manifest.json"))).packages[0].file));
        writeFileSync(input, original);
        // A running 970 identity must not override the physical app_dir_head.
        const incompatible = Buffer.from(original);
        const head = incompatible.subarray(0x60,0x80);
        toggleEntryCipher(head);
        assert.equal(head.readUInt32LE(4), 0x4000);
        head.writeUInt32LE(0x6000,4);
        head.writeUInt16LE(crc16(head.subarray(2)));
        toggleEntryCipher(head);
        const mismatch = join(tmp,"layout-6000");
        const dump = join(tmp,"refused");
        writeFileSync(mismatch,incompatible);
        const sim = simAccess([mismatch,"--dump",dump],m6Sim);
        try {
            await sim.ready;
            const rc = await main(["--confirm-flash","--manifest",join(dirM2,"manifest.json"),
                "--package",join(dirM2,pkgM2.file)], {access:sim.access,timing,say() {}});
            assert.equal(rc,1);
        } finally { assert.equal(await sim.end(),0); }
        assert(sim.log.some(line => line.includes("refused record=none")), sim.log.join("\n"));
        const after = readFileSync(dump);
        assert(after.subarray(0,0xe0000).equals(incompatible.subarray(0,0xe0000)));
        assert(after.subarray(0xe5000).equals(incompatible.subarray(0xe5000)));

        // Start stage one from the published 971 image with an existing effect.
        const previousDir = resolve("web/firmware/m6-store-01");
        const legacy = Buffer.from(original);
        legacy.set(flashBytes(previousDir, JSON.parse(readFileSync(join(previousDir,"manifest.json"))).packages[0].file));
        const kentaur = readFileSync("web/modules/pedal-effects-v1/KENTAUR.llfx");
        const old = legacy.subarray(0x80000,0x80020);
        [0x3646584c,1,0xfffffffe,kentaur.readUInt32LE(12),kentaur.readUInt32LE(16),kentaur.length,
            kentaur.readUInt32LE(kentaur.length-4)].forEach((v,i) => old.writeUInt32LE(v,i*4));
        old.writeUInt32LE(crc16(old.subarray(4,28)),28);
        legacy.set(kentaur,0x80100);
        const oldInput = join(tmp,"from-971"), oldOutput = join(tmp,"upgraded-971");
        writeFileSync(oldInput,legacy);
        const upgrade = simAccess([oldInput,"--dump",oldOutput],m6Sim);
        try {
            await upgrade.ready;
            assert.equal(await main(["--confirm-flash","--manifest",join(dirM2,"manifest.json"),
                "--package",join(dirM2,pkgM2.file)], {access:upgrade.access,timing,say() {}}),0);
        } finally { assert.equal(await upgrade.end(),0); }
        const upgraded = readFileSync(oldOutput);
        assert(upgraded.subarray(0x40000,0xe0000).equals(legacy.subarray(0x40000,0xe0000)));
    }
    const layoutTest = pkgM2.file.includes("m12-flash-headroom-01");
    const previous = resolve("web/firmware/m12-adaptive-recovery-01");
    const oldBuild = layoutTest && JSON.parse(readFileSync(join(previous,"manifest.json"))).packages[0];
    const oldStep = layoutTest ? [[previous, oldBuild.file, oldBuild.product]] : [];
    let installed = false;
    for (const [dir, file, id] of [
        ...oldStep,
        [dirM2, pkgM2.file, pkgM2.product],
        ...(m6 ? [[dirM2, pkgM2.file, pkgM2.product]] : []),
        ...oldStep,
        [reference, rollback.file, rollback.product],
    ]) {
        const output = join(tmp, file + ".nor");
        const prior = readFileSync(input);
        const reinstall = installed && id === "BlackBox_972";
        const args = ["--confirm-flash", "--manifest", join(dir,"manifest.json"), "--package", join(dir,file)];
        if (reinstall) {
            prior.set(readFileSync("build/host/m6-installed.bin"), 0x40000);
            if (layoutTest) prior.fill(0x5a, 0x90000, 0xa3000);
            if (pkgM2.file.includes("-m7-")) prior.fill(0x5a, 0x90000, 0x9a000);
            // A CRC-valid look-alike in protected VM must survive M6 cleanup.
            const record = prior.subarray(0xa3f00,0xa3f50);
            record.writeUInt16LE(0x5441,6);
            record.writeUInt16LE(crc16(record.subarray(2)));
            prior[0x12000] ^= 0x55; // Force an application sector rewrite.
            writeFileSync(input, prior);
            const interrupted = join(tmp, "interrupted");
            const interruptedSim = simAccess([input,"--cut",interrupted], m6Sim);
            await interruptedSim.ready;
            assert.equal(await main(args, {access:interruptedSim.access, timing:{...timing, step2Idle:500}, say() {}}), 1);
            assert.equal(await interruptedSim.end(), 0);
            const partial = readFileSync(interrupted);
            assert(partial.subarray(0x40000,0xe0000).equals(prior.subarray(0x40000,0xe0000)));
            // The first differing sector depends on the two JLFS layouts.
            const written = partial.subarray(0x4000,0x40000);
            assert(!written.equals(prior.subarray(0x4000,0x40000)));
            assert(!written.equals(flashBytes(dir,file).subarray(0x4000,0x40000)));
            input = interrupted;
            args.push("--rescue","--timeout","20");
        }
        const sim = simAccess([input, "--dump", output, ...(reinstall ? ["--resume"] : [])], id === "BlackBox_972" ? m6Sim : undefined);
        try {
            await sim.ready;
            const dry = [];
            if (!reinstall) {
                // These archived identities only accept their original layout.
                assert.equal(await main(["--dry-run",...args.slice(1)], {access:sim.access, timing, say:line => dry.push(line)}), 0);
                assert(dry.some(line => line.includes(file)));
            }
            const rc = await main(args, {access:sim.access, timing, say:console.log});
            assert.equal(rc, 0);
            assert(sim.log.includes("app " + id));
        } finally { assert.equal(await sim.end(), 0); }
        const after = readFileSync(output);
        const expected = flashBytes(dir, file);
        assert(after.subarray(0x4000, expected.length).equals(expected.subarray(0x4000)));
        for (const [lo, hi] of [[0, 0x4000], [expected.length, 0xe0000], [0xe5000, 0x100000]])
            assert(after.subarray(lo, hi).equals(prior.subarray(lo, hi)));
        if (reinstall) {
            // Legacy rollback has its historical record-scanning semantics.
            // Use the pre-fixture VM contents for that separate test.
            original.copy(after,0xa3f00,0xa3f00,0xa3f50);
            writeFileSync(output,after);
        }
        installed = true;
        input = output;
    }
    console.log("PASS: simulated install and rollback, identities, byte-exact app, SPL and user regions");
} finally { rmSync(tmp, {recursive:true, force:true}); }
