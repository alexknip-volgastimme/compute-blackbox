# NAM DUAL v5

Mono A2-Lite at 48 kHz. Install [NAM with its reference capture](../../web/modules/pedal-effects-v1/NAM-DUAL.llfx) from the Amp category in LLFX Library. NAM DUAL v5 is available as an optional Library install and requires the COMPUTE NAM4 firmware.

Use **Add FX → Local LLFX / NAM**, **Library → Import LLFX / NAM** or **Browse TONE3000**. Select one to seven compatible `.nam` or `.namb` captures in the desired order. For combined JSON files the editor selects the 3-channel Lite submodel. A capture must specify 48 kHz directly or through its container. **Model** lists captures from all compatible installed NAM DUAL banks on the pedal and in Editor. Selecting a different bank stages it in the current slot and applies the same bypass state and controls. The hardware needs room for both banks during the switch. If there is insufficient SRAM or the route fails admission, the pedal keeps playing the previous bank. Upgrading a profile 5 bank enables it to receive non-neutral EQ settings from a profile 7 bank.

**Input Gain** rises linearly from silence at 0 to unity at 50, then linearly to 8× (+18.06 dB) at 100. Changes ramp over 64 frames. Above unity, peak limiting before the fixed-point model protects its internal sums. At settled boosts the model input ceiling is ±0.875, so at 100 the full 8× applies up to an input peak of about −19.2 dBFS. **Saved values above 50 drive the model harder after upgrading.** Start at 50 and readjust by ear. **Volume** retains the original linear range from silence through unity at 50 to 2× at 100. **Bass**, **Mid** and **Treble** shape the model output ahead of Volume and final PCM limiting. Bass is a 120 Hz low shelf, Mid is an 800 Hz bell with Q 0.7, and Treble is a 4 kHz high shelf. Each ranges from −12 to +12 dB in 1 dB steps and defaults to 0 dB. The DSP bypasses settled neutral bands and crossfades changes over 128 frames. Add a short CAB after NAM for captures that need a cabinet.

## Upgrade existing banks

Every imported bank contains its own engine. **Update All** can replace the factory module only. A plain LLFX replacement changes the file CRC that Micro Presets use to identify a capture. To preserve those links, do the following **before** updating or reimporting NAM.

1. Save your changes and make a full COMPUTE backup in the installer. Keep this original for rollback.
2. In Editor choose **Library → Import LLFX / NAM → Upgrade NAM in backup…**. Select the original `.compute-backup`. The conversion runs locally, downloads a separate copy and leaves the pedal alone. It needs access to the verified factory template.
3. Review the number of banks. **Restore in the installer replaces all pedal data.** Restore the new copy to the same pedal before making any more edits. Check a saved preset, each model and its Micro Presets. To roll back, restore the original backup.

The converter recognizes the released v1–v4 factory images and their imported bank layouts. It validates checksums, DSP bytes, geometry, controls and ordered bank ID. It copies packed weights directly, retains names and indices and relinks only matching Micro Preset resources. Ordinary presets remain byte-identical. An invalid or unfamiliar candidate stops conversion. A link already broken before the backup cannot be reconstructed this way. Use a pre-update copy. [Archived single-core NAM](../../archive/nam-legacy/) is a separate effect and is left alone.

## Execution

LLFX 1.4, ID `0x4e414d44`, execution profile 7. Each call processes eight stereo frames. The first three parameter bytes hold the model and gains. Bytes 3–6 carry packet index, prefix length, suffix flag and history reset. Profile 7 copies EQ controls into bytes 7–9. Older profile 5 banks keep their original three controls until upgraded. Each core uses the same Q20 history, Q24 weights and signed MACs. See [NOTICE](../../NOTICE.md) for the OpenPocket and EttoreBox sources.

