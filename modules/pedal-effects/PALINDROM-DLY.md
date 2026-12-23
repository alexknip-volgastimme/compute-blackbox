# PALINDROM DLY

PALINDROM DLY is a stereo reverse delay in the DLY category. The dry signal keeps its original stereo channels and timing at 48 kHz. A polyphase halfband converts the mono wet input to 24 kHz and reconstructs the stereo return at 48 kHz. WET sets the repeat level and DRY sets the direct signal level. Both offer mute and −60 to +6 dB.

| Page | Control | Range | Factory Default |
| --- | --- | --- | --- |
| 1 | TIME | 10–1200 ms | 250 ms |
| 1 | FEEDBACK | 0–100% | 35% |
| 1 | RETRIG | OFF / ON | ON |
| 1 | WIDTH | 0–100% | 70% |
| 1 | WET | MUTE, −60 to +6 dB | −9 dB |
| 1 | DRY | MUTE, −60 to +6 dB | 0 dB |
| 2 | MOD RATE | 0.05–10 Hz | 0.35 Hz |
| 2 | MOD DEPTH | 0–100% | 10% |
| 2 | MOD SHAPE | SINE / TRIANGLE / SMOOTH RAND | SMOOTH RAND |
| 2 | LOW CUT | OFF / 10–1000 Hz | 100 Hz |
| 2 | HIGH CUT | 500–11000 Hz / OFF | 7500 Hz |
| SETUP | SYNC | OFF or Master Clock division | OFF |
| SETUP | TAILS | OFF / ON | ON |

SYNC uses the standard straight, dotted and triplet divisions and clamps the resulting window to the TIME range. The editor, MIDI assignments, micro presets and spillover use the standard LLFX services.

## Reverse engine

A single pool stores mono PCM16 in 64-sample blocks. Capture pushes blocks onto a stack. Playback reads that stack in reverse and returns each exhausted block to the same pool, where capture can reuse it. At a steady TIME the captured signal and its feedback go through the same reversal, so a phrase reverses again on every repeat. The main pool holds 29,824 samples (59,648 bytes), including space for partially used blocks during retrigger and resizing. A live instance requests 63,044 bytes (61.57 KiB) of private SRAM. All processing is synchronous on CPU0.

The audible return uses a short window-dependent crossfade across turns. An outgoing edge folds back briefly as the new window fades in. Feedback stays on the unblended reverse path. A single asymmetric limiter and a DC blocker protect the shared loop. The low and high cuts process the sum at each write, so they shape both the first repeat and successive repeats. Active FEEDBACK reaches unity. During detached spillover the loop ramps to at most 55% so even a unity setting decays.

WIDTH adds a stereo difference signal using two short taps off the same mono wet return. The taps produce width at zero modulation and cancel in the stereo sum. The modulation line uses phase-offset movement and cubic interpolation between the SMOOTH RAND targets. At zero depth the effect skips LFO updates once the current ramp has finished.

## Phrase retriggering and TIME edits

RETRIG uses the stereo peak of RAW INPUT before the gate and effects. The detector rearms after 140 ms below its quiet threshold, measured after a short peak release. Once armed, a new attack starts the recording on the corresponding 24 kHz sample. Capture takes its audio from the effect's actual chain position, so short latency from upstream stages places their attack later in that same recording. A prefix recorded before the trigger joins the playback queue. The current reverse fragment finishes, and its feedback remains in the pool.

TIME and tempo edits change the next complete window by up to a quarter of its previous length. The previous recording plays across the transition using fractional reads. Large edits can take several windows. During a glide, the recorder completes its windows so another attack cannot keep postponing the new length. Playback resumes ordinary phrase alignment when the glide reaches its target.

## Build and verify

Build with `make build/modules/pedal-effects/palindrom-dly.llfx`. Run the DSP and package checks with `python3 tests/palindrom_dly.py build/modules/pedal-effects/palindrom-dly.llfx`. Pass `--firmware <matching M12 FWSC>` to run the strict 360 MHz/DMA8 tests for the effect, MIDI edits, bypass and the reference chains. The tests generate internal PCM fixtures.

Strict COMPUMULATOR results on M12 Unified Legacy (0.7.7-memory), with the same phrase fixture across the following chains:

| Chain | CPU0 IRQ | Peak IRQ | Minimum slack |
| --- | ---: | ---: | ---: |
| Empty | 3.39% | 10.72 µs | 155.95 µs |
| PALINDROM DLY, Factory Default | 9.28% | 36.48 µs | 130.19 µs |
| PLATFORM → CABINET → PALINDROM DLY | 18.98% | 45.23 µs | 121.12 µs |
| NAM A2-Lite → CAB IR Short → PALINDROM DLY | 53.11% | 101.49 µs | 64.42 µs |
| NAM A2-Lite → CAB IR Short → PALINDROM DLY → SCHWARZLOCH | 58.60% | 109.23 µs | 56.68 µs |

The matrix held DMA8 without late or overwritten blocks. Host checks verified the alternating repeat order at 10, 50, 450 and 1200 ms and zero additional dry latency. Physical pedal measurements remain open.
