# Minimum hardware DMA for LLFX

A packed ABI 1.4 manifest can declare a hardware DMA floor. Set `"min_dma_frames": 16` for a static requirement. Omission gives 8 frames. Supported sizes are 8, 16, 32, 64 and 128 stereo frames at 48 kHz.

Use the existing metadata condition syntax for modes. Conditions take a parameter name and either a value or a list of values from 0 to 15. The default and all matching rules are combined by taking the highest requirement. An omitted default is 8. A declaration accepts up to 16 rules.

```json
"min_dma_frames": {
  "default": 8,
  "rules": [
    {"when": ["Mode", 1], "frames": 16},
    {"when": ["Mode", [2, 3]], "frames": 32}
  ]
}
```

The declaration concerns the hardware interrupt period. The DSP slice and SPL1/SPL2 block and phase layout follow their existing contracts. A module with a private crossfade or self-managed mode transition must declare a floor that covers every algorithm it may still execute at the selected control value. The host tracks its own transitions, including detached tails, wet playback banks and unfinished jobs. SPL1's host-selected IR slot and Long switch are excluded as condition sources. NAM conditions may read controls within the first three bytes, which both cores receive.

Adaptive admission raises DMA before publishing a control value or route that needs it. The existing recovery policy handles downshifts. FIXED refuses incompatible operations. An already-open USB audio stream can also pin the hardware size. The active minimum applies to the actual processing graph, including any tails that are still running. The loader, SDK and browser validate the declaration. Older firmware rejects the new flag while the ABI and preset layout remain unchanged.

## Binary encoding and diagnostics

LMD1 flag bit 6 marks the record after stable schema, MIDI and resource records and before legacy layouts and UI. Two bytes hold the static floor and rule count. Each five-byte rule holds its floor, one-based parameter index, equality (0) or bitmask (1), and the little-endian 16-bit operand. Existing parameter coordinates and snapshots are unchanged.

Query capability op 9, index 2. Bit 1 of payload byte 1 advertises support on revision 1. Technical diagnostics use op 13, index 1. The six payload bytes contain the actual size (0 while stopped), effective floor and the little-endian module ID that determines the floor (0 when the floor is 8). Legacy CAB statistics remain on index 0.

The firmware scans declarations during admission, foreground edits, timing-key refresh and technical diagnostics. The audio callback does not interpret declaration rules. The record adds 2 bytes plus 5 per rule before alignment and any metadata already present. The host tests exercise real loader, scene, preset and edit paths. Run `make CC=clang spl2-test` to reproduce them.
