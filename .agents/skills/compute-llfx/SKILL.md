---
name: compute-llfx
description: Develop or revise a COMPUTE LLFX, a control, DSP algorithm, envelope, delay or performance optimization. Use for package-level audio and ABI compatibility work.
---

# LLFX development

Find the effect in [the module catalog](../../../web/modules/catalog.json) and read its source manifest, implementation and any UI sidecar. For optional CPU1 analysis or synthesis read the [SPL2 contract and tests](../../../docs/LLFX-SPL2.md). Start new DSP work with [the reuse index](../../../docs/DSP-INDEX.md). Check the closest existing effect and its license, state size, sample rate, worker ownership and tests.

Preserve the published module ID, stable snapshot coordinates, MIDI assignments and existing presets. Read [control layouts](../../../sdk/llfx/CONTROLS.md) when changing descriptors and [gain staging](../../../sdk/llfx/GAIN-STAGING.md) for level changes. Declare choices, layout, state and migration in the SDK metadata. Build the affected module and exercise its changed controls, transitions, bypass and tails. For a new ID, verify uniqueness against both sources and released catalog.

Use the [check runner](../../../tools/agent_checks.py) with the actual changed paths. For an optimization, add `--dsp` on a single module and use the identical input and scenario on both sides. Compare levels, timing, dynamics and spectrum with an existing effect probe or a justified tolerance. Technical DSP comparisons require identical PCM by default. Use `--allow-sound-change "reason"` only for a deliberate sound change and verify its expected behavior. Use the release skill for the affected LLFX when publication is in scope. The user makes the final listening decision.
