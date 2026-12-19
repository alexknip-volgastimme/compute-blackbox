# Tommy OD

This CPU0 effect models a modified LM833N Timmy overdrive. Gain and Bass drive the local clipping network. Feedback closes a second loop around Treble and the second stage. The stereo Dry Mix path adds the input independently of Volume and matches the seven-frame wet latency. The circuit runs at 96 kHz inside the 48 kHz module.

## Changelog

**v2 · Germanium modification** keeps ID `0x544F4431`, parameter order, ranges and stored switch values. **Existing presets saved with Clipping B now use germanium.** They can sound quieter, especially on soft notes. Check Volume after updating. A and C retain their v1 responses.

| Clipping | Circuit |
|---|---|
| A 2N7000 | Measured MOSFET setting |
| B 1N34A | Custom digital modification of the physical pedal, three series germanium diodes for positive feedback-port voltage, one in the opposite direction |
| C 1N914 | Measured asymmetric silicon setting, one positive and two negative |

The B curve uses published measurements of a BKC 1N34A by Kristjan Dempwolf, [DAGA 2018, equation 9 and table 1](https://pub.dega-akustik.de/DAGA_2018/data/articles/000108.pdf). The original pedal was measured with silicon in position B. The digital modification uses the forward power law with zero reverse current. It has no extra leakage or output gain correction. The instantaneous solve includes the linear conductance of both feedback paths. A piecewise rational inverse avoids per-sample iteration.

**v1** introduced the measured pedal with 2+2 silicon at B. The [older Tommy Overdrive](../../../archive/llfx/tommy/) has a separate ID.

[Model, validation and strict CPU0 results](https://github.com/alexknip-volgastimme/drive-profiler/blob/main/profiling/tommy-od-v2.md)
