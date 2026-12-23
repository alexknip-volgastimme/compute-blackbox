# M9 BLE Foundation

The current development baseline is **m9-budget-01**, including the m9-voice-02 MIDI changes and m9-ble-08 CPU1/BLE fixes. [Install](https://alexknip-producer.github.io/compute-blackbox/?version=m9-budget-01) · [DMA budget measurements](DMA-BUDGET.md)

[M9-BLE-08 investigation of CPU0 and CPU1 exceptions on m9-ble-07](M9-BLE-08-INVESTIGATION.md)

## 0.7.15-ble · Windows reconnect and one saved editor pairing

[Recommended installer](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.7.15-ble) · [Editor](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html) · [Manifest](../web/firmware/0.7.15-ble/manifest.json). Legacy and Modern inherit 0.7.14-ble on main. The input commit of the previous recommended version 0.7.9 (6b4b1cc8fa64) is an ancestor. No firmware changes were dropped. RF settings, LL timing, Flash layout, LLFX ABI and preset format remain unchanged.

**Pedal observation.** Windows editing worked after system pairing on Legacy 0.7.14-ble. The first warm reconnect failed during discovery on three trials and the second succeeded each time. After a power cycle links 3 and 4 reported a missing key, no encryption and no ATT. Windows retained the bond across a restart while the pedal held it only in RAM. The warm disconnect cause remains open.

**First use and recovery.** Remove the stale COMPUTE pairing in Windows once, enable Device mode and pair in Windows before opening the Bluetooth editor. Choose Allow on the pedal. The pedal saves one encrypted link's pairing when editor access is approved. Approving a different pairing replaces the previous one. Only the key and its identifiers persist. A matching encrypted reconnect restores the subscription used for approval, even when Windows skips the CCCD write. Editor access requires a fresh decision after radio restart. Forget editor revokes permission for the active session. Bluetooth → Settings → Forget pairing stops Bluetooth and clears the saved key. Remove COMPUTE in Windows too. Older firmware ignores the record and may discard it during settings compaction.

**Storage.** A separate CRC-checked 40-byte record shares the existing Bluetooth journal. The foreground saves a changed pairing in the normal audio pause, which can briefly mute audio. It verifies clearing the old record before replacing it. An interrupted replacement can require pairing again. The record is in plain NOR. Keep full USB NOR backups private. The Bluetooth diagnostic report contains no keys.

**Browser.** For a selected pedal only, the editor retries once on a confirmed disconnect at discovery before protected reads, authorization or editing. A timed-out service or characteristic lookup can finish late after the disconnect event. Its result has no effect on a newer connection. A pending connect, protected read, subscription, write or missing disconnect event still blocks a new session. Save the connection log before reloading if the platform stalls.

**Verification.** Host register and NOR models covered encrypted reuse without a CCCD rewrite, cold permission checks, corrupt records, I/O errors, journal gaps, replacement and deletion. A separate host probe exercised actual preference compaction, MIDI, EQ and factory reset. Chromium with a simulated peer tested early drops, retry bounds, a hanging discovery, delayed disconnect, a late result and authorization. OTA tests covered both directions with 0.7.9 and 0.7.14-ble.

Strict COMPUMULATOR at 360 MHz DMA8 matched continuous PCM for two chains on each profile against both baselines. Heavy chain peak IRQ fell from 71.51 µs to 69.97/70.30 µs (Legacy/Modern). Six preset switches in FIXED and MINIMAL retained at least 50.77 µs slack with no late blocks, overwrites or gaps. In the short Legacy DMA16 render the zero-growth comparison flagged CPU0 IRQ from 1.9625% to 1.9793% and peak from 8.96 to 20.21 µs. Minimum slack was 313.12 µs. The physical Flash pause and RF contention remain unmeasured.

Both profiles add 1,208 bytes XIP and 48 bytes BSS over 0.7.14-ble, or 2,868 and 384 bytes over 0.7.9. Slot headroom is 14,604 bytes Legacy and 6,452 bytes Modern.

**Hardware check.** Repeat Disconnect and Reconnect three times. Power cycle the pedal without removing the Windows pairing, reconnect, approve access and verify edits. Look for encrypted 1, reused 1 and key missing 0. Save both the browser log and the USB report before another attempt. Check Forget pairing separately.

## 0.7.14-ble · Peripheral receive window after first synchronization

[Experimental installer](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.7.14-ble) · [Manifest](../web/firmware/0.7.14-ble/manifest.json). Legacy and Modern inherit 0.7.13-ble on main, including the early version exchange. The recommended pair remains 0.7.9. Use a normal update.

**Pedal observation.** On Legacy 0.7.13-ble a 60 ms link delivered one LL_FEATURE_REQ. The driver handed off LL_VERSION_IND and LL_FEATURE_RSP. It saw no release before the version procedure timed out at 40.04 s (0x22). In 667 more events only EVTCOUNT indicated reception. The Windows Bluetooth switch was turned off after the browser error. The log cannot distinguish filtered repeats from loss of radio contact.

**Experiment.** After the first reception on a peripheral link starting at 60 ms, set WINCNTL0/1 to 50 µs plus twice the existing clock widening, using the peer SCA and our zero listen latency. This follows the peripheral window calculation in the [WL82 reference](https://github.com/isod89/openpocket/tree/995c84b5df53aace5d83478e66e85b37d0fa4372/third_party/jieli-ble/btctrler) (link_layer.c.bc and RF_ble.c.bc). Keep WINCNTL2, WIDEN, the initial transmit window, later connection updates, other intervals, central mode, ACK rules and timeouts unchanged. A phone using the same initial interval also receives the experimental setting.

**Diagnostics.** Op 58 flag 0x8000 adds frozen page 34. Three little-endian 16-bit fields carry initial interval (1.25 ms units), initial supervision timeout (10 ms units) and first post-sync window setting (µs, zero until set). SCA and session follow as individual bytes. The window is a software setting. Its effective duration on the pedal remains unmeasured.

**Checks.** Both controller models exercised all eight SCA classes (106–222 µs at 60 ms), a 30 ms link and a later parameter update. Strict COMPUMULATOR at 360 MHz DMA8 verified USB replies and stale-token rejection. Two continuous DI runs per profile matched 0.7.13-ble and 0.7.9 PCM exactly. The heavier IRQ peak stayed at 71.51 µs versus 0.7.13-ble (67.75/65.25 µs on 0.7.9). Six preset switches in FIXED and MINIMAL kept at least 47.03 µs slack. No late blocks, overwrites or gaps. In the DMA16 comparison the zero-growth check flagged CPU1 scheduled time from 1.917233% to 1.917482% versus 0.7.13-ble. Peak remained 8.964 µs and the timing comparison with 0.7.9 passed.

Each profile adds 48 bytes XIP and 16 bytes static SRAM over 0.7.13-ble, or 1,660 and 336 bytes over 0.7.9. Slot headroom is 15,812 bytes Legacy and 7,660 bytes Modern.

**Hardware check.** Try one Windows Chrome connection with other clients disconnected. Keep Bluetooth enabled. Save the browser log and USB diagnostics immediately and again after 45 seconds before reconnecting. Compare the initial interval, SCA, first window, TX release, ACK and ATT. Check phone and Chocolate Plus separately. Actual RF performance remains open.

## 0.7.13-ble · First packet on 60 ms links

[Experimental installer](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.7.13-ble) · [Manifest](../web/firmware/0.7.13-ble/manifest.json). Both profiles inherit recommended 0.7.9 and all three previous BLE experiments on main. The 0.5.0-blefix access checks and 0.7.6-ble RF calibration remain in place. Use a normal update.

**Pedal evidence.** With 0.7.12-ble Legacy, the Windows link received LL_VERSION_IND and held TXTOG at 1 for 300 events. The driver recorded six bytes in buffer 0, no packet of its own in buffer 1 and zero ACKs. At 17.94 s the length request was still in the queue. The successful phone link had the same initial TXTOG and free bits but advanced twice by the first recorded release. A separate phone attempt reported a missing key and peer termination. These traces cannot show what crossed the air.

**Experiment.** On a peripheral connection starting at 48 × 1.25 ms, queue one LL_VERSION_IND during connection setup if both TX slots read free and stable. The initial interval selects the experiment on any OS. The goal is to have data available before the engine claims an empty slot. [Core 6.0 Vol 6 B §5.1.5](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-60/out/en/low-energy-controller/link-layer-specification.html) permits either side to initiate. The existing version flag prevents a second copy, including simultaneous exchange. Normal controller ownership, ACK rules and timeouts apply. Central mode, other startup intervals, the browser connection flow and bond storage are unchanged.

**Bench check.** Start one Windows Chrome connection with no other client. Copy the browser connection log and USB Bluetooth Diagnostics immediately and after 45 seconds without reconnecting. On page 33 the first sample now includes setup when early TX runs. Bit 7 means queued, bits 5 and 6 show recorded slots after setup. Bit 5 alone with bit 7 clear means busy or unstable. The editor displays `Early LL_VERSION_IND` for these cases. No marker is expected for other starting intervals. A handoff to TX0 or TX1 does not establish reception. Check for buffer release, ACK progress, ATT discovery and editor readiness. Test phone reconnection and Chocolate Plus separately.

**Checks.** Both register models covered simultaneous version exchange, both TX slots, MTU first, missing-key rejection, busy setup and no release. With 360 MHz DMA8 in strict COMPUMULATOR the two continuous DI renders matched 0.7.9 and 0.7.12-ble bit for bit. No late blocks, overwrites or gaps. The heavier peak changed from 71.42 to 71.51 µs. Six preset switches in FIXED and MINIMAL retained at least 45.19 µs slack. The standard DMA16 peak dropped from 9.058 to 8.964 µs. The zero-growth comparison flags CPU1 scheduled time from 1.917192% to 1.917233%. The same timing checks pass against 0.7.9. Physical BLE timing remains open.

XIP grew 144 bytes in each profile with no static SRAM growth over 0.7.12-ble. The cumulative increases over 0.7.9 are 1,612 bytes XIP and 320 bytes SRAM. Remaining slot capacity is 15,860 bytes Legacy and 7,708 bytes Modern.

## 0.7.12-ble · Peripheral TX buffer diagnostics

[Experimental installer](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.7.12-ble) · [Manifest](../web/firmware/0.7.12-ble/manifest.json). Both profiles inherit 0.7.9 and the two earlier BLE experiments on main. The recommended build stays at 0.7.9. Normal update is sufficient.

Two readings on 0.7.11-ble Legacy show the same link. The MTU response reached the driver, which recorded no ACK. The length request (0x14) was still queued after 40.35 s. The stack starts its response timer on enqueue, so 0x22 here does not establish that Windows received the request. The register model reproduces this trace if the controller holds both buffers through 673 events. Releasing the buffer carrying the MTU response lets the driver advance. Physical buffer ownership remains unknown.

Op 58 flag 0x4000 adds page 33 (28 bytes) for the latest peripheral link. The editor displays TXTOG, per-buffer free and software record bits, and the final header lengths (potentially stale on free buffers). The first and last samples use the same pre-service decisions as the driver. Capture stops on the first observed release of a recorded buffer, at 8,192 events or at 65,535 service calls. The event and call counts cover this window only. RX buffer events include repeats and errors. EVTCOUNT-only events had no RX buffer consumed. IRQ45 calls count attempts, while page 32 counts handoffs. No payload, controller writes, RF changes, connection retries or new timers.

On hardware take one Chrome attempt without a competing client. Save the Chrome log and read Bluetooth Diagnostics over USB immediately after the result and 45 s later, before any reconnect. Check the same link number, the Controller block, LL queue and ATT history. Compare DMA fault counters with a pre-attempt snapshot. Phone, Chocolate Plus and real radio contention still need bench verification.

Compared with 0.7.11-ble, static SRAM grows by 56 bytes per profile and XIP by 160/144 bytes (Legacy/Modern). The totals over 0.7.9 are 320 bytes SRAM and 1,468 bytes XIP each. Slot headroom is 16,004/7,852 bytes.

COMPUMULATOR strict at 360 MHz, DMA8, two continuous DI renders per profile produced identical PCM to both baselines with zero gaps, late blocks or overwrites. Peak on the heavier chain was 71.42 µs on both (71.51 on 0.7.11-ble, 67.75/65.25 on 0.7.9). Six preset switches in FIXED and MINIMAL kept at least 44.52 µs slack, down from 47.03. Transition muting affects the exact PCM at switches. The standard DMA16 timing comparison passes against 0.7.9. Against 0.7.11-ble the zero-growth check flags 8.964 to 9.058 µs peak and 1.9625% to 1.9685% CPU0 IRQ. These tests exclude actual radio traffic.

## 0.7.11-ble · Peripheral TX during quiet events

[Experimental installer](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.7.11-ble) · [Manifest](../web/firmware/0.7.11-ble/manifest.json). This build inherits the 0.7.10-ble changes on main. The default remains 0.7.9.

On Legacy, after several Windows attempts, one link ended with 0x16 and the last with a local procedure timeout (0x22). Length exchange had reached 251 octets each way, RX/TX 0x15/0x14, two PDUs handed off and acknowledged, no ATT. The 40 s timeout cannot by itself explain Chrome failing after 2.304 s. There is no one-to-one mapping between that browser log and the two links.

The register model reproduced the last signature with a version exchange, a length response and continuing 60 ms events without further separate RX interrupts. IRQ29 used to be the only TX service. A peripheral feature request (0x0e) queued at event end could wait there until timeout. This order remains a hypothesis on the pedal. IRQ45 can consume RX itself. It now also services outstanding peripheral TX after a received event, reusing the normal hardware buffer and ACK checks. Central mode returns before that path. No new timers or retries.

Op 58 flag 0x2000 enables page 32 with two 14-byte records. The **LL link** lines show elapsed time in 10 ms units (saturates at 655.35 s within the 32-bit microsecond clock period), disconnect origin, last control RX/TX, pending procedures, control queue head, total handoffs, ACKs and handoffs via IRQ45. Counts wrap at 256. Page 31 retains its 102-byte layout. For one attempt, read Bluetooth Diagnostics over USB immediately after the Chrome result and again after 45 seconds without reconnecting. Compare the same link numbers with the Chrome Bluetooth log. Check phone reconnection, Chocolate Plus and BLE IRQ time on hardware.

Against 0.7.10-ble the two profiles add 56 bytes static SRAM each and 256/272 bytes XIP (Legacy/Modern). Remaining app slot space is 16,164/7,996 bytes. Strict 360 MHz DMA8 continuous renders on both loaded chains matched PCM with no late or overwritten blocks or gaps. The heavier peak changed from 72.34/72.22 to 71.51 µs. Six preset switches in FIXED and MINIMAL kept at least 47 µs slack. The standard DMA16 peak remained 8.96 µs. The zero-growth CPU0 IRQ check flags 1.9624650% to 1.9624696% (four additional simulator ticks summed across 750 interrupts). The standard timing checks pass against recommended 0.7.9. These measurements exclude real radio traffic.

## 0.7.10-ble · Windows discovery experiment

[Install the experimental pair](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.7.10-ble) · [Manifest](../web/firmware/0.7.10-ble/manifest.json). Both targets inherit recommended 0.7.9 (`6b4b1cc8fa64`) through main. The earlier BLE fixes and 0.7.6-ble calibration are already present. No RF, access policy, browser connection or timeout changes.

[Windows can connect during uncached discovery](https://learn.microsoft.com/en-us/windows/uwp/devices-sensors/gatt-client). The reported failure in `gatt.connect()` precedes the editor's service lookup. `Unreachable` and an empty protected-request trace leave the earlier LL and ATT exchanges unknown. The register model found Flags `02 01 06` and the incomplete 128-bit BLE MIDI list in ADV_IND, with COMPUTE in SCAN_RSP. An over-the-air capture is still needed to check reception.

On 0.7.9 a full TX ring dropped the MTU reply. A blocked response now waits in existing ATT storage without repeating writes. The model also reproduced a 256/257-byte encrypted LL packet length wrapping to 0/1. This second case requires encryption. The experiment also checks L2CAP lengths before addition, handles characteristic groups and read permissions in Find By Type Value, and closes the parameter procedure on a matching rejection. See Bluetooth Core 6.0 [Vol 3 F §3.4](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-60/out/en/host/attribute-protocol--att-.html), [Vol 3 G §4.4](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-60/out/en/host/generic-attribute-profile--gatt-.html) and [Vol 6 B §5.1.7.2](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-60/out/en/low-energy-controller/link-layer-specification.html). None of these reproductions establishes the cause on Windows.

After one failed attempt, copy the editor connection log before reloading the tab. Read **Bluetooth Diagnostics** over USB before another peripheral link or power cycle. Op 58 flag `0x1000` enables snapshot page 31. The last eight ATT records contain metadata only. Driver means the final fragment reached the controller. LL ACK counts cover the whole link modulo 256. Only a recorded peer termination identifies a remote disconnect with confidence. Save the matching Bluetooth interval from `chrome://device-log`. Check first connection, reconnection, phone and Chocolate Plus separately on hardware.

Both apps add 1,052 bytes XIP and 208 bytes static SRAM. Legacy has 16,420 bytes of slot space left, Modern 8,268. Strict COMPUMULATOR at 360 MHz and DMA8 rendered two loaded chains for 124,800 frames each. Each continuous render matched its 0.7.9 PCM exactly. CPU0 IRQ utilization changed by less than 0.006 percentage points. Peak IRQ on the heavier chain rose from 67.75 to 72.34 µs on Legacy and from 65.25 to 72.22 µs on Modern. Six preset changes in FIXED and MINIMAL left at least 47 µs slack. No late or overwritten blocks or DMA gaps. These audio runs do not measure live radio interrupt latency.

## 0.7.6-ble RF calibration

The [recommended 0.7.6 pair](../web/firmware/0.7.6/manifest.json) ships this calibration for both profiles. The [experimental pair](../web/firmware/0.7.6-ble/manifest.json) was built from [`5b7ae842eaa8`](https://github.com/alexknip-volgastimme/compute-blackbox/commit/5b7ae842eaa8929916c63d4bcd6b2953aa069e59) on main `1b8fdcf4`. The experiment and 0.7.6 use the same calibration implementation. The measurements below compare the original experiment with the 0.7.5 build at `dfcef753285d`.

### Startup and recovery

The [Felucca implementation and license](https://github.com/alexknip-volgastimme/compute-blackbox/blob/experiment/0.7.6-ble/third_party/optimist-ble/README.md) run only during radio preparation between the existing CPU1 checkpoints, with audio drained and BLE interrupts held. The Optimist replay still provides the PLL sequence, power settings and uncalibrated fields. No new work runs in the audio interrupt or on CPU1.

* Read one CRC-checked factory log. Modern uses the preserved copy at `0xbd000`. The stock `0x9f000` sector has been repurposed. Legacy tries the preserved copy first and retains its earlier alternatives. Missing required records prevent radio startup. No calibration writes to Flash.
* Group 7 makes one VCO scan with a 512-probe / 60 ms guard. Validate both comparator directions, monotone thresholds and coverage of divider 121. Use the resulting bank in group 8 and recompute 128 frequency entries. A rejected scan keeps the captured settings and skips loopback.
* After PLL setup, measure the RC filters, TX LO, TX DC, gain and phase, then RX DC at four gain steps. Use the in-memory result for analog and BBP fields, 96 RX table entries and modem C08/C10. Preserve VM106/107/108 and the factory RX IQ values. PA entries 224–255 stay as captured.
* Individual RC and estimator waits are bounded at 5 ms. Stop accepting trim measurements after 1 s. On an unusable signal or failed trim, use VM187 while retaining a valid PLL scan. Invalid TX gains select neutral modem compensation. A stalled timer or BBP/RF-SPI fault takes the existing shutdown and DMA recovery path.
* Bluetooth Diagnostics reuses the retired bisection slots on op 58 page 1 with flag 0x400. Check the VCO table source separately from the trim source, stage times, estimates, filter codes, TX LO, final RX DC step and modem compensation. The editor still reads older reports.

### Evidence and open checks

The native builds use unchanged app slots, loaders and LLFX ABI 1.4. Both baseline applications occupy 264,436 bytes. The Optimist replay expands on the CPU0 user stack once per preparation. The local frame in `bt_radio_prepare` grew from 680 to 6,712 bytes in the Modern disassembly. This excludes nested calls. The reserved stack is unchanged and its high-water mark still needs measurement.

| Profile | App bytes | Flash change | Free slot bytes | FWSC bytes | Static SRAM change |
| --- | ---: | ---: | ---: | ---: | ---: |
| Legacy | 267,600 | +3,164 | 8,688 | 303,941 | −16 |
| Modern | 267,576 | +3,140 | 520 | 303,940 | −16 |

Only the static BLE section shrank, from 16,088 to 16,072 bytes. The effect pool and states, RAM code, data, BSS and retained allocation are unchanged. The packages keep the same padded sizes. The default zero-growth Flash check fails.

Host tests exercised the actual replay against a simulated RF front end, including a known nonzero optimum, rejected measurements, factory fallback and rollback. Run `make m9-ble-test CC=gcc` and `node tests/bluetooth_report.mjs`. Installer checks covered both profiles, including modeled OTA updates and downgrades between 0.7.5 and 0.7.6-ble.

Strict COMPUMULATOR runs used 360 MHz, 48 kHz, 12,000 frames, RED LLAMA v2 → NAM-DUAL → CAB IR short (Atlanta) from the fixed NAM test. All runs stayed at DMA8 with zero late or lost blocks and no diagnostics. CPU columns give percentages over the run. The two peak columns separate the first 128 frames from subsequent playback. Values compare main → experiment.

| Profile / mode | CPU0 IRQ % | CPU1 scheduled % | Initial peak µs | Later peak µs | Minimum slack µs |
| --- | ---: | ---: | ---: | ---: | ---: |
| Legacy FIXED | 55.06 → 51.65 | 58.46 → 61.76 | 98.75 → 95.60 | 103.75 → 103.61 | 61.74 → 62.28 |
| Modern FIXED | 55.06 → 51.65 | 58.46 → 61.76 | 98.75 → 95.60 | 103.75 → 103.61 | 61.77 → 62.51 |
| Legacy MINIMAL | 57.28 → 56.09 | 56.32 → 57.46 | 100.44 → 101.68 | 109.00 → 117.14 | 57.66 → 48.84 |
| Modern MINIMAL | 57.38 → 55.35 | 56.22 → 58.17 | 100.44 → 101.68 | 109.00 → 108.34 | 57.66 → 58.32 |

NAM work distribution changed. Both modes differed by up to four PCM24 counts on identical input. The Legacy SPL2 DMA8 control matched bit for bit. Empty DMA16 also matched on both boards, with IRQ peak rising from 13.92 to 15.17 µs and CPU0 IRQ load from 1.992% to 2.005%. This exceeds the zero-growth timing limit. These runs do not model RF quality or sustained Bluetooth contention.

The wider suite remains red. The Fraktur DMA and silence assertions, effect menu tail assertion, and demo and USB editor label case mismatches also reproduce on main. The EttoreBox runner tried to load a UI sidecar as pad.ui.llfx. Running the 49 DSP modules separately passed. Browser checks needed a separate Chromium run outside the process sandbox.

The final 0.7.6 applications use 267,584 bytes on Legacy and 267,544 on Modern, leaving 8,704 and 552 bytes in their respective slots. The RF host tests and 0.7.5 ↔ 0.7.6 OTA simulations passed for both profiles. The final strict run of RED LLAMA v2 → NAM-DUAL → CAB IR short at 360 MHz stayed at DMA8 with zero diagnostics and 44 samples of impulse latency. Relative to 0.7.5, the FIXED peak fell from 103.75 µs to 102.31 µs on Legacy and 102.40 µs on Modern. In MINIMAL it rose from 109.00 µs to 109.86 µs and 110.69 µs respectively. FIXED rendered identical PCM and MINIMAL differed by up to five PCM24 counts.

Physical qualification of 0.7.6 is still open. Use the [bench procedure](BENCH.md) on both generations. Save the original backup, compare the factory sectors before and after repeated cold/warm starts and role switches, and capture reports including fallback reasons. Check stack usage, advertising, scanning, pairing, reconnect, editor transfers and MIDI under sustained DMA8 playback and USB streaming. Compare range, disconnects, audio dropouts, CPU1 faults and DMA counters against 0.7.5.

## m9-ble-07 Bluetooth menu

Settings → Bluetooth contains the radio switch, the Mode picker and two role-specific submenus. Choose **Device** for a phone or computer that connects to COMPUTE. Choose **Host** for a controller that COMPUTE connects to. Rotate PARA in the Mode picker, then press PARA to apply. Use the usual double press of HOME to cancel. Switching Mode with the radio off stores the choice for the next enable.

In Host Settings, **Scan devices →** opens a list with **Scan again** and **Back**. Press PARA on a controller to store the selection and return to Host Settings. Choose **Connect** to initiate the connection. In Device Settings, **Disconnect** returns the unit to advertising after the link closes. The parent menu keeps its cursor when leaving a submenu.

[Install m9-ble-07](https://alexknip-producer.github.io/compute-blackbox/?version=m9-ble-07) · [Roll back to m9-ble-06](https://alexknip-producer.github.io/compute-blackbox/?version=m9-ble-06)

## m9-ble-06 stability experiment

Android discovered COMPUTE-0C87 on physical m9-ble-05, connected and enumerated the standard BLE MIDI service. That run establishes RF visibility and GATT discovery. End-to-end MIDI and sustained audio on the pedal still need measurement. The owner also saw resets during RF group 14 and after 164 advertising event interrupts. Zero BB END occurred in successful and failed starts.

| Finding | Consequence for m9-ble-06 |
| --- | --- |
| Warm boot used the ordinary stop path, which sampled the low DMA arena after restart and overwrote the last guard sample. | The three unexpected words in the old E13 report cannot establish when memory changed. The new report freezes the retained samples before rollback and shows the raw boot and post-rollback words separately. |
| Advertising IRQ29 could busy-wait up to 600 µs. A DMA8 period at 48 kHz is about 167 µs. | IRQ29 consumes a buffer marked complete. The event interrupt handles content-only buffers at packet end. No radio timeout was extended. |
| A CPU0 fatal exception with CPU1 online can set the same retained BAR used for genuine CPU1 retirement. A same-build warm boot respects it. A foot press could repeatedly target a CPU1-dependent preset that the engine rejected. | CPU1 and fatal records now include PC/SP, fault registers, mailbox and BAR. Another foot press can advance past a refused slot while the current sound stays selected. The M9-05 report contains insufficient evidence to attribute its CPU1 outage or either reset to a particular exception, watchdog, register or DMA write. |

**CPU1 and Flash.** An explicit role transition drains audio, waits for outstanding work, then sends a nonce to the existing CPU1 dispatcher. Both the probe and dispatcher execute from SRAM. With ALNK stopped there is no audio job producer while the RF initializer reads factory VM and ramps the crystal. A second mailbox round trip verifies CPU1 before reopening the original DMA. A timeout, mismatch, CPU1 exception or existing BAR prevents successful enable. Retirement protections and the existing audio recovery at the requested DMA remain in force. Raw Flash operations already mask CPU0 IRQs around their RAM-resident XIP-off section. The normal Bluetooth preferences journal retains its existing format. No new periodic work runs while Bluetooth is OFF.

**Radio.** Group 14 records the substep and actual MMIO destination before the clock, BTEN, C40/C78, BRCON, PLL pointer, AGC and final analog writes. Warm rollback masks both vectors and restores access to the acquired clock domain before peripheral cleanup. The VCO algorithm, divider range, analog constants and captured/calibrated LUT policy follow m9-ble-05. The report names the rejected bank, divider, last raw comparator and rejection condition. PLL, BASE, memory bounds, descriptor validation and guards still gate advertising. Zero BB END remains an experimental exception.

IRQ45/29 run at priority 1 and ALNK at 3. The trace records entry before ACK, service after ACK, maximum completed handler duration in TIMER4 ticks, link state and sampled pending flags. The active monitor checks connection progress using completed events from column 3. The separate IRQ45-in-connection count also includes zero and duplicate column readings. An implausible burst above 64 interrupts per millisecond quiesces the radio. Link-stop waits retain their existing bounds. Their worst-case impact on physical DMA8 audio remains a bench question.

**Panel and editor.** Settings → Bluetooth opens a role chooser. Entering Peripheral or Central preserves the active role. The switch in the chosen submenu performs the transition. Central exposes scan results, device selection, connect, disconnect, auto reconnect and forget. A failed enable leaves its submenu visible. Diagnostics in the USB editor offers Bluetooth, CPU1 and full reports under the existing MIDI session lock. Command 58 page 1 freezes a manual transaction. Capability bit 3 enables pages 3–8 for the session trace, live CPU, retained radio, retained trace, retained CPU and rollback respectively. Copy Report copies the displayed text. The retained CPU data is the last published checkpoint at a transition, active health check, retirement or fatal exception. A watchdog can reset between checkpoints.

**Software verification.** The native COMPUTE driver test runs two complete peripheral sessions against modeled DMA buffers. It exercises early RX, packet end, connection IRQs, ATT subscription, MIDI Write Command carrying Program Change and CC, peer termination and re-advertising. Tests also cover Central scanning, role changes, CPU1 refusal, a failed post-RF handshake, IRQ storms, descriptor and guard faults, interrupted rollback and stale DMA memory across warm boot. Optimist's host driver and ATT suites were also run against COMPUTE's vendored stack, including simulated discovery, reads, notifications, loss, timeout and master operation. The peripheral test fixture delivered the advertising event interrupt after its early RX interrupt. These are software models.

The packaged-image tests at fixed DMA8 and DMA16 verified the panel path, an empty-VM refusal, CPU1 online, completed mailbox probes, restored PCM and all eight frozen USB pages. Separate serial, Wet Lane and split-CAB tests exercised USB MIDI and the editor on the packaged image. Chromium with a simulated USB session verified manual read, transport locking and clipboard copy.

The USB service now dispatches manual BLE reports to a separate function so unrelated commands retain their existing reply buffer and stack frame. BLE-specific transition and panel state lives outside the normal audio BSS. A development image had declined USB playback on the six-effect Minimal route at 44.1 kHz with the radio off. After isolation, the same packaged-image scenario opened both directions at DMA8 and transferred all 250 packets each way, with unchanged admission limits.

The DMA8 refusal scenario also passed with the Wet Lane fixture and both USB Audio endpoints streaming. The simulator completed CPU1 jobs after the transition and reported zero wet misses. The linker map places the 604-byte request buffer outside the radio reset arena. Retained SRAM occupies 0x3CA8 of the 0x3D50-byte NOINIT reservation. These are build sizes. The IRQ timing in the report is for measurement on the pedal.

**NAM regression detail.** The compiled NAM golden-reference scenarios passed at fixed DMA8 and Minimal with an emulated ESR of −92.63 dB. The strict live-add scenario flagged masked DMA completions during the intentional NOR/activation transition. An identical run with the published m9-ble-05 image produced the same 25 masked completions and first diagnostic at frame 704. Both images ended at DMA8 with CPU1 online, zero NAM misses, zero late blocks and zero overwritten blocks. Live-add remains a failing strict regression on both images.

**Black Box acceptance.** Start on a known working preset. Read a full report before enabling Peripheral. With Android, discover the MIDI service, subscribe to notifications and exchange a known PC and CC in both directions. Disconnect, reconnect, disable, then repeat. Switch explicitly to Central and scan for a known MIDI controller. At fixed DMA8 and DMA16, exercise presets and scenes from the pedal, Wet Lane, NAM Layer Split, Long CAB and USB Audio during those transitions. Record any audio dropout. If the pedal restarts, copy the full report before another attempt. The pre-fault guards and their sample index, CPU1 BAR and retirement reason, fatal PC/SP, reset source, group-14 address and IRQ progress distinguish the next investigation. Hardware acceptance remains pending.

[Install m9-ble-06](https://alexknip-producer.github.io/compute-blackbox/?version=m9-ble-06) · [Roll back to m9-ble-05](https://alexknip-producer.github.io/compute-blackbox/?version=m9-ble-05) · [USB editor](https://alexknip-producer.github.io/compute-blackbox/editor.html)

**m9-ble-05** is the opt-in Black Box advertising experiment based on m9-ble-04. [Install m9-ble-05](https://alexknip-producer.github.io/compute-blackbox/?version=m9-ble-05) · [Roll back to m9-ble-04](https://alexknip-producer.github.io/compute-blackbox/?version=m9-ble-04)

## m9-ble-05 bench procedure

1. Set fixed DMA8 and connect the USB editor. Start an active BLE scan on a separate device before enabling Peripheral on the Black Box. Leave the USB session connected.
2. Enable Bluetooth once. After two seconds use **Diagnostics → Read Bluetooth Diagnostic → Copy Report**. Repeat the manual read a few seconds later. Expect the advertising start count to be positive, IRQ45 and advertising event counts to advance and the three guard words to match. IRQ29 can stay at zero without an incoming packet.
3. Save the scanner's advertising or scan-response data, the COMPUTE name, address and RSSI alongside the report. An LCD state, an issued start or an IRQ establishes only local progress. Check that the instrument and USB audio recover at the original DMA size after enable, stop and fault rollback. Repeat at DMA16. [USB editor](https://alexknip-producer.github.io/compute-blackbox/editor.html)

**Basis for the exception.** On physical m9-ble-04 the owner observed E11 at stage 19/group 15 with T34=0x0901, correct PLL and BASE, intact guards, and zero END immediately after writing and before starting. The VM at 0xBD000 supplied all four trims. The fixed-divider probes were 31 LOW, 47 LOW, 55 LOW, 59 HIGH, 57 LOW and 58 LOW. The m9-ble-05 experimental package enables the zero-END exception. A nonzero wrong value at either startup read is fatal. The driver still writes the exclusive END. Write-only behaviour remains a hypothesis.

**DMA and rollback.** In this link map BB occupies `[0x01C04004, 0x01C045E8)`. A new guard separates BB from the 972-byte PLL table at `0x01C045EC`. Guards are `0x94BDE712` at the head and middle and `0x6B4218ED` at the tail. Before arming a link the driver verifies PLL/BASE/END, all eight instance entries, the four exact RX/TX offsets and the RX limit of 255 bytes. Each RX buffer has 264 payload bytes, each TX buffer 256, after its 20-byte software header. The fixed allocation and 15-bit instance offset are checked before use. The captured RF program writes Wi-Fi frame-DMA control/status only. It submits no TX/RX transfer address or length at 0x30F10–0x30F1C.

The active foreground service checks guards and checks the register window and descriptors every 20 ms. BLE IRQ entry also checks guards. A detected error disables the engine and its interrupts immediately, preserves the snapshot and returns to OFF through the existing rollback. TIMER5 tracks event progress independently of the radio's TIMER4. Advertising has a 1.1 s no-event timeout, sampled every 20 ms. Connections use three negotiated intervals plus 500 ms. A CPU or MMIO hard hang still relies on watchdog reset and the existing retained fault. The BLE health monitor runs only while Bluetooth is on.

**Calibration.** V23's RF startup at `0x0205F244` passes divider 121 to its bank calibration. The V23 coarse scan probes centre and endpoints of successive 16-bank windows across 0–127 at divider 73. The fine scan computes thresholds for 47 banks using dividers 73–171. This build uses the measured table only after a coarse transition, monotone thresholds spanning the operating divider, and both comparator polarities. It declines a table that would wrap the bank field. TIMER4 bounds each settle, the overall scan has a 512-probe and 60 ms budget checked before each probe, and an independent iteration bound catches a stopped timer. A flat, ambiguous, incomplete or timed-out table falls back to the captured LUT. A stopped timer, transport error or incomplete LUT write stops startup.

In the 512-word Optimist RF program, exactly 128 command-0xD words use the measured bank in bits [15:9]. Their actual dividers span 80–166. Other fields, including other factory-dependent LUT fields, retain the captured values. Group 8 writes analog controls again, so the final bank/divider are latched after LUT programming. The reference-dependent edge and settle delays are estimates from V23's clock-scaled loops. Black Box measurements still need to establish RF visibility and suitability of the bank mapping. [Calibration implementation](../firmware/ble/vco_calibration.h) · [Pocket Onyx reference](https://github.com/28spawn/Pocket-Onyx/blob/d9dc07590eacd2bd66a66b56670598f3f62e2eda/custom-fw/src/board/ble_radio.c#L315)

**Diagnostics and validation.** Command 58 retains offsets 0 and 1. Bit 2 of the sample flags announces offset 2, a snapshot frozen by offset 1 and read under the same token and USB lock. It reports start commands, advertising event IRQs, IRQ45/29, connection events, sampled guards, fault, calibration status, completed thresholds, divider/bank, elapsed time and LUT source. No USB polling is added. Native tests exercise zero and nonzero END, pointer and guard corruption, missing event IRQs, measured and fallback LUTs and a stopped timer. Packaged-image DMA8/16 regressions use an empty simulated VM and check audio recovery and all three diagnostic replies. Physical active-radio audio timing and over-the-air discovery are pending.

## m9-ble-04 baseband and VCO investigation

The supplied **physical m9-ble-02** report stopped at stage 19, group 15, E11. VM sector `0x000BD000` provided all four trims. PLL and BASE matched before the END comparison failed. The expected exclusive END was `0x01C045E8`, the observed value was zero. `0x00BBD001` is the encoded last RF/BBP operation. The failing MMIO address is `0x0002FCBC`. Six comparator probes ended at band 58 with `0x00020081` (low).

**Baseband.** The vendor BlackBox_023 image writes BLE enable, CON=1 and **T34=0x0901** starting at XIP `0x020602B0`. It zeroes an allocation of `0xE7E` bytes, writes its base to `0x2FC84` and its exclusive end to `0x2FCBC` (stores at `0x02060324` and `0x0206032A`), then configures the buffers and IRQs. There is no END comparison in this sequence. The AC791N controller's `le_hw_init` also writes a byte address plus allocation length. Optimist's FM-1 V15 boot trace shows BASE/END `0x01C26480/0x01C272E2` and T34=0x0A01. COMPUTE now uses the Black Box T34 value. Its BB object is word-aligned, its offsets fit in 16 bits and its exclusive end coincides with the start of the distinct PLL table. Factory examples accept a halfword boundary for END. There is no evidence for rounding up into the PLL table. [BlackBox_023 vendor package](https://yms-file-store.oss-cn-hongkong.aliyuncs.com/software/firmware/BlackBox.fwsc) · [AC791N controller](https://github.com/isod89/openpocket/blob/995c84b5df53aace5d83478e66e85b37d0fa4372/third_party/jieli-ble/btctrler/RF_ble.c.bc) · [Optimist V15 trace](https://github.com/w0ts/optimist/blob/0aa4a2116330931edfe1be3dfe4077bbf44bbe97/docs/ble-traces/v15-boot-ble-mmio.txt#L127)

**Readback and rollback.** Capture END after the store and a core sync, then sample PLL, BASE, END, T34 and both guards after baseband setup, before link start and IRQ unmask. A transient first sample is a warning if the final checks pass. A final mismatch still returns to OFF. The vendor image inspected has SHA-256 `67b087c9bd2aae98f09d63d70a6ab7fbe54826c4389b0dc874a4f183ab84415c`. The stock writes and a successful CPU-side bounds check cannot establish what the Black Box DMA engine latched. Guard values at startup can only show corruption that already happened. Write-only semantics and the cause of the owner's zero remain open.

**RF.** Optimist bisects bands 0–63 at a captured fine code. Comparator bit 17 requests a higher band, bit 18 a lower band, neither marks an in-range sample. Both asserted now end the diagnostic search with no lock. Every probe retains its band and raw word. V23 at `0x0207F590` selects command 1 by replacing the upper nibble at `0x11968`, then pulses `0x11978` eight times. The old OR could preserve stale command bits. This build follows V23. The user's last comparator alone cannot distinguish settling time, an in-between threshold, or range error. No stale nibble was measured on the reported unit.

V23's calibration at `0x0203DB26` probes coarse triples across the seven-bit band field, then sweeps the fine divider per bank. Its latch routine at `0x0203DA4C` scales its delay loops with clock settings. Pocket Onyx uses that style of bank table to patch RF LUT command 0xD, entries 0–127, bank bits [15:9]. Its reported working delays are board-specific. COMPUTE retains Optimist's nominal 2 µs edge / 50 µs settle and captured final band and LUT. The search result is diagnostic only. Even a successful probe at one frequency cannot supply a per-channel calibration table. The LUT and timings still need validation on Black Box. [Pocket Onyx calibration and LUT](https://github.com/28spawn/Pocket-Onyx/blob/d9dc07590eacd2bd66a66b56670598f3f62e2eda/custom-fw/src/board/ble_radio.c#L315) · [Optimist RF HAL](../third_party/optimist-ble/hal/fm1_ble_rf.h)

**On the pedal.** Set fixed DMA8, connect the USB editor, enable Bluetooth once in Peripheral mode and open **Diagnostics → Read Bluetooth Diagnostic → Copy Report** before retrying or cycling power. Reading uses the existing USB MIDI session and editor lock. It returns the retained startup snapshot on request, including while OFF. Check that USB and audio recover at the original DMA size. If the pedal reaches Advertising, run an **active** BLE scan and record the displayed COMPUTE name, address, advertising/scan-response data and RSSI. A live scanner result is needed to establish radio visibility. Repeat at DMA16. With E11, record both END samples, PLL, BASE, T34 and guards. With a VCO warning, retain every probe. [Open USB editor](https://alexknip-producer.github.io/compute-blackbox/editor.html)

SysEx command 58 offset 0 retains the 14-word m9-ble-02 response. Offset 1 returns that prefix plus 20 little-endian words in one reply. The extension contains sample-valid flags (bit 0 immediate, bit 1 pre-start), expected PLL/BASE/END, immediate END, final PLL/BASE/END, head/tail guards, two packed band words (one byte per probe, low byte first), final T34 and seven raw comparator words. The CLI and editor fall back to the legacy report when the device rejects offset 1. Capturing touches only radio startup. Reading diagnostics does not start the radio or schedule polling.

The packaged m9-ble-04 passed the strict DMA8 and DMA16 startup scenarios (104,000 simulated audio frames each, empty VM, menu re-entry, legacy and extended USB reports), host RF fault injection and warm rollback, and package CRC/identity checks. Chromium exercised manual read and clipboard copy with simulated USB. These checks do not measure analog RF lock, advertising or interrupt margin on silicon.

## Startup diagnostics in m9-ble-02

Opening Settings → Bluetooth with the switch OFF reads the menu state and the last diagnostic. Pushing the switch parks audio and CPU1 during factory VM reads and the RF crystal ramp, then resumes the previous DMA configuration. Expect an audible pause during this operation. The driver releases the shared clock gates before programming the front end, checks the PLL and baseband DMA register readbacks and checks guard words around the DMA buffers. On failure it releases the hardware acquired so far and returns to OFF.

The LCD shows the error, initialization stage and RF group. With the pedal connected over USB, run `npm ci --prefix tools` once, then `node tools/ble-diag.mjs` from the checkout. This read-only SysEx query also reports the operation, register address, factory sector, trim mask, expected/read-back values and VCO scan result. Record the LCD and USB report before another enable attempt. A warm watchdog restart during a radio session retains the last stage in SRAM and boots with Bluetooth OFF. Power loss may erase the report.

| LCD code | What to check |
| --- | --- |
| E01 / E02 / E03 | Missing factory trims, raw VM read error, or factory record 187 checksum |
| E04 / E05 / E06 / E07 | Shared RF clock gates, BBP timeout, RF SPI timeout, or RF program opcode |
| E08 / E09 / E10 / E11 / E12 | DMA region or guards, PLL table address, baseband start address, end address, or engine enable bits |
| E13 / E14 | Reset during an active radio session, or audio pause/resume failure |

On the affected unit, enter and leave Bluetooth Settings repeatedly while OFF. Enable once with audio passing. If it fails, check audio and USB MIDI, record the diagnostic, leave with a double HOME tap and reopen the menu. It should show OFF and the same error until the next attempt. Repeat at fixed DMA8 and DMA16. RF lock, a working MIDI link and the cause of the original m9-ble-01 failure require measurements from the pedal.

## Pedal controls

Open **Settings → Bluetooth**. Set Bluetooth ON/OFF, choose Device or Host under **Mode**, and open **Settings** for that role. Turn PARA to select rows and press it to act. Double-tap HOME to go back.

- **Device** shows the advertised name and connection status. Connect from a BLE MIDI host. **Disconnect** appears when a link is active. The status shows **Connected** once MIDI is ready.
- **Host** shows the selected controller and its current status above the actions. **Scan devices** lists discovered controllers and the result count. The first result is highlighted automatically. Turn PARA to select a controller, or press it to connect and return to Host Settings. Hold PARA to rescan. Double-tap HOME to leave the scan.
- **Connect** uses the remembered controller. **Cancel** stops an attempt. **Disconnect** ends a connection and suspends automatic reconnection until the next manual Connect or Bluetooth restart. **Forget device** clears the saved controller and its pairing data. While pairing, the display shows the PIN when the controller requests one. A failed manual attempt shows the reason and offers a retry.
- A newly selected controller is remembered when its MIDI connection becomes ready. Role, enable state, saved controller and auto-reconnect are global and survive reboot. SMP keys are kept for the active radio session. Leaving the menus or switching presets and scenes keeps the BLE connection. A reset during a BLE session next boots with Bluetooth OFF.
- Use USB for the editor and firmware updates. M9 uses one BLE MIDI port.

Explicit saves in Bluetooth settings use the existing global NOR preferences pause. Configure them before measuring uninterrupted audio. The Bluetooth settings journal occupies spare bytes of the panel preferences sector at 0x9A000. Panel changes in M9 preserve the latest Bluetooth record. The standalone M8 firmware can rewrite the panel sector in its old format.

## Image and memory

Build with `make m9-ble`. Use `make m8` for the BLE-free image. The build uses the pinned [Optimist sources and notices](../third_party/optimist-ble/README.md).

| Measured from the linked image | M8 baseline | m9-ble-01 | m9-ble-02 |
| --- | ---: | ---: | ---: |
| App Flash bytes | 167,768 | 212,396 | 214,824 |
| Lower SRAM `.ble` | 0 | 8,152 | 7,928 |
| Main SRAM `.bss` bytes | 98,088 | 98,088 | 98,088 |
| Main SRAM `.data` bytes | 168 | 172 | 172 |
| RAM code bytes | 3,460 | 3,496 | 3,496 |
| Upper SRAM `.noinit` bytes | 14,356 | 14,360 | 14,684 |

Compared with m9-ble-01, m9-ble-02 adds 2,428 bytes of app Flash and 100 bytes across linked SRAM sections. The 239,424-byte app slot has 24,600 bytes free. Menu state and reset diagnostics reside in upper SRAM. The baseband control block and buffers use 1,508 bytes at 0x01C04004. The 972-byte PLL table begins at 0x01C045E8. The linker allocates BLERAM in `[0x01C04000, 0x01C07F00)`. Its used section ends at 0x01C05EF8. The SPL update header at `0x01C02000`, entry debug scratch at `0x01C07F00` and RAM loader at `0x01C0A800` lie outside it. The loader matches the M8 binary. Radio startup checks baseband and PLL register readback before enabling its IRQs. The driver requires valid unit RF calibration from factory VM.

DSPPOOL, Flash library, preset slots and module size limit retain their bounds. The RF startup burst must execute inside the existing guarded RAM code window. Its placement and alignment consume 32 bytes of the dynamic executable LLFX arena. Radio IRQ 29/45 run on CPU0 at priority 1, below TIMER5 at 2 and ALNK at 3. OFF masks both lines, stops the link and disables the baseband. No radio polling runs in OFF. CPU1 continues to run the existing DSP and ASRC jobs.

## Hardware acceptance

1. Cold-boot M9 with Bluetooth OFF. Check clean 48 kHz audio, both USB audio directions, USB MIDI/editor and ordinary USB update discovery. Record an OFF baseline at FIXED DMA16 and DMA8 with parameter edits, MIDI Clock and representative presets.
2. With the instrument quiet, enable Peripheral. Test Chocolate Plus (H) and a BLE-MIDI host. In Central, test a regular Chocolate in MIDI mode. Check Learn, scene CC, PC, LLFX MIDI IN/OUT and BIDIRECTIONAL MIDI including BLE Clock. Switch presets and scenes while connected. Turn the controller off and back on, test manual disconnect, then Forget and rescan.
3. At both fixed DMA sizes repeat with USB duplex, the USB editor, a MIDI burst and Wet Lane delay, Long CAB and NAM. Log max IRQ time, actual DMA size, run faults, missed CPU1 jobs, USB XRUNs and audible gaps. Include radio scan, connection, timeout, settings save and turning the radio OFF. A muted NOR save is an explicit setting operation. Assess uninterrupted streaming with settings held constant.
4. Verify a warm reset from an active session leaves Bluetooth OFF with USB available. Cold-boot after normal shutdown and check the remembered role, device and retry setting. If the panel reports missing RF calibration or radio failure, record the board revision and USB build ID. Compare against the OFF run before claiming any BLE latency budget.

Run `make m9-ble-test` for injected RF/MMIO failures and warm reset. Run `python3 tests/ble_startup.py build/m9-ble-04/*.fwsc 8` and repeat with `16` to exercise panel input, an empty factory VM, audio before and after the failure, menu re-entry and the exact USB diagnostic in the packaged firmware.

Software validation covers BLE transport queues, sender timestamp wrap, overflow and the Chocolate advertisement fallback. The host model covers USB Audio, MIDI Router, Wet Lane, Long CAB and NAM admission. The actual Black Box radio, links and DMA timing with BLE active await hardware acceptance.
