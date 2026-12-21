---
name: compute-firmware
description: Use for COMPUTE firmware, adaptive or fixed DMA, USB/BLE protocols, real-time DSP load, memory headroom, Flash, loader, storage or hardware validation.
---

# Firmware, DMA and hardware

Identify the build profile and reproduce the chain, routing, input, CPU clock, controls, services and DMA mode. Read [Split/Merge checks](../../../docs/SPLIT-MERGE.md), [adaptive recovery evidence](../../../docs/DMA-ADAPTIVE-RECOVERY.md), [COMPUMULATOR](../../../docs/COMPUMULATOR.md) and the [linker map definition](../../../firmware/app.ld) as needed. Record the failing operation before changing a threshold, buffer or allocator.

For a successor, resolve `defaultVersion` through the paired manifest to the build commit. Find its branch, run `git merge-base <build> origin/main` and inspect both sides with `git log --left-right <build>...origin/main`. Compare firmware, hardware startup, protocols and tests from the common ancestor. Integrate and recheck relevant fixes on the current main base. Keep later routing and data compatibility changes. Compare strict load only at equal actual DMA, including the cold admission and warmed playback counters separately.

Run the selected system checks. For a sustained or interactive problem, reproduce the affected MINIMAL and FIXED cases including live edits, chains, preset/scene transitions and USB streaming. Use the real DI and the recovery matrix/live commands in the investigation. Compare counters, CPU0 IRQ peak/slack, CPU1 scheduling, dropped blocks, fault deltas and the smallest stable DMA for that graph. Compare package, app, Flash headroom and SRAM by section under the same profile. Track per-instance LLFX histories separately from the shared package image.

For changes to timing, ABI, persistent state or device protocols, request an independent review with the original goal, diff and test evidence. Use [the bench procedure](../../../docs/BENCH.md) for analog loopback latency and continuity, ADC/DAC clocks, Flash/loader recovery, radio contention and sustained physical USB operation. Attach the device build, setup and measurements or mark the check open.
