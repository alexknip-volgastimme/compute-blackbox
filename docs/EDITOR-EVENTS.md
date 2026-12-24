# Editor event synchronization v1

The pedal publishes a revision notification when the live state changes. The editor uses it to read the current state and the selected slot. Browser edits still use the existing revision-checked incremental commands. The protocol works over the existing USB SysEx and Bluetooth Editor GATT transports.

## Wire format

All multibyte fields are little-endian. Existing transaction headers, acknowledgements and errors apply.

| Message | Payload |
| --- | --- |
| Capabilities, op 9 | Bit 0 of payload byte 6 advertises v1. A response without this byte uses polling. |
| Subscribe, op 59 index 0 | Version `1:u8`, subscription token `u32`. Acknowledge with no payload. A nonzero token starts or renews a six-second lease. Zero releases the lease. A new token starts a new sequence. |
| Counters, op 59 index 1 | Empty request. Reply contains three `u32` counters since boot for that transport: emitted, superseded while queued, deferred by transport backpressure. |
| Notification | Version `1:u8`, token `u32`, sequence `u16`, revision `u32`. Sequence starts at 1 and wraps through 0. Revision is an opaque state fingerprint. |

USB uses message type `0x4a` with the standard COMPUTE seven-bit SysEx packing and checksum. The complete MIDI message is 23 bytes (eight USB-MIDI packets). Bluetooth uses a notification on the Editor IO characteristic with serial 0, offset 0, total 11, and the 11-byte payload. The characteristic value is 17 bytes and fits at ATT MTU 23. Bluetooth requires the existing encrypted and authorized editor session.

## Sound Editor control descriptions in 0.8.0-alpha

The incremental USB and Bluetooth paths use the module ID from the selected slot in ED_STATE and the CRC32 returned by ED_SLOT mode 3. The loader reads that CRC from the final four little-endian bytes of the validated LLFX. The CRC in the reply is independent of the value signature. Replacing a binary under the same ID and version changes the lookup key.

The web publisher runs `node tools/llfx-distribution.mjs --refresh`. It validates each catalog image, uses the shared LLFX decoder and the Demo wire adapter to run the production mode 4 reader, and writes [controls.json](../web/modules/controls.json). The browser starts a conditional HTTP fetch alongside the catalog. Pedal synchronization never waits for it. A cold read can fall back to the pedal if the file is still in flight. Increment the key format in [control-cache.js](../web/control-cache.js) when changing the projection.

The editor checks session memory, local storage and the published index in order. The key contains the format, ID and CRC32. A separate checksum covers the key and projected fields. The browser checks parameter count and UI capabilities. A miss uses revision-checked modes 4/5 and ED_CHOICES, including for private and archived modules. Successful static reads can persist for up to 64 modules and 24,576 characters per entry. Demo uses session memory only. Non-incremental peers keep their existing direct reads.

Mode 3 supplies current values, maximums, visibility and writability for up to 24 controls per page. Only the current session retains live samples, scoped by slot, ID, preset, scene, library and state revision. MIDI Settings resolves mapped slots when visible and shares confirmed reads with Sound. The pedal still supplies assignments, IR directory, NAM models, scenes and telemetry.

### Reproduce the comparison

With the register model from `make spl2-test`, run `MENU_MODEL=build/host/spl2 node tests/demo_editor.mjs`. This compares every published definition with the firmware's ED_SLOT and ED_CHOICES replies. The 118-module snapshot produced 247,595 bytes of JSON, 33,144 bytes with `gzip -9c`. Counts cover opening a slot with an empty session cache and contextual reads. Byte counts include requests and responses with six bytes of framing per 14 payload bytes at ATT MTU 23. They exclude radio overhead, retransmissions, connection setup, state, and resource transfers.

| Effect | Requests before → after | GATT bytes before → after |
| --- | ---: | ---: |
| POLY24 | 124 → 2 | 20,456 → 351 |
| SPEKTRALMASCHINE | 27 → 1 | 4,219 → 170 |
| SCHWARZLOCH | 49 → 1 | 7,981 → 139 |
| QUADRAMASCHINE | 303 → 2 | 49,933 → 398 |
| PITSCHMASCHINE | 46 → 2 | 7,227 → 377 |
| NAM | 17 → 1 | 2,279 → 102 |
| CABINET | 8 → 1 | 1,256 → 139 |
| CAB IR | 5 → 1 | 562 → 91 |