CPU0 runs the input and a prefix of 23 residual layers. CPU1 finishes the preceding quantum and the head. Two packets carry the input, skip sum and boundary activations. The pipeline adds eight samples (0.167 ms), bypass adds none. The split starts at 12 for DMA8. DMA16 and larger start at 14 and keep that floor because consecutive quanta have less time for overlap. Every 16 quanta the host charges the rest of the route to CPU0 and can move the boundary by one layer. It only takes a layer back from CPU1 after completion. A busy worker pins its state. A miss latches bypass. Correct the load before re-enabling NAM.

One active NAM reserves CPU1. USB MIDI, ordinary synchronous LLFX and short CAB can run within the route budget. A second NAM, wet worker or ringing wet tail, Long CAB and USB Audio streaming compete for that reservation. No hardware accelerator or new admission exception is required.

[v3 optimization measurements, tradeoffs and reproduction](MEASUREMENTS.md)

## Verification

After building the paired firmware and LLFX, run the focused Legacy checks from the repository root. Each output directory must be new.

```sh
fw=build/m12-unified/COMPUTE-0.5.0-fft7-Legacy-BlackBox.fwsc
python3 tests/nam_gate.py "$fw" build/nam-gate
python3 tests/nam_gate.py "$fw" build/nam-gate-cab --cab
python3 tests/nam_gain.py "$fw" build/nam-trim
for rev in bcee25c da1e427 b7ed47a 2646ac0; do
    git show "$rev":web/modules/pedal-effects-v1/NAM-DUAL.llfx > "build/$rev.llfx"
done
node tests/nam_upgrade.mjs build/bcee25c.llfx build/da1e427.llfx build/b7ed47a.llfx build/2646ac0.llfx
python3 tests/nam.py "$fw"
python3 tests/nam_ab.py "$fw" build/2646ac0.llfx
python3 tests/nam_models.py "$fw"
python3 tests/nam_editor_browser.py
clang -std=c11 -O2 -DLLFX_SAMPLE_RATE=48000 -Isdk/llfx tests/nam_eq.c -lm -o build/nam-eq-host
build/nam-eq-host
```

Profile 7 adds 152 bytes of state per NAM instance for the filters and
crossfade. It retains the eight-frame return, the v3 inference kernels and
the existing CPU1 job. Model navigation keeps a 144-byte count and layout
cache on LIB4. Label requests read one short NOR record at a time in the
foreground. Cross-bank loads use the existing soft-mute and route admission
path. A code SRAM rejection detected before the NOR transfer leaves the
playing route undisturbed.

## Black Box check

The figures in the measurements are emulator results. Run this check on a physical pedal before drawing conclusions about cold starts, contention, radio load or audible transitions.

1. Cold boot with USB disconnected, empty saved preset, 48 kHz, MINIMAL, Overclock Off. Play a continuous DI. Add factory NAM and repeat from cold with a user bank. Record firmware build, bank CRC, model, actual DMA and the exact message on refusal.
2. In **Global Settings → CPU usage** record peak, free time, Run err, NAM C1 and misses. If available, turn PARA and photograph BOOT, BEFORE, AFTER and SRAM. On failure also capture RUN FAULT, EXCEPTION, RETIRE and FAULT TIMING before restarting. Include the mailbox request and completion counters. A quantum spans 4,000 ticks at 24 MHz.
3. At fixed DMA8 play for at least 6 min 1 s without changing models or bypass. This covers the common history wrap at 353.34 s. Repeat the transitions at DMA16. Capture line out during add, model changes, bypass, scene and preset recall, reorder and removal. Listen for gaps or clicks. Compare a reamped impulse with bypass, allowing for the eight-frame pipeline.
4. Repeat with short CAB and MIDI control over USB and BLE. Try Long CAB, DIGITAL DELAY and USB Audio in both activation orders. Confirm safe refusal, continued sound on the previous route and recovery after removing the conflicting resource. Repeat a saved preset at 396 MHz. Stop on any miss, worker trip or repeated recovery.
