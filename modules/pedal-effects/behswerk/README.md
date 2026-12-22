# BEHSWERK

Mono 48 kHz bass amp/DI for COMPUTE. The AMP panel's primary menu contains DRIVE, VOLUME, BASS, TREBLE and PRESENCE. Scroll to MORE for BLEND. The pedal displays four menu rows at a time.

The DI sends the input buffer directly to the loaded BLEND potentiometer. The wet leg runs through the V1 Early twin-T and PRESENCE stage, the DRIVE gain and asymmetric rail clip, and the recovery filters. Both legs share the LEVEL circuit, coupled Baxandall BASS/TREBLE network and output coupling caps. VOLUME zero mutes the LLFX output. BLEND preserves the V1 Early pot loading and frequency-dependent crossfeed at its endpoints.

The model follows [NoAmp Low Rider DI V1 Early at a8f387a](https://github.com/tehguitarist/NoAmp-Low-Rider-DI/tree/a8f387a9fe9854a24582b9b358801a65059295e6). The fixed linear stages use scalar sections obtained by the bilinear transform of the original circuit. The blend and Baxandall retain the trapezoidal capacitor states and move resistor-dependent terms to the control rate. Exact first-order antiderivative antialiasing and a 15-tap half-band pair cover the local 2× drive and recovery region. The bridged-T runs at base rate. The DI delay matches the FIR pair's seven frames. The small-signal even-harmonic corrections use a bounded float32 approximation to the source shapers.

Input volts use the Black Box jack calibration of 1.62 V peak per full-scale PCM. A fixed output trim uses NoAmp's V1 Early output scaling referred to the Compute jack. Comparisons drive both models with identical volts at the circuit input and remove that fixed output trim.

## Build and verification

With the [pinned JieLi toolchain](../../../tools/setup-toolchain.sh) selected in `JIELI_TOOLCHAIN`, run from the COMPUTE root.

```sh
make build/modules/pedal-effects/behswerk.llfx
node tests/agent_llfx.mjs
```

To compare with the original DSP, check out the pinned NoAmp commit with its submodules. Set `NOAMP` to that checkout. The comparison needs a C++20 compiler, zlib development files and Python with NumPy. The two helpers stream temporary measurement samples through pipes.

```sh
mkdir -p build/host
cc -std=c11 -O2 -Isdk/llfx modules/pedal-effects/behswerk/host.c -o build/host/behswerk
juce="$NOAMP/libs/JUCE/modules"
c++ -std=c++20 -O2 -DNDEBUG -DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 \
    -DJUCE_USE_CURL=0 -DJUCE_USE_FLAC=0 -DJUCE_USE_OGGVORBIS=0 -DJUCE_WEB_BROWSER=0 \
    -I"$NOAMP" -I"$juce" -I"$NOAMP/libs/chowdsp_wdf/include" \
    modules/pedal-effects/behswerk/reference.cpp \
    "$juce/juce_core/juce_core.cpp" "$juce/juce_core/juce_core_CompilationTime.cpp" \
    "$juce/juce_audio_basics/juce_audio_basics.cpp" \
    "$juce/juce_audio_formats/juce_audio_formats.cpp" "$juce/juce_dsp/juce_dsp.cpp" \
    -ldl -pthread -lrt -lz -o build/host/behswerk-reference
python3 modules/pedal-effects/behswerk/verify.py build/host/behswerk build/host/behswerk-reference
```

## Measurements

Against the pinned 2× V1 Early, the largest response difference was 0.233 dB at 30 Hz–12 kHz over 145 control settings, considering bins no more than 40 dB below each setting's maximum. In 28 nonlinear cases the maximum fundamental and THD differences were 0.106 dB and 0.230 dB. The low-B probe at 30.87 Hz and 1.62 V peak matched the reference peak within 1%.

Strict COMPUMULATOR on COMPUTE 0.7.7-memory, with firmware from `61522ed4`, 360 MHz and fixed DMA8. Default rows use separate instances and the same built-in input. IRQ duty includes the rest of the audio IRQ. SRAM below is persistent DSP state per instance.

| Module or workload | CPU0 audio IRQ duty | Peak IRQ | Minimum slack | LLFX | State |
|---|---:|---:|---:|---:|---:|
| Empty, Legacy | 3.39% | 8.22 µs | 158.43 µs | | |
| RED LLAMA, Legacy | 10.81% | 25.71 µs | 140.95 µs | 2,256 B | 152 B |
| TOMMY OD, Legacy | 12.61% | 23.75 µs | 142.91 µs | 6,072 B | 264 B |
| BEHSWERK v1, Legacy | 15.02% | 32.50 µs | 134.17 µs | 3,340 B | 344 B |
| BEHSWERK v1, Modern | 14.99% | 31.15 µs | 135.51 µs | 3,340 B | 344 B |
| BEHSWERK v1, Legacy with strong low B and MIDI changes | 14.93% | 39.90 µs | 126.07 µs | 3,340 B | 344 B |
| BEHSWERK v2, Legacy | 14.06% | 30.89 µs | 135.77 µs | 3,556 B | 344 B |
| BEHSWERK v2, Legacy with strong low B and MIDI changes | 14.00% | 37.12 µs | 129.55 µs | 3,556 B | 344 B |

LLFX v2 processes both 96 kHz samples at each stage before advancing to the next stage. The shared resident image grows by 216 B. Sampled Legacy IRQ stack peaks dropped from 988 to 968 B. CPU1 scheduled time on the default input changed from 1.931% to 1.942%. The module runs entirely on CPU0.

Legacy v1 and v2 produced bit-identical default PCM with the same 23 frames to first detected output, including seven frames of LLFX latency. In a separate 36,000-frame host comparison with controls changed on fixed block boundaries, PCM and filter states matched byte for byte. The 36,000-frame live MIDI runs had no missed deadlines, overwrites or stalls. Their PCM first differed after the second BLEND command. A parameter trace showed the firmware applied that command at different blocks. Physical-board measurements are pending.

BEHSWERK is distributed under [AGPLv3](../../../web/modules/pedal-effects-v1/BEHSWERK-LICENSE.txt). See the [source notices](../../../NOTICE.md#behswerk) for NoAmp, Tommy OD and the SDK.
