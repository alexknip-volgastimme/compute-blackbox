# SPRING

WET, DRY, DECAY, DWELL, TONE and WIDTH share the scrollable effect menu. SETUP has
standard TAILS, KICK, FOOT SOURCE and FOOT CC. The local KICK gesture uses the
host's UP contact. MIDI and BOTH use the same host contact counter and MIDI
Learn as other LLFX. Enable KICK, set FOOT SOURCE to MIDI or BOTH and
edit FOOT CC. Press MOD + PARA or turn PARA past 0 or 127. In the connected
editor, click Learn beside FOOT CC. Send the desired CC and save the preset.
BOTH joins held contacts into one logical footswitch.
LIVE keeps the host's short-release navigation behavior. At WIDTH 0 the two springs already contribute to one mono
wet signal. WIDTH spreads their difference around that signal.

The synchronous 48 kHz entry applies the electrical driver before filtering
and decimating its output to 12 kHz.
Each spring uses two cascades with different coefficients and two- and
three-sample stretches. Delay peaks near 2 and 3 kHz separate the chirps.
Opposite reflection polarities and passive cross-coupling give different
return patterns. TONE opens the driver winding, pickup and reflection
filters. DWELL changes drive saturation and transient emphasis.
A common pickup envelope controls overload without changing the mono sum.
A 48-tap FIR protects the 12 kHz tank against aliasing. Four polyphase
branches of the same filter reconstruct the wet mid and, when needed, the
side at 48 kHz. The two passes add 47 samples of group delay to the return.
The original stereo dry samples enter the mixer at their original time.

The circuit is an economical approximation of the dual-dispersion approach.
Tuning uses the published impulse-response spectrograms of the Olson X-82 and
Leem KA-1210 tanks as reference points for the chirp and reflection structure.
[Parker and Välimäki, Efficient Dispersion Generation Structures](https://doi.org/10.1155/2011/646134) · [Bilbao and Parker, A Virtual Model of Spring Reverberation](https://doi.org/10.1109/TASL.2009.2031506)

KICK drives damped modes at 112, 335 and 985 Hz and sends a burst and irregular
collisions into both lines for 450 ms. Four overlapping strike envelopes
share the modes. A fifth simultaneous strike replaces the oldest rattle
without clearing the modes or either tank line. The extra work stops after
the last envelope. The mechanical input bypasses DWELL.

## Levels

SPRING and REVERB use the LLFX OFF, −60 to +6 dB level scale.
DRY defaults to unity. WET starts at −9 dB in SPRING and −14 dB in REVERB.

The active SPRING ID is `0x53505231`. The earlier `0x53505247` is a
separate [legacy effect](../../archive/llfx/spring/).

## Model verification

With 0.7.8 Legacy at 360 MHz and fixed DMA8, strict COMPUMULATOR measured
12.08% CPU0 IRQ duty at WIDTH 0, 13.29% at full width and 14.40% with eight
overlapping KICK presses over the capture. NAM → CAB Short → SPRING under
edits and strikes peaked at 108.81 µs with 57.84 µs minimum slack. The FIR
histories add 240 bytes per instance for a total of 6,372 bytes.

At unity wet with DRY off, TONE 100 and DWELL 50, a 0.012 FS sine at
3,503 Hz produced an image at 8,497 Hz at −72.4 dBc (v3 −14.6 dBc).
The fundamental changed by −0.03 dB. Reversing the input and measured
frequencies reduced the folded tone by 36.5 dB. At default tone and decay,
twelve KICKs spaced two seconds apart measured 4.8 dB lower RMS than v3.
Their strongest spectral peak moved from 179 to 112 Hz.

```sh
python3 tests/reverb_levels.py
mkdir -p build/host
cc -std=c11 -O2 -Wall -Wextra -Werror -DLLFX_HEADROOM=1 -Isdk/llfx tests/spring_tank.c -lm -o build/host/spring-tank
build/host/spring-tank
```
