# COMPUTE — presets, scenes and performance controls

Each of 40 user slots holds a single LLP preset with up to 16 ordered module instances. A/B/C/D share the instances, parameters, routing and Gate. Each scene has its own enable mask. One optional Split/Merge and its Balance are shared across scenes. Duplicated module IDs have independent controls and DSP history. A fresh or cleared preset bank is empty. A scene switch changes the enable mask and keeps the shared parameter values.

## Split/Merge

Choose **SPLIT** at the end of the ADD FX category list. Hold PARA on an effect and choose **Insert before** to start there, or use the plus on an empty chain. The first two effects from that position become A and B. MERGE follows them. One effect leaves B dry. With no effects both lanes pass the input. Earlier effects stay in PRE. The merged signal passes through POST once.

Serial holds up to 16 LLFX. A single SPLIT and MERGE reserve two of those places, leaving up to 14 LLFX across all four sections. Unresolved modules keep their places. Empty positions and the IN gate are free. Older Parallel presets with 15 or 16 stored effects can still play, move, change parameters and save. Adding requires space under the new limit. Removing the pair from an oversized route means you must reduce the count to 14 before adding the pair again.

- Turn PARA to select an effect, junction or section add point. Hold PARA on an effect and choose **Move to slot** to shift it within a section or to another section, including a dry lane. A section plus appends immediately after its last occupied position when space permits. A bypassed or empty lane passes the SPLIT input.
- Hold PARA on SPLIT or MERGE and choose **Move split** or **Move merge**. Turn for a preview, press to commit, or double-tap HOME to cancel. A trades positions with PRE or POST. B moves intact. At least one physical position must remain between the boundaries.
- Tap MERGE, turn PARA to listen to Balance and tap again to finish. The display gives A and B percentages. Balance is B’s share, initially 50%. Both branches keep processing at the endpoints. The linear gains sum to unity with no extra dry path. A full-range change slews over 256 frames at 48 kHz.
- Hold either junction and choose **Remove parallel** to return to Serial in PRE → A → B → POST order. Save the preset to retain the edit. The editor and Demo use the same order, section drop targets and percentage scale.

Legacy Serial loads unchanged. A former two-slot Parallel preset with two stored IDs imports at 50%, including unresolved IDs. A single ID imports as Serial to preserve its old sound. LIB5 layout and LLFX ABI 1.4 are unchanged. **Keep a backup from before the upgrade.** Older firmware can reject a whole group of eight containing a new route. Restore the original backup on downgrade.

LLP files keep their lengths, snapshots and CRC. Byte 433 holds the parallel bit and a seven-bit code in bits 1–7. Zero code uses legacy semantics and requires zero upper boundary fields. A new route encodes 1 + Balance (1–101) with bit 0 set. Bits 3–7 of bytes 434, 438 and 439 store the three exclusive ends of PRE, A and B. Low bits retain latency, attack and release. Require 0 ≤ pre ≤ mid ≤ end ≤ 16 and pre < end. Dev preset JSON accepts the same four numbers as `"parallel": [pre, mid, end, balance]` with end within the supplied chain.

Only the known eight-frame NAM difference is aligned when no other branch processor declares latency. Time effects, unknown latency, filters and phase shifts can still cause cancellation. Detached spillover uses the branch level at departure and joins the output after POST. Worker reservations and resource admission still apply.

## Pedal

[View the 240 × 240 pedal captures and release checks](evidence/070-midi/README.md). For 0.7.4 see [LIVE FSW and MIDI](MIDI-CONTROL.md).

When adding a module from CHAIN or Manage FX, the pedal shows the cause of a rejected load. State RAM holds effect history and code RAM holds executable modules. The current route keeps playing after an allocation failure.

