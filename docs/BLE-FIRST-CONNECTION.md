# Bluetooth first connection · 0.5.0-blefix

[Experimental installer](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.5.0-blefix) · [Editor](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html) · [Regular installer](https://alexknip-volgastimme.github.io/compute-blackbox/) · [Firmware source](https://github.com/alexknip-volgastimme/compute-blackbox/tree/27c3c0123f5bb46a39abbe9e3390a986e1b67d63)

The regular pair remains 0.5.0-mastereq-fft. Check the offered version before installing over USB. Use the regular installer to go back. Both pairs use LIB4, LLFX ABI 1.4 and the existing 974/975 protocols. The new editor can also be tested first with the regular firmware.

## Pedal acceptance

1. Use Bluetooth **Device** mode. In the [HTTPS editor](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html), choose Bluetooth and press Connect once. Select COMPUTE, accept the OS prompt when offered and allow editor access on the pedal. Wait for Ready and check the displayed state. Note phone, OS, browser and pedal profile.
2. Count 20 consecutive successes in total, including fresh pairing, pedal cold starts and reconnection with the radio still on. Include a cold start with a saved phone bond. Record failures before clearing anything. Count a second physical connection separately, even if automatic. A replay with the same serial on the same connection is a single connection.
3. Before reload, copy **Settings → Diagnostics → Bluetooth Connection Log → Copy log**. This bounded log lives in the tab. No upload is performed. A browser may omit the radio disconnect reason. If an operation never settles, copy the log before reloading.
4. Without rebooting, switch the editor to USB, connect and use **Settings → Diagnostics → Bluetooth Diagnostics → Read & Copy**. Capture promptly. The current and previous peripheral links are available even if Bluetooth setup failed. The optional op 58 page 29 uses capability bit 512 and contains two 16-byte summaries, never keys. The first protected opcode/handle identifies a direct read or CCCD request. For ATT 0x05, compare requested, deferred, queued and last drained to driver. Only a radio capture can prove reception at the phone. Check SMP pairing, peer failure, encryption, key missing, new/reused bond, CCCD and disconnect code alongside the browser phases.
5. The pedal retains a single peripheral bond in radio RAM. A phone may still have the key after a restart. If key missing is reported and the OS does not offer pairing, forget COMPUTE in system Bluetooth settings and pair again. Record this as a failed trial. A stale key never grants access.

## Findings and scope

The initial Android timeout after 94e3949 remains unconfirmed on hardware. In the original code all direct editor ATT requests waited for foreground polling and space for an entire MTU. WL82 loads TX at the end of RX and its TX kick is empty. The new five-byte authentication error can enter the TX ring during RX. A busy ring retains the rejection determined at receipt until the LL accepts it, including across an encryption transition. Discovery and normal editor processing remain deferred. A second reproduced race allowed LL length or feature negotiation during startup encryption because the LL pause only blocked data. Those local procedures now wait. Matching an existing key restores subscription and trust only once encryption succeeds.

The editor reads protected status before subscribing if readable. The OS may pair earlier or during CCCD access. There is one GATT connect per click. A completed transient discovery failure or lost read-only response can be retried once on that link. Response replay keeps the serial and bytes. A pending native operation and the disconnect event must finish before the next connection. There is no automatic replay of edits or retry on explicit refusal. The browser cannot inspect keys or force a system pairing dialog.

The actual pi32v2 preprocessor reports BLE_CENTRAL=1, BLE_LL_ENC=1, BLE_SMP_LEGACY=1, BLE_SMP_SEC_REQ=0 and BLE_MIDI_NEED_ENC=0. [Optimist](https://github.com/w0ts/optimist/tree/9e21ff415238ae8779f47432761e4a5821aaa5b8/firmware/src/ble) still matches the pinned SMP, LL and configuration files. [FM-1 Base](https://github.com/charlesvestal/fm1-base/tree/d5f4cb5ef63c5c305a91449e3a8a479a3b99dd27/bt/ble) also defaults to no proactive security request, sends authentication errors directly and lacks this LL guard. Neither implements the COMPUTE mailbox. No stack update was made.

## Apple and browser limits

[Chrome's GATT API](https://developer.chrome.com/docs/capabilities/bluetooth) provides discovery, reads, writes and notifications on Android, Windows and macOS. Check the actual [Web Bluetooth](https://developer.mozilla.org/en-US/docs/Web/API/Bluetooth/requestDevice) and [Web MIDI](https://developer.mozilla.org/en-US/docs/Web/API/Navigator/requestMIDIAccess) permissions in Chrome or Edge. On macOS allow Bluetooth for the browser or MIDI with SysEx for USB. Safari alone provides neither API. [Bluefy](https://apps.apple.com/app/id1492822055) and [beacio for Safari](https://beacio.com/docs.html) provide Web Bluetooth routes on iOS/iPadOS. See [setup](../README.md#connecting-the-editor). Keep the page in front. Their API claims do not establish protected read retry, CCCD restoration or notification delivery on this pedal. The editor uses feature detection and supports the older writeValue method on the write-with-response characteristic.

[Apple Accessory Design Guidelines](https://developer.apple.com/accessories/Accessory-Design-Guidelines.pdf), sections 57.6 and 57.9–10, advise open discovery and rejection of protected access before requesting pairing. Unsolicited Security Request could affect Windows and MIDI-only sessions. It stays off. The preferred 15–30 ms interval and zero latency fit the guidelines. The 1 s preferred supervision timeout falls outside the current 6–18 s recommendation. The fast update request is tied to MIDI subscription, not the editor handshake. Leave timing unchanged pending measurements. Durable bond storage and deletion across power cycles would require a separate design. Apple hardware qualification remains open.

## Evidence

Against main 48e7c89, app size went from 257048 to 257644 bytes on both targets. Legacy and Modern have 18644 and 10452 bytes free respectively. BLE SRAM increased by 64 bytes to 15736 for event snapshots and USB reporting. Other SRAM sections and package sizes were unchanged. The default zero-growth memory check flags these costs. No periodic instrumentation, IRQ priority, clock, DSP or DMA policy changes.

Strict COMPUMULATOR at DMA16, 12000 frames, yielded identical PCM and 32-frame impulse latency with no gaps, late, overwritten or masked blocks. CPU0 firmware stayed at 5% in both profiles.

| Profile | CPU0 IRQ % | CPU1 scheduled % | Peak IRQ µs | Minimum slack µs |
|---|---|---|---|---|
| Legacy | 1.976 → 1.968 | 1.934 → 1.932 | 13.94 → 13.85 | 319.39 → 319.48 |
| Modern | 1.961 → 1.968 | 1.934 → 1.932 | 16.35 → 13.85 | 316.54 → 319.46 |

These short renders do not measure physical RF contention or analog latency. Legacy DMA admission, bypass, topology, MINIMAL/FIXED release, sustained recovery and USB MIDI scenarios passed. The register model exercises real RX handling and TX buffer contents. Chromium uses a simulated MTU-23 peer. OTA tests use synthetic NOR. The wider selector still reports the memory deltas, the experiment header differing from the regular installer default, and baseline failures in TNMSCHN catalog expectations, QUADRAMASCHINE version and host Master EQ preference definitions. The installer check passes on the publication tree with the separate link-only pair.

Reproduce on the firmware branch with `make m9-ble-test CC=gcc`, then `python3 tools/stage_firmware.py --experiment` and `python3 tools/stage_firmware.py --experiment --check` in a clean checkout before importing the staged pair and catalog entry into the distribution. On main run `python3 tests/wireless_editor_browser.py`, `node tests/bluetooth_report.mjs`, `node tests/installer.mjs` and `node tests/agent_packages.mjs`.
