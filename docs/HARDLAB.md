# COMPUTE HARDLAB

Headless USB bench for one LIB6 Black Box. See the [first measurements](evidence/hardlab.md) and [firmware guide](../.agents/skills/compute-firmware/SKILL.md). No Web MIDI session is needed.

## Native tools

Use PowerShell 7 and Node 24 in the worktree. Install the existing transport with `npm ci --prefix tools`. Run `node --test tests/hardlab.mjs`. The shell launcher `bash tools/hardlab/hardlab detect` delegates to Windows Node from WSL on a mounted Windows checkout. Use repository-relative arguments. For Windows builds put PI32 LLVM 23 for r3 on PATH. Python 3.12, numpy and a matching [COMPUMULATOR](COMPUMULATOR.md) executable are needed for preflight. Set `COMPUMULATOR_LEGACY` or `COMPUMULATOR_MODERN` to that executable on Windows. Set `COMPUMULATOR_READELF` to pyelftools' readelf.py if GNU readelf is absent. Install sounddevice for WASAPI only. The release toolchain and production installer are unchanged.

```powershell
function Invoke-Hardlab { node tools/hardlab/cli.mjs @args }
Invoke-Hardlab help
Invoke-Hardlab detect
Invoke-Hardlab status
Invoke-Hardlab telemetry
$backup = Invoke-Hardlab backup | ConvertFrom-Json
$env:HARDLAB_BACKUP = $backup.dir
Invoke-Hardlab telemetry > "$env:HARDLAB_BACKUP/baseline-dma.json"
Invoke-Hardlab quick platform
```

Connect one device directly and close competing MIDI clients. On detection failure check Windows MEDIA devices with Get-PnpDevice, the MIDI input/output names (normally COMPUTE) and open Editor/Installer sessions. The identity response and COMPUTE firmware metadata determine the target. There is no verified unique board serial. Keep the same pedal attached. A Windows named pipe excludes other HARDLAB instances across worktrees. An external editor or BLE controller can still change state. Keep monitoring levels low while using test signals.

The initial export uses the Editor backup parser, SHA-256, CRCs and exact rollback package. Preserve the starting preset and save unsaved work before testing. Benchmark runs check the bank, library and Editor revision, use a temporary graph, recall the original and compare its state. The standard firmware gives **OBSERVED** for successful windows without positive DSP and input evidence. **FAIL** stops a matrix. Open the per-run result even on failure. Recovery tests should specify their observation window and target DMA.

## Diagnostic build and return

For this native diagnostic path use the 0.9.7 pair, ABI 1.6. The repository catalog also permits backup of supported 0.9.6 devices. No automatic version upgrade, migration, Clean Install or bootloader write is provided. Only the exact original and the local diagnostic image can be selected. Before the first OTA keep a private NOR capture in the backup directory. Reuse it for this same unchanged baseline. Do not run an OTA if a runtime change suffices.

```powershell
Invoke-Hardlab nor
python tools/hardlab/build.py --profile Legacy
python tools/hardlab/preflight.py
Invoke-Hardlab flash diagnostic --dry-run
Invoke-Hardlab flash diagnostic
Invoke-Hardlab info
Invoke-Hardlab quick platform
Invoke-Hardlab dma-lab raw platform drive parallel wet worker
Invoke-Hardlab matrix '{"build":"diagnostic","signal":{"type":"burst","level":128},"modes":[16,"minimal"],"expectedDma":16}' poly
```

Use the detected profile. The native builder caches unchanged objects. `--control` builds the same application with instrumentation disabled. Preflight checks the original application against the capture, unchanged loader payload, actual PI32 execution, signal and restored graph. The diagnostic and original versions must match. OTA uses the existing updater and verifies the booted build after reconnection. Software reboot via `reboot` requires diagnostic firmware. Each graph repeat is a RAM reload with timing caches retained. Neither action cycles physical power.

```powershell
Invoke-Hardlab restore
Invoke-Hardlab flash rollback --dry-run
Invoke-Hardlab flash rollback
Invoke-Hardlab verify --idle
Invoke-Hardlab telemetry
```

Check the exit code after each step. On link loss use `detect`, inspect the actual build and stop if the loader persists. Never loop OTA. A diagnostic or storage read may pause DMA on release firmware. On heavy graphs prefer `verify --idle` to verify all stored banks and files under a temporary empty graph and check the live cursor separately after recall. It requires a clean saved preset without a working snapshot. A stopped engine requires checking current state and `restore` before further work. Verify that amp is 2, pairs advance, the revision matches and the expected graph is active. For a known empty temporary graph after a rejected recall, `matrix --resume-empty raw` can run an isolated release trial and attempt recall once. Reserve `restore --replace-library` for explicitly authorized replacement of the entire library. It makes another backup on the source firmware and invokes the destructive Editor restore flow. No standard test calls it.

## Scenarios

