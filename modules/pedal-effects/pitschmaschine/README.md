# PITSCHMASCHINE

Pitch shifter for COMPUTE at 48 kHz. The POLY PITCH SOLA engine aligns overlapping grains by waveform correlation. Both algorithms sum the input to a single mono wet voice with shared mono pitch history and feedback; the dry path retains stereo. The dry path and wet-only unison have zero added sample delay. Shifted voices read up to about 2040 frames of recent input. The combined interval and gliss range is −48…+48 semitones.

The factory sound runs PROBLEMATIK over 16 forward steps at the preset's sixteenth-note rate. For the demo, set Master BPM to 125. RATE's first position uses the native division. Its remaining positions cover 0.25…512 Hz (93.75 samples per step at maximum). Positions 1–100 retain the v1 rates up to 16 Hz. Each nine positions above 100 doubles the rate. Position 127 remains 128 Hz. GLIDE spans 0…500 ms.

RETRIG uses the native OFF / ON / TAP selector. ON restarts on a stereo input attack or an accepted tap. The STUTTER detector compares fast and slow envelopes of the dry input and allows 30 ms between attacks. TAP follows accepted taps only. The right pedal's MOMENTARY RETRIG control is visible in SEQUENCE and ALTERNATE. Outside TAP MODE, MOMENTARY, GLISS and MOM RETRIG respond on press. Releasing before 300 ms also advances the preset or live scene. A longer hold ends on release in the current preset and scene. Each restart takes effect at its audio frame.

Open **Manage FX → Preset** or the editor’s **Micro Preset** selector to load PROBLEMATIK, ARPEGGIATOR, UPWARD or DOWNWARD. Each selection copies all sixteen notes into the instance. In SEQUENCE every step is editable, including steps beyond the current playback length. Earlier LLP patterns are expanded on recall.


ALGORITHM follows MODE. POLY is the default. CLASSIC uses a mono wet voice with a decimated YIN period estimate and period-aligned overlap-add. Its combined interval is limited to ±24 semitones. Both modes return centered wet audio.

MOMENTARY ON passes dry input until the right switch is pressed and removes the feedback tail on release. New instances default to GLISS in STATIC. GLISS adds the GLISS PITCH while held. Release returns to the base pitch over GLISS FALL. RISE spans 0–5000 ms, FALL has 15 times from 0 to 5000 ms plus Use rise for existing presets. GLISS is unavailable in rhythmic modes. TAP MODE owns the right switch.
