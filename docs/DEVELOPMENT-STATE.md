# COMPUTE development state — engineering record

This is a build-specific historical engineering log, not the current feature list or a hardware support matrix. For the present M8 platform, start with the [project overview](../README.md), [roadmap](ROADMAP.md) and [handoff](HANDOFF.md). Preserve earlier findings with their original firmware IDs; passing a software or emulator test does not qualify the physical pedal.

## LIVE footswitch debounce · 0.8.3-fix

The released 0.8.3 inputs (`2b8e515ab9f3`) are an ancestor of main. The later MT2 library changes, including its withdrawal, are preserved. No engine fixes were omitted. In the host model a scene recall after the first raw RIGHT sample but before debounce allowed FLÜRESCENT MICRO v3 to receive a press in the new scene. [The regression](../tests/live_foot.h) also exercises a single low sample and a temporary page change during debounce.

Compared with the archived [0.8.3 pair](../web/firmware/0.8.3/manifest.json), [build a8054e876676](../web/firmware/0.8.3-fix/manifest.json) saves 64 bytes of XIP and 16 bytes of static SRAM per profile. LIB5, the LLFX pools and the loaders retain their layouts.

Strict COMPUMULATOR runs used 360 MHz, FIXED16 and the same 12,000-frame input on each side. PCM matched exactly in all four comparisons. Changes in CPU0 IRQ duty are in percentage points.

| Chain | Legacy | Modern | Peak IRQ, both profiles |
| --- | ---: | ---: | --- |
| Empty | +0.0040 | +0.0050 | 7.82 → 6.57 µs |
| FLÜRESCENT MICRO v3 at defaults | −0.0138 | −0.0082 | 11.83 → 11.83 µs |

The empty-chain duty increases exceed the default zero-growth check. CPU1 scheduled time decreased in all four captures. No deadlines were missed in those captures. Separately, both profiles selected DMA16 after the deliberate DMA8 overload in the [smaller-fault scenario](../tests/dma_admission_compumulator.py). The thresholds and bank ownership checks are unchanged. Physical footswitch and audio checks remain open.

## Legacy migration on hardware · 2026-12-15

