# SPRING v2

WET, DRY, DECAY, DWELL, TONE and WIDTH share the scrollable effect menu. SETUP has
standard TAILS, KICK, FOOT SOURCE and FOOT CC. The local KICK gesture uses the
host's UP contact. MIDI and BOTH use the same host contact counter and MIDI
Learn as other LLFX. BOTH joins held contacts into one logical footswitch.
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
Linear interpolation reconstructs the wet mid and, when needed, the side.
The original stereo dry samples enter the mixer at their original time.

The circuit is an economical approximation of the dual-dispersion approach.
Tuning uses the published impulse-response spectrograms of the Olson X-82 and
Leem KA-1210 tanks as reference points for the chirp and reflection structure.
[Parker and Välimäki, Efficient Dispersion Generation Structures](https://doi.org/10.1155/2011/646134) · [Bilbao and Parker, A Virtual Model of Spring Reverberation](https://doi.org/10.1109/TASL.2009.2031506)

KICK drives three damped modes and sends a direct burst and irregular
collisions into both lines for 450 ms. Four overlapping strike envelopes
share the modes. A fifth simultaneous strike replaces the oldest rattle
without clearing the modes or either tank line. The extra work stops after
the last envelope. The mechanical input bypasses DWELL.

## Levels and presets

SPRING v2 and REVERB v3 use the LLFX OFF, −60 to +6 dB level scale.
DRY defaults to unity. WET starts at −9 and −14 dB respectively. The old
MIX slot now controls WET, including existing MIDI mappings to that index.
The N/9 and P/11 legacy layouts map every other saved field by its old bit
offset, including TAILS and the SPRING foot routing. These layouts cannot
convert a percentage to two dB levels. Old presets start with both level
defaults. Keep original presets for rollback before saving in the new format.

The active SPRING ID is `0x53505231`. The earlier `0x53505247` is a
separate [legacy effect](../../archive/llfx/spring/).

## Model verification

With 0.7.8 Legacy at 360 MHz and fixed DMA8, strict COMPUMULATOR measured
10.73% CPU0 IRQ duty at WIDTH 0, 11.03% at full width and 12.13% with eight
overlapping KICK presses over the capture. Empty chain measured 3.43%.
NAM → CAB Short → SPRING under edits and strikes peaked at 103.51 µs
with 63.16 µs minimum slack. SPRING uses 6,132 bytes of state, up 340 bytes
for dispersion, mechanical excitation and controls. REVERB remains at
39,460 bytes and measured 10.48% CPU0 IRQ duty.

At unity wet with DRY off, a 0.8 FS impulse at default controls showed
9.2 dB less RMS at 3.2–4.2 kHz over the first 500 ms than v1. The 1.8–2.15
kHz energy peak moved from about 24 to 50 ms. In-band decay estimates
(550–2200 Hz) were 0.33, 2.10 and 5.85 s at short, default and long DECAY.
Sixteen KICKs spaced two seconds apart gained 16.9 dB RMS over v1.
These host measurements leave final listening to the physical pedal.

```sh
python3 tests/reverb_levels.py
mkdir -p build/host
cc -std=c11 -O2 -Wall -Wextra -Werror -DLLFX_HEADROOM=1 -Isdk/llfx tests/spring_tank.c -lm -o build/host/spring-tank
build/host/spring-tank
```