1. **CHAIN** starts with the preset title selected. Outside LIVE, four squares in the status bar represent A–D from left to right. The active square is larger and uses the LIVE scene color. The others are gray. A red dot beside the battery marks unsaved edits. CLIP temporarily covers the scene indicator. The color bar and faint gray background behind the title disappear when focus moves. The action strip stays black while the title is selected. Status fields use the preset color while LLFX tiles keep their own colors. LIVE displays A–D. Both screens show the scene at the top left with DMA beside it. Press PARA for Presets, turn right once for the first block or left for **IN → Smart Gate**. Tap HOME to switch between CHAIN and LIVE. Double-tap HOME on either working screen for Presets. In a submenu, double-tap HOME to go back. Hold HOME for Settings.
2. On CHAIN the footswitches cycle through saved presets. On LIVE the HOME light stays on. **Global Settings → LIVE FSW** defaults to **SCENES**. Choose **PRESETS** for the same short-press navigation as CHAIN, including the preset change policy. The pedal stays in LIVE. **PRESETS IF EXT** switches presets while BLE MIDI is ready and scenes otherwise. **SCENES IF EXT** reverses these assignments. CHAIN and LIVE show a yellow **MIDI** when the BLE MIDI link is ready. A connection to Sound Editor alone does not count. The LIVE footer shows the effective short-press action. Turn PARA to preview a neighbouring saved preset, skipping empty slots, or push to browse. Push the candidate to load it. Double-tap HOME to cancel. **Copy scene to** copies the current mask to another scene in the working preset.
3. **SAVE** writes changed settings and masks at the active address. **LOAD** shows 00–39. Hold MOD while turning to move ten addresses per detent. **NEW EMPTY** starts an unaddressed working sound. Use the single **SAVE AS** command to store it. Choose an address and **SAVE COPY** to keep the current name and color, or edit either before saving. Overwriting another preset requires confirmation with **Cancel** selected. An asterisk marks unsaved edits. AUTO DISCARD allows a direct switch. FOOT CONFIRM lets the same footswitch confirm a pending discard and load. MANUAL CONFIRM uses the on-screen decision. Scene selection alone leaves the sound clean.
4. Install the referenced LLFX in the module library for standalone recall. A RAM-only or missing module retains its ID, slot, parameters and scene assignments. After installation, load the preset again to resolve it.

