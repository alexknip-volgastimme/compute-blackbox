# LLFX 1.4 controls

Set `abi_minor` to 4 in the module manifest. An optional `lcd_name` supplies the short display name in the package header. The manifest’s `name` identifies the effect in the catalog. A packed parameter can also set `lcd_name` for its descriptor label. Its unique manifest `name` still identifies metadata rules, allowing mutually exclusive fields to share a visible label. Declare parameters in DSP order. The SDK assigns consecutive fields in a 16-byte control snapshot. A field stores an unsigned absolute value in 1–16 bits. By default the SDK uses the smallest width that can hold the declared maximum. Set `bits` explicitly to reserve range or to byte-align a frequently read control. The default fits up to 128 bits, allowing up to 128 switches or eight full-width u16 controls. Sequence profiles already use 24 bytes. Use the existing widths unless the module needs more space.

```json
[
  {"name":"CHANNEL","min":0,"max":3,"default":0,"step":1,"choices":["CLEAN","BREAKUP","CRUNCH","LEAD"]},
  {"name":"STOMP","min":0,"max":1,"default":0,"step":1,"choices":["OFF","ON"]}
]
```

For this example use `llfx_bits(parameters, 0, 2)` and `llfx_bits(parameters, 2, 1)`. Bit zero is the low bit of byte zero. The packaged RITMIK AMP declares eight bits per field and reads each value directly by byte index. Keep each field’s index, meaning, offset and width stable for preset recall with the same module ID. Append new controls or allocate a new module ID for an incompatible layout.

## Package

The 64-byte LLFX header retains the parameter count at byte 32. A little-endian u32 at byte 64 gives the total choice-table length in bytes. Starting at byte 68 each parameter has one 24-byte descriptor. All multibyte integers are little-endian.

| Offset | Bytes | Meaning |
|---:|---:|---|
| 0 | 12 | Printable ASCII name, NUL-terminated |
| 12, 14, 16 | 2 each | Minimum, maximum, default |
| 18, 19 | 1 each | Step and unit (0 plain, 1 ms, 2 dry dB, 3 wet dB, 4 Tails, 5 signed semitones) |
| 20, 21 | 1 each | Bit offset and width within the snapshot |
| 22 | 2 | Choice table byte offset plus one, or zero for a numeric control |

The first bit offset is zero and each subsequent field starts at the end of the preceding one. The maximum and default must lie on the step grid starting at the minimum. Choice labels follow all descriptors in parameter order. Each named field supplies one fixed 12-byte printable ASCII, NUL-terminated record per selectable value in ascending order, up to 255 records. Pad with zeroes to the next 16-byte file boundary after the last label. Execution data starts at that boundary. Flag 0 uses the synchronous entry, flag 1 the wet entry and flag 2 the SPL1 descriptor and entries. CRC, entry offsets and execution rules follow the corresponding earlier profile. Wet worker reset remains at byte 16 after the control snapshot.

## Hosts

The M8 firmware advertises ABI 1.4 in bit 2 of the operation 9 capability flags. Bit 7 advertises paired Dry/Wet dB controls. Bit 0 of extension byte 3 advertises the Tails control. Bit 2 of that byte advertises the continuous pitch unit. Editor operation 36 pages four descriptors at a time and reports the number of choices in descriptor byte 21. Operation 39 takes the slot in the request header and a payload of live revision (u32), field index (u8) and first choice (u8). The reply contains up to eight consecutive 12-byte labels. All pages use the same revision. Direct edits and MIDI learn address each field independently. [Preset storage and MIDI mapping](../../docs/LLP.md)

