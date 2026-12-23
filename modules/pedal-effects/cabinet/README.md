# CABINET

Standalone 48 kHz mono cabinet with a centered mic and stereo room reflections. Build from
the repository root with `make cabinet-test`. The output is
`build/modules/cab/CABINET.llfx`. The module has its own ID (0x4341424e).
CAB OPEN and CAB IR presets retain their existing IDs.

| CAB | Close mic | Source |
|---|---|---|
| SUHR V30 | SM57 | Suhr V30 4×12 closed |
| SUHR GREEN | R-121 | Suhr G12M Greenback 4×12 closed |
| HEDGE G1265 | SM57 | Suhr Hedgehog G12-65 2×12 open |
| VOX BLUE 62 | SM57 | Vox Blue 1962 2×12 open |
| IOMMI 412 | SM57 | Tony Iommi TI412S 4×12 closed |
| HERITAGE112 | MD421 | G12M Heritage 1×12 open |
| BN10 410 | FET 47 | BN10-200X 4×10 |
| BN15 115 | FET 47 | BN15-400X 1×15 |

**MIC** selects Balanced, Bright, Dark, Dark 2, Fat or Thin. Hedgehog and
Vox also have Rear. If the stored Rear selection is unavailable, the DSP
uses Balanced, matching the display. The selection returns on a compatible
cabinet. A short fade through silence isolates changes to the filter bank.

**SHIFT** moves all twelve CAB/MIC sections together. 50 is neutral,
0 lowers the tuning by six semitones and 100 raises it by six. This
scales the analog frequencies before the bilinear transform, so the
shift tapers towards Nyquist. AIR, THUMP and room timing stay fixed.
Knob changes update one section per block, up to five units per sweep.

**AIR** and **THUMP** scale the supplied EQ curves from 0 to 100% after
the mic and before the room feed. AIR combines a dip around 2.62 kHz
with a broad boost around 12.88 kHz (about −6.3 and +11.7 dB combined
at full depth). THUMP adds up to 11.25 dB around 73 Hz. Each bell uses
fixed poles and a smoothed depth control. At zero its processing stops.
Both default to zero and leave the direct input independent.

**ROOM** adds eight early reflections derived from the corresponding stereo
TLM 107 recording. The offline fit picks the strongest 0.25 ms interval per
window from 2 to 32 ms. Its signed level and channel energy imbalance set
the mid and side weights. The 24 kHz feed uses a half-band filter and a
single 1024-word delay with a custom floating-point encoding. **PRE-DELAY**
shifts all taps by 0–10 ms. **WIDTH** controls the room stereo width, from
mono to full stereo. At zero Room the processor skips the reflections
and invalidates old samples. There is no feedback or late tail.

**VOLUME** controls cabinet output. **MORE / MODE** offers stereo CAB, LR MIX
(left module input, mono cabinet) and RECORDING (left raw input, mono
cabinet).

**ADVANCED / DRY MIX** (MORE on the pedal) adds 0–200% of the signal
entering CABINET. At 100% the direct signal has unity gain, independent
of VOLUME, ROOM and PRE-DELAY. CAB mixes the original left and right
inputs into their respective outputs. LR MIX and RECORDING keep their
dedicated left output and add the right input to the cabinet on the right.
The default is 0%. CABINET adds no buffering to the direct signal.

## Rebuilding the coefficient bank

Normal builds use the checked-in bank. The optional generator needs the
original private 8cabs archive, NumPy, SciPy, a host C compiler and the
[Guitar-TECHS loops and attribution](https://github.com/alexknip-volgastimme/pitschmaschine/tree/049b8bbcae5870d5dd74d0b66f0f1b72eda1bdb8/assets/loops).
The recordings stay outside the module and repository.

```sh
OPENBLAS_NUM_THREADS=1 python3 modules/pedal-effects/cabinet/fit.py /path/to/8cabs.zip /path/to/assets/loops
make cabinet-test
```

The fitter optimizes one high-pass, one low-pass and ten peaking sections.
Each section occupies one 32-bit word. The runtime expands only the active
model. The fit targets magnitude, so the original time of flight, phase and
long decay can differ. The report compares level-aligned dB magnitudes
smoothed to 1/6 octave, sampled at 48 points per octave from 80 to 8000 Hz.
The comparison uses the first 512 samples of each source. Output trims target
a median change of −2 dB across five one-second DIs through all four RITMIK
AMP channels with Stomp off and on.
