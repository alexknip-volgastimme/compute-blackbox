# LLFX SDK — native DSP modules for COMPUTE

LLFX is COMPUTE's native, independently installable effect format for the supported AC791N Black Box. The current 48 kHz runtime loads compatible pi32v2 executable modules into SRAM, with metadata-driven controls, per-instance state and resource/deadline admission. Modules can be installed in Flash and used by saved LLP presets; compatible firmware also supports temporary RAM loads.

The SDK describes ABI versions and execution profiles, synchronous processing, asynchronous CPU1 wet work, split convolution and host clock/footswitch services. LLFX 1.4 supports extended control descriptors and newer execution profiles; micro presets extend the container independently. Use the capability requirements of the module rather than assuming every historical firmware accepts it. The following sections preserve build-specific protocol details and older examples for compatibility.

Start with [the module catalog](../../web/modules/catalog.json), [effect sources](../../modules/) and [controls reference](CONTROLS.md). For current player workflows, see [LLP presets and scenes](../../docs/LLP.md). The [NAM module](../../modules/nam/) documents the experimental layer-split profile and its CPU1 reservation.

The optional [LLFX MIDI I/O extension](MIDI.md) covers MIDI metadata, per-block event timing and routing to USB or other instances.

## Categories

The [canonical categories](categories.json) define the panel menu order, short tags, RGB565 colors and native button groups. Use a short tag in `module.json`, such as `CMP` for Comp or `PIT` for Pitch. The SDK validates declared categories and writes their canonical tag. The pedal and editor recognize published aliases such as `COMP`, `PITCH` and `DRIVE`. A missing or unrecognized tag in an installed file appears under Other. The category remains part of the existing display field, so installed binaries retain their module IDs, ABI and parameter layouts.

Run `python3 sdk/llfx/categories.py` after editing the table to regenerate the firmware and browser definitions. In the public catalog, `origin` records the release family (`COMPUTE` or `LEGACY`). Provenance and package version are displayed separately from the native button group.

[Minimum hardware DMA](MINIMUM-DMA.md) documents static and conditional DSP requirements in ABI 1.4.

## Extended controls