No new firmware command or ABI is required. Cold connection still reads FX_LIST and IR_LIST in groups of four, plus preset names and colors. A full 118-effect directory takes 30 serial FX_LIST requests. Before changing the protocol, measure those reads separately from pairing and authorization on a physical pedal. A future revision could advertise a compact directory keyed by library revision with ID and installed CRC32. That would let MIDI Settings identify unopened packages before reading live constraints. Retain mode 3 for dynamic fields and validate the slot and revision on writes.

## Global panel controls in 0.7.4

Op 35 index 11 takes the same revision and returns 86 bytes. Bytes 0–82 match index 9. Byte 83 is Default Page, 84 is LIVE FSW (0 Scenes, 1 Presets, 2 Presets if Ext, 3 Scenes if Ext), 85 is Recall Scene (0 Always A, 1 Last Used). Op 38 index 33 accepts fields 0, 1 and 2 in that order. The existing editor revision covers all three settings. Request index 10 for 0.7.3 and index 9 for earlier supported MIDI versions. Index 10 reports zero for conditional modes.

The MID1 record retains its 24-byte size and CRC. Offsets 12 and 16 store LIVE FSW and Recall Scene as little-endian 32-bit words. Old padding decodes as zero. LIB5 backups carry optional `liveFsw` and `recallScene`. Restore checks compatibility before clearing storage and applies the options before recalling a preset.

## Global panel controls in 0.7.3

With firmware identity 0.7.3, op 35 index 10 accepts the current revision (u32 LE) and returns the unchanged 83-byte index 9 MIDI response followed by Default Page (0 Chain, 1 Live) and LIVE FSW (0 Scenes, 1 Presets). Older clients can still request index 9. Op 38 index 33 uses the standard revision prefix followed by field (0 Default Page, 1 LIVE FSW) and value, both u8. Each edit persists immediately and changes the revision. The editor hides the new controls on older firmware.

Default Page retains its panel word. LIVE FSW uses the zero-filled word at offset 12 in the existing 24-byte MID1 journal record, covered by the same CRC. Only value 1 enables preset navigation. Reset writes a factory record before a preset can be imported. The eight command bytes and the LLP format are unchanged.

## Split/Merge

For firmware identities 0.6.0-parallel, 0.6.1-parallel and 0.6.2-ui, request op 35 index 8 over USB or BLE. Conditional reads and revision checks are unchanged. The 132-byte state extends index 5. Byte 18 bit 7 confirms support, bit 0 indicates parallel. Shift bytes 19, 23 and 24 right three for the exclusive ends of PRE, A and B. Their low three bits retain latency, attack and release. Bytes 36–51 contain the name and byte 52 contains Balance (0–100). Clients with unknown or older firmware use the existing state page and disable route editing.

