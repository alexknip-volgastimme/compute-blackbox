# LLFX gain staging

The reference instrument signal is **−18 dBFS RMS at 48 kHz**. Measure RMS against 8,388,608 counts and peaks against the same scale. A full-scale sine reads −3.01 dBFS RMS. Use the same input waveform on both sides of a comparison. Report both the RMS difference and peak level. A sustain pedal, a gate, a filter and an ambient return can legitimately have different RMS readings.

## Audio contract

| Point | Representation and level |
|---|---|
| ADC and RAW INPUT | Signed PCM24, −8,388,608 to +8,388,607. Decode packed hardware words once at ingress. |
| Headroom-capable LLFX | Signed interleaved int32, identical units, range −67,108,864 to +67,108,863. Three guard bits provide 18.06 dB above converter full scale. |
| Master and DAC | Apply the Master gain to the signed graph signal, then saturate to PCM24. A converter overload sets the existing CLIP indicator. |
| USB audio | The PCM16 endpoint is a physical format boundary. Convert there. |

Declare `"audio_headroom": true` in the manifest when the module accepts and returns this signed range. The SDK sets bit 7 of the scheduling byte at offset 34 and defines `LLFX_HEADROOM`. The library/loader capability is bit 7 of byte 5 of the effect-capability reply. Existing profile 1 payloads retain the PCM24 contract. A route inserts a saturating conversion when a wide producer feeds a narrow consumer. NAM's fixed-point inference input uses this contract. GLITSCHMASCHINE converts only at its packed sampler write and keeps the original graph signal for its dry path.

Use `llfx_audio_sample(x)` for graph output in PCM counts. An internal float value of 1 represents codec full scale when using normalized calculations. Keep guard bits across sums and gain stages. Use float or a sufficiently wide integer for multiply-accumulates and fade deltas. Sign-extending the low 24 bits of an already signed graph word wraps peaks. Saturating it to 24 bits before a downstream cut flattens them.

## Black Box voltage calibration

The measured Black Box reference is **1 FS = 1.62 V peak**. A sine with a
0 dBFS peak has **1.146 V RMS (+3.4 dBu)**. The voltage scale uses the codec
reference of 8,388,608 PCM counts per FS, including when a graph sample carries
guard bits.

New circuit models that work in volts must include [`calibration.h`](calibration.h)
and use `llfx_pcm_to_volts(sample)` at the model input and
`llfx_volts_to_pcm(volts)` at the graph output. Use
`LLFX_BLACK_BOX_FS_VOLTS_PEAK` whenever you need the full-scale reference
directly. Keep circuit thresholds, bias and supply rails in volts.

The input helper takes a signed, right-aligned `int32_t` in codec PCM counts.
For RAW INPUT, decode the sample with `llfx_raw_input_sample()` first.
The output helper scales back to PCM counts, truncates toward zero and applies
the declared LLFX output limits. With `"audio_headroom": true`, ±3.24 V maps
to ±2 FS, and the graph can carry up to 8 FS in magnitude. The default PCM24
contract saturates at the converter limits. The positive integer endpoint
is one count below the magnitude of the negative endpoint in both formats.
The helpers use single-precision floats, so round trips can differ by a few
counts. NaN converts to silence and infinities saturate.

## Effect design

- At neutral gain, preserve both channels and the integer sample wherever the algorithm permits. A linear EQ with flat bands passes the entire stereo input. A user IR with coefficient 1 at tap 0 and Volume 100% passes the cabinet's mono input at unity.
- Sum dry and wet according to the declared controls. Apply a calibration trim only to the signal that control represents. Keep original stereo dry when a mono wet source is panned or duplicated.
- Keep intentional circuit saturation and feedback coloration in the model. Select the storage scale of a compact delay line explicitly. For example, a normalized Q14 history has about +6 dB of write headroom, with its corresponding reciprocal on read. Test the first pass, later repeats and maximum supported feedback separately.
- A normal serial slot has gain 1. A two-branch parallel graph sums one half of each branch. Identical parallel dry branches therefore have unity gain. Sum independent harmonizer voices at their individual faders and pan gains.
- Calibrate against the nominal stimulus and instrument DI with default controls. Prefer fixed, control-rate compensation after the intended circuit and before conversion to integers. Preserve user boost, expressive dynamics, loop behavior and independent dry level. Also test a hot signal followed by downstream attenuation to expose clipping invisible to an output peak meter.

## Regression

From the repository root, build the release with `make m9-ble`, then run `make gain-staging-test`. The test renders every catalog package in strict COMPUMULATOR, checks nominal gain against the recorded reference, and tests stereo unity, branch summing, dry/wet, coherent voices, echoes and cabinet linearity. Artifact directories contain the scenarios, WAVs, reports and a CSV. To supply an additional nominal instrument recording, run `python3 tests/gain_staging.py build/m12-headroom-01/*.fwsc /tmp/compute-di --di recording.wav --only catalog`. The WAV must contain stereo PCM24 at 48 kHz. DI runs enforce peak and execution checks and report the gain of that performance.

See the [catalog measurements](../../docs/evidence/llfx-gain.csv) and [release measurements](../../docs/LLFX-GAIN-AUDIT.md).
