# COMPUTE 0.7.5 · Scene indicator and Replace FX

[Install Legacy or Modern](https://alexknip-volgastimme.github.io/compute-blackbox/?version=0.7.5) · [Package SHA-256 values](../../../web/firmware/0.7.5/manifest.json)

## Display model

The host LCD model captured these 240 × 240 RGB565 frames from the production renderer. The four positions map to A–D from left to right. The larger square uses the same scene color as LIVE.

| A | B | C | D |
| --- | --- | --- | --- |
| ![Scene A](ui-scene-a.png) | ![Scene B](ui-scene-b.png) | ![Scene C](ui-scene-c.png) | ![Scene D](ui-scene-d.png) |

| Compact indicator | Replacement confirmation |
| --- | --- |
| ![Global Settings](ui-global-recall.png) | ![Replace selected](ui-replace.png) |

The host tests check that CLIP temporarily covers the scene indicator, the original pixels return when clipping ends, and an unchanged status bar sends no pixels. The replacement test covers cancel, reopening, confirmation by pressing PARA, and the unchanged Cancel default for removing an effect. The LIVE capture with a connected MIDI controller matched 0.7.4 byte for byte.

## Release inputs

The previous recommended build `9289aecb37cb` is an ancestor of the new firmware input `2c60504e28b6`. Intervening main changes preserved both firmware profiles. The separate DMA experiments remain outside this UI release. The active LLFX catalog and Basic Pack include the concurrent OCTAVER update from `ce8923f9`.

| Bytes | 0.7.4 | 0.7.5 |
| --- | ---: | ---: |
| App per profile | 263,728 | 264,272 |
| Legacy free XIP | 12,560 | 12,016 |
| Modern free XIP | 4,368 | 3,824 |
| Linked SRAM per profile | 408,112 | 408,112 |

The release keeps LIB5 and LLFX ABI 1.4. The pedal display and encoder still need physical verification. The reported DMA8 pair expiry with a connected BLE controller remains open.

## Validation notes

Both profiles passed the host loader upgrade from 0.7.4 with the existing boot area and user library preserved. The LLFX metadata and snapshot regressions used CC21 for individual mappings. They also failed on 0.7.4 because the global Scene Next command takes priority. Both tests now use CC26. Firmware MIDI defaults and dispatch are unchanged.

## 0.7.5 refresh

The refresh restores the context-dependent hold from 0.5.0-alpha. A hold on the open effect's button toggles bypass once. On CHAIN, the longer hold opens the replacement picker. The model tests cover both thresholds, a MOD hold and release, and MOD used as Shift. Short taps still cycle through effects in the same category.

The red dot beside the battery indicates unsaved edits. The model checks its appearance, its position outside the scene strip, and that it clears when the edit is undone.

| CHAIN with unsaved edits | Effect with unsaved edits |
| --- | --- |
| ![Red dot beside the battery on CHAIN](ui-chain-dirty.png) | ![Red dot beside the battery on the effect screen](ui-fx-dirty.png) |

Build `dfcef753285d` occupies 264,436 bytes per profile. Legacy has 11,852 bytes of free XIP and Modern has 3,660. The same-version firmware update was checked on the host NOR model for both profiles.
