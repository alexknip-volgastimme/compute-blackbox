# GLITSCHMASCHINE

A stereo glitch, stutter and freeze effect for COMPUTE. Load the local package into a slot, or install it in Flash for preset recall. The packaged release requires `m8-micro-01` or later and includes Subtle, Random Freeze and Destroy. [Installable module](../../../web/modules/pedal-effects-v1/glitschmaschine.llfx)

The module uses the SFX category tag for the pink Glitch color on the pedal. Install the updated module to apply it to an existing setup. To switch the whole effect on or off on m8-live-05 or later, select its slot in CHAIN and tap PARA. On earlier firmware, open the slot menu and select Bypass. The assigned footswitch controls the freeze while the slot is on.

| Hold | Mode | Playing the effect |
|---|---|---|
| Off | Either | Auto. Frame sets the capture interval. Density is the probability of playing a freeze for that interval. At zero the wet lane carries live input with Degrade. |
| On | Momentary | Hold the assigned switch to repeat the last Grain of input. Release to return to live audio. |
| On | Hold | The first hold freezes the input. The next hold releases it. With Latch Mute on, Dry cuts and returns on the first sample of the corresponding LLFX block. Mix still controls the wet level, so Mix at zero gives silence during the latch. |

COMPUTE sends the press immediately after debounce and clears the held state on release. HOLD claims the right switch. Holding the left switch enters TAP MODE and releases a pedal freeze. Both switches together retain the tuner gesture. Auto ignores Latch Mute. [Host controls](../../../sdk/llfx/README.md#preset-tempo-and-footswitch-input)

## Timing and sound

**Sync, Grain and Frame.** With m12-sync-labels-01 or the updated editor, the two controls show only the selected timing scale. Earlier pedal firmware still displays both scales together. With SYNC OFF, Grain spans 0.125–768 ms and Frame spans 1–6144 ms. A division sets the Frame clock directly. Grain length follows the ratio between the Grain and Frame note labels, so changing the clock scales the pattern together. For example, 1/8 Grain against 1/4 Frame repeats twice per frame. Six extra Frame choices carry the /2 and /4 subdivisions for old 1/64 and 1/128 patterns. Migrating a BPM preset selects its original Frame division and preserves the Grain ratio. The local Frame clock starts when Auto is selected. A tempo change preserves the elapsed fraction of the current Frame and updates the next grain repeat.

**Random** sets both the chance of choosing another length at a repeat and how far it can move in the ordered Grain choices. Random affects Grain duration only. Degrade follows its own setting, and Density and Chaos draw from independent random sequences. BPM lengths stay on named divisions at every Random setting. **Chaos** can reverse, skip, offset, halve or double the read speed of a repeat while its rhythmic duration stays fixed. **Clicks** defaults to On for hard splices, including when loading older presets. Off smooths wet capture, wrap and release transitions for up to 1 ms (shorter for tiny grains). Latch Mute still cuts and restores Dry immediately. **Shape** sets the grain envelope. Higher values extend smooth attack and release ramps on the grain itself.

**Degrade** reduces bit depth and holds samples on the wet lane, including while the input is live. **Destroy** requantizes and attenuates the frozen samples after reading them. Each pass hears the previous pass's damage. Fresh captures still use the original rolling input. **Mix** blends current Dry and Wet. **Volume** sets the output level after Mix. Existing preset values 0–100 keep their original gain (100 is 0 dB). The next twelve steps add 1 dB each, up to +12 dB (3.98×). Peaks above digital full scale clip.

For continuous light degradation, set Hold to Off, Density to zero and bring up Degrade. For a pitched stutter, select SYNC OFF, set Grain below 1 ms and hold a switch with Shape and Chaos at zero. For a disintegrating freeze, select Latch mode, turn up Destroy and engage the assigned switch.

## Storage and verification

The synchronous CPU0 entry processes native 48 kHz stereo at DMA8 or DMA16. Each input frame contributes to the current dry output. The module uses 64,032 bytes of private state, leaving 189,920 bytes of the shared LLFX arena. It requests zero latency and uses no worker, FFT or oversampling.

The rolling window holds 800 ms, covering all MS grains. The latest 53.3 ms uses stereo PCM16. Earlier audio uses the same four-frame stereo reconstruction as v2. A capture shares pages with the recorder until either side writes to them. Each copy handles 32 bytes. For longer divisions the read loop halves the selected duration until the fragment fits. At 30 BPM a dotted whole note spans 12 seconds and plays a 750 ms fragment sixteen times. The envelope, Random and Chaos still advance on the selected division. A held freeze can repeat indefinitely while fresh input continues to arrive.

Build with `make glitschmaschine`. Run `make glitschmaschine-test glitschmaschine-host-test` with the pinned JieLi toolchain. Tests compare packaged instructions with host C at both block sizes and exercise timing, press counters, hard dry mute, overlapping captures, 48 kHz alternating samples, a twelve-second freeze, Flash recall, scene masks and editor fields. Hardware IRQ headroom and physical switch response require a pedal.

The wrapping read phase and loop point follow Mutable Instruments Clouds. The independent Grain and Frame controls follow the Grain Strain concept. [Clouds LoopingSamplePlayer](https://github.com/pichenettes/eurorack/blob/master/clouds/dsp/looping_sample_player.h) · [Clouds MIT notice](../../../LICENSES/Clouds-MIT.txt) · [Full Bucket Grain Strain](https://www.fullbucket.de/music/grainstrain.html)
