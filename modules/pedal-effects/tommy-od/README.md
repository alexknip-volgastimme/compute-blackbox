# Tommy OD

This CPU0 effect models a modified LM833N Timmy overdrive. Gain and Bass drive the local clipping network. Feedback closes a second loop around Treble and the second stage. The stereo Dry Mix path adds the input independently of Volume and matches the seven-frame wet latency. The circuit runs at 96 kHz inside the 48 kHz module.

## Changelog

**v3** brings 1N34A closer in level to the v1 silicon setting. Check Volume if you previously boosted it to compensate for v2. Each forward branch adds a fixed drop (0.90 V positive, 0.45 V negative). The slope at equal forward current and the charge equations remain unchanged. The new operating points can change the transient waveform. Dry Mix now extends to 200 (+6.02 dB). Values from 0 to 100 retain their original gain, with unity at 100. The labels below retain their original order and stored indices. ID `0x544F4431` is unchanged.

| Clipping | Circuit |
|---|---|
| 2N7000 | Measured MOSFET setting |
| 1N34A | Custom digital modification of the physical pedal, three series germanium diodes for positive feedback-port voltage, one in the opposite direction |
| 1N914 | Measured asymmetric silicon setting, one positive and two negative |

**v2** replaced the second silicon setting with germanium. The curve uses published measurements of a BKC 1N34A by Kristjan Dempwolf, [DAGA 2018, equation 9 and table 1](https://pub.dega-akustik.de/DAGA_2018/data/articles/000108.pdf). The original pedal was measured with silicon in the middle position. The digital modification uses the forward power law with zero reverse current. It has no extra leakage or output gain correction. The instantaneous solve includes the linear conductance of both feedback paths. A piecewise rational inverse avoids per-sample iteration.

**v1** introduced the measured pedal with 2+2 silicon in the middle position. The [older Tommy Overdrive](../../../archive/llfx/tommy/) has a separate ID.

[Model, validation and strict CPU0 results](https://github.com/alexknip-volgastimme/drive-profiler/blob/main/profiling/tommy-od-v3.md)
