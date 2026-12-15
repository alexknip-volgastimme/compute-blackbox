# COMPUTE 0.4.7 · Continuous parameter scrolling

[Installer](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.4.7) · [Firmware manifest and SHA-256](../../../web/firmware/0.4.7/manifest.json)

The highlight moves within four rows. Moving beyond an edge scrolls by one row. Each menu remembers its own top row, including when several turns arrive between display refreshes. SETUP starts a separate window. The effect title now spans the header. The dedicated sequencer keeps its range counter.

## Panel model at 240 × 240

| COMPUTRESSOR | RITMIK AMP entering EQ |
| --- | --- |
| ![DRY MIX with three previous controls](dry-mix.png) | ![BASS below STOMP](ritmik-eq.png) |
| RITMIK AMP at LOW CUT | STRECKWERK at HOLD MODE |
| ![End of EQ](ritmik-last.png) | ![Scrolled SETUP](setup2.png) |

[Targeted regression](../../../tests/effect_menu.h) used existing packaged COMPUTRESSOR, RITMIK AMP, STRECKWERK, CHORUS ENSEMBLE and LEGACY Graphic 10. Checked both directions, returning through BACK to a scrolled parent, conditional visibility, transition into and out of SETUP, and the five-item SETUP. Incremental frames matched cold redraws pixel for pixel. The DRY MIX transition stayed within the four-row pixel budget and the following unchanged frame made no pixel writes.

Firmware build `28c895ca7b9e` includes the migration changes from `e273c41`. Both profiles use 245628 bytes of application Flash (+176) and 403512 bytes of static SRAM (+32) relative to 0.4.6. No LLFX rebuild or changes to the editor, metadata, sequence view, audio paths or Basic Pack.

Physical encoder response and LCD flicker require owner verification on hardware.
