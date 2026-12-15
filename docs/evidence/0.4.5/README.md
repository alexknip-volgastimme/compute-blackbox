# COMPUTE 0.4.5 · LLFX interfaces

Built from `616c0958c671` against main `ce516afe7cda`. The [paired manifest](../../../web/firmware/0.4.5/manifest.json) pins both packages. Its SHA-256 is `085a57699774bc9be13e6c198d6d52efbc2ce28019f47e80d40ac9545d137743`.

## Controls

All 41 COMPUTE entries in the 111-module catalog use [UI 2](../../../sdk/llfx/CONTROLS.md#ui-2-in-compute-045). The SDK compiles menus into the existing LMD1 trailer with shared order and visibility. Op 9 page 2 advertises UI 2 in bit 2. Older hosts cannot install the new packages via the current editor. Update the firmware first, then use Update all or reinstall from the library. Existing LIB4 storage, LLP4 and DSP ABI 1.4 are retained. Six older COMPUTE packages adopt packed 1.4 descriptors with the same byte positions.

On the pedal use PARA to scroll across pages, push to enter a menu or edit, and hold while turning for direct changes. BACK returns to the parent item. Four 40-pixel rows follow the 24-pixel system strip, 32-pixel title and 24-pixel context line. SCENE toggles the slot in the active scene. TAILS belongs to the instance across scenes, is stored with the preset and survives micro preset changes. SYNC preserves the module's timing and division choices. The editor keeps available controls and the sequence grid open, with SETUP last.

## Footprint

Section sizes come from the pinned JieLi builds of the base and candidate with the same profiles. Sizes in bytes.

| Profile | App before | App 0.4.5 | Slot | Free | Static SRAM before / after |
| --- | ---: | ---: | ---: | ---: | ---: |
| Legacy · BlackBox_974 | 244876 | 245756 | 276288 | 30532 | 403464 / 403464 |
| Modern · BlackBox_975 | 244876 | 245756 | 268096 | 22340 | 403464 / 403464 |

The 880-byte increase is in text. The SRAM total includes RAM code, the 253952-byte effect pool, effect states, BLE, data, BSS and noinit. Foreground navigation has a temporary array of 288 two-byte entries plus local variables. Static section totals exclude dynamic stack use. No new audio interrupt path, worker, heap allocation or DSP port. The UI shares the existing host tail bit and retirement paths.

## Verification

* The firmware loader, panel navigation, supported parameter edits and incremental versus cold LCD rendering ran against all 111 files. All 70 LEGACY packages retained their original hashes. The 30 IDs in `tools/basic-pack.json` installed on the LIB4 NOR model, including CAB OPEN and ROTARY. Existing preset, backup, reinstall and interrupted write tests passed.
* The 41 changed packages retained byte-identical executable and constant payloads compared with the base commit. Checked defaults and control offsets. Targeted runs covered DDLY, STRECKWERK, CHORUS ENSEMBLE and PITSCHMASCHINE. CHORUS matched the v4 PCM reference with equivalent settings. No full-library DSP audit.
* Host checks included `m8-test`, `spl2-test`, `sequence-host-test` and `unified-store-test`, using GCC for the host model. Covered live scene changes, MIDI Learn, Master BPM, MIDI Clock, micro presets, CPU1 work in flight, Minimum DMA rollback, cold redraws and active module replacement. A separate KENTAUR test covers independent values in an upgrade with presentation-only LMD1 records.
* Chromium exercised each of the 41 UIs over modeled desktop USB and mobile BLE, including the real ED_SLOT and ED_CHOICES handlers. Event, disconnect, reconnection, lost response, coalescing, sequence and firmware identity checks passed. The installer exposes one pair with automatic profile selection. Both synthetic NOR updates from 0.4.0-alpha.2 passed. Cross-profile OTA stopped before erase. The ROM browser test checked double reads, backup integrity, port selection and recovery commands.
* Hardware acceptance remains open for both boards. Check encoder and footswitch feel, LCD refresh and clipping on hardware, physical USB/BLE, migration from supported stock and OpenPocket, backup and restore, CPU1 spillover and timing under load. Framebuffer and browser tests do not measure analog output, real-time margins, physical display flicker or radio behavior.

## Visual checks

[All PNGs](screens/) come from the firmware framebuffer at 240 × 240 and Chromium at 2× pixel density. The mobile captures use a 390 CSS pixel viewport. Files ending in `-scroll` show the full panel.

![CHORUS ENSEMBLE](screens/chorus.png) ![MORE](screens/more.png) ![SETUP](screens/setup.png)

![STRECKWERK](screens/streckwerk.png) ![POLY24](screens/poly24.png) ![Sequencer](screens/sequence.png)

[Chorus desktop](screens/chorus-ensemble-desktop.png) · [Chorus mobile](screens/chorus-ensemble-scroll.png) · [PITSCHMASCHINE desktop](screens/pitschmaschine-desktop.png) · [PITSCHMASCHINE mobile](screens/pitschmaschine-scroll.png) · [STRECKWERK](screens/STRECKWERK-desktop.png)

## Publication verification

[Publish COMPUTE web distribution](https://github.com/alexknip-volgastimme/compute-blackbox/actions/runs/49558204343) deployed `da1e42741325` to `bfba2ad3bfad` on gh-pages. All 577 files under `main:web` matched the deployed Git tree. Live HTTPS verification checked the sole offer, both FWSC sizes and SHA-256 digests, the catalog and every listed package, all 30 Basic Pack copies in approved order, the pinned manifest, checksums, installer and editor assets. Pages-only recovery and preview files were preserved.

The standalone SCHWARZLOCH regression originally counted DSP fields without the host descriptor. The corrected test checks the TAILS and SYNC bit positions and passed PI32 parity, acoustics and the damping reference. No distributed bytes changed in this correction.
