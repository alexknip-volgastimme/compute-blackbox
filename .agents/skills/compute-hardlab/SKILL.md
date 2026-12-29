---
name: compute-hardlab
description: Run short USB experiments on a physical COMPUTE Black Box using HARDLAB, compare actual DMA, CPU and LLFX timing against COMPUMULATOR, then restore and verify the pedal.
---

# COMPUTE HARDLAB

Read [the procedure](../../../docs/HARDLAB.md) and use [firmware guidance](../compute-firmware/SKILL.md) for firmware changes. Work in an isolated worktree. Use the native Windows MIDI transport. Keep the named pipe lock for the entire operation. Run offline tests before connecting to the device.

1. Run `detect`, `status` and `telemetry`. Identify profile, ABI, layout, build, active graph, BLE and USB service bits. Save a local baseline. Stop on a loader handshake. Without physical access record **NOT RUN**.
2. For the first write use `backup` and bind `HARDLAB_BACKUP` to its verified directory. Reuse only for the same unchanged test pedal. Keep backups, user data, NOR and raw reports private. Recheck before OTA and follow the [release workflow](../compute-release/SKILL.md) for build checks. Never publish an experiment.
3. For QUICK use `quick platform` or one specific scenario. For DMA LAB use `dma-lab raw platform drive` or `matrix` with explicit expectations. Run `poly` separately. Prefer a temporary graph and RAM. Keep USB Audio closed for internal signals. Keep an active controller idle. Record physical connections separately from reported BLE mode.
4. Use `model` on a completed internal-signal result. Review the first failure, admission candidates, IRQ histogram, worker counters, pressure and downshift checks separately. A failed expectation stays failed. Keep thresholds and scheduler unchanged while localizing the cause.
5. Always restore the working graph, roll back an experimental build and verify the library and live audio. Prefer `verify --idle` on a loaded preset. After an interruption probe identity and state before any action. Never retry a blind write. Report the final build, active preset, actual DMA, outstanding risks and untested hardware.
