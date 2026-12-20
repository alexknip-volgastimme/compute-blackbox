# Working on COMPUTE

Start with the [engineering index](docs/ENGINEERING.md). Pick the repository skill whose description matches the request. Read the linked source or test for the subsystem you change. For dev presets use the existing [dev-preset skill](.agents/skills/compute-dev-preset/SKILL.md).

- Keep feedback fast for one LLFX or an editor adjustment. Run `python3 tools/agent_checks.py --plan` to see the checks for the working tree, then run the same command without `--plan`.
- For a firmware successor, resolve the recommended installer pair to its input commit. Compare both histories from their merge base, including experimental branches. Carry verified core fixes and regressions into the main development line alongside later independent changes. Record omissions and reasons.
- Protect continuous audio, real-time deadlines, latency, SRAM and Flash headroom. Prefer bounded DSP work, existing components and measured CPU0/CPU1 costs. A larger DMA needs evidence from the same workload.
- Preserve sound through technical optimization. Compare the old and new render under identical conditions. Label static, host, COMPUMULATOR and physical evidence. Leave musical acceptance and outstanding pedal measurements explicit.
- New circuit models that work in volts must use the Black Box PCM scale and conversion helpers in [LLFX calibration](sdk/llfx/GAIN-STAGING.md#black-box-voltage-calibration). Keep model thresholds, bias and supply rails in physical units.
- Keep the engine, pedal UI, editor and storage independent of individual effects. Put behavior and presentation in the LLFX. Explain the reusable capability in any host extension.
- Keep module IDs, stable parameter coordinates, ABI, presets, scenes, assignments and unknown snapshot data compatible across upgrades and downgrades. Separate implementation version, ABI, control layout and Flash generation. Validate bounds, metadata and checksums.
- For a reproducible bug, exercise the failing case and add a focused regression when feasible. Request independent review of changes to audio, DMA, memory, Flash/OTA/loader, storage, ABI or USB/BLE protocols when the environment supports it. Give the reviewer the original request, diff and evidence.
- Follow the [release skill](.agents/skills/compute-release/SKILL.md) for installable builds. Infrastructure work and release rehearsals use an isolated branch and offline checks. Preserve concurrent work and follow the user's publication scope.