| Edit | Payload after revision |
| --- | --- |
| 6, create or update | `[1, pre, mid, end, balance]` using [LLP bounds](LLP.md#splitmerge) |
| 6, move MERGE | `[2, newMid]` rotates the existing B section, preserving its width |
| 6, remove | `[0]` preserves physical order |
| 17, move | `[source, destination]` |
| 5, add | Existing library key followed by destination |

Physical destinations 0–15 retain slot semantics. In parallel, 18–21 append to PRE, A, B or POST. 16 and 17 represent the junctions on the panel and cannot hold effects. On 0.6.2-ui only, destination 32 + i inserts **before** physical slot i (0–15). This is an edit operand. Never persist it in LLP. Use the existing revision check on the whole operation. Missing modules count toward the limit of 14 effects inside a parallel preset, including PRE and POST. Existing longer routes retain their stored instances. Request a fresh state after an edit or reconnect.

For a live Balance gesture send edit 6 with unchanged boundaries. Reuse the current revision, replace intermediate queued values with the newest value, then read state page 8 before sending the next update. A different session, preset, scene, slot list, bank generation or unexpected route cancels the gesture. Edit 6 uses the normal transport on USB and BLE. The fast ACK format remains restricted to parameters, scene and enable.

When MERGE moves, B rotates as a contiguous interval from the old middle to the new middle. Apply the same permutation to the selected slot. IDs alone cannot distinguish multiple instances of one LLFX.

## Admission errors

After a chain operation returns status 6, send an empty `ED_STATE` request (op 35, index 7) with the failing transaction token. The pedal returns its ASCII reason as the payload. Status 5 means the token no longer matches the most recent failure. Older firmware may reject the query, so clients should retain the original status as a fallback. This read works over USB and the Bluetooth editor transport.

## Scheduling and consistency

- The foreground service holds one pending revision per transport. It samples the existing editor revision at most every 32 ms while subscribed. The initial notification advertises the current revision. Later notifications are sent on changes. USB emits at most once per 32 ms and Bluetooth at most once per 64 ms, with adaptive backoff up to 160 ms under backpressure. Bluetooth preserves reply and ATT queue space. USB reserves room before enqueueing. Flash and OTA transfers take priority. There are no event sends in the audio callback.
- The browser renews the lease during its ordinary background refresh, about every two seconds with an idle connection. Transport loss clears the local listener and the active subscription is invalidated on the device when detectable, otherwise it expires. Hidden pages and the inactive Editor view stop renewing. One editor lease per transport is supported. A later subscriber replaces the earlier lease on that transport; earlier clients retain polling.
- The browser validates the token and sequence and retains only the newest wake-up. Duplicates and older sequences are discarded. A gap initiates the same authoritative read as an in-order event. The editor never applies the notification's fingerprint as state. Its regular one-second polling remains active for compatibility, dropped notifications and reconnection.
- A wake-up triggers the existing conditional `ED_STATE` (op 35) and selected-slot `ED_SLOT` (op 36) read, using cached module definitions and value signatures. Most changes patch controls in place. Preset and chain changes can rebuild the corresponding view. A quieter transport or a slower round trip automatically spaces browser event reads farther apart. The firmware does not send a history of knob positions.
- Capability v1 also permits a contextual `ED_SLOT` value read. Start with the existing request payload `revision:u32, first:u8, 3:u8`, add `moduleId:u32, activePreset:u8, scene:u8`, and optionally append the known `signature:u32` for the first page. The slot stays in the transaction index. The firmware reads current values only if the expected module, active preset and scene match. This lets a knob continue to move between the state and value requests. Legacy value reads and all writes retain their revision checks.
- Local gestures and edits take precedence in the browser's transport queue. A concurrent change can make an outstanding write stale. The device rejects it and the browser reconciles to the current pedal state. Remote UI updates never submit writes or dispatch input events. Cached module schema and untouched controls are retained where their layout stays valid.

## USERSPACE usage directory

Memory uses FX_LIST (op 5) with the existing transaction header, a cursor in the index field and one payload byte set to 1. The first cursor is zero. Ordinary FX_LIST and IR_LIST requests carry no payload and return 33-byte records. The extended read works over USB and Bluetooth and gets metadata from the mounted directory while audio continues.

The reply begins with the library revision (u32), total and free allocation units (u8 each) and the next cursor (u8, zero at the end). Up to three records follow. Each record contains the entry ID (u32, zero-based slot for IR), version (u32), generation (u32), kind (u8, 0 for effect including NAM, 1 for IR, 2 for Micro Presets), status (u8, 0 for valid, 1 for damaged, 2 for incompatible), allocated units (u8), file length (u16) and the existing 20-byte directory name. Each unit holds 3,840 payload bytes. Total counts the currently usable free units and all occupied units, including legacy imports before the first new directory commit.

The editor reads a snapshot on opening Memory and when the existing editor synchronization sees a library revision change. It discards mixed-revision pages. Firmware without the extended list still supplies the free count via ED_STATE.

## Preview validation

Build the experimental Black Box package with `sh tools/build.sh m9-editor-events` using the pinned JieLi compiler. The GitHub Actions workflow builds the same M9 BLE profile and packages it after the layout check.

Run `python tests/editor_events_browser.py` with Playwright and Chromium. It exercises the real browser USB and Bluetooth clients through mocked peers, including motion between reads, a lost notification, an old event and a different token, scene and preset changes, bypass, continued editing, stale writes and reconnect. It prints event frequency, UI delay and notification/reply bytes. The browser suite and firmware build do not establish radio performance, DMA deadlines, CPU1 stability or audible latency on a physical Black Box.

## LLFX UI 2

UI 3 adds a separate op 9 page 3 (revision 1, flag 1). Read it before upload or restore. The ID/CRC cache keeps both labels and all placements in the immutable schema. Resolve labels against the same live values as visibility on every read. Never cache a second value or MIDI target for a placement. A pre-0.8.1 identity cannot use a cached UI 3 record.

Read op 9, page 2 before uploading a module that uses UI 2. Require revision 1 and bit 2 in the flags byte. Inline sections and extra SETUP fields additionally require bit 3 (COMPUTE 0.4.6). Keep the existing ED_SLOT mode 5 layout cache keyed to the installed definition. Mode changes update the visibility and editability of already mounted controls from the device values. Skip empty groups. SCENE uses the existing enable command and active mask. All menu references are local to the presentation and have no edit command or MIDI coordinate. See the [binary layout and example](../sdk/llfx/CONTROLS.md#ui-2-in-compute-046).
