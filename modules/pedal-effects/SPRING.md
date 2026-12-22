# SPRING

MIX, DECAY, DWELL, TONE and WIDTH share the scrollable effect menu. SETUP has
standard TAILS, KICK, FOOT SOURCE and FOOT CC. The local KICK gesture uses the
host's UP contact. MIDI and BOTH use the same host contact counter and MIDI
Learn as other LLFX. BOTH joins held contacts into one logical footswitch.
LIVE keeps the host's short-release navigation behavior. At WIDTH 0 the two springs already contribute to one mono
wet signal. WIDTH spreads their difference around that signal.

The synchronous 48 kHz entry applies the electrical driver before filtering
and decimating its output to 12 kHz.
Two stretched allpass cascades and different pickup and round-trip distances
give the two springs dispersive arrivals. The returns couple weakly and lose
high-frequency energy at each reflection. The group-delay peak is near 3 kHz.
DWELL adds soft driver saturation and input-driven attack emphasis with
partial level compensation. DECAY maps the dial to approximate in-band RT60.
A common pickup envelope controls overload without changing the mono sum.
Linear interpolation reconstructs the wet mid and, when needed, the side.
The original stereo dry samples enter the mixer at their original time.

The circuit is an economical approximation of the dual-dispersion approach.
Tuning uses the published impulse-response spectrograms of the Olson X-82 and
Leem KA-1210 tanks as reference points for the chirp and reflection structure.
[Parker and Välimäki, Efficient Dispersion Generation Structures](https://doi.org/10.1155/2011/646134) · [Bilbao and Parker, A Virtual Model of Spring Reverberation](https://doi.org/10.1109/TASL.2009.2031506)

KICK excites the spring lines directly. One damped case mode and a short series
of randomized rattles overlap across presses. A near-field pickup supplies the
initial impact while the two delayed pickups carry the dispersive response.
DWELL acts on the electrical driver. The same DECAY, TONE, WIDTH and MIX
controls apply to the impact and its tail.

The active module uses ID `0x53505231`. Existing presets using the original
`0x53505247` keep that identity and can use the
[LEGACY v3 archive](../../archive/llfx/spring/).

## Model verification

The LLFX declares 5,792 B of per-instance DSP state. Its complete package is
5,618 B. The strict COMPUMULATOR matrix used the published 0.7.7-memory Legacy
image at 360 MHz, with the catalog A2-Lite NAM model and Atlanta CAB IR Short.
The stress run changed all five musical controls over MIDI and sent eight KICK
presses. WIDTH 0 and WIDTH 100 were also measured independently. All cases
used DMA8. Peak and slack describe the worst block over the three runs of each
mode. CPU0 is the range of measured audio IRQ duty.

| Chain | Mode | CPU0 IRQ duty | Peak IRQ | Minimum slack |
| --- | --- | ---: | ---: | ---: |
| SPRING | FIXED8 | 10.85–11.27% | 36.56 µs | 129.18 µs |
| SPRING | MINIMAL | 10.85–11.29% | 36.11 µs | 130.54 µs |
| NAM → SPRING | FIXED8 | 49.42–49.82% | 98.98 µs | 67.69 µs |
| NAM → SPRING | MINIMAL | 49.44–49.85% | 96.44 µs | 69.68 µs |
| NAM → CAB Short → SPRING | FIXED8 | 54.70–55.10% | 102.76 µs | 63.90 µs |
| NAM → CAB Short → SPRING | MINIMAL | 57.96–58.37% | 111.19 µs | 54.89 µs |

In the matching solo run the empty chain used 3.39% CPU0 and default
SCHWARZLOCH used 12.81% and 64,820 B of state. WIDTH added about 0.25 percentage
points. Eight isolated KICK presses in 0.6 s added about 0.23 points compared
with KICK off. The steady capture had zero DMA errors or missing frames.
Representative NAM stress runs displayed NAM MISS 0 and RUN ERR 0. A
latched DMA ORDER FAULT also appeared after cold startup on the published
firmware, including with NAM → CAB Short alone in MINIMAL and NAM →
SCHWARZLOCH in FIXED8. Spot checks on the published 0.7.6 Legacy image
also held DMA8 for all three graphs. The full chain in MINIMAL peaked at
132.53 µs with 33.47 µs minimum slack and no DMA faults during capture.

The impulse spectrogram shows the first chirps bending toward 3 kHz and
repeating with increasingly overlapping reflections. Fitting the
550 Hz–2.2 kHz energy decay at 0.8 FS gives approximately 0.29, 2.10 and
6.26 s for the short, default and long settings. KICK on silence, repeated
presses, MIDI Learn, changing scenes and re-enabling, and TAILS on/off were
checked through the packaged entry and host. DSP checks also verified stereo
DRY passthrough at MIX 0, a width-independent mono wet sum to within one
PCM count per channel, and no oscillation on silence.

The hot-tone regression drives 3,503 Hz at 0.5 and 0.85 FS with MIX, DWELL, TONE
and WIDTH at 100%. Host wet peaks were 0.679 and 0.690 FS, with the 1,491 Hz
alias 44.9 dB below the fundamental in both cases.

```sh
mkdir -p build/host
cc -std=c11 -O2 -Wall -Wextra -Werror -DLLFX_HEADROOM=1 -Isdk/llfx tests/spring_tank.c -lm -o build/host/spring-tank
build/host/spring-tank
```
