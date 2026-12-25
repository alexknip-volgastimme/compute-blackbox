---
name: compute-firmware
description: Use for COMPUTE firmware, adaptive or fixed DMA, USB/BLE protocols, real-time DSP load, memory headroom, Flash, loader, storage or hardware validation.
---

# Firmware, DMA and hardware

Identify the build profile and reproduce the chain, routing, input, CPU clock, controls, services and DMA mode. Read [Split/Merge checks](../../../docs/SPLIT-MERGE.md), [adaptive recovery evidence](../../../docs/DMA-ADAPTIVE-RECOVERY.md), [COMPUMULATOR](../../../docs/COMPUMULATOR.md) and the [linker map definition](../../../firmware/app.ld) as needed. Record the failing operation before changing a threshold, buffer or allocator.

For a successor, resolve `defaultVersion` through the paired manifest to the build commit. Find its branch, run `git merge-base <build> origin/main` and inspect both sides with `git log --left-right <build>...origin/main`. Compare firmware, hardware startup, protocols and tests from the common ancestor. Integrate and recheck relevant fixes on the current main base. Keep later routing and data compatibility changes. Compare strict load only at equal actual DMA, including the cold admission and warmed playback counters separately.

Run the [system checks](../../../docs/ENGINEERING.md#running-checks) for firmware, ABI, shared SDK, storage or protocol work. Use matching FWSC and ELF in COMPUMULATOR for live routing, MINIMAL/FIXED admission, deadlines, CPU1, preset/scene transitions and USB negotiation. Compare each hardware profile against the same profile and measure timing at equal actual DMA and clock. Record cold admission separately from warmed playback. Compare package, app, Flash headroom and SRAM by section.

For changes to timing, ABI, persistent state or device protocols, request an independent review with the original goal, diff and test evidence. Use [the bench procedure](../../../docs/BENCH.md) for analog loopback latency and continuity, ADC/DAC clocks, Flash/loader recovery, radio contention and sustained physical USB operation. Attach the device build, setup and measurements or mark the check open.