Profile 3 adds units 6 (Sync), 7 (Retrig) and 8 (right Pedal Hold), with host-supplied labels. Native controls may follow Tails. A packed free time/rate field can declare a physical `display` curve. Units 9 and 10 point into the descriptor label area at one little-endian u16 per knob position (hundredths of Hz or whole ms). The editor receives the formatted readouts through the existing paged choice operation. These tables occupy two bytes per position and are read only for display. See the [clock API and foot gestures](README.md#native-clock-and-hold-port-profile-3).

## Tempo sync for new COMPUTE modules

Put a binary `SYNC` (`OFF`, `ON`) in SETUP via `setup.sync`. Keep the
free TIME, RATE or SPEED descriptor on its existing scale and give the
division descriptor the same `lcd_name`. List them next to each other in
the same menu. Make the free value visible at `SYNC=0` and the division
visible at `SYNC=1`. Keep both fields in the snapshot so switching modes
preserves each selection. Include straight, triplet and dotted divisions
in that order, with `1/1` through `1/32` in each group.

Request `host_controls` and read `llfx_master_bpm(p)` for preset BPM, tap
tempo and MIDI Clock. For divisions numbered 1–18, use `llfx_tempo_frames`
or `llfx_tempo_hz` from `llfx.h` at control rate. Clamp the result to the
effect's physical limits. Cache calculations that require division or
expensive coefficient work when BPM and division remain constant. Profile
2 emits a `display` curve as ordinary labels with the same formatted
values. Set the UI widget to `slider` for these free controls.

When replacing native SYNC, check the installed package's packing and
the previous snapshot and MIDI coordinates. An LMD1 migration row can
read an old 0–18 field twice. The host clamps one copy into the 0–1 switch
and the other into the 1–18 division. The two references to the source
field make the row ineligible for positional-to-stable MIDI conversion.
Keep the original descriptor indices, including host-owned fields, so
existing positional mappings still resolve. Keep SYNC at its old index.
Test each old division and recall with SYNC off, including user micro
presets whose schema fingerprints the descriptor table.

Keep related controls in the main list when they fit comfortably. Use a
group or specialized timing control when it supports the effect's musical
workflow. DIGITAL DELAY and ROTOVIBE show the binary setup pattern.

## Synchronous sequence profile 4

An ABI 1.4 module with `factory_patterns` supplies four arrays of 16 signed semitone offsets (−24…+24). The SDK writes the 64 immutable bytes immediately after the executable text, before the optional container 2 micro preset section and the CRC. The synchronous entry receives the profile 3 clock and pedal fields at their original offsets, a contiguous 24-byte parameter snapshot at `LLFX_SEQUENCE_VALUES`, and the native pointer to the pattern bank at `LLFX_SEQUENCE_PATTERNS`. The packed descriptors use the same bit numbering. The native Sync control covers divisions 1…18. A Hz display with `sync_at_min` reserves position zero for SYNC. Capability bit 5 of extension byte 3 identifies this profile.

An optional final request byte of 1 enables presentation flags in operation 36. These editor slot replies keep the unit in bits 0…4. Bits 5, 6 and 7 indicate a hidden field, a read-only value and a semitone value biased by 24. A factory step reads back the currently played pattern's value. Editor action 22 copies all 16 factory steps to CUSTOM and selects it in one revision-checked edit.

### Chain input attack

On m8-env-01 and later, synchronous profile 3/4 modules with Retrig set to ON can read byte 23 (`LLFX_INPUT_ATTACK`). Values 1–16 identify the one-based sample position of an attack in this slice. A value of 255 means no attack. Older firmware supplies zero and the SDK helper falls back to local detection. The detector follows both guitar input channels before the gate and the first effect. Serial and parallel effects receive the same event.

Port profile 6 uses the profile 4 sequence snapshot and pattern pointer. The firmware advertises it in bit 7 of the fourth capability byte. PITSCHMASCHINE keeps the original parameter IDs for MIDI assignments and appends ALGORITHM and GLISS FALL on the wire. The panel and editor present each selector next to its related control.


## 32-byte snapshots

Set `"snapshot_bytes": 32` in a packed ABI 1.4 manifest to opt in. The packager sets bit 6 in header byte 4 and defines `LLFX_SNAPSHOT_BYTES=32` at compile time. Use `llfx_parameter_data(p)` as the base for `llfx_bits`. Its offset is 44 for the new layout. Clock and pedal fields retain their offsets. The SDK helpers also locate sequence tables and RAW INPUT pointers when the module requests those services. CPU1 wet and split jobs receive an immutable copy of the controls. The dedicated dual-core NAM profile retains its existing layout.

A 32-byte module can use up to 255 descriptors and 256 bits. The one-byte descriptor count and the one-byte bit offset are independent limits. Positions are 0–255. For example, 247 bits leave nine bits available in the snapshot. MIDI learn still offers eight assignments per LLP and can address stable coordinates through bit 255.

For a stable layout, declare `metadata.stable` as before and set `metadata.stable_schema` to an integer from 1 to 255. It defaults to 1. Values use their full unsigned range, including zero. The schema revision distinguishes absent fields without reserving a bit pattern in every field. Keep published coordinates and widths reserved. When adding fields, increment the schema revision and set `metadata.stable_since` for the new names. Recall uses their current defaults when the saved revision predates them. Changing implementation version alone does not require changing the schema revision. Legacy stable snapshots continue to use zero for absence and store each present value plus one.

Capability query operation 9 reports this extension in reply byte 4, bit 4. Check it before offering a 32-byte module or restoring extended data. Firmware without the extension rejects the flagged module before execution. [LLP and SysEx format](../../docs/LLP.md)

## Declarative module UI (M12)

Place `module.ui.json` beside `module.json` (for `effect.json`, use
`effect.ui.json`). The packager resolves references against the manifest's
unique parameter names before applying LCD abbreviations. The installed LLFX
contains everything needed by the panel and editor. With no UI file the host
uses the descriptors and existing LMD1 visibility, order and promotion rules.

### UI 3 in COMPUTE 0.8.1

Use one canonical field per control. Insert a reference by full name in a
different menu, even before the original. The [probe](../../tests/fixtures/ui-refs/module.ui.json)
also demonstrates conditional visibility, limits and alternate choice labels.

```json
{"version":3,"primary":["DEPTH","RATE",
  {"title":"MOD","fields":[{"ref":"DEPTH"},"SHAPE"]}]}
```

References inherit visibility (including the original group's conditions),
editability, limits, step, units, choices and MIDI Learn. A reference cannot
add a visibility predicate through its ancestors. Each menu, counting inline
sections as root, can contain a field once. Exclude hidden, SETUP, service
and sequence bindings. The panel tracks menu and field separately. The editor
shows the canonical widget once. Use UI 2 unless using a UI 3 feature.

For a coarse and fine scale on the same control, use e.g.
`"controls":{"RATE":{"alternate":"MODE"}}` and choices such as
`["OFF|OFF","1|SLOW","2|SLOW","3|FAST"]`. MODE must be a binary selector.
Each pair fits one 11-character label. The first text applies at zero.
The second applies at one. Adjacent identical text is a single slider stop.
The stored index does not change when switching scales. A module interprets
the same index according to its selector. Keep the two banks in the cached
definition and resolve them using live values.

The LMD1 UI 2 trailer and ABI 1.4 remain intact. Leading 8-byte rules
`[field,3,group,rank,0,0,0,0]` insert the zero-based field before a
zero-based canonical rank (count means append), in nondecreasing order.
At most 255 placements including descriptors and 255 total rules fit.
A rule `[field,4,selector+1,0,1,0,0,0]` binds alternate labels.
Either extension implies UI 3. Earlier firmware rejects unknown rule types.
Require op 9 page 3 revision 1 bit 0 before transfer as well as UI 2 support
on page 2. Neither rule adds DSP parameters or snapshot data.

### UI 2 in COMPUTE 0.4.6

Use the same sidecar for the pedal and Sound Editor. The following example
assumes a native SYNC field. SYNC goes to SETUP automatically.

```json
{
  "version": 2,
  "primary": [
    "RATE", "DEPTH", "MIX",
    {"title": "MORE", "fields": ["MODE", "TONE", "WIDTH"]}
  ],
  "controls": {
    "WIDTH": {"visible": ["MODE", 0], "widget": "slider"}
  }
}
```

* List every public field once, except for SETUP bindings. Names refer to
  the full parameter names. Changing this order leaves the DSP order and
  snapshot coordinates intact. Flat lists can span any number of pages.
* A group takes `title`, optional `editor`, `fields`, optional `visible`
  and optional `kind: "column"` for adjacent editor columns. Groups may
  contain groups. Prefer a single level. Without an editor alias, MORE
  becomes ADVANCED. The editor displays every populated group inline.
* Field and group predicates use `[source, value]` or `[source, [values]]`.
  They compile into the same LMD1 visibility rules as `metadata.visible`.
  At most two distinct tests can apply to one field including ancestors.
  Use one source for each field's own visibility. The editor gets actual
  visibility and editability from the pedal with the current values.
* Insert `{"view":"sequence"}` once at the desired position. Supply
  `sequence` as below. All step fields must share visibility. Keep any
  timing, length and pattern selectors in the appropriate visible group.
* The host adds SCENE to a final, separate SETUP page. The current scene
  uses the existing per-slot bypass mask. Native unit 6 goes here. For a
  custom division selector use e.g. `"setup":{"sync":"SYNC"}`. Keep the
  timing algorithm, division labels and visibility in the module.
* For an effect supporting spillover, declare e.g.
  `"host_tails":{"index":9,"default":true,"bits":1}` in the DSP manifest.
  Omit TAILS from the algorithm's parameter list and UI. The SDK inserts a
  host-owned unit 4 descriptor at the zero-based saved position so subsequent
  offsets and existing preset, MIDI and wire coordinates remain stable.
  Save the value in the instance snapshot. It follows the preset across
  scenes and survives micro preset changes. The existing bypass, worker
  retirement and DMA paths consult this same bit. The setting does not
  allocate a second tail processor.

The binary stays inside LMD1 flag 0x10. UI 2 sets bit 6 of the trailer's
first byte. Bits 0–5 hold the group count (0–32). Bit 7 independently
selects the variable sequence header. Group 0 means root, 1–32 identify
groups, 63 identifies TAILS/SYNC and 62 identifies other SETUP controls.
List existing pedal behavior controls in `"setup": {"fields": ["MOMENTARY", "MOM RETRIG"]}`
alongside optional `sync`. The host inserts SCENE first. SETUP starts a fresh
page and continues across as many pages as necessary. Visibility rules apply.
Set `"panel": "inline"` on a top-level leaf group to keep its fields in
the root list. The default `"menu"` opens a submenu. Both remain open
sections in the editor. Inline and setup.fields require op 9 page 2 flag
0x08 (0.4.6) in addition to UI 2. A group's first byte holds its earlier parent
index in bits 0–4, inline in bit 5, column in bit 6 and an optional editor alias in bit 7.
Aliases occupy 16 bytes each in group order after all rules, before the
length footer. The parent constraint prevents cycles. A group is emitted
at the first visible descendant. Empty groups disappear. BACK and group
references have no DSP indices. USB and BLE deliver the same trailer via
ED_SLOT mode 5. Query op 9 page 2 and require revision 1, flag 0x04
before starting an upload. SPL2 and Minimum DMA retain flags 0x01 and 0x02.
DSP ABI stays 1.4. The firmware only reads binary data in the foreground.

### Previous UI declarations

```json
{
  "sections": [
    {"title": "Global", "fields": ["MODE"]},
    {"title": "Voice {}", "kind": "column", "repeat": ["A", "B"], "fields": ["{} LEVEL"]},
    {"title": "Advanced", "kind": "advanced", "fields": ["TRIM"]}
  ],
  "controls": {
    "A LEVEL": {"widget": "slider"},
    "TRIM": {"editable": ["MODE", [1, 2]], "limit": [["MODE", 2], 80]}
  }
}
```

Sections appear in declaration order. Consecutive columns share a grid.
Within a section, `metadata.order` sets the control order on both displays.
The pedal presents a flat list of visible controls. Omitted fields use the
standard layout. Titles accept up to 15 printable ASCII characters. A module
may have up to 32 expanded sections and 255 control rules.

`editable` accepts the same equality or value-set condition as `visible`,
or `false` for an unconditional read-only field. `limit` supplies a
condition and an inclusive maximum on the parameter's existing grid.
These rules constrain interactive edits. Stored values remain available when
the condition changes. Widgets are `auto`, `slider`, `select` (choices),
or `semitones` (wire values 0–48 represent −24…+24). Supply physical scales
and value labels through the existing parameter descriptors.

For the existing four-pattern, 16-step sequence port, declare
`metadata.sequence_controls` and add a `sequence` object to the UI file.
`pattern` references the 0–4 selector. `steps` lists the sixteen distinct
0–48 parameters in playback order. Optional `free_rate`, `hold`, and
`hold_retrig` reference the associated controls. Factory positions 0–3
show immutable bank data. Copy to Custom copies the selected bank row
to those sixteen controls and selects position 4. On the pedal, press
PARA on a factory step to copy. See the PITSCHMASCHINE UI file for a
complete declaration.

SPL1 supplies its IR selector and long-mode indices in its existing resource
descriptor. The NAM layer-split profile exposes its capture action through
the same editor capability response. A synchronous host-control module may
bind `"service": "freeze_foot"` to one 0–2 OFF/LEFT/RIGHT parameter.

LMD1 flag 0x10 adds a trailer after the migration rows. It contains two
counts, twenty one-based sequence bindings (zero means absent), two bytes
per parameter (section and widget), 17-byte section records and 8-byte
conditional/service records. The trailer ends with its own little-endian
length before the existing LMD1 length. Hosts advertise support in bit 6
of capability byte 5. ED_SLOT mode 5 returns revision-checked pages of
up to 96 bytes plus SPL1 resource indices and the total layout length.
The editor shares the existing module definition cache for incremental reads.

### Onboard sequence editor

A packed module may put 2–32 unique parameter names in `sequence.steps`
in playback order. Each field keeps its descriptor range, increment, choices,
unit and widget. Bind `sequence.length` to an integer parameter with minimum
at least 2, maximum equal to the step count, and increment 1. Without this
binding the length is fixed. Hidden steps keep their packed values. All fields
must fit the module's existing snapshot. Factory banks on profiles 4/6 still
require their original four rows of sixteen offsets. Only those banks declare
`metadata.sequence_controls` and the pattern service roles.

Example UI for a three-position sequencer:

```json
{"sequence":{"steps":["First","Second","Last"],"length":"Count","playhead":true}}
```

With `playhead: true`, reserve byte zero of synchronous instance state as a
mailbox. Call `llfx_sequence_playhead(state, one_based_position)` after each
audio block. Zero clears the marker. The foreground samples this byte at LCD
cadence. Worker/split modules can use the editor without a playhead.

In the UI trailer, bit 7 of the section count selects the variable header.
After section/rule counts and four existing service refs come the one-based
length ref (zero for fixed length), capacity, playhead flag, then exactly
capacity one-based step refs. The fields, sections, rules and size footer
follow as before. Legacy trailers retain their 22-byte headers and work
as fixed 16-step bindings. No DSP port or preset fields are added.

On the pedal, open EDIT with PARA. Turn to select, press to toggle value
editing. The cursor moves across pages as you turn PARA. For a variable-length
sequence, hold and turn PARA to resize directly on the graph. Release
to continue in the previous mode. HOME returns to the effect.
Any other panel button or footswitch closes the sequence on its first press.
Edits apply immediately to the working preset. Use the usual LLP save command
to store the preset in flash. Factory material is copied to CUSTOM on the first value adjustment.

## Retained control state on bypass (M12)

Synchronous ABI 1.4 modules may declare `"retain_bypass_state": true` with at least 16 state bytes. Only the first `LLFX_RETAINED_STATE_BYTES` (16) bytes survive the foreground bypass scrub. They must contain control state only, never audio samples or pointers. The remainder is cleared before processing resumes, with `LLFX_RESET` asserted. Fresh installation/replacement still zeroes all state. Modules must resynchronize event counters on reset without replaying old edges. The LMD1 flags byte uses bit 5; FX_SLOT_COUNT capability byte 6 bit 5 advertises support. Older firmware rejects the new flag. No CPU work is scheduled during bypass by this option.

## Contextual time choices

On packed modules with native Sync, a field may declare parallel lists
`"choices": ["0.125", "16"]` and `"sync_choices": ["1/128T", "GRID/2"]`.
Supply unsigned decimal milliseconds as strings and one division per step
(`1/N`, `1/NT`, `1/ND` or `GRID/N`). The existing 11-character limit
applies to the combined record. The SDK keeps the compact legacy spelling
`.125 1/128T` or `16ms GRID/2` so choice hashes and preset coordinates remain
stable. Hosts with Sync label support resolve these records from the current
native Sync value on display. Older hosts display the combined text.
The stored index and its interpretation by the DSP stay unchanged.

### NAM worker port

NAM profile 5 copies Model, Input Gain and Volume into bytes 0–2. Bank, split,
suffix and reset occupy bytes 3–6. Profile 7 extends the runtime port with
Bass, Mid and Treble in bytes 7–9. The stored packed snapshot appends those
three controls at bytes 3–5. It retains the existing LLP tag, ID and control
indices. Firmware with profile 5 support alone rejects profile 7. The
execution capability page (op 9, index 2) advertises bit 7 for the new host.

The editor reads installed models using op 66. Its request carries the
library revision and a zero-based list offset. Each response page contains up
to seven records with u32 bank ID, u8 model index and a 12-byte label. ED_EDIT
action 28 selects a model with a revision-checked slot, u32 bank ID and model
index. Presets store the selected bank ID and its local model index.

## Optional instance footswitch over MIDI

For packed ABI 1.4 modules that use the host switch counters and have UI metadata version 2, add `"foot_midi": true` to the module JSON and bump the module version. The SDK appends the two reserved descriptors below to the parameter list and SETUP after all existing fields, including TAILS. It updates stable offsets for the appended fields, advances the wide snapshot schema where required and fills factory defaults. Leave enough room in the snapshot and check the emitted metadata. Existing descriptors and the process entry point keep their ABI.

| Reserved trailing descriptor | Range | Default |
|---|---|---|
| FOOT SOURCE | 0 LOCAL, 1 MIDI, 2 BOTH, 3 OFF | 0 |
| FOOT CC | integer 0–127, step 1 | 0 |

The host recognizes this ordered pair by its reserved names and scalar ranges. Learn is an editor or pedal action. The stored CC is always numeric. The standard instance snapshot owns both values. Loading a micro preset preserves the active instance routing. Older binaries without the pair retain local operation. Distribute these new modules for COMPUTE 0.7.0-midi or later.

Consume `llfx_foot_held(p, LLFX_FOOT_UP)`, `llfx_foot_presses(p, LLFX_FOOT_UP)` and `p[LLFX_HOLD_CANCEL]` as usual. The host joins physical, USB and BLE contacts before counting transitions. A hold ends when the final contact lifts. Cancel stale holds on cancellation changes. Keep the effect's own HOLD, LATCH, retrigger, ramp and freeze logic. No module MIDI port or assignment slot is required for this feature. See [ROTOVIBE](../../modules/pedal-effects/optical-vibe.json) and [MIDI storage](../../docs/LLP.md#global-midi-and-llp5).
