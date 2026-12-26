# EB6014 qualification record

[Owner guide and recovery limitations](README.md) · [Issue 27](https://github.com/alexknip-volgastimme/compute-blackbox/issues/27)

## Decision

Diagnostics only. The report describes a successful staged capture and two independent refusals. It contains no private dump, exact residue header bytes, scope traces or physical write test. A different AC791N product provides corroborating command evidence. There is insufficient information to approve a Black Box erase, programming, cancellation or recovery operation. No new RAM service ID, NOR writer, protocol revision or firmware package was released. The preview does not call an update or return command. It can verify saved resources, but its reference services cannot write EB6014.

| Input | Commit or SHA-256 |
| --- | --- |
| Main base | `cbc82e2de79f0205533d6c39a31916181bdc4b7f` |
| Recommended 0.8.1 | `a8014cb040216c64441d8dc28f437be6d41b5168` |
| Experimental 0.8.2-dma | `bac5bd1b6d30db2951f6d782841b6cc9b097816b` |
| 0.8.1 Legacy FWSC | `92ce4c115e80e12ad1c8aa2d6d83768ff2c6da6dd321d088b967c78a75d252b9` |
| 0.8.2-dma Legacy FWSC | `b32612f658dfa4274b4717182a502d2304e2eca04af43d08d463575a0986cc96` |
| Initial diagnostic Pages commit | `30ddd5f1dbb9d1650999c4a200b09cde6444544c` |

Both inputs are ancestors of main. The 25 commits from the recommended input to the experimental input include the MINIMAL recovery, hysteresis, worker race and bounded evidence changes. All 33 later commits through the base are retained, including the recovered regression suite and installer capability checks. No firmware tree delta between the DMA input and this base. Both Legacy packages use LIB5, ABI 1.4 and UFS5. The public catalog still recommends 0.8.1.

## STATIC ANALYSIS

[FM-1 base](https://github.com/charlesvestal/fm1-base/blob/6701f09b64f5ae2ec0f1a79f69b8b72af5f19bd5/device/fm1_flash_ok.h) and [Felucca](https://github.com/hugelton/Felucca/tree/b8e9fde1197b7491d96a0f1cd992a5b0729f3ff4) cover Puya and UC25HQ80. [Felucca BSP](https://github.com/hugelton/felucca-bsp/blob/c29b16931fa017a0ec4ede14c96d4176b1fa294f/chip/fm1_flash.h) shares the SPI approach. [m-bootloader §3.4](https://github.com/jvitkauskas/m-bootloader/blob/6e6aeaa62cda3bcb8dc6487d684b00c6f480379f/docs/SPEC.md) documents EB6014 on SMK and the common command set. [fm1-emu](https://github.com/joakimeriksson/fm1-emu/blob/59842cab93571ad73a763165e5e730c0c946f928/crates/fm1-soc/src/spiflash.rs) models instantaneous writes. [OpenPocket recovery](https://github.com/isod89/openpocket/blob/995c84b5df53aace5d83478e66e85b37d0fa4372/docs/RESCUE.md) describes a crash loop on another unit. It does not establish a forced ROM entry on this revision.

No authenticated manufacturer datasheet tying 0xEB6014 to TH25Q-80UA was located. Tsingteng is a candidate only. Capacity is consistent with the reported 1 MiB Full Backup and JEDEC exponent 20. A size code does not establish a compatible command set.

| [Local driver](../../firmware/hardware/bsp/fm1_flash.h) | Evidence and missing qualification |
| --- | --- |
| 9F, 24-bit addressing, 0B + 8 dummy clocks | Consistent with m-bootloader and successful capture. Confirm bus mode, timing and repeated identical reads on this unit. |
| 20, 4096-byte erase, 02, ≤256 bytes per page | Upstream contract. Local timeouts 500 ms and 10 ms measure WIP polling, not maximum part timings or a bound on every peripheral wait. |
| 06, 05 and 35 | WREN must set WEL (SR1 bit 1). WIP is SR1 bit 0. WEL alone cannot prove a sector is writable. Candidate BP/TB/SEC mask 7C, CMP mask 40 in SR2, QE bit 1 in SR2. Do not copy upstream auto-unlock or QE writes. |
| XIP | Driver refuses continuous modes 6/7. SPI and cache waits include unbounded loops. A timeout does not prove idle or safe XIP re-entry. Confirm recovery after busy/error on the exact silicon. |
| Application publication | First page programmed from offset 2, read back, then first two bytes programmed separately. Invalidation, retry of a partial pin and local VM copy can program an already programmed page. Need documented byte granularity, repeated program/ECC rules and allowed program count between erases. |
| Read or write errors | Stop and preserve the matching transaction. Invalidated app cannot safely be canceled. Readback detects mismatches but cannot repair a lost request, aliasing or consistently wrong reads. Test WIP/WEL, protection, read failures and supply loss independently. |

Existing op 61 exposes JEDEC, size, bytes and service-dependent CRCs. It has no raw status or SFDP operation. Starting a new diagnostic loader through V20 would itself write NOR. A bench capture of the chip marking, SR1/SR2, SFDP (5A if supported), clock, voltage, SPI mode and verified limits is needed before adding a device-side preflight. Unknown or inconsistent values must block writes. The host model's conservative status masks are hypotheses.

The stock V20 USB MIDI identity reply exposes the product. The pinned WL82 ROM path uses a RAM loader to report the three-byte JEDEC ID and read the NOR. It requires the device to be in ROM mode. The alternate [M-Flasher RAM loader](https://github.com/jvitkauskas/m-bootloader/blob/6e6aeaa62cda3bcb8dc6487d684b00c6f480379f/docs/SPEC.md#102-flash-loader-commands) reads the same JEDEC triplet and can return a per-chip serial. It provides no SFDP, extended model ID or raw protection-register read through its USB command set. The [Linux SPI NOR](https://github.com/torvalds/linux/tree/master/drivers/mtd/spi-nor), [U-Boot SPI NOR IDs](https://github.com/u-boot/u-boot/blob/master/drivers/mtd/spi/spi-nor-ids.c) and [OpenOCD SPI table](https://github.com/openocd-org/openocd/blob/master/src/flash/nor/spi.c) checks did not resolve this part. The minimum evidence for identification is a manufacturer or board-vendor mapping for this ID or part marking. SFDP and status on a matching lab sample would characterize capabilities even without a verified model name.

### Admission and ownership

- The production [planner](../../web/stock-plan.js) uses the four exact IDs for applicable migration services. [stock.js](../../web/stock.js) selects the pinned service. CNOR packing and dump capture check capacity, which only admits a read. Legacy stockPlan may construct a transfer even on other IDs. This is not device authorization.
- [stock.c](../../firmware/loader/stock.c) V4 checks those four IDs. [backup.h](../../firmware/loader/backup.h) uses that geometry for expanded routes. [stock_layout.h](../../firmware/loader/stock_layout.h) is excluded from this experiment. [stock_usb.h](../../firmware/loader/stock_usb.h) cancellation checks capacity and can program a journal and request. The preview never sends op 62. [loader.c](../../firmware/loader/loader.c) keeps the existing ranges, service IDs and staging.
- [update.h](../../firmware/usb/update.h) in the immutable application gates storage and OTA cleanup by capacity. Neither ordinary OTA, user saves, LLFX install/delete nor Restore Backup has independent EB6014 hardware qualification. No Modern support or SPL change follows from host admission. The unmodified four IDs remain supported where previously accepted.
- The [USB ROM tool](../../tools/device_recovery.py) now checks an exact ID, key and size before opening the write window. The [transport](../../tools/recovery_usb.py) still permits captures by capacity. No global limit moved. The separate offline V20 planner requires the original application through A4FFF, matching native boot, a known tail, an erased or matching A5000, an intact BD000 journal and unchanged protected data. It copies RF only from the current image. It refuses to retire active or changed scratch. The plan has no write method. A Full Backup is evidence of readable data only.

### OTA fingerprints

Verified [original inputs](../../docs/MIGRATION-ENGINEERING.md#verified-originals) including both FWSC hashes, flash.bin and both AM4 members. The 19,969-byte type-100 OTA in each hashes to `ef1f2db89b011fa53e71df363f0122de0ea896618c53fb53e8da676322004541`. V20 guest staging of the vendor OTA yielded B8000, not B7000. The host fixture derives B7000 by changing the self-address and CRC on the observed header. The paired pattern is modeled from the report. Different padding or placement is rejected until independently characterized.

| Bytes | Expected value |
| --- | --- |
| Each outer head | LE CRC16 of bytes 2–31, data CRC FFFF, self-address, length 19969, LE word FFFFFF41, `LOADER.BIN` + NUL + `SHA-2` exactly |
| B7020–B7FFF and B8020–B8FFF | SHA-256 of OTA [32,4096) `32c2186875342fe1c89c537a6429590ca92b9b3151c1e5e6db4a54e4a72be957` |
| B9000–B9FFF | SHA-256 of OTA [4096,8192) `53d670ce90e2d651913b2417f8c10ea611db6277c5700873502e6818fe3652f8` |
| C model, full B7000–B9FFF | `2670e8fbfe3c35ce5bbeb67e82a5997d40942ccf57902a1c7f09014127a3ef66` |

The [owner's check of the original backup](https://github.com/alexknip-volgastimme/compute-blackbox/issues/27#issuecomment-8093711043) confirmed all three OTA fragments and identified four differing bytes in the Factory_005 restart record. Diagnostics 27.2 verifies the original restart CRC16 and compares the full LE32 length at +0x2C with the occupied VM journal at BD000, including its four-byte header. All entry lengths and checksums and the erased sector tail are checked. The BA000–BCFFF hash normalizes only the length to the 173-byte reference and recomputes its CRC16 in a temporary copy. This covers the service body, erased gaps, empty pin and other restart bytes. The exact V20 image and the existing three-sector OTA criteria still apply.

`node experiments/eb6014/diagnostics.mjs "$V20"` reconstructs both reference windows and checks synthetic journals without running migration. `python3 experiments/eb6014/browser.py --archive build/eb-diagnostics/safety.compute-device` exercises Check Backup and Copy log offline with that fixture. Add `--url` with the public preview URL to check the deployed copy.

### Service budget

| Unchanged service | Packed bytes | Limit | Spare | SHA-256 |
| --- | ---: | ---: | ---: | --- |
| Factory_010 | 11478 | 11520 | 42 | `90b79dbcfff189516445cc82fd1491836d8f059362b790985175b4068cca6375` |
| V20_006, rollback-lib5-v4 | 11590 | 12288 | 698 | `08e5f3dec676c3ac92beaca170450a8e1e7375b3909de52a904adbfe28472a17` |

Both rebuilt byte-identically. The host SHA implementation needs OpenSSL and large host buffers. It cannot fit as written. A candidate architecture is a small pinned stage-one verifier loading a separately authenticated second stage into bounded SRAM. Validate the entire second stage before execution on every restart, including after browser reload. The second stage must independently stream the V20 and residue fingerprints, RF and protected checks and recompute the transaction digest before accepting a partial pin. Prove SRAM separation, USB handoff, restart behavior, recovery and both packed limits before assigning new IDs. Never depend on CRCs from the host for origin. Keep BCD00 and BCF00 fixed.

## HOST SIMULATION

Host-only copies of the original planner and C services in `build/eb-model` allow an exact synthetic EB6014 and model additional admission checks. No generated model or transfer is part of the site. These tests assume a cooperative NOR with 1→0 writes and deterministic half-operation cuts. The seed models a reselected safety archive. The C harness checks a fixed SHA, local bytes, target binding on installation and the normalized source digest on rollback. Host memory access is stronger than the shipped service protocol.

| Route | Flash operations | Byte-identical Resume | Cuts after request retirement |
| --- | ---: | ---: | ---: |
| V20 with modeled residue → 0.8.2-dma | 1341 | 90 | 4 |
| 0.8.2-dma → V20 | 3764 | 124 | 3 |
| V20 without residue → 0.8.2-dma | 1338 | 90 | 4 |

Counts include USB drops and selected partial erase/program cuts, including the first 44 and last 25 operations, pin, journal, app, bank and publication. After request retirement the application and all bytes outside scratch matched. **Those 11 cuts did not demonstrate full cleanup or a usable next migration.** No automatic cleanup is proposed. Preflight refusals assert zero migration writes. Modeled protection, read failure, erase and program timeout returns and ignored programs exercise failure handling only. The diagnostic UI cannot infer a physical timeout from an archive.

For all 180 resumable Factory cuts the JS planner rebuilt the identical transfer from a saved source and a fresh capture taken by the C harness at the interruption. The Stock planner rebuilt its transfer from either the exact staged source or a matching direct post-boot source. The direct dump immediately after installation **before first boot** is stale for that return transaction. The guest changed 24 bytes at 9AF00–9AF17 on startup, producing a different pin. This is a planner replay without a live browser or device.

The host suite also checks the four previous IDs, an unknown size-matched ID, header and payload mutations, order and missing sectors, mismatched service, changed protected data, damaged RF, wrong build, incomplete pin, transfer corruption, return files and the ROM difference profile. Legacy 0.8.1 plans and the existing Legacy/Modern upgrade tests are separate from physical qualification. The historical 008/009 test now uses its original LIB4 0.4.9 pair. The standalone firmware update regression passed 114 Legacy and Modern transitions. Chromium checked identity-only detection on V20, offline CNOR verification, corruption, return resources and two viewport sizes.

## COMPUMULATOR

The control guest uses the default 856014, USB MIDI, original V20, unchanged Factory_010 and V20_006, and released Legacy 0.8.2-dma. It completed installation, return, reinstallation and an application handshake. The host results match the corresponding guest NOR bytes. The entire factory bank and 80-preset file including PATCHEND match. Live verification of 120 sounds is separately available over MIDI. COMPUMULATOR models the reset handoff and does not execute the mask ROM or SPL. V23 is used only as a verified source of the shared vendor OTA for a first-stage observation.

## PHYSICAL HARDWARE

No device connected or programmed. Independent ROM entry on an unbootable EB6014 Black Box, normal operation, interrupted service cleanup, cancellation, status semantics, timing, audio, Bluetooth, LLFX, subsequent stock OTA and repeated power-cycle recovery remain open. No brick-proof guarantee.

## Reproduction

Use the repository toolchain, Node 22+, C compiler with OpenSSL development headers, Rust, Python and Chromium/Playwright. Supply private paths to the exact [originals](../../docs/MIGRATION-ENGINEERING.md#verified-originals). Run from the repository root. Do not publish the build tree.

```sh
sh tools/build-stock.sh factory modern lib5
sh tools/build-stock.sh rollback v4 lib5
for profile in layout layout-modern layout-factory backup; do sh tools/build-stock.sh "$profile"; done
node tests/stock.mjs "$V20" "$ZIP"
node tests/stock_layout.mjs "$V20" "$V23" "$ZIP"
node tests/backup_usb.mjs
python3 tests/rom_recovery.py
node experiments/eb6014/guest.mjs "$(tools/compumulator.sh build | tail -1)" "$V20" "$ZIP" "$V23"
node experiments/eb6014/test.mjs "$V20" "$ZIP"
python3 experiments/eb6014/browser.py "$V20" "$ZIP"
```