COMPUTE 0.4.5 uses [UI 2](CONTROLS.md#ui-2-in-compute-045) for effect menus, inline editor groups, conditional visibility, sequence views and instance settings. The SDK packs one `module.ui.json` into the LLFX. For spillover, use `host_tails` in the module manifest. The same unit 4 wire descriptor still reaches the host.

LLFX 1.4 supports named choices and packs variable-width parameters into a 16-byte snapshot by default and supports opt-in 32-byte snapshots. Set `abi_minor` to 4. RITMIK AMP v2 uses nine independent one-byte fields. [Format and SDK example](CONTROLS.md)

Packed modules can opt into `"shared_tables": true` on M12-QM-OPT-01. The first descriptor emits its table as usual. Later descriptors can reference that entire table by its one-based offset if the encoded entries, count and stride match. The loader rejects forward references, partial overlaps and mismatched shapes before binding any code. The editor checks FX_SLOT_COUNT capability byte 6, bit 3. Omitting the option preserves the original sequential layout.

Native builds default to `"optimize": "size"` (`-Os`). Use `"optimize": "speed"` (`-O3`) when profiling the target shows a worthwhile improvement within the image budget.

## Module micro presets

Add an optional `micro_presets` array to module.json. For example, a two-control module can declare `[{"name":"Subtle","values":[25,100]}]`. Each row contains all descriptor values in declaration order. Names are unique printable ASCII, 1–15 characters. Values must be integers on their descriptor's min/max/step grid. The SDK emits container 1 when the array is absent or empty.

Container 2 sets header byte 4 to 2. After native text and all existing constants comes an MPR1 section. Its eight-byte header is ASCII MPR1, section version 1, row count 1–32, snapshot byte width and descriptor count. Each row has a 16-byte NUL-padded name followed by an ABI parameter snapshot (8 bytes for ABI 1.1, 24 for sequence profiles, 32 for opted-in modules, otherwise 16). The final little-endian u16 gives the section length including itself. The usual file CRC32 covers the section and footer. Text length, entry, ABI and port offsets retain their existing meanings.

Firmware m8-micro-01 adds USB capability byte 4 bit 1. Editor operation 50 uses the live revision and a zero-based chain slot. After the revision, send a one-byte action and a one-byte index. Actions 0–7 are list (seven rows per page, indexed by ordinal), export, load, save as, replace, rename, delete and import. List returns the total count followed by (row ID, name[16]) entries. IDs below 32 address factory rows, 128 and above address user rows. Save as and rename append a name[16]. Import and export exchange a 56-byte record: little-endian module ID, parameter prefix hash and resource CRC (three u32), field count, resource kind, two reserved bytes, name[16], and snapshot[24]. Resource kinds 0–3 denote no external binding, IR, embedded NAM and empty IR slot. A stale revision or incompatible resource rejects the edit. The extended form is 64 bytes with a 32-byte snapshot and byte 15 set to 1. For a stable extended record, byte 14 is 1 and byte 12 contains the stable schema revision. Legacy exports remain 56 bytes. A mixed user micro library uses the MPU2 header with 56-byte legacy and 64-byte extended records distinguished by byte 15. MPU1 remains the format for legacy-only libraries.

The pedal stores up to 48 user records in one copy-on-write directory object. Only explicit library edits write it. A micro preset loads into an instance; normal LLP save captures the resulting values independently. Appended controls take their defaults if the saved parameter prefix still matches. Footswitch ownership controls remain under the local preset's control.

## Preset tempo and footswitch input

Set `"host_controls": true` in the LLFX manifest. The builder emits stereo port profile 2 at header byte 33 and defines `LLFX_HOST_CONTROLS=1`. Capability bit 3 in the pedal's slot-count reply advertises this profile. The process signature and the first 16 parameter bytes are shared with port profile 1. Profile 2 works on CPU0, parallel branches, asynchronous wet jobs and SPL1 head/tail jobs.

| Parameter byte | Meaning |
|---|---|
| 16 | Wet discontinuity reset, reserved for synchronous modules |
| 17 | Effective master tempo, 30–250 whole BPM. Read with `llfx_master_bpm(p)`. |
| 18 | Held footswitches. Bit 0 is UP, bit 1 is DOWN. Read with `llfx_foot_held(p, foot)`. |
| 19, 20 | Per-instance UP and DOWN press counters modulo 256. Read with `llfx_foot_presses(p, foot)`. |

Starting with **m8-sync-01**, holding LEFT for 300 ms toggles TAP MODE. In that mode each debounced RIGHT press taps immediately. The next valid interval sets the manual BPM. External MIDI Clock has priority when enabled and receiving ticks. Outside TAP MODE a module with HOLD enabled claims RIGHT on press. Release ends momentary actions. The two-switch tuner chord still has priority.

### Native clock and hold (port profile 3)

Declare ordinary parameters with the following units. The packager selects profile 3, advertises its requirement in the file header and defines `LLFX_NATIVE_CLOCK`. Extension bit 3 of capability byte 3 identifies supporting firmware.

| Unit | Range | Purpose |
|---|---|---|
| `sync` | 0–18 | OFF, then whole through thirty-second notes, in straight, triplet and dotted groups. |
| `retrig` | 0–1 | Opt in to TAP edges while the instance and its RETRIG control are enabled. |
| `pedal_hold` | 0–1 | Assign the right footswitch to this instance. |

All three use step 1. The host supplies labels for the pedal and editor. Free-running modules read their usual Time or Rate. Call `llfx_sync_frames`, `llfx_sync_seconds` or `llfx_sync_hz` with that free value to select the effective duration or rate. Durations use 48 kHz frames even for internally decimated processors. Digital and EttoreBox delays have two seconds of history, Reverse Delay a one-second grain. Larger synced windows saturate at those limits.

| Snapshot offset | Meaning |
|---|---|
| 21 | Hold cancellation counter. Clear a pedal latch on change, including between worker calls. |
| 22 | Per-instance accepted RETRIG count modulo 256. Track the previous value in instance state. |
| 24, 28 | Effective division in frames and Hz as little-endian floats. Both are zero in free mode. |
| 32, 36 | First frame of this block modulo 2³² and quarter-note phase in 1/2,880,000 beat units. |
| 40 | Audio frame of the most recent accepted RETRIG. On a changed counter, use `llfx_retrig_offset(p, frames)` to find its sample within the job. |

Workers own their submitted snapshots until completion. Running tails retain their tempo. Tap edges reset the local beat phase only under internal clock. Each effect chooses its own response to a RETRIG. Profile-3 packed presets use the N discriminator in the existing LLP slot. The loader converts the private DIGITAL DELAY, NEBEL and GLITSCH division encodings and both old foot assignments on recall.

## Split modules and shared impulse responses

ABI 1.3 adds a CPU0 head, an optional CPU1 tail and separately installable 48 kHz impulse resources. CAB IR uses this profile. [Wire format and scheduling](SPL1.md) · [CAB build and controls](../../modules/pedal-effects/cab-ir/README.md)

## Asynchronous wet modules

On `m6-wet-01`, set `abi_minor` to 2 and declare `async_wet` with `block_frames` (32, 64 or 128), `return_blocks` (2), and `tail_quiet_ms` (1–65535). Choose a silence window longer than the longest possible gap between audible repeats. The package uses header byte 35 for the wet flag (1), bytes 60 and 61 for the two frame settings, and bytes 62–63 for the little-endian silence window. The SDK defines `LLFX_WET_FRAMES` when compiling this entry.

The CPU1 entry receives one full block of signed 24-bit interleaved stereo, replacing its input with **wet only**. CPU0 adds dry. Sixteen parameter bytes contain the usual u16 controls. A nonzero byte 16 requests a reset after startup or dropped input. Drop any outstanding DSP history before processing that block. Each job gets an immutable control snapshot. Keep state private to the worker. Compensate the two-block transport in the audible output wherever the algorithm permits. A time effect whose desired first wet event is earlier than the transport cannot fully compensate it.

From `m8-wet-01`, declare `dry_db` and `wet_db` as a pair with range 0–67 and step 1. Zero mutes the path. Values 1–67 encode −60 through +6 dB, with unity at 61. For asynchronous effects CPU0 captures the full input, then applies both faders when summing dry and the normalized worker return. Changes ramp over 64 frames. Turning either fader down preserves the feedback history. Synchronous effects apply the same gain law with `levels.h` in their own entry.

From `m8-polyharm-01`, `"unit":"pitch_st"` displays a 0–100 control as −24 through +24 semitones in steps of 48 cents. The module receives the original integer value.

Firmware `m8-tails-01` recognizes a final control with `"unit":"tails"`, range 0–1 and step 1. The panel and editor display Off and On. All library delays and reverbs default to On. Async modules reuse the wet worker's silence window. A synchronous effect declares `sync_tail_ms` (header u16 at offset 62), receives silent input during spillover and must discard its previous history when byte 16 is set on reactivation. Choose a window longer than any possible gap between repeats. On COMPUTE, once a synchronous instance has stopped processing, the host clears its private state in the foreground before reactivation, including for existing modules that ignore byte 16. A still-ringing instance keeps its history. CPU1 modules use their existing reset flag to invalidate stale samples without clearing audio rings in realtime. In either mode the bypassed guitar passes at unity.

The generic CPU1 mailbox accepts a function and a scalar job argument. A single CPU0 dispatcher submits work without waiting. A wet instance uses it only for a bounded block, so future parallel-chain or heavy-DSP clients can share it. When CPU1 is unavailable the firmware refuses new wet activations and keeps dry running.

### Hardware real FFT2048 and DUCK

On COMPUTE 0.5.0-alpha-fft, an ABI 1.4 async wet module can declare `"real_fft2048": true`. Reserve the first `LLFX_REAL_FFT_WORDS` signed 32-bit words of private state for the in-place transform. Read the CPU1 port with `llfx_wet_port(parameters)` from [wet.h](wet.h). Write 2048 real samples, submit with `llfx_real_fft2048(port, 1)` and poll with `llfx_real_fft2048(port, 0)` in subsequent jobs. A successful submit returns `LLFX_FFT_PENDING`. A busy submit leaves input intact and can be retried. After a successful submit, read or reuse the buffer only when poll returns `LLFX_FFT_READY`. The unnormalized result holds 1025 interleaved complex bins including DC and Nyquist. Choose the integer scaling to keep spectral components inside the signed 29-bit range. Retry or abandon from the module state machine without looping in a worker job. A fault returns `LLFX_FFT_UNAVAILABLE` and quarantines the DMA buffer until restart.

An ABI 1.4 async wet synthesizer with the existing DRY/WET pair can declare one packed `"unit":"duck"` control with range 0–100, default 0 and step 1. Contribute one value per wet frame through `port->envelope` when supplied. Values 0 and 65535 represent zero and unity on the common synthesis envelope. The host plays the envelope with the same returned block as the wet PCM and applies `DRY × (1 − DUCK × Envelope)`. Use the envelope that gates the synthesizer as a whole, including its attack and release. A muted WET fader restores DRY over the existing mix ramp. Bypass restores the normal direct signal while the configured wet tail can still play.

The host can briefly reduce the DUCK amount when it detects an attack on the current DRY input. It ramps to the DRY fader level in 0.5 ms, starts returning to the envelope-controlled level about 20 ms after the attack and completes the return over 30 ms. The current slice supplies the input, so the contour adds zero frames of delay and works while a module holds its wet sound.

Hardware FFT sets bit 7 in LMD1 metadata byte 9. The host advertises hardware real FFT2048 and DUCK in bits 4 and 5 of execution capabilities page 2. A module declaring either feature requires matching firmware for activation and installation. The experimental Hardware DSP diagnostic retains exclusive control of its FFT/Vector hardware in its own firmware profile.

### Real FFT256 for SPL1 tails

Declare `"split_fft256": true` in an ABI 1.4 SPL1 manifest with 128-frame blocks. Execution capabilities page 2 advertises the port in bit 6. With this profile, LMD1 metadata byte 9 bit 7 denotes FFT256. The existing async wet meaning of that bit stays FFT2048.

From the CPU1 tail, call `llfx_wet_port(job->parameters)` to borrow the host's 258-word workspace. A null port means the accelerator is busy or unavailable. Use the same software transform for that phase. `llfx_real_fft256(port, 0)` returns 129 complex bins from 256 signed samples. For inverse, supply those bins with zero imaginary components at DC and Nyquist and call `llfx_real_fft256(port, 1)`. The inverse includes 1/256 normalization. Both calls return `LLFX_FFT_READY` on success. Use block scaling to keep spectral components in the signed 29-bit range.

Only access the workspace inside the tail callback. The host bounds the wait on CPU1 and keeps the scratch reserved after a hardware timeout. Continue with the software transform if the call returns `LLFX_FFT_UNAVAILABLE`. The SPL1 phase and playback schedule is the same on both paths.

## Serial-chain build

Select `?version=m6-chain-01` in the installer. Connect the updated pedal and click **Load KENTAUR → MISTRESS to RAM**. On tempo-capable firmware the loader also includes DIGITAL DELAY v6 when the pedal supports independent output levels. It verifies the selected packages and replaces the live route as one operation. Loading a chain is temporary. Individual modules can also be installed in Flash. The serial engine supports 16 slot addresses, with actual capacity set by state memory, executable SRAM and deadline admission. Parallel uses slots 1 and 2. Clear higher occupied RAM slots before selecting Parallel.

Hold MOD while turning PARA to move ten steps per detent in numeric editors. Millisecond parameters move 50 steps. DIGITAL DELAY’s TIME is 20–2000 ms, default 363 ms. DIGITAL DELAY v6 also provides FDBK, TONE, SYNC and independent DRY and WET output levels. Feedback reaches 0.95.

LLFX ABI 1.2 supports wide parameters and variable-sized private state. Set `abi_minor` to 2 in metadata. Each 16-byte parameter descriptor holds an eight-byte NUL-terminated label, little-endian u16 minimum, maximum and default, a u8 step and a u8 unit (0 plain, 1 milliseconds, 2 dry dB, 3 wet dB, 4 Tails, 5 signed semitones). Process receives consecutive little-endian u16 values. State length combines header offsets 26 (low u16) and 38 (high u16). The state arena is 248 KiB. ABI 1.1 modules keep byte controls.

USB-MIDI operation 9 returns the number of supported serial slots after the status byte. A chain uses BEGIN and WRITE with concatenated complete LLFX files, followed by commit operation 8 with the total byte size. Admission and publication cover all files together. Operation 10 takes a zero-based slot number as the argument and clears that RAM slot.

## RITMIK AMP

Build the four-channel 48 kHz guitar amplifier with `make ritmik-amp` and exercise its packaged entry with `make ritmik-test`. [Package, controls and model references](../../modules/pedal-effects/ritmik-amp/README.md)

## Build and load KENTAUR

The metadata sample rate sets both the package header and the compiler constant LLFX_SAMPLE_RATE. The latency build uses 48 kHz and ABI 1.1. Every module processes 8 or 16 stereo frames immediately in place and preserves history across calls. DMA32/64/128 use consecutive 16-frame calls. Build the current effects with `make kentaur mistress digital-delay`.

Use x86-64 Linux, Python 3 and the project's pinned JieLi toolchain. From the repository root, run the following commands to build the file independently of the firmware.

```sh
sh tools/setup-toolchain.sh
make kentaur
```

The underlying SDK command is reusable with other sources and metadata.

```sh
python3 sdk/llfx/build.py modules/kentaur/module.json modules/kentaur/kentaur.c "build/modules/KENTAUR.llfx"
```

Install the experimental m6-latency-01 firmware and connect one running pedal over USB. In the browser installer, click **Connect**, choose the slot and route, then click **Load effect to RAM**. The default file is the published KENTAUR. To send your build, select it under **Use a local .llfx file** before loading. To use Node 22+ instead, run these commands from the repository root. The uploader uses the same RtMidi dependency as the firmware CLI.

```sh
npm ci --prefix tools
node tools/load-llfx.mjs "build/modules/KENTAUR.llfx" 1 serial
```

The uploader also accepts the path to a downloaded file. On older builds slot numbers are 1 and 2. The serial-chain build accepts slots 1–16. A load replaces that slot, initializes its parameters and selects it on the pedal. An upgrade to a higher version of the same ID that appends parameters carries forward compatible positional values. Appended controls use their metadata defaults. The topology argument applies to the whole route. Serial runs occupied slots in increasing order. Parallel with both slots occupied uses two equal half-gain branches. A single occupied slot runs at unity branch gain.

```sh
node tools/load-llfx.mjs "build/modules/KENTAUR.llfx" 2 parallel
```

Turn PARA to select a parameter. Press, turn to adjust, then press to return to selection. DOWN toggles the selected slot on release. UP selects the other occupied slot on the effect screen. HOME returns to Master, where PARA can reopen either slot. Hold both feet for 0.7 seconds to tune silently. The detector reads RAW INPUT and exiting restores the route. Full bypass, with gate off and Master settled at 50%, passes exact signed 24-bit PCM.

## Install or remove an effect on M6

Connect the running M6 pedal in the browser installer. **Install effect to pedal** validates the bundled KENTAUR or the selected local LLFX and stores it under its module ID. Installing the same ID replaces that catalog entry. On BlackBox_972 each LLFX can use up to 65,534 bytes. The library has 78 data sectors, each holding 3840 payload bytes. An update needs free sectors for its entire new copy. The browser reads names and versions from the pedal on connect and after each change. Select an entry and press **Remove** to delete it. A damaged entry can be removed or repaired by reinstalling its module.

With a single installed KENTAUR, power-up selects slot 1 and opens the effect screen with its four metadata defaults. If several modules are installed, the lowest numbered playable catalog entry starts in slot 1. An empty catalog starts in RAW THRU. Select **Load installed effect** to read another installed entry directly into the chosen slot. **Load effect to RAM** still replaces the selected live slot temporarily. Installed files survive supported M6 firmware updates. Downgrading to an older firmware erases the M6 catalog. [Flash layout and software acceptance](../../docs/DEVELOPMENT-STATE.md#m6-persistent-effects)

## File format

The following table describes ABI 1.1. For ABI 1.4 see [Extended controls](CONTROLS.md). Integers use little-endian byte order. The file consists of a 64-byte header, parameter records in display order, native text and a final four-byte IEEE CRC-32 (the Python `zlib.crc32` of all preceding bytes). M5 and BlackBox_971 accept up to 4096 bytes. BlackBox_972 accepts even file sizes through 65,534 bytes, the maximum even size in a u16 transfer.

| Offset | Type | Meaning in format 1 |
|---|---|---|
| 0 | char[4] | `LLFX` |
| 4–7 | 4 × u8 | Format 1, ABI major 1, ABI minor 1, CPU profile 1 (pi32v2 R3, fprev1) |
| 8 | u32 | Exact file length including CRC |
| 12, 16 | 2 × u32 | Stable nonzero module ID, nonzero module version |
| 20, 24 | u32, u16 | Sample rate 48000 Hz, maximum call size 16 stereo frames |
| 26 | u16 | Zero-initialized persistent state bytes per instance, 0–4800 in m6-latency-01 |
| 28, 30 | 2 × u16 | Native text length, process entry offset from its start. Both are even. Entry is inside nonempty text. |
| 32 | u8 | Parameter count, 0–8 |
| 33 | u8 | Port profile 1. One interleaved signed 24-bit stereo input/output in 32-bit words, in place. No MIDI or auxiliary ports. |
| 34, 35 | 2 × u8 | Scheduling profile 1, bit 7 optionally declares audio headroom. Byte 35 selects execution features |
| 36, 38 | 2 × u16 | Declared algorithmic latency in frames, scratch bytes (0 in this ABI) |
| 40 | char[20] | Nonempty printable ASCII display name, NUL terminated. An optional NUL-terminated ASCII category follows within the same 20 bytes |
| 60 | u32 | Reserved, zero |
| 64 | 16 bytes each | A NUL-terminated printable ASCII name in 12 bytes, followed by u8 minimum, maximum, default and step. Step is positive and divides both the range and the default offset. |
| 64 + 16 × count | byte array | Position-independent native code. The final CRC immediately follows. |

The package builder checks the ELF architecture, allocated sections, relocations, entry symbol, sizes and control ranges. The loader independently validates the received file, CRC, versions, audio profile, declared resources, entry bounds and control metadata. Each changed ABI profile requires an explicit compatibility decision. Identical complete images share one immutable copy.

## Dynamic latency on synchronous ABI 1.4

Set `"dynamic_latency": true` and include `llfx.h`. The SDK defines `LLFX_DYNAMIC_LATENCY=1` and checks the return type. Supply `uint32_t llfx_process(void *state, const uint8_t *parameters, int32_t *stereo, unsigned frames)`. The argument registers stay r0–r3. On return, r0 holds one of these values.

- `LLFX_LATENCY_UNCHANGED` (`UINT32_MAX`) keeps the last value.
- Any other value sets the absolute algorithmic delay in 48 kHz stereo frames for this instance. Zero clears a previous delay. Exclude DMA and transport latency.

Start with the u16 `latency_frames` at offset 36. Report an effective change when audio switches paths, including the first call after a fresh start or a state scrub. Keep returning the sentinel while a pending control edit fades out the old path. PLATFORM v1 reports 5 for 2× oversampling and 0 for native or JAZZ. Use Library → PLATFORM → Details → Reinstall to replace an earlier v1.

The SDK prefixes native text with the 15 ASCII bytes `LLFX-LATENCY-R0` and version byte `0x01`. The length and entry offset include this descriptor. Legacy hosts jump directly to the same aligned code and ignore r0. New hosts bind a returning entry only for that descriptor on synchronous CPU0 modules. Untagged images retain their void signature. Wet workers, split entries and NAM keep their original contracts.

The existing NAM eight-frame alignment applies only while other active branch processors declare zero delay. No general delay line is added. COMPUMULATOR exposes `slot0.latency_frames` and `slot0.dynamic_latency` through the matching ELF, likewise for the other slots.

## Native ABI and host services

Include `llfx.h` and export `llfx_process`. The pi32v2 C calling convention puts the state, parameter vector, stereo buffer and frame count in r0–r3. Preserve the compiler ABI's callee-saved registers. State is 16-byte aligned, starts at zero on installation and belongs to one instance. ABI 1.1 passes u8 values in declaration order. ABI 1.4 uses the bit positions in its descriptors. Input words are sign-extended. The default audio contract uses −8388608 to +8388607. Modules declaring `audio_headroom` use the signed graph range documented in [Gain staging](GAIN-STAGING.md). Parameter and route edits publish between audio blocks. Bypassing pauses that instance's history and retains its parameters.

New circuit models that work in volts must use the [Black Box voltage calibration](GAIN-STAGING.md#black-box-voltage-calibration) and the helpers in [`calibration.h`](calibration.h).

ABI 1.1 has a single process entry and zero host imports. Use a single executable section containing position-independent instructions, local relative branches and immediate constants. Mutable globals, separate constant pools, external calls and link-time relocations are outside this profile. The SDK rejects objects requiring them. Persistent state belongs in the declared state region. Keep stack use small and bounded. Do all setup expressible as metadata at load time. A process function must finish in bounded time without allocation, blocking, I/O, flash writes, register access or retaining the audio buffer. Report any algorithmic delay in the manifest. M4 mixes the current block without branch delay compensation.

On M6 BlackBox_972, USB upload and foreground flash reads share a 65,534-byte buffer. The latency build reserves 14,496 bytes of SRAM for three aligned instance descriptors and histories. The loader uses first fit in the remaining executable image pool and shares identical live images. A replacement needs a contiguous extent while the old route is still live. On M5 the foreground receives and validates in a separate 4096-byte staging buffer. Three aligned 4096-byte banks follow resident RAM code in on-chip executable SRAM. The linker checks their end against the RAMTEXT boundary and the target PC guard covers that region. Copying uses the direct SRAM mapping and a pi32v2 `csync` before publishing the indirect call address. CPU1 is held stopped. Two user slots share the image pool and use distinct state. A spare instance, a spare image bank and alternate M4 route storage allow the foreground to prepare a replacement while the old route runs. Only admission and publication exclude the audio IRQ. A partial or rejected upload leaves the previous route available.

Native modules execute with firmware privileges. Install code from a trusted source. The CRC detects transfer damage. It provides no signature or runtime isolation. Publish the LLFX, its SHA-256, source revision, module version and required ABI together.

## RAM transfer protocol

Use the running firmware's USB-MIDI port. Each message uses the existing M-UPGRADE envelope `F0 pack7(00 59 cmd length24 body checksum) F7`. Length is little-endian. Pack7 emits successive seven-bit groups least-significant first. Checksum is the bytewise complement of the body sum modulo 256. Request command is 0x48 and reply command is 0x49.

All requests begin with an operation byte, nonzero u32 transaction ID and u16 argument. BEGIN (1) carries the total size as its argument, then zero-based slot and topology (0 serial, 1 parallel). WRITE (2) carries a contiguous file offset and 1–256 payload bytes. COMMIT (3) carries total size and ends at the common header. The eight-byte reply echoes the seven-byte request header plus one status byte. Status codes 0–6 mean success, format, ABI/profile, bounds, CRC, sequence and mode/load respectively. Wait for the matching reply to each request. Identical retries of a chunk or successful commit are idempotent. A new transaction ID supersedes an incomplete transfer.

## Persistent transfer protocol

M6 store-02 reports `BlackBox_972`. Use the same BEGIN and WRITE messages as a RAM transfer. To install, send PERSIST (4) in place of COMMIT with the same transaction ID and total size. A success acknowledges a verified persistent copy. Installation tries the new image in live slot 1 using the serial route. The directory can still be updated if live workload admission is unavailable.

LIST (5) takes a transaction ID, a count of occupied entries to skip and no payload. Start at zero and advance by the record count until a short page. On BlackBox_971 only page zero is supported. Its reply contains the common eight bytes followed by zero to four 33-byte records in catalog order. Each record contains the LE32 module ID, version and catalog generation, one damage flag, and a 20-byte NUL-terminated display-name field. A flagged file is excluded from boot selection. REMOVE (6) takes argument zero followed by the LE32 module ID and generation from LIST. Repeating a removal of an absent ID succeeds. A stale generation on a present ID returns sequence error. Read LIST again after an ambiguous response or reconnect. Status 7 means the catalog is full and status 8 indicates unavailable storage or a flash I/O error.

ACTIVATE (7, BlackBox_972) takes argument zero followed by the LE32 ID and generation, zero-based slot and topology. It validates the stored file and loads it into executable RAM. It supersedes a staged upload. Status 9 means the stored image is damaged. Starting with m8-load-01, load responses distinguish insufficient state RAM (10), insufficient executable RAM (11), no free instance descriptors (12), an occupied slot (13), a slot outside the parallel pair (14), a missing or replaced module (15), and failure to stop audio for loading (16).

## Reproduce acceptance

`make m5-accept` builds the core, the KENTAUR module and a three-control loader fixture. It runs the native programs from the model's SRAM, checks parameter migration and compares the complex response against an independent AC circuit calculation. [Results](../../docs/DEVELOPMENT-STATE.md#kentaur)

## Module metadata and compatible revisions

A Module ID identifies one effect across releases. The module version identifies a release and sorts catalog updates. The ABI and port profile describe the actual DSP calling convention. The Flash generation is a concurrency token for the installed entry. A new version or generation alone cannot make a preset reference missing.

Packed ABI 1.4 modules can opt into `metadata` in their manifest. Firmware advertises support in capability reply byte 4, bit 2. The SDK sets bit 7 of the container byte and appends an `LMD1` record to the packed label area. The DSP ABI remains the same. Older firmware rejects the flagged container before executing it.

- `order` is a permutation of the parameter names. `hidden` contains controls omitted from the generic UI. `visible` takes up to two conditions per control. For example, `"AUTO RATE": [["TALK", 201]]` shows the rate only at value 201. A list of values in the second position means any of those values, each in 0–15. Both conditions must pass.
- `promote` moves one declared choice immediately after the minimum in the pedal and editor. The control still stores and sends its original value.
- `stable` maps each parameter name to `[bit offset, width]` in the saved snapshot. These coordinates identify the control, independent of its name and DSP packing. Allocate nonoverlapping widths early and leave holes for removed controls. Keep their coordinates reserved across versions. In 128- and 192-bit layouts, zero means absent and the stored value is the raw value plus one. [32-byte layouts](CONTROLS.md#32-byte-snapshots) use the saved schema revision to identify absent fields. MIDI mappings use the stable bit offset when available. Factory rows stay in DSP layout. User micro presets and LLP use the stable layout when the module declares it.
- `legacy` describes old packed layouts using the LLP tag (`P` by default, `N`, `W` or raw 32-byte `X` otherwise), field count, micro preset schema hash and each compatible field's old bit offset and width. Old LLP snapshots have no layout hash, so choose at most one interpretation for a tag and count. Do not describe an ambiguous layout. Keep immutable legacy adapters for already published port quirks.
- `sequence_controls` selects the existing sequence-port editor controls for a module with the standard sequencer port layout.
- `input_peak` requests the same pre-graph input peak used by all requesting synchronous profile-2 modules. Read it with `llfx_input_peak(p)`. An empty object requests all blocks. `{"except": ["TALK", 201]}` suppresses capture in AUTO. The pointer is available for the current CPU0 callback. Do not read it while the request is suppressed. Native clock modules continue to declare the attack detector via their retrigger control.

Settings with a known stable coordinate carry forward and back, including controls that move in the DSP descriptor. The host rounds or clamps to the current range and retains the saved raw value until the control is edited. Standalone legacy binaries retain their original ABI. When a saved layout cannot be decoded, recall uses safe defaults and keeps the original snapshot for a later compatible revision. Parameter identity across arbitrary historical layouts cannot be recovered from a positional snapshot alone.

A successful library update refreshes every matching active instance, including bypassed and previously unresolved slots. The engine stages all copies before writing Flash. If the new route fails admission after the file is written, the playing graph is retained and the device reports the rejection. Reinstalling retries the active update. Available runtime SRAM and DMA admission can limit live replacement of a large chain.

## RAW INPUT sidechain

Set `"raw_input": true` in a packed ABI 1.4 manifest to borrow the original physical input for a synchronous CPU0 callback. The SDK sets bit 1 in the LMD1 flags byte. Device capability reply byte 4 advertises RAW INPUT in bit 3. Firmware and the editor reject the request on unsupported firmware and on asynchronous wet and dual-core NAM execution ports. SPL1 head callbacks additionally require capability byte 5 bit 5. Existing modules keep their current port layout and need no rebuild.

```c
const int32_t *raw = llfx_raw_input(p);
unsigned count = llfx_raw_input_frames(p, frames);
for (unsigned i = 0; i < count; ++i) {
    int32_t left = llfx_raw_input_sample(raw, i, 0);
    int32_t right = llfx_raw_input_sample(raw, i, 1);
    /* Use these as a detector input. Process pcm[] as usual. */
}
```

The pointer is read-only and valid only until the synchronous callback returns. It points at the current slice of the completed I2S RX bank before the Gate, auto-tap fade or effects. All requesting callbacks in both branches see the same slice. Samples are interleaved stereo at 48 kHz, with signed PCM24 right-justified in native 32-bit words. Bits 24–31 are unspecified. Use the accessor to sign-extend. The SDK exports `LLFX_RAW_INPUT_RATE`, `LLFX_RAW_INPUT_CHANNELS` and `LLFX_RAW_INPUT_BITS`. The available count equals the current DSP callback length when the pointer is present. It is zero and the pointer is null when a detached synchronous spillover tail is running on silence. Do not retain or pass the pointer to a worker.

The pointer occupies one native word after the sequence pattern pointer in the existing parameter port. It is separate from the pre-graph `llfx_input_peak()` and attack/retrigger fields. The current USB reamp route bypasses the guitar graph. The foreground admission profiler supplies a synthetic input slice to exercise raw-reading modules.

## Adaptive PCM16 delay

[multirate_delay.h](multirate_delay.h) implements one 48 kHz mono delay per
zero-initialized `LlfxMultirateDelay`. Pass the requested time in **48 kHz
frames** to `llfx_delay_time`. The component clamps it to 48,000 frames.
A caller can compare the original request with `MRD_MAX` to indicate LIMIT.
The line uses 12,001 PCM16 cells, a 24-cell mirrored end and two decimator
histories. Internal PCM represents approximately ±2.0 at 16,384 counts per
unit. Apply feedback gain and any send headroom before the write.

For each frame, call `llfx_delay_read`, form the output as
`tap.past + tap.direct * input`, then call `llfx_delay_write` exactly once.
A feedback caller can use the two tap components separately to avoid an
instantaneous loop. At zero time the direct coefficient reaches unity.
The current storage rate in Hz is `48000u >> line.shift`.

Above 250 or 500 ms the line changes to 24 or 12 kHz. Shortening a delay
restores the faster rate at 245 or 490 ms. Each 2:1 stage uses a linear-phase
31-tap halfband. The reader compensates 15 or 45 full-rate decimator frames
and evaluates the centered synthesis phases in recorded history. Changes
within a rate crossfade two taps over 240 frames. A rate change fades out
for 240 frames, starts a new recording epoch, waits for the new tap and
filter support, then fades in for 240 frames. `llfx_delay_discard` invalidates
the old epoch without clearing the PCM ring. Each instance owns its filters,
clock, hysteresis and transitions.

### Live editor readouts

An active delay module can report its actual storage rates using the
existing LLFX USB musical SysEx input and output on m8-midi-router-01 or
later. The editor sends `F0 7D 4C 44 01 token id0 id1 id2 id3 id4 F7`.
The ID occupies five 7-bit groups, least significant first. A matching module
replies with the same header, opcode 02, followed by (visible descriptor index,
rate) pairs and F7. Rate is 48, 24 or 12, with bit 6 set when the selected
division exceeds the available delay. The editor matches the token and ID
and attaches each readout to its control. It polls a unique enabled instance
of the selected module. Bypassed modules have no live readouts.

### AUX audio and instance limits

Synchronous packed 48 kHz modules can borrow one stereo send and one stereo
return during a CPU0 call. Include `aux_audio.h` and use `llfx_aux(parameters)`.
The host owns the storage. Each non-null endpoint contains exactly `2 * frames`
interleaved signed PCM24 words. Write every send word, leave the input untouched
and discard both addresses before returning. A null send cannot accept frames.
A writable send can still be priming; `send_valid` means the sink has started
consuming its audio. A non-null input is valid, including digital zero.
`frame` is the wrapping 48 kHz frame counter at the beginning of the slice.

For either key in `aux_audio`, use `true` for unconditional routing, omit
the key for no request, or supply a selector and a list of active values.
For example, `{"send":["MODE",[0,1]],"return":["MODE",[0,2]]}` makes MODE
0 duplex, 1 send-only and 2 return-only. The graph reserves declared directions
for enabled instances and resolves the selector in the audio callback.
Independent send-only and return-only modules can coexist. Bypass releases
the ports. The optional `max_instances` integer (1–255) limits copies of a
stable module ID throughout one preset, including bypassed slots. Omission
allows any count that fits the normal graph budgets.

These declarations use LMD1 flags byte 9 bit 3. Seven bytes follow the MIDI
record, before legacy layouts: limit (0 for unlimited), then for each of send
and return a one-based selector field and a little-endian 16-bit value mask.
With selector 0, mask 0 disables the direction and mask 1 enables it.
The optional AUX pointer follows the MIDI pointer. Existing port offsets,
snapshots and the entry signature are unchanged. Capability reply byte 5
bit 3 covers both declarations. ED_STATE index 6 with the current live
revision returns 16 per-slot instance limits. Status 21 reports an instance
limit and 22 reports an occupied AUX direction.

The experimental Black Box backend maps AUX to UAC stereo capture/playback
through its existing ASRC. Global REAMP has priority. Tuner uses the normal
USB monitoring path and retains its physical-output mute. The audio IRQ
never waits for the host. A direction changing owners requests a stream
re-prime; queued ASRC results from its old epoch are discarded. Profiling
uses independent scratch PCM instead of consuming live endpoint data.

USBMASCHINE LOOP fades to local audio if either direction is unavailable.
RETURN adds playback to local audio; SEND passes local stereo at unity.
Full wet uses external audio, including a DAW sending silence. A live but
misconfigured DAW cannot be distinguished from intentional silence. The
module introduces no local buffering. USB, ASRC and host buffers delay the
external path, so intermediate MIX can produce comb filtering.


SPL1 modules may declare `raw_input: true` on firmware advertising capability
byte 5 bit 5. The pointer is available only in the CPU0 head callback and is
advanced to that callback's first frame. The CPU1 tail cannot use the pointer.
The editor checks this capability before installing the module.
