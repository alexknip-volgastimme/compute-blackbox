---
name: compute-llfx
description: Develop or revise a COMPUTE LLFX, a control, DSP algorithm, envelope, delay or performance optimization. Use for package-level audio and ABI compatibility work.
---

# LLFX development

Resolve the effect by ID using [the active module catalog](../../../web/modules/catalog.json), then read its source manifest, implementation and UI sidecar. Legacy entries in that catalog are active. For archived DSP, build the selected source explicitly and keep existing package and preset compatibility tests. For new DSP check [the reuse index](../../../docs/DSP-INDEX.md) and [the SPL2 contract](../../../docs/LLFX-SPL2.md) if it uses CPU1.

Preserve the published module ID, stable snapshot coordinates, MIDI assignments and existing presets. Read [control layouts](../../../sdk/llfx/CONTROLS.md) when changing descriptors and [gain staging](../../../sdk/llfx/GAIN-STAGING.md) for level changes. Declare choices, layout, state and migration in the SDK metadata. Build the affected module and exercise its changed controls, transitions, bypass and tails. For a new ID, verify uniqueness against both sources and released catalog.

For new COMPUTE modules, put binary SYNC in SETUP. Present the division at the same TIME, RATE or SPEED position as the free control and store both values independently. Use the SDK clock helpers and update sound when the host tempo changes. Keep each visible musical control active. Keep controls in the main list when they fit comfortably. Use a separate menu or a specialized timing selector when the musical workflow calls for it. Verify migration from the actual released control descriptors before replacing native Sync.

Use the [check runner](../../../tools/agent_checks.py) with the actual changed paths. For an optimization, add `--dsp` on a single module and use the identical input and scenario on both sides. Compare levels, timing, dynamics and spectrum with an existing effect probe or a justified tolerance. Technical DSP comparisons require identical PCM by default. Use `--allow-sound-change "reason"` only for a deliberate sound change and verify its expected behavior. Use the release skill for the affected LLFX when publication is in scope. The user makes the final listening decision.