5. Turn PARA through occupied effects and available add points. Serial shows four tiles at a time, left to right. Enabled effects use a solid category color. Bypassed effects show a white abbreviation on a gray tile. The underline marks the selected slot. Its color and the FX title background follow the effect state. The detail fields show its full name, slot and ON/BYP. Parallel shows lanes A and B between SPLIT and MERGE. On a loaded tile, tap PARA to toggle the selected effect in the current scene. Hold PARA for the action menu. Double-tap HOME to go back. Push **+ ADD FX**, choose a category with PARA, then choose an installed module. Double-tap HOME to go back one level. **Parameters** opens the selected LLFX controls. To edit a highlighted parameter inline, hold PARA and turn it. Release PARA to resume browsing. You can also push PARA to open the full value screen. **Move to slot** previews the final order while the original chain plays. Push to move the block or double-tap HOME to cancel. The intervening slots shift one position, including empty slots and missing modules. MIDI assignments and all four scene masks move with the instances. **Remove from chain** also works on unresolved modules. See [Split/Merge](#splitmerge) for branch editing.
6. In **Presets → RENAME**, turn PARA to pick a character, then push for the next position. Hold PARA to finish the name. Pushing on an empty character also ends entry. Save writes the working name. Names hold up to 16 printable ASCII characters.
7. FX, AMP, MOD, DLY, REV and CAB use the category’s panel button. Tap to open its first installed instance and tap again to cycle in chain order, including bypassed copies. When the category is absent, **Add FX** offers all installed effects grouped by category. **Preset Settings → Panel Buttons** overrides the category with one slot. Choose **Auto** to restore category selection. Save the preset to retain assignments. They follow moved instances. With an effect open, hold its category or assigned button for 700 ms to toggle bypass once. Release MOD after the hold to toggle its effect. From CHAIN, hold the category or assigned button for 1,400 ms to open **Replace FX**. For MOD, release when the replacement preview appears. A MOD chord or accelerated turn consumes the gesture. Check both names. **Replace** is selected initially. Press PARA to confirm or turn to **Cancel** and press PARA to return to the effect list. Replace verifies the installed file before unloading the selected instance and cutting its tails. The new instance can reuse its code and state space. A successful pedal replacement enables the new effect in the current scene and preserves the other scenes, panel bindings and bypass CC assignments. If allocation or admission then fails, the slot stays empty and the pedal reports the cause. Removing clears bindings, MIDI and scene bits for the slot. The web editor handles library uninstalls.
8. **Global Settings → CPU usage** shows the peak audio callback time, DSP headroom and run faults. **Back paint** is the greatest CPU0 foreground time for one graphical update following a HOME double-tap, excluding audio and timer interrupts. Push PARA on this page to reset the peaks.

Hold HOME and select **Preset Settings** or **Global Settings** with PARA. The preset section also contains MIDI Assignments, tempo, USB routing, latency and the fixed-mode DSP limit. Single-value items open directly for adjustment. Double-tap HOME to step back. Open **Smart Gate** from IN or under **Preset Settings**. **Global Settings → Default Page** selects CHAIN or LIVE. The former Main setting opens CHAIN. Hold both footswitches together for the tuner. Turn PARA there to set A4 from 415 to 466 Hz in 1 Hz steps (default 440 Hz). The setting is global and saves after a second at rest or on exit. In **Global Settings → Startup Logo**, push PARA, turn to ON or OFF and push to save. The pedal reads this global setting on startup. An erased preference enables the animation. The setting occupies its own sector at 0x9A000, immediately beyond the LLP bank.

**Global Settings → LATENCY OVERRIDE** controls the DMA policy for every preset. **PRESET** uses the recalled preset's Latency setting. **SAFE** adapts between DMA16, 32, 64 and 128. **FIXED 32**, **FIXED 64** and **FIXED 128** use the selected size. The override saves globally. The editor exposes it under Settings and shows the active override alongside the saved Latency in Sound. The status continues to show the actual DMA. An incompatible request keeps the working configuration and reports the reason.

Switching scenes publishes the bypass mask at the current DMA size while I2S keeps running. A change to synchronous effects smooths the processed signal over 32 samples. The same module instances retain their filter history and the asynchronous Delay continues its tail. **Global Settings → RECALL SCENE** applies to loads from the panel, Sound Editor and MIDI. **ALWAYS A** is the default and avoids separate scene writes. It leaves the stored scene intact on recall. **LAST USED** remembers each preset’s selected scene. With Keep Last State off, the existing journal writes after three seconds of quiet input and output, once any bypassed wet tail has drained and USB Audio is idle. With Keep Last State on, the working checkpoint covers the current scene. In both cases saving, loading another preset or saving a copy commits the pending scene during the existing Flash pause. A power cut before a write can lose the latest change. A valid working checkpoint at boot restores the actual working scene in either mode.

## USB Audio

In **Preset Settings**, choose the recording source with **USB send** and the playback destination with **USB return**.

| Setting | Signal |
| --- | --- |
| SEND · RAW DI | Analog input before Smart Gate (default) |
| SEND · POST GATE | Analog input after Smart Gate and before effects |
| SEND · OUTPUT | Stereo chain including tails and Master EQ, before USB output monitoring and physical Master volume |
| RETURN · OFF | No USB playback in the analog mix (default) |
| RETURN · INPUT | Add playback after the gate and before the effects |
| RETURN · OUTPUT | Add playback after Master EQ and before physical Master volume |

The analog instrument stays connected. A module that claims an AUX direction takes priority for that direction. OUTPUT send with INPUT return records processed playback too. Disable software monitoring of the recorded track in the DAW when using this combination to prevent feedback. Lower playback gain if the sum clips.

Save on the pedal to keep the routing. Old presets with USB reamp enabled now recall OUTPUT monitoring alongside the instrument. The existing per-bank preference journal and working checkpoint store the extra choices on the device. Portable LLP files retain their original two USB bits. After file transfer or backup restore, reselect SEND OUTPUT (falls back to RAW DI) and RETURN INPUT (falls back to OFF) if used.

USB Audio locks the running DMA while the host keeps an audio interface open, even when the track is silent. Stop and release the audio device in the DAW to unlock it. USB MIDI and the editor alone leave MINIMAL free to choose a size.

## Module micro presets

On firmware supporting the m8-micro-01 feature, open an effect and hold PARA to enter **Manage FX → Preset**, or use the selected effect's **Micro Preset** controls in the editor. Factory rows are shipped in compatible LLFX files; user rows can be managed separately from the LLP bank. Load a row into an instance, edit its controls and save the complete LLP preset normally. Loading a micro preset does not create four independent parameter sets for the four scenes. PITSCHMASCHINE's factory patterns are editable after loading. The SDK describes the separate format, compatibility checks and user storage limit. [Micro preset format](../sdk/llfx/README.md#module-micro-presets)

## Master BPM and MIDI clock

**Preset Settings → Master BPM** edits the shared tempo from 30 to 250 BPM (default 120). Turn PARA for 1 BPM or hold MOD for steps of 10. **MIDI BPM** is a separate per-preset ON/OFF setting, initially OFF. Both settings are available in the web editor. Save the preset to store them. All four scenes use the same settings.

With MIDI BPM on, USB MIDI Timing Clock (24 pulses per quarter note, channel independent) sets the effective tempo. The pedal measures a complete quarter note and rounds to whole BPM. Before lock, or after a 250 ms gap, modules use the preset's manual BPM. Saving while clocked preserves that manual value. Clock changes are RAM-only. Timing Clock can run independently of MIDI transport.

Hold LEFT for 300 ms to enter **TAP MODE**. Tap LEFT or press a panel button to return to the previous screen. Tap RIGHT to send an immediate audio-timestamped retrigger to listening effects. Turn PARA in either tap mode to fine-tune the tempo by 1 BPM per detent when external MIDI Timing Clock is inactive. In AUTO TAP the next tempo estimate starts with fresh attacks. Two taps within the 30–250 BPM range also set the manual tempo. When external MIDI Timing Clock is active, taps leave its tempo and phase intact. Keep LEFT held for 1,200 ms from the initial press, or hold LEFT again for 1,200 ms from TAP MODE, to enter **AUTO TAP**. Accepted attacks set the tempo and align the Master Clock to the attack's sample position. External MIDI Timing Clock retains priority. Release LEFT and keep playing to set the tempo. Tap LEFT or press a panel button to exit with the resulting phase and BPM. In TAP MODE and AUTO TAP, the display inverts for 80 ms at each Master Clock quarter note. It returns to normal colors on exit. **LONG TAP MUTE** on the pedal (**Settings → Preset Settings → Mute input during Auto Tap** in the editor) defaults to OFF for new presets. When enabled, it fades new guitar input over 512 frames while effects tails continue. Set it OFF to play through the chain during detection. Save the preset to keep the mute setting and manual BPM.

In LIVE, releasing RIGHT before 300 ms navigates to the next scene or preset according to **LIVE FSW**. At 300 ms, the host sends one press to enabled LLFX that use the local switch. The display inverts to acknowledge the hold. Release ends the local contact and keeps the selected scene or preset. Each effect applies its own LATCH, HOLD, MOMENTARY, MOM RETRIG or FREEZE behavior. On CHAIN, local effects respond at the press and an unclaimed short press navigates on release. Holding both switches opens the tuner and consumes a pending single-switch gesture. MIDI and Sound Editor controls act immediately. With FOOT SOURCE set to BOTH, the combined hold ends when the last active contact lifts.

## MIDI

**Global Settings → MIDI** selects channel 1–16 or OMNI and seven independent CCs. Factory defaults are channel 1, Scene Select CC16, Tap Tempo CC17, Scene Prev/Next CC20/21, Preset Prev/Next CC22/23 and Tuner CC24. Updates preserve existing settings, including disabled commands. Scene Select values 0–3 select A–D. Scene Prev/Next wraps. Preset Prev/Next uses normal recall. Tap Tempo and Tuner accept momentary presses. For these six switch commands send ≥64 on press, then <64 on release. Global CCs are unique and take precedence over local assignments. Program Change 0–39 recalls the corresponding preset. MIDI Clock and LLFX MIDI routing retain their own settings.

Hold MOD and push PARA in an effect overview to learn bypass, or during parameter editing to learn that parameter. **Preset Settings → MIDI Assignments** holds eight destinations. Repeat a CC across slots. MIN and MAX follow the control step, with MIN > MAX for inverse response. DIRECT enables at 64 or above. TOGGLE reverses the current scene state once per press. Save the preset to retain edits.

An effect can also offer **SETUP → FOOT SOURCE** (LOCAL, MIDI, BOTH or OFF) and **FOOT CC**. Learn with MOD + PARA on FOOT CC or turn past the range. These settings are saved per instance and use no assignment rows. In the editor, use Learn beside the destination, then send a CC through either pedal transport. [Examples for M-VAVE Chocolate and Chocolate Plus](MIDI-CONTROL.md)

## Storage and editor access

Five groups of eight presets occupy ten 4 KiB NOR sectors in [0x90000, 0x9A000). Each group alternates between two snapshot sectors. Each snapshot includes its eight slots, a global revision, the globally selected preset and a CRC. The RAM cache holds one group. The directory tracks occupancy and the last scene across all 40 slots. Selection records append to the current snapshot. Saving or compacting writes the inactive sector and verifies the body before programming its seal. The final 256 bytes of each sector stay erased. The LLFX library ends at 0x90000 and the M6/M7 update image ends at 0x40000.

The portable LLP2 file is 456 bytes, little-endian. It starts with ASCII LLP2 and a 32-bit file length, followed by the 444-byte preset and a 32-bit field containing CRC-16/CCITT (0x1021, initial 0) over the length and preset. The preset holds these fields in order.

| Count | Field |
|---|---|
| 8 × 4 bytes | MIDI mapping (used, CC, zero-based slot, parameter code: 0–7 for fields 0–7, 8 for bypass, 9–128 for fields 8–127) |
| 16 × 24 bytes | Instance (32-bit LLFX ID, 16 bytes of control values, one-byte parameter count, one preset-name character, two format bytes). ID zero is an empty slot. |
| 4 × 2 bytes | Scene enable masks in A/B/C/D order |
| 12 bytes | Last scene (0–3), route and Balance, latency index (MINIMAL then FIXED 8/16/32/64/128), DSP limit, Gate enabled/threshold/attack/release, MIDI channel (0–15), scene CC, USB flags, manual BPM |
| 4 × 2 bytes | RGB565 scene colors in A/B/C/D order |

LLP1 banks and files load with the four default scene colors. Saving an old bank writes the updated format to its alternate sector. Editor state exposes the four colors as RGB565 words at byte 120. ED_EDIT action 16 accepts a zero-based scene index and a little-endian RGB565 word. Save the working preset to retain the change.

Preset Settings → Color sets the preset number color independently of all four scene colors. In portable LLP2 files the palette index is stored in bits 3–5 of the USB flags byte. Existing LLP1 and LLP2 records read as yellow (index zero). On the pedal the eight indices occupy the alignment padding after the snapshot CRC. Earlier firmware can recall these sounds and uses its default color. Import colored LLP files with color-aware firmware.

Portable presets use bit 7 of the MIDI channel byte to disable long-tap mute. Import these opt-out files with AUTO TAP firmware. Legacy files default to mute on. On the pedal the opt-out mask is stored in a journal entry that earlier firmware skips, keeping the base records readable. USB flags use bits 0–2 for gated send, reamp and MIDI BPM. Older LLP1 records have a 0 or 1 in the BPM byte for reamp. They recall at 120 BPM with MIDI BPM off.

A native clock instance uses `N4` (or N with a tagged button mask). On recall the loader translates older packed Sync and Hold values before applying the current schema. An instance with format bytes `P4` stores its LLFX 1.4 packed parameter snapshot. Earlier instances store up to eight little-endian u16 values. Modules keep their field indices and bit positions stable across compatible revisions. Newly appended controls take their defaults on recall. RITMIK AMP v1 presets also migrate the combined MODE to CHANNEL and STOMP.

Starting with 0.4.9, a preset with manual overrides uses the existing second format byte `0x80 | mask` in all 16 slots, including empty slots. Bits 0–5 represent FX, AMP, MOD, DLY, REV and CAB. Only explicitly assigned buttons set bits. The host resolves all other buttons by position at runtime. Previous releases mixed automatic category assignments and manual choices in the same sparse masks. Loading an incomplete table clears those bindings in the working copy. Reassign them in Panel buttons and save if needed. A fully tagged older table is indistinguishable from a new one and retains its assignments. Packed parameter tags, preset size and Flash layout are unchanged.

The editor transport in web/llfx.js exposes presetBank, readPreset and writePreset. Reads and writes carry the directory generation. A write imports into Flash and an explicit Load publishes the stored graph. A retry of the same file is idempotent. Use `make m8` to build and `make m8-test` to run the NOR, runtime and catalog checks.

## Web editor and library

Choose **USB → Connect** to grant MIDI SysEx access the first time. With permission already granted, Sound Editor connects automatically to a single COMPUTE USB MIDI pair on page load or when you plug in the pedal. It waits during firmware transfers. **Disconnect** pauses automatic connection until you click **Connect**, switch back to USB or reload the page.

Open [the editor](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html) and connect with Web MIDI SysEx access. The editor reads the pedal's LLFX descriptors, live parameters, all four masks and saved preset names. It polls RAM once per second and checks the live revision on edits. The separate firmware installer opens its own MIDI session.

In Sound or [Demo](../web/demo.html), open **+ ADD FX**, choose **Before slot 1** and select **SPLIT** at the end of the installed list. Use a plus between effects to insert or a lane’s final plus to append. Drag cards between paths. Drop directly on DRY to fill an empty branch. With a card focused, use Alt + Left or Right to move it one slot. Select a junction for position and removal, or use its left and right arrow keys. Select MERGE to adjust Balance while dragging. On narrow screens tap an effect and choose **Actions → Move…** or drag by its handle. The rest of the chain stays available for scrolling.

Install or update from the GitHub catalog, or select a local LLFX file. Installing writes the library. **Add to chain** creates an instance. Existing running instances keep their loaded version until recalled or replaced. Removing a module from Flash preserves the preset's references and parameters. Desktop shows the preset actions below the bank. On mobile, open **Manage presets**. **Save** writes the active preset and opens **Save as…** for a new unsaved preset. On mobile a second **Save** stays next to the preset title. Apply a name with Enter or **Set**, choose a color and save. **Export saved** downloads the selected slot as an .llp file, excluding unsaved edits. **Import .llp** opens a file picker, then lets you choose a destination and confirm the write. File transfers require USB.

To publish a module, place the built file in the [shared LLFX library](../web/modules/pedal-effects-v1/). Run `node tools/catalog-module.mjs web/modules/pedal-effects-v1/<name>.llfx <category> [variant]`. The optional variant label describes the processing mode, such as CPU1 wet. A fourth argument supplies the full catalog name when the LLFX uses a shorter LCD name. Remove superseded .llfx files for the same module ID from the published tree, update links and compatibility checks in the quick loader, update the library README and SHA256SUMS, then commit them with the binary and `web/modules/catalog.json` on `m3-development-48k`. The editor reads that branch directly when opened or when **Refresh catalog** is pressed. Downloads verify the catalog SHA-256 and LLFX CRC. The pedal validates the target, ABI, memory bounds and controls before installation.

## Copilot USB MIDI

Capability bit 6 in the FX_SLOT_COUNT flags identifies Copilot. Operations 40–42 use the editor's existing request token, index, checksum and reply envelope. All multibyte fields below are little-endian.

| Operation | Index and data | Reply data |
|---|---|---|
| 40 State | Index 0, empty | Current performance or tuner snapshot |
| 41 Preview | Saved slot 0–39, four-byte preset epoch | RGB565 color, then 17-byte NUL-terminated name |
| 42 Action | 0 scene or 1 load, four-byte epoch and one-byte target | Snapshot after applying the command |
| 42 Action | 2 enter tuner or 3 exit tuner, empty | Snapshot after applying the command |

A performance snapshot contains tag 0, preset epoch (4 bytes), current slot (255 for a live chain), scene, preset color (RGB565), four scene colors (RGB565), name (17 bytes), then five occupied-slot masks. A recall, save or import invalidates an older preview. Preview uses the RAM directory. Load uses the same recall path as the physical pedal.

Bit 0 of FX_SLOT_COUNT capability byte 5 advertises the extended preset snapshot. Editor State (operation 35, index 4) adds one byte with Scene CC in bits 0–6 and the dirty flag in bit 7. Editor Edit action 25 sets Scene CC. Copilot State index 1 and Copilot Action indices with bit 8 set add a dirty byte to the performance snapshot and use slot 254 for the unsaved working preset.

An active tuner snapshot contains tag 2, MIDI note (255 while listening), signed cents and the A4 frequency (2 bytes). Tag 1 alone means the tuner page is open but unavailable under the current mode or load. The host waits 60 ms between completed active tuner reads and 300 ms otherwise. The firmware sends one snapshot per request in the foreground. The first read after tuner exit returns a performance snapshot. The editor and Copilot share the selected ports and the installer’s Web Lock.


**Per-preset overclock (experimental).** The pedal and **Settings → Preset Settings → Overclock on recall** in the editor store OFF, AUTO or ON. Save the preset and recall it to apply the change. Old presets start at OFF. The bank keeps the clock modes in the last four padding bytes before its scene journal. The portable preset uses bits 6–7 of its USB flags byte. No LLFX ABI change is required.

AUTO targets 20% nominal deadline headroom across all four scenes. It uses the fixed DMA deadline or the smallest candidate in MINIMAL, the streaming lock, LLFX probes, previous whole-IRQ measurements and worker estimates for wet and phased tails. CPU Usage shows the independently measured core frequency and any refusal. The experimental 396 MHz setting needs validation on individual Black Boxes. The SPL supplies both rails. Firmware reads their settings without raising them.

The AC791N transaction follows the [TBBR Black Box PLL2 observations](https://github.com/mystery2312/tbbr/blob/main/fw_maison/fw6/clock.c). CPU0 runs the transition in SRAM after the soft mute and CPU1 drain. TIMER4 and the CPU0 total-cycle counter verify the resulting frequency before XIP resumes. A failed upclock restores the stock multiplier. A reset during the transition or initial playback temporarily inhibits boosting on the next boot.

LLP3 adds eight packed parameter bytes per instance after the 444-byte LLP2 preset. Its portable file is 584 bytes. Slots tagged W use these bytes with their 16-byte base snapshot. Exports of presets using earlier profiles retain the LLP2 encoding. The firmware reads LLP1, LLP2 and LLP3.

A group containing W slots writes the first 3572 bytes of its expanded bank at its regular checkpoint address. The remaining 1024 bytes, including the CRC over the joined bank, occupy one sector in [0x9B000, 0xA1000). The sealed primary header identifies that sector. Five groups share six sectors. The writer verifies the new extension before sealing the inactive primary copy and keeps each currently selected extension until the commit succeeds. The existing scene journal still starts at the same address.


## Global MIDI and LLP5

The first boot without a global MIDI record takes the legacy channel and Scene CC from the working preset. Subsequent recalls retain the global configuration. The two bytes in older preset bodies remain for compatibility. The settings journal shares the reserved tail of the preferences sector with Master EQ. Its 24-byte MID1 record contains the eight values, eight reserved bytes and a CRC32. A full backup carries the global array separately.

LLP5 extends the LLP4 body with eight little-endian pairs of unsigned 16-bit range endpoints and a 32-bit mask. Bit i enables a custom range for parameter i's mapping row, or TOGGLE for a bypass row. The file is 748 bytes including header and CRC. Shared CCs, collisions with a legacy Scene CC and non-default ranges or modes select this format. Older compatible bodies retain their existing formats. LLW2 accepts the new working body and recovery still reads LLW1. Keep a pre-upgrade backup before downgrading firmware.

On 0.7.0-midi, editor state operation 35 index 9 with the current revision returns 83 bytes. The first eight bytes contain receive channel (0–15 or 16 for omni), Scene Select, Scene Prev, Scene Next, Preset Prev, Preset Next, Tap and Tuner (128 means off). Next come Learn kind, slot and field. Each of eight nine-byte rows holds status, slot, field (255 for bypass), CC, custom flag and two little-endian endpoints. Status bit 7 indicates an unresolved field. Revision-checked edit operation 38 accepts action 30 (index and value or all eight global bytes), 31 (row index followed by the last eight row bytes, or just the index to delete) and 32 (kind, slot, field). Learn kinds are 0 cancel, 1 target, 2 global, 3 instance foot and 4 existing row. The pedal resolves incoming CCs and publishes the resulting revision over the existing editor link.

## LLP4 parameter snapshots

A preset that contains a 32-byte snapshot uses LLP4, a 712-byte file. It retains the 444-byte LLP2 body and adds 16 bytes per instance. The first 16 parameter bytes stay in their original slot. An `X` slot stores a native snapshot and descriptor count. A `Y` slot stores a stable snapshot and schema revision. An LLP4 may also contain any older slot format. LLP1–3 files remain readable and legacy-only exports keep their previous sizes.

The on-device store keeps LLP4 groups in the existing rotating extension sectors. The existing two-copy seal and CRC cover the full group. Only groups that need LLP4 use the new tag. A preserved snapshot of an unavailable module is included in exports and backups.

Read the file using the existing 128-byte pages. To upload, use the standard LLFX BEGIN and WRITE with slot 0 and parallel 0. Finalize with operation 52. Put 712 in the request header's offset and send the zero-based destination slot and the expected bank generation (little-endian u32) as the five-byte payload. Operation 53 validates the same complete upload with no payload. Legacy PUT and validation operations retain their original framing. The editor and installer query snapshot capability before sending an extended file.

## Unsaved working preset

NEW EMPTY opens a blank working sound labeled `--` outside the user bank. SAVE AS asks for a destination in 00–39. With Keep Last State enabled, a changed working snapshot can be written at most once in 30 seconds. The pedal checks for three seconds of quiet at the raw input and after effects and tails. A Preferences or micro preset write can also save the snapshot while Flash is already available. Active USB Audio defers the checkpoint. Global Settings → CPU Usage → Keep Last State shows the checkpoint status, pending preset edits and the result of the last restore. A power cut can therefore lose edits made since the last completed write.

The working journal occupies NOR sectors `0xa1000` and `0xa2000`. It appends a checksummed working body with its source slot, dirty flag and user-bank generation. The seal is programmed last. On reboot, a stale generation falls back to the normal bank selection. The two sectors alternate so the previous seal survives an interrupted write. Turning Keep Last State off uses the ordinary startup behavior.

An installer backup can include an LLP4 or LLP5 working record alongside the regular presets. It includes the working source and dirty flag separately, and uses the existing global preferences word for Preset Change and Keep Last State. Clear User Space also clears the working journal.
