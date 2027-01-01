# COMPUTE · Migration engineering

## Experimental LIB5 ↔ LIB6 path

The [native migration protocol](LIB6.md) uses the original SPL and requires a direct, verified, same-device backup. It separates the 0x54000 and 0x48000 layouts, native services, and two profiles. The [test record](evidence/086-lib6/README.md) tracks software evidence and unresolved recovery cases. The earlier physical tests on this page cover other layouts. The public installer recommends 0.8.6-lib6 and offers 0.8.3-fix for LIB5. The 0.8.7-switching trial uses the same LIB6 layout. [Current installer and transition guide](PRESET-BANK.md)

This page records implementation details and engineering evidence. For ordinary installation, backup and restoration see the [English Restore Guide](RESTORE-STOCK.md). The [previous detailed engineering record](https://github.com/alexknip-volgastimme/compute-blackbox/blob/416597ebcbe04ef9bd2f562bcb7944cdd00214ab/docs/RESTORE-STOCK.md) is preserved at its original revision, including older services, exact reproduction instructions, regional Flash tables and historical observations. Do not follow obsolete setup or migration steps from the historical record for a new operation.

## Direct LIB6 installation and interrupted Factory transactions

The V20 case in [#56](https://github.com/alexknip-volgastimme/compute-blackbox/issues/56)
contains an earlier complete OTA under the current stage. The original host
rejected B2000 as unknown VM. Factory_014 independently rejected a different
VM journal at B7000 and a pending record at B7F00 (writer result -4).
Keep its 10881-byte image for Resume. New installations use Factory_015.

The host validates the current BA000 stage through BCFFF against its pinned
service and restart record. It verifies the relocated 19969-byte loader at
B2000, including the header CRC, full payload SHA-256, padding, the B8000
prefix and continuation, plus the old journal and restart record. The
previous journal has to parse exactly up to vmLen, fit below B7F00, and
agree with the radio calibration saved at BD000. The rest must be erased.
The separate #27 prefix rule still accepts the two known loader sizes.

The transport trusts the verified planner for SHA-256, device identity and
RF comparisons. The writer reads the physical source against the sector
table before pinning. For #56 it additionally compares seven fixed sector
CRCs, parses the old journal with per-record checksums and erased slack,
checks the request CRC16 and compares a CRC32 over the normalized request
and padding. Only vmLen and its dependent CRC vary. CRCs detect corruption
and do not authenticate a hostile host. The RAM code also validates target
ranges, protected data and write readback. The 11265-byte image leaves 255
bytes before BCD00 in the 12 KiB stage. Its linked code and BSS end at
0x1C10F6C, leaving 55444 bytes in the 80 KiB loader region before runtime
stack use. SHA-256 is
`7782c9025afbbe979c403369aff0fa79d6e0a837f2e1b95b354bf7fef678c822`.

| Interruption | Recovery |
| --- | --- |
| Before pin | Revalidate all physical input and save the staged backup before writing. |
| Partial pin | Require identical source except compatible programmed bits. If the digest is incomplete, keep the 015 backup filename containing the package SHA. For 014 explicitly confirm the original target. |
| Confirmed pin through app, LIB6 and OTA erases | Resume with the same device, original verified backup, package and service. Check the original OTA fingerprint in the backup. Live B2000–B9FFF must be an erased prefix, at most one torn erase and the untouched suffix. |
| Header pending or published, service still active | Resume the pinned operation. The writer verifies the body before publishing the header. |
| Restart retired or stage cleanup interrupted | Reconnect and verify the booted application and library. Do not start a new transaction on unknown fragments. Keep the backup for documented recovery if boot fails. |

Run these checks with the pinned compiler, the corresponding COMPUMULATOR
profile, original V20 FWSC and M-EFCS resources outside the checkout.

```sh
sh tools/build-stock.sh factory modern factory6
python3 tools/agent_checks.py installer
node tests/nor_compatibility.mjs "$V20" 0.9.9-alpha
node tests/lib6_factory.mjs "$EMU" "$V20" "$BANK" Legacy --issue56 0.9.9-alpha eb6014
node tests/installer.mjs --issue56
node tests/flash_lib6.mjs build/lib6-factory-legacy-eb6014-0.9.9-alpha--issue56 eb6014
node tests/midi_node.mjs
```

Use --issue27 for the shorter residue or --014 with 0.9.7 for historical
Resume. The guest runs the stock handoff, the actual writer, application
boot and Restore Stock. The previous V23 → V20 history and power cuts are
synthetic. The vendor second stage stops at unsupported bkpt 0x119A8 in
COMPUMULATOR. ROM, USB and Flash timing still require hardware evidence.

For CLI preflight use `node tools/flash.mjs --dry-run`. Factory installation
and Factory Resume require `--clean-install --backup-dir DIR` with an existing
private folder. Physical SPL selection requires a staged service and is
deferred on dry runs. Use `--backup-dir DIR` without clean for a supported
library migration. An ordinary update preserves the library. Every write
requires `--confirm-flash`. Keep the original manifest and package for
recovery. OTA rescue cannot select a migration or identify a pedal by USB
name. Disconnect other pedals and verify the selected route after a change.

## Validation status

The owner reported COMPUTE Legacy → V23 (122.1 s) and V23 → V20 (76.9 s) on a physical Black Box; each target responded and its 120 factory sounds matched the M-EFCS resources. The earlier factory return required an existing direct archive. Migration Tool 009 removes that requirement: the owner subsequently confirmed V20 ↔ V23 in both directions on the pedal without an old backup. See the [physical test record](RESTORE-STOCK.md#physical-tests).

Migration Tool 009 also has COMPUMULATOR and Chromium (modeled USB MIDI) evidence for both directions without historical archives. The prior 006–008 services remain relevant to interrupted older transactions. Keep the distinction between an owner-reported physical test, a modeled processor/Flash run, a browser simulation and an independently recovered physical device.

The Legacy route COMPUTE 0.4.0 → V20 → OpenPocket → COMPUTE was also physically exercised. V23 → COMPUTE Modern → V23 has model evidence. V21, V22, other third-party source variants, BLE/audio under load and interrupted bootloader recovery require separate physical evidence.

## NOR and stock OTA

[4e93d771](https://github.com/alexknip-volgastimme/compute-blackbox/commit/4e93d771) restricted migration to 856014. [77efa0ad](https://github.com/alexknip-volgastimme/compute-blackbox/commit/77efa0ad) added EF4014, C84014 and C22014. The same driver contract now covers EB6014 and B36014. It requires three-byte addresses, 0B fast read, 06 write enable, 05 WEL/WIP, 20 sector erase, 02 page programming and readback. The writer never clears protection. The running app checks density in `firmware/usb/update.h`. That check and the looser policies of [OpenPocket](https://github.com/isod89/openpocket/tree/995c84b) derivatives and [JuiceBox](https://github.com/JPMViana/juicebox-nam-player/blob/16edaee/fw/src/juicebox.c#L3802) alone cannot establish write compatibility.

- [V17 hardware log](https://github.com/guysoft/blackbox-fm1/blob/312f103/PROGRESS.md#L448) and [Disposition](https://github.com/guysoft/disposition-mvave-blackbox-pedal/blob/df45fef/PROGRESS.md) describe the same EB6014 unit. Its five NOR primitives match COMPUTE. Its OTA writes the body then the first 32 bytes of the same page. COMPUTE publishes the first two bytes last. [Undertone](https://github.com/VinSpee/undertone/blob/ddaf3c4/docs/RESCUE.md#L600) also reports EB6014 with the V22/V23 head. [TBBR](https://github.com/mystery2312/tbbr/blob/5adef4d/fw_maison/fw6/storage.c) names the ID in source.
- [Felucca #320](https://github.com/hugelton/Felucca/issues/320#issuecomment-7079515237) reports persistent saves and update entry on B36014 (UC25HQ80) on an FM-1. Black Box support in the related drivers is software evidence. None of these reports establishes physical COMPUTE timing or power-loss behavior.
- The V17 report found a blank A3000 after updates. That observation alone cannot establish what survived at BD000. COMPUTE requires a valid relocated journal there, matching RF records, checksums and BTIF before factory installation. Both LIB generations exclude BD000–BEFFF from library writes. Native rollback copies the saved journal back before publishing stock. Missing and conflicting calibration stop installation.
- [Issue #27](https://github.com/alexknip-volgastimme/compute-blackbox/issues/27#issuecomment-8093711043) and [diagnostics 27.2](https://github.com/alexknip-volgastimme/compute-blackbox/pull/30) motivate the occupied VM length check and exact vendor OTA fingerprints. The recognized layouts are B8000 + B9000, optionally with a second self-addressed prefix at B7000. The prefixes come from checked 19969-byte (V17/V20/V22/V23) and 19958-byte (V8/V9) OTA entries. No arbitrary VM sector is treated as scratch.

Factory packages V8/V9, V17 and V20 place VM at A1000, A3000 and A5000 respectively. Their SPL bytes match. V8/V9 have six different bytes in the configuration and its directory CRCs. The V20 writer pins that head separately and verifies the combined image CRC. [V22 and V23](https://github.com/VinSpee/undertone/blob/ddaf3c4/rescue/kit/firmware/README.txt) share a longer head and VM at 9F000. Other versions still require verified descriptors and staging. Layout changes keep the stricter whole-head pins.

Run `python3 tests/nor_services.py` with the PI32 toolchain and `node tests/nor_compatibility.mjs <V20.fwsc>`. After the stock fixture, run `node tests/lib6_factory.mjs <compumulator> <native.fwsc> <M-EFCS.zip> Legacy --issue27 0.8.8 eb6014`. For another original, use `--all` and append its FWSC path. Use the Modern emulator and V23 target for Modern. The guest runs real OTA and RAM code with a simulated 9F response. ROM, SPL handoff and electrical characteristics are outside this model.

## Source and transaction lifecycle

The stock updater uses the existing M-UPGRADE transport and a temporary RAM service. The browser attempts to retrieve originals; it verifies the source packages and prepares a route-specific target and protected-region plan. It does not expose unrestricted Flash erase/write operations.

- With direct NOR access, save and verify the snapshot before launching the writer.
- With a stock application, the native OTA transport launches the temporary Factory service and may relocate VM data. Save the verified staged snapshot from the current operation; it is not an untouched historical NOR image.
- Validate the physical boot area, geometry, application/VM structure, the current service's OTA request, RF and BTIF. Source sector CRCs including the key sector are checked against the agreed source before writing and on repeat.
- Factory 009 distinguishes the known current service from an unrelated pending operation; ordinary Restore Stock must not depend on a historical backup. The prepared target and matching transaction backup are required to resume a bound operation. Unrecognized or unrelated active requests are not a license to erase.
- Finish by validating the target and protected data, starting its application, and verifying the factory sound bank.

Use [stock-plan.js](../web/stock-plan.js), [stock.js](../web/stock.js), [stock.c](../firmware/loader/stock.c) and [stock_layout.h](../firmware/loader/stock_layout.h) for the actual current rules. Factory 009 works from the factory OTA window; older 006/007/008 packages and older plan formats remain available for the matching interrupted operations. Do not use an unrelated historical archive to satisfy a current operation.

## Boot layouts and protected data

The two known factory boot layouts have different physical application windows. The following values were verified for the known original V20 and V23 files; end addresses are exclusive.

| Region | V20 / Legacy | V23 / Modern |
| --- | --- | --- |
| uboot.boot | 000A0–038D0, CRC16 71C8 | 000A0–05CA0, CRC16 0B93 |
| isd_config.ini start, length, CRC16 | 038D0, 02BB, CC15 | 05CA0, 02F3, EDE3 |
| app_dir_head / PRCT end | 04000 / A5000 | 06000 / 9F000 |
| flash.bin CRC32 | 9D4B2065 | BECD09D2 |
| VM start, before BE000 | A5000 | 9F000 |

Both have a 1 MiB NOR geometry. Admission checks the full boot region hash, descriptor/configuration checksums, application, geometry, service/OTA contract and local VM journal. A recognized MIDI name or version string alone cannot authorize an image. Known V20/V23 boot configurations allow a supported SPL change; same-layout updates retain the native start.

| NOR range (hex) | Purpose / check |
| --- | --- |
| A3000, A5000 | Known VM or permitted empty page; Legacy A3000 may also contain known V20 app tail/zero padding. |
| A4000, A6000–B9FFF | Includes LIB4 pages; never assume these are vacant. Older profiles require recognized VM and application bounds. |
| BA000–BCFFF | Restart/service area on compatible routes: factory staging can contain a loader, record at BCF00, factory sound upload data or local RF journal. Recognized retired loaders and verified journal duplicates have narrowly defined handling. Unknown data, inconsistent radio journals or genuine pending transactions block unrelated operations. |
| BD000, BE000 | Saved VM/RF and BTIF. Validate and preserve device-specific data. |
| E0000–E4FFF | COMPUTE OTA scratch; direct migration requires the applicable validated scratch state and then the exact chosen service. |
| BF000–E7000 | V20 factory bank: 20 amp resources, 8192 bytes each. |
| E7000–FB000 | V20 factory bank: 20 cab resources, 4096 bytes each. |
| FB000–FD000 | 80 V20 patches of 92 bytes and 10-byte PATCHEND; preserve the required final-sector tail. |
| FD000–FFFFF | Protected settings and service data. The V20 settings log consists of five-byte records; the key_mac area starts at FF000. |

Radio comparison includes the authenticated RF records 106, 107, 108 and 187, and the relevant BTIF/key data. Empty `key_mac` was supported in service 007 (all 4096 bytes FF are valid when the descriptor and bounds are correct); an absent or corrupted sector is different from an erased sector. Models exercised both original OTA source applications with empty keys. If BD000 is empty, the verified direct Legacy route can use a valid local calibration journal at A3000 or A5000 and copy it before the source is retired. Unrecognized journals or contradictory records must not be silently overwritten.

### Restart area · 008 and newer

The direct Legacy/Modern 008 services receive a CRC table for all 256 source sectors and three alternate-service sector CRCs. A transaction ID and its inverse are published in E3D00 before reuse of the BA000–BCFFF area. The service validates the restarted source and its pin, creates/verifies the alternate service and BCD00 pin, then publishes the BCF00 request checksum last. It retires E4000 before E0000. Retired OpenPocket/factory OTA loader fragments are recognized by header and body SHA-256, not by filename alone. A canceled known loader whose request CRC was invalidated differs from an active request. See the current planning logic for the exact accepted fingerprints.

After checking the application, VM and bank, the layout service keeps the first 24 KiB of the verified target boot region in RAM, programs/validates the boot region with sector zero published last, and removes the temporary service. **This is not power-loss atomic.** The current bootloader recovery guarantees are limited; separate ROM entry/read tests do not establish the ability to repair every corrupted SPL.

### Factory OTA observations

Both original apps use the same embedded ota.bin (19,969 bytes; SHA-256 `ef1f2db89b011fa53e71df363f0122de0ea896618c53fb53e8da676322004541`). Static examination of M-UPGRADE 3.11.1617 showed offset/length data requests. In COMPUMULATOR, submitting the full opposite factory package allowed the first stage in 47 requests, relocated VM to BD000 and published BCF00. The original second stage reached an unsupported instruction at 0x119A8; the vendor's exact SPL-programming and downgrade behavior was not established. COMPUTE uses its own compatible transport and RAM services instead.

For V23, the native application moves RF journal contents to BD000 when entering the service. The current service uses BA000–BCFFF and BCF00; on a successful V23 restoration it writes the local VM at 9F000 and retains a copy at BD000. Initial layout changes and recovery procedures for older services were documented separately in the [historical record](https://github.com/alexknip-volgastimme/compute-blackbox/blob/416597ebcbe04ef9bd2f562bcb7944cdd00214ab/docs/RESTORE-STOCK.md).

## Backup scope and restoration

Direct backup reads the NOR without overwriting its original contents. The earlier direct-read protocol compared two 128-byte transfers per block; temporary services can transfer 512-byte blocks and independently verify 4 KiB sector CRC32. Archive and raw BIN SHA-256 are checked again after saving.

The compatible direct LIB4 archive format CNOR0001 supports a migration back to the snapshot's firmware and user space. Both profiles expose 540 KiB useful library allocation. The route checks JEDEC, authenticated RF records, the complete BTIF and key_mac, retains the current local journal/protected settings and validates known duplicates. Do not promise arbitrary whole-device cloning across different pedals. For older profiles the restore path may require the entire protected ranges to equal the target snapshot and reject the operation even on the same board if those bytes have changed.

Before application writes, earlier backup services bind the SHA-256 of the target and its inverse in E3D00. Resume with the target file, the correct operation snapshot and matching service revision, not an arbitrary file. A staged source snapshot may include temporary service contents. Preserve the matching package/revision so old transactions can continue. See [Recovery](RECOVERY.md), [Unified integration](UNIFIED-INTEGRATION-STATUS.md) and the [historical service tables](https://github.com/alexknip-volgastimme/compute-blackbox/blob/416597ebcbe04ef9bd2f562bcb7944cdd00214ab/docs/RESTORE-STOCK.md) for old service IDs and exact ranges.

## Verified originals

The [vendor FWSC URL](https://yms-file-store.oss-cn-hongkong.aliyuncs.com/software/firmware/BlackBox.fwsc) served V23 at verification time. An [archived copy of the same official URL](https://web.archive.org/web/20260714131521id_/https://yms-file-store.oss-cn-hongkong.aliyuncs.com/software/firmware/BlackBox.fwsc) provided V20. The verified FWSC lengths are 700,436 bytes and 676,884 bytes respectively. [M-EFCS ZIP](https://yms-file-store.oss-cn-hongkong.aliyuncs.com/software/pc/M-EFCS.zip) provides the factory sound resources. The previously known original V21 hash was not matched by a retrieved package; the separate ROM utility retains its V21 profile.

| File | SHA-256 |
| --- | --- |
| BlackBox_020 FWSC | `c0fef191b860d3b20f77fc492a24986eef2d12df44bb5e38355684820e26cb08` |
| V20 flash.bin | `a992ac21458b07d3b9591e1f23298326cc8fc03133358cb748aa80bfbbef1aa5` |
| blackbox_am4_ampCab.bin | `7e77ce724e53b8880415b5f3c40e60b5760a49ea110012931beeab6b93e7ec0d` |
| blackbox_am4_preset.bin | `a76c5a3b710b38ee0d3859977987ebb29d50dee3e10527ef73c09accc9194467` |
| V23 FWSC | `67b087c9bd2aae98f09d63d70a6ab7fbe54826c4389b0dc874a4f183ab84415c` |

ZIP validation checks sizes, permitted compression, central directory, unique entry names, headers, CRC32 and extracted file hashes. FWSC validation checks product, SHA-256, AC791N, UFW/CRC, lengths, JLFS and decrypted segments. The browser attempts direct downloads without credentials; CORS restrictions trigger an exact-file fallback. No third-party proxy is used. Original proprietary firmware, AM4 files and private NOR snapshots are not distributed.

## Developer reproduction

Use the pinned JieLi toolchain, Node 22+, Python/Playwright and Chromium. Provide local original V20/V23 FWSC files and M-EFCS ZIP. No proprietary inputs or generated NOR images are published.

```sh
for variant in layout layout-modern layout-factory; do sh tools/build-stock.sh "$variant"; done
node tests/stock.mjs "$V20" "$ZIP"
EMU20=$(tools/compumulator.sh build | tail -1)
EMU23=$(PYTHONPATH=tools/compumulator python3 -c 'from build import binary;print(binary(True))')
node tests/stock_layout.mjs "$V20" "$V23" "$ZIP" "$EMU20" "$EMU23"
python3 tests/stock_browser.py "$V20" "$ZIP"
python3 tests/stock_browser.py "$V23" "$ZIP" --direct
python3 tests/stock_browser.py "$V23" "$ZIP" --layout
python3 tests/stock_browser.py "$V20" "$ZIP" --reverse
```

For backup-only tests:

```sh
sh tools/build-stock.sh backup
node tests/backup_usb.mjs
python3 tests/stock_browser.py
node tests/stock_ota.mjs "$(tools/compumulator.sh build | tail -1)" --backup
```

Model C exercises transaction admission and both OTA stages, corrupted images, partial erase/program, protected regions and link interruptions. Chromium uses modeled MIDI and file handles. COMPUMULATOR executes apps and unpacked RAM services but models control transfer at reset; it does not execute the mask ROM/SPL. Bank verification uses 560 MIDI replies to check the contents of all 120 sounds after the stock app answers. These tests complement rather than replace physical pedal validation.

See [engineering workflow](ENGINEERING.md) for current targeted test selection and [historical Restore Stock record](https://github.com/alexknip-volgastimme/compute-blackbox/blob/416597ebcbe04ef9bd2f562bcb7944cdd00214ab/docs/RESTORE-STOCK.md) for additional old-variant reproduction and sources.

## Related upstream work

The migration approach builds on investigation of [Felucca](https://github.com/hugelton/Felucca/tree/f5b8b5d), [Felucca BSP](https://github.com/hugelton/felucca-bsp/tree/135fe4b), [fm1-base](https://github.com/charlesvestal/fm1-base/tree/21a823b), [FM1Kit](https://github.com/ocean/FM1Kit/tree/359942b), [m-bootloader specification](https://github.com/jvitkauskas/m-bootloader/blob/6e6aeaa/docs/SPEC.md) and [OpenPocket](https://github.com/isod89/openpocket/tree/995c84b). OpenPocket [PR 26](https://github.com/isod89/openpocket/pull/26) informed sound-bank verification through MIDI; bootloader restrictions were compared with [PR 35](https://github.com/isod89/openpocket/pull/35) and [related discussions](https://github.com/isod89/openpocket/issues/33). Black Box requires its own NOR map and AM4 bank handling. See [NOTICE](../NOTICE.md) for licenses and provenance.