The operator completed COMPUTE 0.4.0 → stock V20 (120 factory sounds matched M-EFCS, 122.7 s) → OpenPocket → COMPUTE 0.4.0 on one physical Black Box. The COMPUTE installer completed the OpenPocket migration with an unknown installed-version display. Direct COMPUTE → OpenPocket using the third-party installer was unavailable and is not a supported COMPUTE exit route. Exact alpha suffix and OpenPocket version were not separately recorded in the operator report. [Canonical physical evidence and remaining Modern gates](RESTORE-STOCK.md#аппаратные-переходы--2026-12-15).

## Measured DMA admission · m12-dma-admission-02

MINIMAL uses the same foreground publisher for module edits, bypass and latency changes.
Scene changes first try to keep the current epoch. Ordinary rendering and USB Audio
admission continue to use the fast path. New synchronous instances are timed with
pitched input at their prepared settings. The existing specialized pitch stress
profile remains an estimate. A warmed instance peak and a qualified callback peak
are separate evidence. Whole-graph measurements apply only to the same controls,
tempo, clock, routing, tails, services and measured DMA size.

On estimated refusal, one muted transaction tests compatible sizes in descending
order. Each size gets 12,000 warmup frames and 6,144 additional frames. The peak
includes warmup. The limit is 90% of the shortest observed callback interval.
A complete five-size sweep takes approximately 1.9 seconds plus driver transitions.
The firmware restores affected histories before resuming the smallest passing size.
An explicit edit can retry recorded failures. Repeated failed measurements of the
same graph have a one-second cooldown. Background reconsideration never starts a sweep.

Active USB Audio pins DMA. A stream edit that cannot fit its measured or estimated
budget returns a USB-specific refusal. Worker restrictions and insufficient space
to restore touched DSP histories can prevent a muted trial. Trailing zero bytes in
those histories require no scratch storage. COMPUMULATOR exposes the initial estimate
in TIMER4 ticks at the largest candidate, the last attempted size, peak, interval,
fault count and the selected size. A zero selected size denotes a rejected trial.

Strict COMPUMULATOR at 360 MHz, QUADRAMASCHINE v10 from commit 0737b71, nominal DMA8
deadline 166.67 µs. Each pair compares the published -01 and -02 firmware with the
same inputs and gestures. IRQ peak and minimum slack are extrema across the run.

| Configuration | Bypass enable, before / after | DMA | Peak IRQ µs | Minimum slack µs | DMA faults |
| --- | --- | --- | --- | --- | --- |
| COMPUTRESSOR + QM | All / all | 8 / 8 | 66.06 / 70.58 | 94.80 / 92.89 | 0 / 0 |
| COMPUTRESSOR + QM + GLITSCHMASCHINE, then remove GLITSCHMASCHINE | All / all | 8 / 8 | 81.61 / 77.64 | 77.95 / 88.26 | 0 / 0 |
| COMPUTRESSOR + QM, USB duplex | One repeat refused / all | 8 / 8 | 73.36 / 78.84 | 88.49 / 67.39 | 0 / 0 |

The no-USB hardware refusal did not reproduce on the old image in the emulator.
The new package passed the FIXED32 → enable → MINIMAL → bypass → enable case,
MIDI/scene/parameter/preset changes, and module replacement. The duplex test
exchanged 1,200 packets each way. A stress fixture forced a real sweep on
bypass release. A second fixture faulted at DMA8 and resumed at DMA16. Faults
at the initial DMA128 rejected an overloaded replacement and restored the old graph.
The register model also exercised unavailable rollback RAM and retry of a prior veto.

```sh
sh tools/build.sh m12-dma-admission
python3 tests/dma_admission_compumulator.py build/m12-dma-admission-02/*.fwsc /tmp/compute-sweep
python3 tests/dma_bypass_compumulator.py build/m12-dma-admission-02/*.fwsc /tmp/compute-bypass
```

Pass `--quad path/to/quadramaschine.llfx` to test a specific module revision.

## USB Audio on adaptive DMA · m6-usb-01

The I2S interrupt packs the selected capture tap and takes converted playback frames from an independent queue. The 44.1/48 kHz endpoints retain their SOF clock estimator and 12-tap stereo ASRC. TIMER5 batches up to 49 frames per direction for the shared CPU1 worker. While a wet lane (including a tail) or parallel route owns DSP priority, or the worker is busy/offline, TIMER5 runs the same filter directly from the input ring. At DMA8/16 the converted queues prime at 64 frames and target 96. Larger playback bursts at DMA64/128 use a deeper USB return queue. This buffering applies to USB capture and return. Stream restarts invalidate outstanding results per direction. MINIMAL accounts for the I2S copy cost initially and uses the measured peak for the streaming graph after 32 paired callbacks. An open stream pins the automatic DMA size.

Build with `make wet`. The `wet-test` register model exercises DMA8/16, both host rates, capture, playback, duplex, MIDI and reamp with KENTAUR, MISTRESS and the CPU1 Digital Delay. Board measurements of IRQ peaks, USB latency and sustained streaming remain open.

## Experimental latency policy · m6-wet-02

With USB Audio idle, MINIMAL tries DMA8 and then DMA16 when the sum of cold probe estimates fits within 120% of the nominal period, or the graph has demonstrated 32 clean blocks at that size. During playback, three strikes from faults or callback times above 98% of their own windows trigger reassessment. After 32 clean blocks the strike count resets. Larger sizes use the 90% budget. USB Audio holds the automatic size while streaming. FIXED applies the requested size even when the estimated peak exceeds DSP LIMIT or the graph previously incurred faults at that size. The LCD shows the warning, and edits to the graph use the same policy. The driver must still start successfully. An active or ringing 64-frame wet lane supports DMA8 through DMA64.

M12-DMA-ADMISSION-01 adds a measured fallback for a chain add, remove or
replace rejected by the estimated MINIMAL budget. It stages the exact
route, backs up retained DSP histories, mutes the output and tries the
largest compatible size that has no recorded fault or budget veto for the
candidate. The trial runs 250 ms of warmup and at least 128 ms of measurement
on a changing stereo test signal. There is one attempt per edit, with a
500 ms measurement timeout. Acceptance requires a peak within 90% of the
shortest measured block interval and no DMA or CPU1 errors. The test
input is discarded from effect histories before starting audible playback.
Two seconds later MINIMAL can reconsider smaller sizes using a conservative
projection from the measured peak and the ordinary live deadline checks.

USB Audio, FIXED, scene, bypass and parameter changes keep their existing
admission paths. Trial memory uses free state or code arena space for
rollback. When that space is insufficient, the previous graph remains
active. An SPL1 trial can use the current short IR binding. Long CAB
and changes requiring a new IR binding use normal admission.

The pedal reports the last admission outcome under LATENCY. COMPUMULATOR
reports `dma_admission.attempts`, `frames` (DMA size), `peak` and
`interval` (24 MHz TIMER4 ticks), `faults`, `blocks`, and `result`.
The refusal that triggers the trial is the calculated MINIMAL budget. The
result codes are idle (0), rollback RAM (1), resource binding (2),
startup (3), DMA or CPU1 fault (4), timeout (5), over budget (6), and
accepted (7).

Against M12-QM-OPT-01, initialized image content increased by 104 bytes and
static RAM by 40 bytes. The LLFX code and state pools and installer package
size stayed the same. In strict COMPUMULATOR at 360 MHz on DMA8, average
CPU0 audio IRQ time went from 3.34% to 3.37% with an empty chain and from
27.18% to 27.64% with COMPUTRESSOR, QUADRAMASCHINE and STIMMASCHINE.

```sh
sh tools/build.sh m12-dma-admission
python3 tests/dma_admission_compumulator.py build/m12-dma-admission-01/*.fwsc /tmp/m12-dma-check
```


## Experimental CPU1 wet lane · m6-wet-01

Build with `make wet` and run `make wet-test`. The Digital Delay v2 receives stereo sends in 64-frame jobs. CPU0 renders dry immediately and consumes only the wet result due for that sample window, 128 frames later (2.667 ms at 48 kHz). The audible tap advances 64 half-rate ticks. Feedback keeps its original tap. An unavailable or late job cannot block dry. A dropped send marks the next job for a history reset.

On the firmware register model, MINIMAL selected DMA8 for KENTAUR → MISTRESS → DIGITAL DELAY (40% estimated CPU0 margin). Direct comparisons of packaged PI32 modules at 20, 363 and 2000 ms placed the first echo at frames 961, 17425 and 96001, matching the synchronous delay and feedback. Removing the effect before the first echo retained the tail. A competing CPU1 job and an intentionally late return exercised the drop and recovery paths.

One wet instance may be active or ringing. A removed instance retains its SRAM and code and gets silent input until its declared silence window elapses. Its tail joins the new guitar output before Master. The driver admits DMA sizes up to the wet block size. USB size locking still applies. Hardware acceptance includes CPU1 startup, wet peak and miss count, sustained DMA8 under USB and Flash operations, and listening across actual preset changes.

## Experimental serial-chain build m6-chain-01

Open the installer with `?version=m6-chain-01` and connect the updated Black Box. The original bench loaded KENTAUR, MISTRESS and synchronous DIGITAL DELAY. The current quick loader offers the first two on this firmware. MOD shifts numerical PARA edits across the firmware. TIME moves by 1 ms or by 50 ms with MOD. The other numeric controls move by one or ten steps. Individual modules retain their existing Flash installation path.

The native register model selected DMA8 for DIGITAL DELAY and DMA16 for the trio, with estimated deadline margins of 55% and 31% respectively. Both produced identical PCM and state in DMA8 and DMA16. Four serial KENTAUR instances passed admission in FIXED 64 / 90%. A second 2-second stereo delay exceeded the 248 KiB state pool and the prior graph stayed live. Chromium exercised one-click load, clearing slot 3 and reloading through Web MIDI against the firmware model. The individual delay restored from Flash with its 363 ms default. Three parallel slots were refused. A rejected serial bundle left the previous routing intact, and retrying a successful commit preserved it.

The packaged pi32v2 delay was exercised at 20, 21, 363 and 2000 ms. Each additional millisecond moved the echo by 48 frames. Pair averaging and reconstruction put the first nonzero wet sample one frame after the nominal tap. The dry impulse came through immediately with unity gain and the opposite channel stayed silent. Physical MOD operation, delay tails during edits and sustained target deadlines with the trio still require a Black Box.

## Experimental latency build m6-latency-01

The 48 kHz build starts in MINIMAL on each boot. Open LATENCY from Master, push to edit MODE, turn PARA and push to apply. FIXED exposes DSP LIMIT from 50 to 90% in 1% steps, initially 80%. MINIMAL reserves 30% and considers DMA8/16/32/64/128. USB capture or playback pins the current size during automatic admission. A graph or USB alternate setting that exceeds the pinned budget is refused. Three pressure events separated by fewer than 32 clean blocks queue a foreground decision. A pinned stream keeps its size and displays a warning. The CPU page shows peak service load and free time against the smaller of the nominal period and the shortest observed IRQ interval. DMA8 and DMA128 carry the experimental flag. [Firmware and manifest](../web/firmware/m6-latency-01/) · [ABI 1.1 modules](../web/modules/m6-latency-01/)

Build with `make adaptive` and test with `make adaptive-test`. In the installer serving this checkout, use `?version=m6-latency-01`. Load KENTAUR into slot 1 and MISTRESS into slot 2 for the combined route. At 48 kHz the stock JieLi bitcode passes nonzero `sr_points` through to ALNK LEN. DMA8 uses 16 words per channel half and 256 bytes across both rings. DMA128 uses 256 words and 4,096 bytes. The electrical timing of both sizes awaits a Black Box.

**Software measurements.** The first percentage below is the firmware admission estimate with native DSP in the register model. The remaining columns are one Linux x86-64 run of the full native transfer routine. Per graph, the test timed 4,096 DMA8 and 2,048 DMA16 callbacks using CLOCK_MONOTONIC_RAW. Unfiltered wall-clock maxima include host scheduling delays and varied substantially between runs. Negative spare means a host call exceeded the nominal 166.67 or 333.33 µs period. The pedal measures its own ALNK service times with TIMER4.

| Graph | Estimated DMA8 margin | DMA8 p99 / peak (µs) | DMA8 peak spare (µs) | DMA16 p99 / peak (µs) | DMA16 peak spare (µs) |
|---|---:|---:|---:|---:|---:|
| KENTAUR | 61% | 1.073 / 79.192 | 87.475 | 2.090 / 330.580 | 2.753 |
| KENTAUR x2 serial | 49% | 2.068 / 103.192 | 63.475 | 4.260 / 173.042 | 160.291 |
| KENTAUR x2 parallel | 47% | 2.178 / 755.626 | -588.959 | 28.932 / 499.938 | -166.605 |
| MISTRESS | 55% | 0.299 / 150.834 | 15.833 | 0.484 / 20.642 | 312.691 |
| KENTAUR + MISTRESS serial | 43% | 1.271 / 67.397 | 99.270 | 2.375 / 46.646 | 286.687 |
| KENTAUR + MISTRESS parallel | 41% | 1.295 / 1853.350 | -1686.683 | 2.321 / 2927.306 | -2593.973 |

The packaged KENTAUR v4 at DMA8 reproduced the shipped v3 DMA16 output exactly on 19,200 stereo frames with changing controls. Native graph tests compared samples and final private histories for all six configurations. The pi32v2 package runner independently compared both mixed routes. MISTRESS measured +6.000 dB on the dry path at its default VOLUME of 100. At maximum RANGE in MATRIX its tap is 12 ms, and an isolated impulse decays by a factor of 0.920 per repeat at maximum COLOR. The fixed-mode, USB pin, 520 ms SOF clock, startup, flash restore, package integrity and rollback checks passed. Physical checks remain for sustained IRQ deadlines, USB duplex, click-free transitions and listening to COLOR at high feedback.

## M6 experimental adaptive DMA

Build `m6-adaptive-01` runs the M6 library and LLFX engine at 48 kHz. Select it explicitly with `?version=m6-adaptive-01` in the installer serving this checkout. Reproduce the package with `make adaptive` and the graph/driver acceptance run with `make adaptive-test`. [Black Box package](../web/firmware/m6-adaptive-01/COMPUTE-0.2.2-m6-adaptive-01-BlackBox.fwsc) · [Manifest and SHA-256](../web/firmware/m6-adaptive-01/manifest.json)

Every graph publication budgets the active instances, parallel mix and core services. A new module runs two 16-frame slices on temporary state to estimate its cost. Admission uses the greater of this cost and a provisional per-module allowance. The core adds a per-interrupt allowance and charges the DSP work for every slice. The smallest size with at least 30% estimated margin wins. A cache retains measured demand, including short gaps, and rejected sizes for twelve recent configurations. The CPU page gives the reason for rejecting smaller sizes alongside the existing Peak, Gap and fault measurements.

| Host driver model with native KENTAUR | Selected frames | Estimated margin |
|---|---:|---:|
| Empty | 16 | 79% |
| One active KENTAUR | 16 | 67% |
| Two serial | 16 | 55% |
| Two parallel | 16 | 53% |
| Two parallel with USB capture and playback at 44.1 kHz | 32 | 31% |
| Same graph after injected DMA32 faults | 64 | 32% |
| One active plus a parallel dry branch, USB duplex | 16 | 40% |
| Module with an injected 176 µs cost per slice | 64 | 30% |

The hardware evidence below comes from the earlier fixed-size builds. At DMA16, the reported CPU0 readings were 12%, 24%, 37% and 38% for empty, one, two serial and two parallel respectively. Peak/Gap ranged from 70/263 µs to 110/223 µs with zero reported run faults. The adaptive build's table reports admission estimates from the host scenarios. Its on-pedal probe and live observations can change those choices.

The host exercised stored-module boot, graph edits, bypass, persistent faults, silent-bank drain, open failure and rollback, exhausted modes and recovery. PCM and private effect histories matched consecutive ABI-size calls. USB retained both alternate settings across a resize and its next 520 ms SOF window counted 24,960 core frames. Physical acceptance remains open for live mode changes, audible fade-out/in, sustained USB duplex, and worst-case timing on the Black Box.

## M6 persistent effects

The experimental default is **m6-store-02**, 48 kHz / DMA16, application BlackBox_972 and RAM loader ota-OpenPocket_902. The application including its pedal UI occupies 45,240 bytes of its 239,424-byte executable slot. The installer is hosted separately. [Installer](https://alexknip-producer.github.io/compute-blackbox/)

The FWSC flash image ends at physical offset 0x40000. Both the packager and the loader enforce this boundary. The installed JLFS app and config descriptors must fit below it before the application enables writes. The 80 sectors in [0x40000,0x90000) belong to the module library. All protected ranges above and below it are as documented in the table for the previous release below.

Two sectors alternate as directories. The other 78 supply 3840 bytes of LLFX payload each, reserving each final page for SPL compatibility. Capacity is 299,520 payload bytes before per-file sector rounding. A distinct KENTAUR-sized file uses one sector, and SOFT FOLD uses three. Installing an update requires free sectors for the whole replacement. Removal needs no free data sectors. The writer programs free sectors, verifies their bytes, writes and verifies the inactive directory, and seals its magic last. Cold boot reads the newest valid revision. The first edit on a 971 library imports its live entries in place and preserves the old headers through the first directory commit.

The existing USB transfer uses 16-bit lengths and offsets. The SDK and firmware accept even-length LLFX images up to 65,534 bytes. Active images share 87,264 bytes of executable SRAM using aligned variable-sized allocations. The browser can load a catalog entry into either live slot without transmitting its file again. Startup selects the lowest occupied playable entry for slot 1. The player interface is unchanged.

**Software acceptance.** Chromium installed KENTAUR (2536 bytes) and SOFT FOLD (8532 bytes). After clearing volatile state the model played KENTAUR, switched to the stored SOFT FOLD, checked its native transfer curve and dry MIX setting, and booted it directly after removal of KENTAUR. The NOR model exercised first install, multi-sector update and removal under four torn-command patterns, full capacity, retry and legacy import. The updater model preserved the library and protected regions across a supported firmware update and interrupted recovery. Physical standalone boot, audio, PARA, foot bypass, flash-write transients and cold RAW THRU still require the pedal.

| Artifact | SHA-256 |
|---|---|
| m6-store-02 FWSC | `b39850813afc9c61b66a98591c960bad45395b8783bc81d0716f7657bbdb3317` |
| KENTAUR v3 | `e5477db314277d11559a41faacfbbe838d3d4b69a2626a2af543699c935daec9` |
| SOFT FOLD v1 | `61272e3ff1610ddf3ebe510837a1737573c2ed5749350a8354a6459c0411ed2c` |

## Earlier M6 build m6-store-01

The previous build `m6-store-01` targets the 1 MiB Black Box with its application directory at `0x4000`, at 48 kHz / DMA16. The running app reports `BlackBox_971`, and the M6 RAM update loader reports `ota-OpenPocket_901`. The development base was `8303434ddd7b0037393151b5ba692b7637582f7b`. [Installer](https://alexknip-producer.github.io/compute-blackbox/?version=m6-store-01)

### Flash ownership and supported updates

All ranges below are half-open physical byte offsets. Erase commands operate on aligned 4096-byte sectors. A page program can clear bits within one 256-byte page. The retained SPL maps the application directory at CPU address `0x02000000`. The M6 linker, directory, package length and RAM loader each bound the firmware payload below the effect store.

| Physical range | Owner and write policy |
|---|---|
| `00000–04000` | Device flash head, SPL, chip key and configuration. The loader reads the device head and key before writing. Factory V22+ has its app at `06000` and is refused. |
| `04000–80000` | M6 firmware update window. It holds the JLFS directory, shortened app.bin, cfg_tool.bin and nested cfg. Their CRC domains end inside this window. |
| `80000–90000` | M6 LLFX catalog and data. The previous M5 app.bin descriptor owned `04120–A1860`, and its loader updated this whole span. M6 explicitly releases these 16 sectors from the executable file. Neither firmware update stage writes them. |
| `90000–A3000` | Remainder of the old COMPUTE application region. M6 leaves it untouched. |
| `A3000–BE000`, `BE000–BF000` | COMPUTE VM and BTIF descriptors. Factory V21 also uses `BA000–BD000` for EXT_RESERVED/usr. M6 preserves these regions. |
| `BF000–FF000` | Stock V21 pd40j and the COMPUTE USR descriptor. Stock stores amp models, cabinets, presets and globals here. The inherited COMPUTE OTA window **E0000–E5000** overlaps the stock sound bank. On a running M5 or M6 this is already update scratch. The supported update reuses precisely those five sectors. Other bytes in this range are protected. |
| `FF000–100000` | Factory key_mac. No erase or program. |

The M6 packager moves both configuration files forward and shrinks the padded executable slot to `0x7A740`. The flash.bin entry ends at `0x80000`. The new loader requires that exact length, checks the staged record at `0xE4F00`, verifies the image CRC and restricts application writes to `[0x4000,0x80000)`. Its cleanup erases the sector of that specific record. The app checks the JEDEC capacity and the installed JLFS extents before enabling effect storage. The flash driver accepts LLFX writes only inside the store via the storage entry points. [FWSC packager](../tools/pxpkg.py) · [RAM loader](../firmware/loader/ldr_core.c) · [Running updater](../firmware/usb/update.h) · [Stock V21 file ownership](https://github.com/alexknip-producer/pitschmaschine/blob/fc2443d3aec6a6c734499fff5af0f26485000a82/docs/STOCK-FIRMWARE.md#104-what-the-stock-firmware-keeps-in-the-flash)

Use M5 → M6 or M6 → M6 through the COMPUTE updater. From an older supported factory image, select M5 first. Resume an interrupted M6 update using its matching package. A deliberate rollback to a pre-M6 image reinstates the longer executable slot and overwrites installed effects.

### Catalog and audio

Four independent catalog positions each own two 8 KiB copies. A copy begins with a 32-byte header containing its generation, the inverse generation, module ID, version, image length, LLFX CRC and header CRC. Install or replacement writes the inactive copy, reads back and validates the entire LLFX, then writes and verifies the header fields. A final four-byte program seals that generation. Deletion uses the same protocol with an empty record. Startup selects the newest sealed generation in each pair. The previous copy stays intact throughout a change. The last page of every sector is excluded from module data to avoid the SPL update-record location. An unreadable store yields RAW THRU, and a damaged module is excluded from playback. USB firmware recovery and temporary RAM loading remain available.

During physical SPI NOR access the AC791N driver disables SFC/XIP and masks interrupts around each command. The linked RAM routines occupy `0x01C5E000–0x01C5EB20`. Disassembly shows no calls from that section and its branch targets stay inside RAM. The normal audio callback runs from XIP. Foreground storage operations fade Master down, wait for both DMA halves to contain silence and for the serializer to drain, disable PA9 and close ALNK. Startup and resume require healthy DMA progress before PA9 is enabled and gain ramps back. The fade/drain timeout aborts the edit. Command execution time and audible transients require pedal measurements. [NOR driver](../firmware/hardware/bsp/fm1_flash.h) · [Audio transition](../firmware/hardware/audio.h)

### Acceptance

- The NOR model exercised four torn erase/program patterns at every command of first install (14 commands), full 4096-byte replacement (20) and removal (4), for 152 interruptions. Each fresh mount recovered the expected old or new file or tombstone. Neighboring catalog positions and all bytes outside the store remained intact. Full storage, stale removal, retry, corrupt file repair and read failure passed.
- The USB-MIDI model upgraded a module by ID, loaded KENTAUR from flash into M5 executable SRAM after clearing volatile state, exercised the native audio path, PARA, DOWN bypass and tuner, then verified exact signed 24-bit RAW THRU after removal and restart. Dropped install and remove acknowledgements were retried. The headless Chromium installer ran against that model with the published and local LLFX.
- The actual stage-one updater and RAM loader core installed M6 over M5. A model reporting BlackBox_970 with a physical app directory at 0x6000 was refused before any application erase. An interrupted M6 reinstall resumed over MIDI with a populated catalog. Readback matched every byte of the installed effect store, SPL, protected user data and key sector. M6 also preserved a CRC-valid update-record look-alike in protected VM. A separate rollback restored the working dma-start image. Historical M5 tests passed for all three DMA profiles.
- Reproduce with `make m6-accept installer-check` and, with Playwright and Chromium, `python3 tests/m6_browser.py`. Physical M6 installation, cold standalone audio, PARA, foot bypass, write interruption on silicon, and post-removal cold RAW THRU await the pedal trial. The M5 readings below remain the hardware evidence for DMA16. Adaptive DMA qualification stays in M2.

| Artifact | SHA-256 |
|---|---|
| M6 FWSC | `1106acf2f20a64e39a1cd0abfcd74b62902fabc930aca6d1c79dbb5dcea400e8` |
| KENTAUR.llfx | `e5477db314277d11559a41faacfbbe838d3d4b69a2626a2af543699c935daec9` |

## M5 DMA diagnostics

The M5 installer default was `m5-dma16-01`. The companion builds `m5-dma32-01` and `m5-dma64-01` start directly in their respective 48 kHz profiles. Each processes the released KENTAUR in consecutive 16-frame stereo slices within the current hardware half. Each image uses a fixed DMA size during playback. Reproduce the three images and loader, audio and timing tests with `make m5-accept`.

On Master, turn PARA to **CPU usage** and press. Press PARA again to start a fresh timing run. HOME returns to Master. The run reset keeps the audio route, effect histories, lifetime fault count and workload admission history. The LCD shows the hardware DMA size and rate, CPU0/CPU1, peak service time, estimated minimum gap and faults since reset. The timing display refreshes once a second. A dash means the meter is waiting for a complete observation.

* **Peak** spans the first observed ALNK C-handler entry for a completed RX/TX pair through return from the vendor handler that finished it. It includes the intervening wait for split interrupts. The display rounds microseconds up.
* **Gap est** is the smallest observed interval from that return to the first IRQ of the next completed pair, capped at the nominal period minus the preceding service time. A DMA fault observed in the IRQ sets the run gap to zero. The display rounds down. Interrupt entry delay, the hardware bank edge and the final return to interrupted code require independent timing for M2 qualification.
* **Run faults** is the increase in the DMA fault counter since reset. The Master screen retains the lifetime count for the active profile.

Start with DMA16. Reset after each route change and compare empty, one active KENTAUR, two in series and two in parallel under the same playing conditions. Record CPU0, Peak, Gap est, Run faults and the run duration. Repeat with DMA32 and DMA64 for the same module. All three packages passed the loader, route, LCD and simulated flash/rollback checks. For each hardware half size, the host compared PCM and private KENTAUR histories with consecutive ABI-size calls. The timing tests covered split interrupts, timer wrap, a fault, and reset between the two callbacks. The M2 criterion uses worst response including uncertainty and at least 30% of the shortest measured ownership window in reserve. The qualification table awaits those hardware measurements. [Physical timing procedure](BENCH.md#m2-acceptance-and-rejection)

### DMA16 pedal readings

Four operator photos show the CPU usage screen on COMPUTE 0.2.2, build `m5-dma16-01`, at 48 kHz. The requested setups below follow the test sequence. The LCD shows “Effect route” for all three loaded runs and gives no slot count, routing topology, elapsed time or reset history.

| Requested setup | Route on LCD | CPU0 | CPU1 | Peak | Gap est | Run faults |
|---|---|---:|---:|---:|---:|---:|
| Empty | RAW THRU | 12% | 0% | 70 µs | 263 µs | 0 |
| One active KENTAUR | Effect route | 24% | 0% | 70 µs | 263 µs | 0 |
| Two active KENTAURs in series | Effect route | 37% | 0% | 106 µs | 227 µs | 0 |
| Two active KENTAURs in parallel | Effect route | 38% | 0% | 110 µs | 223 µs | 0 |

The displayed one-second CPU0 load increased by 12 percentage points for the first comparison and 13 for the second. Peak and Gap est retain their extrema until reset. Compared with the serial run, the parallel run showed one percentage point higher CPU0 and a 4 µs higher peak. The estimated gaps were about 68% and 67% of the nominal 333.33 µs period, respectively. All four DMA16 photos showed zero run faults. Independent hardware timing for M2 qualification remains open.

### Parallel route across DMA sizes

The three photos show builds `m5-dma16-01`, `m5-dma32-01` and `m5-dma64-01` at 48 kHz. Each LCD shows “Effect route”. The requested setup for each was two active KENTAURs in parallel. Run duration and reset timing are unconfirmed.

| DMA frames | Nominal period | CPU0 | CPU1 | Peak | Gap est | Gap / period | Run faults |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 16 | 333.33 µs | 38% | 0% | 110 µs | 223 µs | 66.9% | 0 |
| 32 | 666.67 µs | 37% | 0% | 215 µs | 451 µs | 67.7% | 0 |
| 64 | 1333.33 µs | 37% | 0% | 424 µs | 907 µs | 68.0% | 0 |

Across all three sizes, the displayed CPU0 load was 37–38% and the estimated gap occupied 66.9–68.0% of the nominal period. DMA16 had the shortest period and recorded zero run faults in this comparison. Independent timing of the hardware ownership window remains open for adaptive mode selection.

## KENTAUR

`m5-kentaur-01` runs the four-control DRIVE module at 48 kHz / DMA16. KENTAUR uses the original module ID and parameter positions, with MIX appended at 100%. The runtime migrates compatible values when replacing a live three-control instance. This branch has RAM slots. Persistent presets, scenes and the browser editor are future milestones.

The model solves the two feed-forward networks, dual-gang feedback and loaded germanium clipping junction at the current sample. A 392 kΩ / 820 pF summing stage precedes active treble and the loaded output pot. Native-rate processing preserves branch alignment and adds zero buffering latency. Controls slew over up to 20 ms. The jack calibration assumption is 1 V peak at digital full scale. The native module passed the loader and routing checks. At 93.75 Hz, 750 Hz and 6 kHz across three gain/treble settings, the maximum relative complex-response error against an independent small-signal circuit solve was 0.44%. A separate 96 kHz module build also matched the host C evaluation on 25,600 stereo frames with control changes and full-scale inputs. The pedal still runs at 48 kHz. Physical input calibration, listening, high-gain aliasing and DMA16 headroom with one and two instances remain open. [Build and load](../sdk/llfx/README.md) · [Circuit source and license](../NOTICE.md#kentaur)

The first pedal trial confirmed that KENTAUR loads into RAM and plays. The operator reported FAULTS 0 and a startup CPU reading of 10% before loading the module. With one KENTAUR active, the operator observed 22–23% CPU. The difference from startup is 12–13 percentage points. A same-screen bypass comparison and the worst-case DMA16 processing time are still pending. To compare active and bypassed readings on the same screen, briefly press HOME from the active effect to return to Master. Read CPU0, CPU1 and FAULTS while playing, then tap DOWN to bypass the selected instance and repeat after the one-second meter refresh. For a larger readout, turn PARA on Master to CPU usage and press it.

## Historical M5 Klon Drive

Former installer default `m5-klon-01` boots at 48 kHz / DMA16. Firmware and SDK source is `eb40e0bc9ff94b71cd396c064e845ae061194f1c`, based on the fetched M4 head `1e6dded48d2efa75205c93abd9fa8ec2bc4ee59a`. Klon Drive is a separate 330-byte module with 214 bytes of native pi32v2 code and 16 bytes of filter history per instance. The firmware boots empty. The uploader selects a RAM slot and the serial or parallel topology. [Installer](https://alexknip-producer.github.io/compute-blackbox/?version=m5-klon-01) · [Klon Drive.llfx](https://github.com/alexknip-producer/compute-blackbox/tree/73bdba2/web/modules/m5-klon-01) · [SDK, ABI and load command](../sdk/llfx/README.md)

| Artifact | SHA-256 |
|---|---|
| M5 firmware package (FWSC) | `c8be40a5cd5b99b529909b831f03e3bc8bed0d232988710ca224b5fa34f7cbc1` |
| Core app image during both uploads | `28e9eaed347c6a471b3f71e0fb42211f4598d70f2946a79a7ad6eff89a4a5a18` |
| Published Klon Drive, module version 1 | `e72d3e910c796b02a8fe2e231f1db73d1ec6db6b10fe619a65b7887f60eccd65` |
| Acceptance build, module version 2 | `a8efbc9956ba7a67b7b34d6dd930a13dc7e33b1f9f6123ea2f3e28004d9f1433` |
| Installer manifest | `4e5df50ffd8c0cdea2c2059e3f4d5c137b3187dfb95b2cc8d3d87da1945ae09b` |

### Software acceptance

The command-line uploader sent both native builds through the production USB-MIDI event parser, foreground loader and M4 route in a host model. For each installed version the instruction runner read the bytes at the bound SRAM entry. It translated the exercised pi32v2 integer subset using the pinned JieLi disassembler. A separate fixed-point calculation matched every stereo sample and the final filter states. The target ELF also contains the indirect process call into the loaded bank. The control signal comprised 1024 frames with 375 Hz on the left and 4875 Hz on the right, Gain 45, Treble 50, Output 50 and Master at unity.

| Check | Result |
|---|---|
| Separate builds, same core | PASS. Version 1 output PCM SHA-256 `a98f5291ea774c8b4df1a99648b134190b04ed693015df3ee47b703436708485`. Version 2 used drive coefficient 20 in place of 12 and produced `e7498be12f3b50776d2ef2b823898f1660d1ec2af874024e9b24b614143e8f94`. |
| Gain, Treble and Output | PASS. At 375 Hz, moving Gain from 0 to 100 raised the third harmonic from 0.000063% to 29.92% of the fundamental. At Gain 0, the Treble sweep raised the 6 kHz response by 5.06× and the 375 Hz response by 1.05×. Output 25 gave 0.49999× the level at 50. Output 0 gave digital silence. |
| Two instances and M4 routing | PASS. Two copies shared one code image. Each retained its own three values and stereo filter history. DOWN paused just the selected state. The other branch continued. Equal parallel mixing and serial processing of two different native versions matched the expected samples. The M4 12/16-instance regression suite also passed. |
| Pedal controls, tuner and unity | PASS. Modeled encoder detents, both push contacts, effect name, active/bypass state, parameter label/value and foot selection passed. The two-foot hold found A2 on RAW INPUT through a closed gate and muted effect outputs. Outputs were zero after the fade. A fully bypassed route with gate off and Master 50 passed packed signed PCM including both rails. |
| Loader failure and retry | PASS. CRC damage, incompatible ABI/CPU profile, invalid block size, excessive state, invalid entry, parameter count/step, missing chunks and out-of-order chunks were rejected. The prior instance and its state still produced the expected samples. A lost COMMIT reply was retried successfully. |
| CPU display | PASS on host. Master shows CPU0 and CPU1. The CPU usage view identifies CPU1 as stopped. CPU0 uses elapsed TIMER4 ticks outside the foreground idle poll plus interrupt time during that poll. Nested audio time is charged once. Modeled idle, half load, full load and timer wrap passed. |
| Build and installer | PASS. Two builds reproduced identical FWSC and LLFX bytes. ELF bounds, embedded app/loader and CRCs passed. The default picker loaded M5 and historical links remained valid. Simulated M5 install and rollback to the working dma-start image preserved the protected flash regions. The M4 package also reproduced byte-for-byte. |

Reproduce with `make m5-accept installer-check` and `node tests/recovery.mjs --working-baseline build/m5-klon-01`. After `npm ci --prefix tools`, load the released module with `node tools/load-llfx.mjs "web/modules/m5-klon-01/Klon Drive.llfx" 1 serial`.

**Physical checks are pending.** In the combined session, check installation, audibility and control feel for both slots, silent tuner entry/exit, CPU display and worst-case DMA16 response with one effect and two. The one-second CPU average and the host instruction model do not measure the pedal's DMA deadline margin. USB Audio remains deferred. Flash installation, presets and the browser editor remain M6, M7 and M8 respectively.

## M4 parallel guitar routing

Experimental build `m4-route-02` was the M4 installer default at 48 kHz / DMA16. Firmware source `042867e1ff8c4b0514173e73f6032169417fa219`. Package SHA-256 `f84f11b9f16fd0c73b944a2906d365e38ec35f36f778ca174530627c0320c7c8`. [Install this build](https://alexknip-producer.github.io/compute-blackbox/?version=m4-route-02)

A serial route uses one branch at unity. A parallel route sends the same post-gate stereo block to two serial branches. Each branch gain ranges from zero to unity in steps of 1/256. A muted branch skips its processors. An audible branch with every slot bypassed contributes dry input to the mix. When the whole route has zero active processors, it takes the existing direct path. The mixer sums both weighted samples before rounding and saturates to signed 24-bit PCM before tuner mute and Master. Both branches operate on the current block. Compensation for processors with different internal delays is future work.

Preparation uses available main SRAM beyond static data and the DMA buffers. On pi32v2 each enabled instance in an audible branch needs 8 bytes for its function and state pointers. Mixing adds one 128-byte stereo block. A 16-instance serial route therefore takes 128 bytes of workspace, and a 12 + 4 parallel route takes 256 bytes. Instance DSP state and the fixed route descriptor are separate. The build has no fixed slot-count ceiling. Memory and the execution time of the actual effects determine the usable route on the pedal. The image boots empty and needs zero route workspace at startup.

| Software check | Result |
|---|---|
| Route size and independent state | PASS. Two successive 16-frame blocks ran through 12 serial instances, 16 serial instances, and 16 split 12 + 4. Both stereo sample values and every instance counter matched. |
| Parallel mix | PASS. Input 32 split to an offset of +12 and a gain of ×2 produced 54 at equal half weights. Both branches received the same input when the gate had already written the DMA output half. Dry mixing, muted branches, unity for odd signed samples, and saturation at both PCM rails passed. |
| Bypass and preparation | PASS. An empty or fully bypassed route needed zero workspace and passed exact PCM at unity. Invalid gains and insufficient workspace preserved the previous route. Existing tuner, Master, serial order and bypass checks passed. |
| Target and installer | PASS. pi32v2 image layout, loader, packaged app, CRCs and SHA-256 verified. The installer loaded the new default. Simulated installation and rollback preserved the protected flash regions. |

Reproduce with `make m4-dev installer-check` and `node tests/recovery.mjs --working-baseline build/m4-route-02`. Physical installation, listening and timing for this build are **NOT RUN**. USB Audio remains deferred. The next effect is the standalone Klon Drive LLFX in M5.

## M4 serial guitar routing

Experimental build `m4-chain-01` runs at 48 kHz / DMA16. Target source `5976ba5b2cebfea47dda4ac8d04a4ab00cf9402c`. It was the first M4 installer default. Package SHA-256 `63ee93832d83c8ade752bcb189613d0693f62ca5c801241b5662cb5a6fef4d8a`. [Install this build](https://alexknip-producer.github.io/compute-blackbox/?version=m4-chain-01)

The foreground prepares up to eight serial slots before audio starts. Enabled slots keep their declared order and each callback receives its own instance state and a signed 24-bit stereo block in the DMA output half. With zero active slots the firmware goes directly to the existing output stage. The published image starts empty. Test effects live in the host fixture. Smart Gate uses its existing controls. The tuner samples RAW INPUT before the gate and fades the physical output after route selection. Master follows the fade.

| Software check | Result |
|---|---|
| Serial order | PASS. For input 32, add 12 then double produced 88. Reversing the two processors produced 76. Both stereo slots were checked across all 16 frames. |
| Bypass and state | PASS. Empty and fully bypassed chains preserved unity PCM, including packed 24-bit rails. A bypassed instance paused its history while a second instance of the same processor continued. Re-enabling used each instance's own settings and history. |
| Route isolation | PASS. Closing the gate before an offset processor and applying quarter-gain Master produced the expected output. Reamp and fallback skipped the chain. The tuner detected A2 on RAW INPUT while both output slots were silent after the fade. |
| Build and install | PASS. Target layout, package CRCs and embedded app and loader bytes verified. The installer selected M4 by default and loaded the pinned package. Simulated install and rollback preserved the protected NOR regions. |

Reproduce the first serial package with `make m4-dev` at the source commit above. Physical audio, timing and installation checks for this build are **NOT RUN** and are deferred to the combined pedal session. Parallel routing followed in m4-route-02. Klon Drive and its parameter screen are scheduled for M5.

## Task 03 core services

M2 physical exit and M3 physical exit are **OPEN**. The starting branch was clean at `960aa815530e3b3db7422a16864e57c0497053fc` after `git fetch origin`. Main was `a87e38d278f9192384dd9b9c32527f06e1fc03e5`. Both installable intake pairs reproduced byte-for-byte. This host produced different ELF debug digests. M2 firmware is `fec7b4020e1405784518de57f342a3837b52ae4d`. Its evidence and handoff are `1e4f26feb3e87c448e7dd413bec302755b577711`. The pinned read-only Pitschmaschine reference is `fc2443d3aec6a6c734499fff5af0f26485000a82`. [Intake commands and hashes](evidence/m3-intake.txt)

Physical USB streaming is deferred while development starts on the first M4 analog route. Resume it when connecting USB RETURN to the graph. M3 remains OPEN. [Current work](ROADMAP.md#current-work)

The M3 installer default was `m3-core-04` with the factory V21 USB name and IDs. The owner confirmed both Windows sound directions on the previous m3-core-03 install. Physical discovery and stock flasher detection on m3-core-04 are **NOT RUN**. [Identity evidence](evidence/m3-core-04-usb.txt) The operator tests the assembled Black Box via its external controls, USB and RME interface. Board probing is outside the operator’s scope. Rollback evaluation is deferred until a release exists. The target is AC791N with the supported 1 MiB app-at-0x4000 layout. PCB revision, converter part numbers, RME model, actual clock, routing and stack high-water remain **OPEN**. The working rollback is `0.2.2 dma-start`, package SHA-256 `8f5c1504bef7712d5514a37bcb70467083f70e64783e8f9bb08473d94f98e784`. Physical rollback is **NOT RUN**. The five clean starts were at 44.1 kHz/DMA64. At nominal 48 kHz the owner listened successfully on DMA64/32/16 and heard clean DMA16 audio. The existing WAVs give a relative difference of 96 frames (2.000 ms) between DMA64 and DMA16. Observed serial timing, shortest ownership, calibrated analog onset/peak, absolute latency and the LL 964 comparison are **OPEN**. [Existing per-pulse results](evidence/dma48-source-relative.csv)

CPU0 runs ALNK0 at priority 3, USB/MIDI TIMER5 at priority 2 with a 1 ms encoder sample, and tuner analysis, LCD and controls in foreground. CPU1 is held at boot. DMA callbacks operate on fixed storage. Experimental service activation checks 48 kHz/DMA16 and the previously observed service maximum for the requested combination. The nominal 16-frame period is 333.33 µs, giving a 233.33 µs ceiling before accounting for the shortest measured ownership. The qualifying table is empty. Times from a Linux process and C-handler maxima cannot establish the target boundary-to-exit margin.

| Linked image | Flash payload, bytes | Main SRAM through BSS, bytes | RAM text | Retained |
|---|---:|---:|---:|---:|
| Public 0.2.2 | 28,564 | 10,736 | 2,784 | 404 |
| `m3-gate-01` | 29,340 | 10,800 | 2,784 | 404 |
| `m3-core-01` | 34,236 | 17,080 | 2,784 | 404 |
| `m3-core-trace-01` | 34,320 | 18,616 | 2,784 | 404 |
| `m3-core-02` | 36,296 | 17,168 | 2,784 | 404 |
| `m3-core-trace-02` | 36,376 | 18,704 | 2,784 | 404 |
| `m3-core-03` | 36,332 | 17,168 | 2,784 | 404 |
| `m3-core-trace-03` | 36,412 | 18,704 | 2,784 | 404 |
| `m3-core-04` | 36,376 | 17,168 | 2,784 | 404 |
| `m3-core-trace-04` | 36,460 | 18,704 | 2,784 | 404 |

The m3-core-02 performance build adds 7,732 bytes of flash and 6,432 bytes of main SRAM over public 0.2.2. Physical load measurements for each service and combination are **NOT RUN**.

| Software exercise | Result |
|---|---|
| Standalone gate | Independent AUTO and four manual values on each control. All 25 combinations, same-frame onset, linked stereo, quiet closure, separate RAW detector, bypass and exact signed 24-bit unity passed on host. On the assembled Black Box the operator reported that the requested one-note FX/bypass comparison went well, with a displayed fault count of 0. Listening smoke check **PASS** for the integrated `m3-core-01` trial. The report supplied a single counter reading. |
| Panel and Threshold (m3-core-02) | Host GPIO tests cover both PARA push contacts, both turn directions, footswitch entry, HOME/ROM separation and service admission. All 25 manual opening levels were checked with signals on both sides of each threshold. Default Threshold is AUTO. Physical panel and threshold check **NOT RUN**. |
| Tuner | Foreground pitch estimate from decimated RAW INPUT. The fixture tested E1 through E6 at A4 = 440 Hz with a second harmonic, a silent left slot, and −30/0/+30 cents. Error ≤3 cents across the fixture. Silence clears the reading. On m3-core-01 the operator saw USB ROM RECOVERY when trying to enter the tuner. On m3-core-02 the modeled pedal displays A2 at 110 Hz while its outputs mute. Tests cover both physical output slots, USB DI and post-gate capture, playback routing, interrupted fades and Master changes. Each complete fade takes 128 frames (2.67 ms at 48 kHz). On the assembled pedal the operator observed A2 and Faults 0. The owner subsequently confirmed the tuner works. Single-note display smoke check **PASS**. The running build ID, physical mute and cent accuracy were not independently verified. |
| USB transport | Actual descriptor and endpoint code ran against modeled SIE registers. Both stereo PCM16 endpoints negotiated 44.1 and 48 kHz independently. Reset, alt 0/1, unsupported requests, suspend/resume, starvation, re-priming and host capture stalls exercised. On Windows the operator reported four failed installer Connect attempts before writing m3-core-02 and no visible Device Manager change on replug. On a USB 3.0 port Connect succeeded. The attempt to install m3-core-02 stopped waiting for the staged loader. That attempt ended before the application write command. The running build was not reported with the subsequent A2 observation. The owner subsequently confirmed that the installer sees the pedal but Windows does not list it as an audio device. Audio discovery failed on that earlier setup. After installing the latest m3-core-03, the owner confirmed both directions in Windows Sound. Hortator tracked unplug/replug and changed to COMPUTE BlackBox after removing the saved entry. Physical USB capture, playback and interruption recovery are **NOT RUN**. [Operator log](BENCH.md#windows-usb-discovery-before-the-m3-core-02-install) |
| USB drift | At host 44.1 kHz with simulated core +750 ppm the final estimate was 48,036.047 Hz. At host 48 kHz with core −650 ppm it was 47,969.227 Hz. Each simulated run lasted 30 minutes, delivered 90,000 MIDI CCs, redrew LCD text at 10 Hz and recorded zero stream ring underruns or overruns during sustained streaming. Fault injection followed each run. |
| Timing and rollback | Raw SOF windows and native-process wall-clock maxima are archived. Target ownership, response and analog isolation remain **OPEN**. Simulated installs and rollback to 0.2.2 passed byte-for-byte with protected NOR regions intact. |

[Current panel, mute and target checks](evidence/m3-core-02-host.txt) · [Current matched targets and clock windows](evidence/m3-core-02.zip) · [First integrated build and conditions](evidence/m3-core-host.txt) · [Raw clock windows](evidence/m3-clock-windows.csv.gz) · [Host timing maxima](evidence/m3-usb-stress.csv) · [Target digests](evidence/m3-targets.sha256)

## Historical M3 starting configuration

The operator approved continuing at 48 kHz after the RAW THRU listening checks. `make m3-dev` builds and verifies the existing performance profile with a 48 kHz/DMA16 boot mode. The operator reached DMA16 via the bench mode selector. Hardware testing of a direct DMA16 boot and of added M3 services is **NOT RUN**. The normal installer package is 0.2.2 dma-start (44.1 kHz/DMA64).

Host verification passed with `make check m3-dev`. Build ID: `bench-perf-48000-16`. SHA-256 digests:

- `COMPUTE-0.2.2-bench-perf-48000-16-BlackBox.fwsc` — `f89f3bd2074408d2baebccfc74d6999e72c5a8fa1bdadd8581d9a5e7fd0f4c06`
- `manifest.json` — `98f0dafff92955fe59f00c01e1c0f04efdf0cbac3cc05e2c7834ab47e4b35da5`
- `compute.elf` — `084417b7bdd43019ac6850d348f308bc2e241560b86c0b4a2dc75210bdc0bf23`

## 0.2.2 dma-start

**M2 physical exit OPEN.** The second pedal photo identifies the 0.2.1 failure at Master 51% (+0.2 dB). The LCD shows `startup-diag`, `Audio stopped`, `TX DMA address`, `Faults 0` and `00000000/01C08028`. No sound was heard. The check failed after SDK open and before rate setup, channel enable or the first audio callback.

The WL82 register map declares ADR0–3 and LEN write-only. The zero in the photo is the value returned by an unsupported read. The driver writes the base addresses and sample count during open, and uses its retained buffers and the readable CON0 bank bits to deliver callbacks. Starting with 0.2.2, COMPUTE validates the allocated arena size, each direction's callback pointer and byte count, and bank ownership. The startup mute still requires both silent TX halves and a subsequent transfer. [Pinned vendor register map](https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK/blob/0617f4cc09685332aaf1104893718291c54ee5bb/include_lib/driver/cpu/wl82/asm/WL82.h#L665) · [Commands, hashes and host results](evidence/dma-start-host.txt)

| 0.2.2 dma-start | Result |
|---|---|
| Normal configuration | Nominal 44.1 kHz, 64 frames per half. Physical qualification table empty. |
| CPU and memory | CPU0 owns DMA/audio, foreground ADC/LCD and USB-MIDI polling. CPU1 held. Linked main RAM through BSS 10,736/98,304 bytes, RAMTEXT 2,784 bytes, NOINIT 404 bytes, application 28,564 bytes. Stack high-water **NOT RUN**. |
| Operator listening check after the 0.2.2 fix | **PASS** for audible output and Master adjustment. The operator photo shows COMPUTE 0.2.2, dma-start, Master 50%, +0.0 dB, RAW THRU, DMA64 44100 and Faults 0. The operator subsequently reported five clean starts with zero displayed faults on this setup. Listening duration per start, output contact and PCB revision were not supplied. Full cold-start and workload qualification remains open. |
| Measured gain, stability and physical rollback | **NOT RUN · OPEN**. |
| Observed digital clock/lag, worst CPU0 margin | **NOT RUN · OPEN**. |
| Calibrated analog onset/peak vs LL 964 | **NOT RUN · OPEN**. |
| M3 and M4 | M3 development proceeds at 48 kHz. M4 awaits M3 exit. |

The operator deferred the physical 0.2.2 → tagged 0.1.0 → 0.2.2 round trip. It remains **NOT RUN · OPEN**. The 48 kHz listening trial used `bench-perf-48000-64` built from `a4851f8907aa714c4af8e1bd691274de68ec8811` with `sh tools/build.sh perf 48000-64` and verified with `python3 tests/package.py build/bench-perf-48000-64`. FWSC SHA-256 `0a30fccc91fba2d58235586a1fd6cbd138962b0dbec2f5203b07228416486d88`, manifest `d16597879891a3efdb9773080879b0b2114ba9ce49a4e122cf54d07d8ba11a00`, ELF `1ba5260c51657e9457285d3e2f50aed1cc0439017b1a9c30866789d815b64550`. Both installable files match the previous clean source build. The operator reported normal operation. The supplied LCD photo shows COMPUTE 0.2.2, bench-perf-48000-64, Master 58% (+1.9 dB), RAW THRU, DMA64 48000 and Faults 0. Listening smoke check passed by operator report. Duration and counter history were not supplied. Actual clock, worst-case margin and calibrated analog onset at this setting remain **NOT RUN · OPEN**. The operator subsequently reported normal sound on DMA32 in the same nominal 48 kHz trial. DMA32 counter values and listening duration were not reported. Its timing and workload qualification remain open. At nominal 48 kHz/DMA16 the operator heard no clicks or dropouts. Listening duration and fault counts were not supplied. Calibrated analog latency, digital timing and worst-case workload margin remain **NOT RUN · OPEN**.

### Source-relative delays from the 48 kHz exports

The supplied `dma test.zip` (SHA-256 `58a0aee46f34d5ee3f442ed45b86282505dfa095aa71e7359a6e78ed86d1c148`) contains four 48 kHz float32 mono WAVs of 526629 samples. The samples in `source +.wav` match the distributed digital stimulus at unity followed by silence. The archive contains one return file per DMA size and no direct analog RME cable return.

Pair the source (left) with each named return (right) at file sample zero, then call `tools/latency_wav.py`'s `impulses` at −30, −40 and −50 dB. Each file yields 32 pulses. At −40 dB the median onset and peak offsets from the source are both 55, 87 and 151 frames for DMA16, DMA32 and DMA64, respectively. Absolute cross-correlation over each source-triggered window (400 samples before through 800 after) confirms the peak offsets on all pulses. Under common routing, export alignment and compensation, DMA16 reduces the peak delay by 96 frames (2.000 ms) vs DMA64. The residual 23 frames beyond two nominal halves is common to all modes; its division among the pedal, RME and DAW remains unknown. [Per-pulse source-relative results](evidence/dma48-source-relative.csv)

The operator chose to continue without an RME correction. The deferred run tests sustained continuity at nominal 48 kHz/DMA16. Its result is **NOT RUN**. For a later RME correction, record a single direct analog cable return through the same physical output and input with identical DAW compensation, levels, sample rate, buffer and export origin. Subtract its source-relative onset and peak separately. Absolute calibrated pedal latency and comparison to LL 964 remain open.

## First physical report — 0.2.0 baseline

**Analog RAW THRU smoke test: FAIL on the reported Black Box.** The operator heard no output while turning the control. The supplied LCD photo shows `COMPUTE 0.2.0`, `baseline`, `MASTER 0%`, `MUTE`, `AUDIO STOPPED` and `FAULTS 0`. This confirms that the application reached the status screen. The operator subsequently confirmed that the Master percentage changes while the display continues to show AUDIO STOPPED at every tested position. Exact values at additional positions, package digest on-device, PCB revision and cold-start repeatability remain unverified. The original Task 03 intake below predates this observation.

In this build the foreground reports `AUDIO STOPPED` when no healthy transfer stream is observed. A failed start and a subsequent 40 ms stall can both leave the output muted. Start failures and stalls have separate counters from the displayed DMA faults. The photo cannot distinguish these cases. The 44.1 kHz/DMA64 row remains unqualified and M3 pending. Measured digital timing and calibrated analog onset are **NOT RUN**.

## 0.2.1 startup diagnostic

This image displays a persistent startup or stall reason with proportional Liberation Sans Bold. A DMA geometry mismatch also shows the captured readback and expected value in hexadecimal. The operator can report both from one photo. Digital audio settings remain the M2 nominal baseline at 44.1 kHz/DMA64. No configuration has qualified.

| 0.2.1 startup-diag | Result |
|---|---|
| Host and package | PASS. Clean target build, package/manifest reproduction, activation and LCD renderer tests, installer catalog and simulated NOR round trips with tagged 0.1.0 and pinned LL 964. [Digests, commands and output](evidence/startup-diag-host.txt) |
| Cores and memory | CPU0 runs ALNK0/DMA, Master, USB-MIDI polling and foreground ADC/LCD. CPU1 is held. Linked main RAM through BSS is 10,736 of 98,304 bytes. RAMTEXT is 2,784 bytes, NOINIT 404 bytes, app 28,528 bytes. Physical stack high-water **NOT RUN**. |
| Physical report | Boot to status screen observed, Master 51%, +0.2 dB. Audible RAW THRU **FAIL**. Systematic LCD, Master, cold starts, update/rollback and recovery trials **NOT RUN · OPEN**. |
| Observed digital clocks, lag and worst response/window margin | **NOT RUN · OPEN**. No analyzer traces. |
| Calibrated analog onset and peak vs LL 964 | **NOT RUN · OPEN**. No direct/reference/return WAV files. |
| M3 and M4 | M3 pending M2 physical exit. M4 pending M3 physical exit. |

## Task 03 entry decision

**M2 physical exit OPEN. M3 PENDING.** At intake, `origin/main` and the peeled Task 01 tag were `a87e38d278f9192384dd9b9c32527f06e1fc03e5`. M2 firmware and tests are at `fec7b4020e1405784518de57f342a3837b52ae4d`. The M2 evidence ledger and Task 02 handoff are both at `1e4f26feb3e87c448e7dd413bec302755b577711` on `task02-m2`. The normal build starts at nominal 44.1 kHz/DMA64. The selector has zero measured response/window entries for RAW THRU across 44.1/48 kHz × 64/32/16 frames. Every row is still open.

### Software reproduced

`make check` passed for the M2 handoff, the M2 source and the detached Task 01 tag. The M2 package and manifest matched byte for byte between the two M2 builds. Their SHA-256 digests, the app and the RAM loader match the baseline inventory. The tagged rollback package and manifest also match the Task 02 record. The pinned Pitschmaschine LL 964 package and manifest were verified at `fc2443d3aec6a6c734499fff5af0f26485000a82`. The host NOR simulator passed LL 964 → COMPUTE → LL 964 for both COMPUTE packages. The WAV analyzer passed its synthetic fixture. [Commands, checksums and host output](evidence/task03-host.txt) · [Package inventory](M2-ARTIFACTS.csv)

The local M2 debug ELF SHA-256 is `13bd9cecb7fac5aa5968874fb4b254866286783f0416ea9782d93bce93c685ee`. The Task 02 inventory records `595f255771bf3cd628a89ea7c1a9aaee4b913403cd9782ad93ac785f2db72a1d`. DWARF includes the compiler's absolute header path. Rebuilding with the same compiler installed under a second path changed the debug info, line table and symbol table. Both builds produced identical installable bytes. Record the ELF digest alongside the package for debugger captures.

| M2 normal build | Task 03 result |
|---|---|
| CPU roles | CPU0 owns ALNK0/DMA, Master, LCD/ADC, watchdog and TIMER5 USB-MIDI polling. CPU1 is held at startup. |
| Linker footprint | 10,736 of 98,304 bytes main RAM through BSS, including the 2,048-byte DMA arena. RAMTEXT 2,784 bytes, NOINIT 404 bytes. App payload 22,276 bytes. Physical stack high-water **NOT RUN**. |
| Modeled digital delay at nominal 44.1 kHz/DMA64 | Two aligned halves, 128 frames, 2.902 ms. |
| Observed digital timing | **NOT RUN**. No measured LRCK, DAT1→DAT0 frame lag, minimum free-half window or worst boundary-to-service completion. Actual CPU0 margin is unknown. |
| Calibrated analog onset and peak vs LL 964 | **NOT RUN**. No simultaneous direct/LL 964/COMPUTE captures or derived distributions. |

### Missing physical records

The review host exposed neither a USB bus nor an audio device. The submitted M2 tree contains a build inventory and bench procedures. No board revision, setup record or raw physical capture accompanied the handoff. The following results are required to close the corresponding criteria. [M2 procedures and numeric thresholds](BENCH.md)

| Exit criterion | Physical result | Missing record |
|---|---|---|
| Board, startup and recovery | **NOT RUN · OPEN** | Identified PCB, converters and 1 MiB app-at-0x4000 layout. Power/setup, cold boot, warm reset, startup mute, LCD/diagnostics, host identity, install, rollback, forward update and HOME/ROM recovery on that board. |
| Baseline RAW THRU and Master | **Smoke FAIL · OPEN**, full characterization **NOT RUN** | Jack/contact and stereo slot mapping, sample equality/order at unity, 0/25/50/75/100% gain, ramp and signed clamp, CLIP clear/relatch, and fault counters. |
| Clocks, ownership and workload margin | **NOT RUN · OPEN** | Per rate/size and workload, LRCK/BCLK/MCLK, converter lock, RX/TX phase and continuous decoded stereo. Timestamp the earliest relevant boundary through completion, including uncertainty, and the shortest ownership window. Show worst response ≤70% of the shorter of that window and the nominal period. |
| Continuity, startup and switching | **NOT RUN · OPEN** | For each candidate, the specified perf/trace runs with idle/busy MIDI and LCD, 20 cold starts, 100 activations, switch mute duration, fault deltas, fallback and reset logs. |
| Analog comparison | **NOT RUN · OPEN** | RME setup and levels, raw direct/LL 964/COMPUTE WAVs, per-pulse CSV and calibrated onset/peak distributions at all three thresholds. |
| M3 standalone Gate and tuner | **NOT RUN · OPEN** | Gate with independent AUTO Attack and Release, no lookahead, and tuner operation on a qualified configuration. |
| M3 USB Audio and analog route isolation | **NOT RUN · OPEN** | 44.1/48 kHz host send/return, connect/disconnect, measured clock drift and ASRC tracking, underruns, simultaneous MIDI/LCD, analog unity with USB active, and workload-specific worst-case margin. |

USB Audio/BLE coexistence remains **NOT RUN · OPEN** for M9.

## Task 02 result

**M2 incomplete. No configuration has a COMPUTE physical qualification record.** The normal package retains the 44.1 kHz/DMA64 startup route. Bench images can activate each of the six modes. The development host had no Black Box, USB bus, RME, logic analyzer or external captures. Board revision, converter part numbers, actual clock rates, jitter, RX/TX phase, CPU0 worst-case response and remaining headroom, stack high-water, digital loop delay, analog gain and calibrated analog onset are **NOT RUN**. No firmware was installed on a physical device.

At task start, remote main and the peeled annotated Task 01 tag both resolved to `a87e38d278f9192384dd9b9c32527f06e1fc03e5`. The tag object is `f76908d6eacb6c69d5a2a3383bd48bb4df342534`. The trees were identical and the checkout clean. Task 02 source is commit `fec7b4020e1405784518de57f342a3837b52ae4d` on `task02-m2`. The Pitschmaschine reference remained at `fc2443d3aec6a6c734499fff5af0f26485000a82`.

### Geometry, modeled timing and qualification

Each entry has two stereo slots per frame, one signed 24-bit sample per 32-bit slot. The SDK assigns two halves per direction in one allocation. TIMER4 budgets use 24 MHz and integer floor division. The pairing window is exclusive. The response ceiling is 70% of the shorter of the nominal period and the shortest measured ownership window. The last timing column models aligned RX/TX ping-pong as two halves. It excludes the converters.

| Nominal Hz | Frames/half | Words = sr_points | B/half | Driver B | Period ticks | Pair window ticks | Nominal response ceiling ticks | Half ms | Modeled digital frames / ms | Physical result |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| 44100 | 64 | 128 | 512 | 2048 | 34829 | 17414 | 24380 | 1.451 | 128 / 2.902 | NOT RUN, original startup target |
| 44100 | 32 | 64 | 256 | 1024 | 17414 | 8707 | 12189 | 0.726 | 64 / 1.451 | NOT RUN, bench only |
| 44100 | 16 | 32 | 128 | 512 | 8707 | 4353 | 6094 | 0.363 | 32 / 0.726 | NOT RUN, bench only |
| 48000 | 64 | 128 | 512 | 2048 | 32000 | 16000 | 22400 | 1.333 | 128 / 2.667 | NOT RUN, bench only |
| 48000 | 32 | 64 | 256 | 1024 | 16000 | 8000 | 11200 | 0.667 | 64 / 1.333 | NOT RUN, bench only |
| 48000 | 16 | 32 | 128 | 512 | 8000 | 4000 | 5600 | 0.333 | 32 / 0.667 | NOT RUN, bench only |

All six rows are withheld from automatic selection for missing physical evidence. No experiment has established a failing converter rate or an unsafe DMA size. Bench firmware alone permits manual trials. Admission requires a compatible workload mask, a reviewed physical record for that precise workload and sufficient worst-case margin. Activation chooses the fewest frames, then the higher compatible rate to minimize equal-frame latency. The selector runs on activation. A failed selection leaves the current stream in place. A failed reconfiguration rejects the requested workload and makes one bounded attempt to restore baseline RAW THRU. A failed restore leaves PA9 muted and update/recovery available. Evidence and fault interpretations are specified in [BENCH.md](BENCH.md).

### Clock and driver audit

The pinned pi32v2 compiler emits inspectable IR for the shipped `iis.bc` (SHA-256 `c277873db320ce11c57ecde3301e39d330b9738d4c9423fa354fd7df53b40595`). AC791N is ALNK0 master on IIS_PORTA. In `iis_set_sample_rate`, the 44100 case clears CLK_CON2 (0x10014) bit 8. The 48000 case sets bit 8 and the analog control at 0x119A4 bit 25. Both clear bit 9 and set ALNK0+0x0C divider fields [7:5]=4, [4:2]=0. The 48-family branch enables a likely audio PLL output. Absolute oscillator/PLL rates and PA4 MCLK-to-LRCK ratio still require probing. Nominal PA5 BCLK at 64 clocks/frame is 2.8224 or 3.072 MHz. PA6 carries LRCK. A stock constant of 44,118 Hz in the reference is separate from a frequency measurement. [Pinned hardware audit](https://github.com/alexknip-producer/pitschmaschine/blob/fc2443d3aec6a6c734499fff5af0f26485000a82/docs/HARDWARE-HANDBOOK.md)

PA8/DAT1 receives the external ADC. PA7/DAT0 feeds a DAC marked “344C”, followed by the SGM8905 output amp. The pinned source identifies the signal path and historical guitar-left observation. The converter model, clock tolerance, supported MCLK ratios and reliable operation at 48 kHz on the bench revision remain open. [Pinned board notes](https://github.com/alexknip-producer/pitschmaschine/blob/fc2443d3aec6a6c734499fff5af0f26485000a82/docs/AUDIO-SDK.md)

The SDK retains the pin descriptor across calls, assigns DAT0 first and DAT1 second, programs ADR0/ADR1 and LEN, and returns the inactive half with length `4 * sr_points`. The single aligned arena reserves 2,048 bytes for the maximum mode. Each open accepts exactly the active allocation and clears it. Channel-on also zeroes each whole ring before enabling that channel. The SDK refuses to close a running stream. Firmware masks ALNK, calls channel-off then close, discards pending addresses and reopens with new geometry. Both immediate and saved pointers must belong to free halves. A post-store bank sample detects observed reclamation. Finite sampling cannot exclude an intervening hardware transition. The external trace and PCM continuity checks remain necessary.

CPU0 runs ALNK0, foreground LCD/SPI DMA, ADC and watchdog service, and TIMER5 USB-MIDI polling. CPU1 is held at startup and has no audio, worker or IRQ assignment. USB Audio and BLE are absent. Their IRQ costs and coexistence qualification remain open for M3 and M9. No ASRC or optional DSP runs in the analog path.

### Build and test evidence

Developed on Linux x86-64 with GCC 14.2.0, Python 3.12.14, Node 24.22.3 and JieLi pi32v2 clang 4.0.1. The verified vendor archive SHA-256 is `a1545cddbc451a06bac43eb5cd96d831470c42a97c5c0b1f98879a20fc7647bd`. All M2 images show COMPUTE 0.2.0 and their build ID on the LCD. The boot ID remains on screen during mode changes, alongside the actual running geometry. USB product is COMPUTE BlackBox, M-UPGRADE identity is BlackBox_970 and loader identity is ota-OpenPocket_900 across images. The manifest, embedded build label and file digest identify the experimental binary.

| Artifact | FWSC SHA-256 | Manifest SHA-256 |
|---|---|---|
| Task 01, COMPUTE 0.1.0, BlackBox_970 | `b422740cc092ecd6314977663f52ac5b3a2b2eeb872eb8337643f465d68ef2b1` | `8d2eb423e5e6026bfda63f5c0872cfd106b86ec5082d8639af42b4fd1583556b` |
| M2 normal, COMPUTE 0.2.0 baseline, BlackBox_970 | `3faa79ced7054743172af866e73285fcbea1439b21fed60b8f71d56272f0cd66` | `c1482e44391886fac572d18718392d404690af31b214f76b925d5bb7b47e3c9a` |
| Pinned v54.3 LL, BlackBox_964 | `48ba23679abeb5127e5f56aa035c173a75e54d5ffb749a0582ef5c6434d9f7bc` | `3a56664741e124449604a2517fe9d6c76745ad89adeab06ea8eb0b5b62da811f` |

A second clean checkout reproduced the byte-for-byte inventory. The complete inventory records all 13 M2 FWSC, manifest, app, ELF and loader SHA-256 values, file sizes and linker footprints. All packages have the same 676,083-byte fixed layout. The rebuilt 7,391-byte OTA loader matches Task 01. The normal M2 app occupies 22,276 bytes of Flash and 10,736 bytes of main RAM through the end of BSS including alignment, of 98,304 available. Bench performance uses 10,736 bytes there and trace uses 12,288. All M2 images use 2,784 bytes of RAMTEXT and 404 bytes of NOINIT. Stack reservations remain separate. These are linked sizes. [Per-image inventory](M2-ARTIFACTS.csv)

| Verification | Result |
|---|---|
| Detached Task 01 tag, `make check` and pinned NOR update simulation | PASS. Exact requested FWSC, manifest, loader and 964 round trip. |
| M2 `make check bench` | PASS. 13 target images. ELF entry, addresses, section/payload bounds, 0x4000 app area, embedded loader, manifest, CRCs and decrypted slot contents checked per image. |
| `make test`, GCC ASan + UBSan | PASS. 100,000 alternating stereo pairs per mode, both orders, independent bank phase, missing/repeated RX/TX, stale/active/interior addresses, bad lengths, timer wrap, gain curve/ramp, both clamp boundaries and CLIP clear/relatch. |
| Actual activation and callback code against a modeled SDK and registers | PASS. 120 mode changes, nonzero stream drained into two silent TX halves, cleared reused arena, rejected allocations, reset pairing history, guard against reclaimed writes, failed open/rate/geometry, missing IRQs, baseline recovery and silent double failure. Selection rejects missing evidence and a one-tick margin violation. |
| Pinned NOR simulator with all 13 M2 manifests | PASS. LL 964 → each package → LL 964, app identities/bytes and preserved boot head/user regions. |
| Capture analysis fixtures | PASS. Synthetic clock ratio/ppm, decoded stereo lag/corruption and ambiguous silence, and 11 synthetic RME pulses with calibrated onset 133 / peak 143 frames at three thresholds. |
| Physical boot/install/rollback/recovery, Master, CLIP, channel/contact mapping, sample order, actual clocks and converter lock, worst-case headroom, cold/switch/stress trials and LL 964 RME comparison | **NOT RUN** throughout. No physical trace, WAV, CSV, measured latency or analog calibration exists for these builds. |

## Task 01 record (COMPUTE 0.1.0)

Task 01 produced an independent pi32v2 target build and host validation for M0/M1. Nominal configuration is 44,100 Hz, signed 24-bit stereo slots, 64 frames per DMA half. Physical Black Box and RME validation are **NOT RUN**. The release name on the screen is COMPUTE 0.1.0. Its USB device product is COMPUTE BlackBox. BlackBox_970 is the M-UPGRADE protocol identity chosen for this image. The RAM loader retains ota-OpenPocket_900 for installer recognition.

## Hardware and dependency audit

The reference revision is fc2443d3aec6a6c734499fff5af0f26485000a82 on experiment/low-latency. The separate 964 comparison build used this revision and the same pinned JieLi toolchain. [Source tree](https://github.com/alexknip-producer/pitschmaschine/tree/fc2443d3aec6a6c734499fff5af0f26485000a82)

| Reference sources | Finding and COMPUTE decision |
|---|---|
| firmware/px_audio.h, firmware/sdk/iis.bc, docs/AUDIO-SDK.md, docs/STOCK-FIRMWARE.md | External ADC → PA8/DAT1 → ALNK0 RX DMA. Master clocks are PA4/5/6. PA7/DAT0 → external DAC → SGM8905 output amp, enabled by PA9. Two right-aligned 24-bit words per frame. SDK sr_points is 128 words, half size is 512 bytes, both RX and TX rings together occupy 2,048 bytes. sdk/iis.bc was also inspected as LLVM IR. |
| firmware/px_aorder.h, docs/LOW-LATENCY.md | Normally RX completes just before TX. A late combined IRQ runs DAT0 TX first. The reference saves a free TX half and a deadline. COMPUTE pairs RX/TX in either order on CPU0, holding just the address of the first free half. The second event performs the output transfer immediately. The original code checked CON0 bits 12/13, read back ADR0/ADR1 and LEN, and checked elapsed TIMER4 ticks. The 0.2.2 register map audit corrects the ADR/LEN assumption. A TX-first orphan is silenced. A stale half is discarded. Faults include repeated half addresses, long RX intervals, late pairs and an IRQ at or above one nominal period. |
| engine/px_dsp.h, engine/px_dsp.c, firmware/px_audio.h | LL 964 extracts left guitar input, scales by 0.5 before input trim, runs the graph/amp/NAM on CPU1 with CPU0 helper work or fallback, collects results and mixes optional USB/Bluetooth. Its master coefficient is (p/100)² and its soft knee bends above 0.8 full scale. COMPUTE links a dedicated stereo integer transfer, Master and final PCM clamp. CPU1 is unused. |
| firmware/openpocket.c, docs/HARDWARE-HANDBOOK.md | Reused the LCD transport, PA10 ADC control, watchdog, stack/write/bus/PC guards and repeated-failed-boot ROM recovery. COMPUTE holds the amp disabled until DMA progresses with silent output, then ramps to the knob level. An observed stream stall after startup mutes the amp and leaves the update interface running. Fault handling retains the crash record. HOME on PA1 or the USB soft key enters ROM recovery. |
| firmware/app.ld, firmware/bt/app-bt.ld, firmware/build.sh | Kept the XIP entry, main RAM, RAMTEXT, stack guards, NOINIT and reserved ROM/vector areas. Preserved the packaged app slot of 0x9D740. Dropped CPU1 mailboxes, effect pools and cache-way repurposing. Link and image checks cover every allocated section, file payload and RAM loader address. |
| firmware/px_usb.h, firmware/px_uaudio.h, docs/USB-AUDIO.md | USB device/SysEx, TIMER5 polling, staging validation and ROM entry serve updates. M1 runs TIMER5 below ALNK0. USB Audio requires stream descriptors, endpoint handling, rings, clock tracking and future independent ASRC. |
| firmware/px_editor.h, firmware/px_midi_io.h, firmware/ble, firmware/bt | Upstream editor frames serialize its static effect/preset types. Musical MIDI routes to the old control engine, BLE requires radio configuration, controller/host stacks, interrupts and RAM. Future Core services must own their ports and state. M1 drains ordinary USB MIDI events to keep update SysEx responsive. No musical routing, editor protocol, A2DP or BLE stack is active. |

## Audio semantics

Both input slots keep their channel and sample order. At settled 50%, each signed 24-bit PCM value is copied exactly, regardless of unused high bits. This includes both PCM rails. The upstream hardware notes identify the guitar on the left and a low-level right input. The M1 routing choice preserves the right slot for measurement. Test the left output contact for guitar THRU. Analog gain, codec group delay and physical channel balance require measurement.

Target gains and displayed dB are table lookups calculated from the specified formula when building. Unity is exactly 1 in Q24. Each change interpolates from the current coefficient over 128 stereo frames, with one coefficient per frame. The ramp introduces no audio FIFO. The widened signed product is compared with both PCM rails before quantization, saturated if needed, otherwise truncated toward zero. At unity the fast path bypasses multiplication. The clip latch uses the actual post-gain sample including any in-progress ramp.

The main loop serializes Master updates, clip clear and status snapshot by briefly disabling interrupts on CPU0. The whole audio callback runs on that same core. An old block cannot publish a late clip after the clear. Rendering uses the snapshot with interrupts enabled. Identical knob settings return without clearing the latch.

## Build and resource evidence

The Linux x86-64 vendor archive is pinned to SHA-256 a1545cddbc451a06bac43eb5cd96d831470c42a97c5c0b1f98879a20fc7647bd. Rebuild with the commands in README.md. The Task 01 revision is identified by the annotated task01-m0-m1 Git tag.

| Linked or generated quantity, bytes | COMPUTE 0.1.0 | Pitschmaschine LL 964 |
|---|---:|---:|
| Unpadded application payload in Flash | 20,436 | 643,928 |
| FWSC including fixed app slot and loader | 676,083 | 676,083 |
| Main RAM occupied through end of BSS, of 98,304 | 10,080 | 95,904 |
| RAMTEXT code | 2,784 | 77,908 |
| RAMTEXT region free, of 90,112 | 87,328 | 232 |
| NOINIT allocation | 396 | 15,576 |
| Dedicated DSP pool / cache RAM allocated by linker | 0 / 0 | 253,444 / 8,016 |

The COMPUTE app has 17,636 bytes of XIP text/constants, 16 bytes of initialized main RAM and 10,064 bytes of BSS. The DMA rings are included in BSS. Fixed stack reservations remain outside the main RAM row. LL 964 additionally allocates 24,036 and 7,596 bytes in its two low-RAM regions. These are linker measurements. Stack high-water, cache stalls, actual clock, worst-case processing time and interrupt headroom on hardware remain open.

| Build output | SHA-256 |
|---|---|
| COMPUTE-0.1.0-BlackBox.fwsc | b422740cc092ecd6314977663f52ac5b3a2b2eeb872eb8337643f465d68ef2b1 |
| COMPUTE-0.1.0.bin | 536052ecc2c29ad1b94c9c9a464d08737974032b4f8b92a2777a31d481d69f6f |
| ota.bin (7,391 bytes, rebuilt and byte-identical to the pinned reference loader) | c28ee7acb6607be567f819750fa7e313a1555e9695cfe4923d508a80a96ca2a8 |
| Independently rebuilt BlackBox_964.fwsc, matching its pinned manifest | 48ba23679abeb5127e5f56aa035c173a75e54d5ffb749a0582ef5c6434d9f7bc |

## Verification

| Command or check | Result |
|---|---|
| make check with target toolchain | PASS. App and RAM loader link, ELF entry, section boundaries, physical load addresses, binary contents, manifest, both UFW CRCs, embedded loader and decrypted app bytes verified. |
| make test | PASS. All 101 settings, signed PCM extrema, exact unity, mute, linear signal transfer through the former knee, boost to the clamp, retarget mid-ramp, both clip signs/channels, persistence on silence and status reads, same-setting retention, clear and relatch. |
| DMA model in tests/audio.c | PASS. 100,000 alternating DMA64 half pairs with mixed callback order, wraparound of the timer, exact sample equality, active-half protection, stale pairs and bad lengths. The current RX appears in the free TX half at the same boundary. |
| GCC host build with AddressSanitizer and UndefinedBehaviorSanitizer | PASS on the audio/DMA suite. |
| node tests/recovery.mjs /path/to/pinned-reference | PASS. Actual FWSC and M-UPGRADE protocol on a simulated 1 MiB NOR, running the imported C updater and loader core. LL 964 → COMPUTE → LL 964. Verified reported identities, app bytes, unchanged boot head and every byte outside the app and staging ranges. |
| python3 tests/test_latency_wav.py with NumPy/SciPy | PASS. Recovered 133-frame onset and 143-frame peak on 11 synthetic impulses at three thresholds. |
| Physical audio, boot, LCD, knob, updater, recovery and RME capture | **NOT RUN**. No Black Box or RME interface was attached. |

At nominal 44.1 kHz one DMA half spans 1.451 ms. In the aligned ping-pong model the matching sample reaches TX after 128 frames, or 2.902 ms. Both M1 and the reference RAW THRU share this model. The analog delay also includes converter filters and RX/TX phase. Use BENCH.md to obtain real measurements. A check of half ownership at callback time cannot prove sufficient remaining time to complete the writes on the physical board.