[Examples](../tools/hardlab/scenarios) use COMPUMULATOR module paths, parallel layout, parameters, clock policy, DSP limit and DMA. Each bundled graph pins package SHA-256. `run FILE [JSON]` overrides timing, input, actions or expected values. A diagnostic build is resolved to its actual ID. For new local modules set a matching hash or omit hashes to record the current file. Runs use installed assets when they match the backup digest and generation checks, otherwise RAM upload. Confirm that the module supports that mode. Manual `install SLOT FILE` persists an LLFX and invalidates the old test baseline. Use `ram SLOT FILE` for temporary work. Slots start at 1. Preset, scene and parameter indices start at 0. Bypass 1 disables an effect.

```powershell
Invoke-Hardlab matrix '{"build":"diagnostic","signal":{"type":"sine","frequency":500,"level":128},"modes":[8],"repeats":3}' platform
Invoke-Hardlab matrix '{"build":"diagnostic","signal":{"type":"burst","level":128},"modes":[8],"cycles":{"kind":"bypass"}}' platform
Invoke-Hardlab run tools/hardlab/scenarios/platform.json '{"build":"diagnostic","signal":{"type":"noise","level":128,"seed":76},"actions":[{"ms":500,"args":["parameter",1,0,45]},{"ms":1100,"args":["parameter",1,0,40]}]}'
Invoke-Hardlab run tools/hardlab/scenarios/raw.json '{"build":"diagnostic","diagnostic":true,"audio":{"mode":"duplex","rate":48000}}'
```

QUICK runs FIXED8. DMA LAB runs 8, 16 and MINIMAL expecting 8 by default. The fixed size is the expectation for fixed runs. A MINIMAL run can demand another actual DMA through expectedDma. Default steady windows are 5 or 10 s after 1.5 s warmup, 2.6 s for MINIMAL. Specify 30000–60000 ms only for targeted instability. Event times are host milliseconds. `cycles.kind` accepts scene or bypass for 10 round trips by default. Actions accept parameter, bypass, scene, preset, temp, gate, add, remove, replace, route or dma. For scene and preset actions specify the expected enabled mask in the event's mask field. Preset events also require an ordered ids array. The scene cycle explicitly tests scene B with all modules bypassed, then returns to A with all enabled. Return to the expected graph and mask before the end. A restart, mute or DMA change during a strict steady window is a failure. For transitions outside steady windows use the individual control commands and telemetry, or arm, start, stop and download. No test edits the DMA thresholds.

MIDI-only diagnostic signals are silence, impulse, sine, deterministic noise, burst or di with signed PCM16 arrays of 16–128 frames, level at most 4096. The host prepares the table before measurement. The firmware passes each stereo slice through the normal raw input, DMA and DSP path. `arm` takes a signal object and returns the table. `start LENGTH MS` starts a bounded capture. After automatic freeze use `download`. Use `reset` between manual experiments. There is a 90 s firmware timeout.

USB Audio uses Windows exclusive playback, capture or duplex at 48000 or 44100 Hz. Set audio.mode to playback, capture or duplex. The source is an independent low-level tone or audio.di pointing to a matched-rate mono/stereo PCM16 WAV with peak ≤4096. Set audio.save to true to keep capture.wav locally. USB Return INPUT mixes playback at the input, USB Send OUTPUT captures the result. Auxiliary LLFX routing can take priority. Capture is never sent back to playback. Analog latency and converter behavior are outside this bench.

The nam and vibe scenarios require the pinned Atlanta.llir already present at slot 0 in the verified backup. They use NAM DUAL v5 and CAB IR v8 with Long off. The vibe variant adds ROTOVIBE v4 at 100% stereo. Check storage in `status`. HARDLAB checks the IR digest and live binding and never evicts a user file. For a model-only run use `python tools/compumulator/cli.py run --firmware build/hardlab/hardlab/m12-unified/HARDLAB-BlackBox.fwsc --mode strict --scenario tools/hardlab/scenarios/nam.json --warmup-ms 2600 --out build/hardlab/nam-cold`. Set dma in the scenario to the string minimal to select that mode.

## Evidence

Reports under ignored `build/hardlab` include result.json and summary.csv. Keep the private device-backups directory outside Git. Run `model RUN_DIRECTORY` for the first complete steady internal signal window. The strict replay verifies firmware, module hashes, clock, actual DMA, mask and captured PCM activity. It has no physical controller, uses cold model boot, and does not replay live edits or USB audio. `compare HARDWARE_DIRECTORY REFERENCE_DIRECTORY` writes JSON/CSV signed and absolute differences and percentages relative to the reference, with null for zero denominators. Use the same warmup, graph, input and service class. Set HARDLAB_REPLAY to a local runs directory to include replay in the host tests.

TIMER4 runs at 24 MHz. History contains the last eight decisions and all five candidate slots. Only tested rows are qualifications. A direct estimate can include measured history. The event ring carries qualification boundaries and retains eight events after the first trigger. Costs and budgets are ticks unless named in microseconds. The nominal DMA8 period is 4000 ticks. The C handler histogram excludes the assembly wrapper, final tail and recorder. The paired gap is a service-window proxy. Deadline and ownership fault counters remain separate. CPU1 busy time estimates completed jobs only. The firmware load sample is the last reporting interval. The first sampled handler follows warmup. XIP misses, bus contention, LCD load, radio connection status and absolute peripheral-edge slack are unavailable as independent measurements.
