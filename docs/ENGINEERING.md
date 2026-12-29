# COMPUTE engineering index

Read the [firmware catalog](../web/catalog.js) for the single published `defaultVersion`. The [build script](../tools/build.sh) resolves profiles, slots and output paths.

| Working on | Read first | Evidence / next lookup |
| --- | --- | --- |
| USB hardware experiments | [HARDLAB workflow](../.agents/skills/compute-hardlab/SKILL.md) | [Commands](HARDLAB.md), [DMA measurements](evidence/hardlab.md) |
| Platform and hardware | [Platform specification](COMPUTE-SPEC.md), [handoff](HANDOFF.md) | [Bench protocols](BENCH.md), [open validation](ROADMAP.md) |
| LLFX, controls, presets | [LLFX workflow](../.agents/skills/compute-llfx/SKILL.md), [DSP index](DSP-INDEX.md) | [SDK](../sdk/llfx/README.md), [SPL2 worker](LLFX-SPL2.md), [minimum DMA](../sdk/llfx/MINIMUM-DMA.md), [control coordinates](../sdk/llfx/CONTROLS.md), [LLP](LLP.md) |
| CPU, DMA, SRAM or audio parity | [Audio and firmware workflow](../.agents/skills/compute-firmware/SKILL.md) | [DMA recovery](DMA-ADAPTIVE-RECOVERY.md), [resource comparison](LLFX-DSP-RESOURCE-COMPARISON.md), [linker layout](../firmware/app.ld), [0.7.7 memory audit](evidence/077-memory/README.md) |
| Editor, library, device events | [Editor workflow](../.agents/skills/compute-editor/SKILL.md) | [Event protocol](EDITOR-EVENTS.md), [wireless transfers](WIRELESS-LIBRARY.md) |
| FFT, Vector Core, EQ or SRC | [Hardware DSP diagnostic](HARDWARE-DSP.md) | [Driver](../firmware/core/hardware_dsp_driver.h), [USB MIDI model check](../tests/hwdsp_compumulator.py) |
| Build, verify, prepare release | [Check selection](../tools/agent_checks.py), [release workflow](../.agents/skills/compute-release/SKILL.md) | [Make targets](../Makefile), [workflows](../.github/workflows), [model limitations](COMPUMULATOR.md) |
| Engineering history | [Build-specific decisions](DEVELOPMENT-STATE.md), [measurements](evidence) | Find the build ID, setup, rejected alternatives and open board checks before extending a result |
| One dev preset | [Existing dev preset workflow](../.agents/skills/compute-dev-preset/SKILL.md) | [Contract](DEV-PRESET.md) |

## Firmware identity and publication

[COMPUTE 0.8.8](../web/firmware/0.8.8/manifest.json) retains application Build ID `b1816411fa4a` and ABI 1.5. Run `sh tools/build.sh m12-pair` for one COMPUTE_DUAL application and two native packages. Individual `m12-unified` and `m12-modern` commands remain available. Build ID follows application source inputs independently of packaging and RAM services.

Set [COMPUTE_VERSION](../firmware/core/version.h) once and commit the inputs. Run `python3 tools/stage_firmware.py` to replace the current pair and archive its predecessor for recovery. Use `--refresh-build` only for an explicitly requested rebuild. Run `python3 tools/agent_checks.py installer` for targeted offline installer verification with the current published application. See [release workflow](../.agents/skills/compute-release/SKILL.md) and [factory tests](MIGRATION-ENGINEERING.md#nor-and-stock-ota).

[0.9.6](../web/firmware/0.9.6/manifest.json) is the recommended pair. [0.9.7](../web/firmware/0.9.7/manifest.json) is offered as Latest alongside it. The explicit 0.9.4 link offers rollback. Keep the withdrawn 0.9.5 reference on main for byte comparisons. The installer and Pages export exclude it.

USB and Bluetooth use the existing capabilities command (op 9). Bit 7 of payload byte 6 at index 0 advertises index 1. Its reply is ASCII `COMPUTE|version|profile|layout|ABI|build` without a terminator. Read the protocol ID separately from the M-UPGRADE or GATT handshake. A missing or malformed page leaves the installed version unknown. This query requires no Flash access. Package selection uses OTA compatibility and the physical JLFS check during migration. MIDI port labels only affect probe order.

## Web publication

Use the [prebuilt LLFX procedure](LLFX-PREBUILT.md) for a separately built image.
Check [SDK and firmware rights](LLFX-LICENSING.md) before distribution.

Publish prepared artifacts under `web/` in `main`. [Publish COMPUTE web distribution](../.github/workflows/publish-web.yml) runs on main and is the sole publisher. Effect workflows verify builds and produce artifacts. Commit firmware, editor, LLFX, catalog and updated Basic Pack together before pushing the complete change set. A manual dispatch on `main` also uses the latest committed distribution.

The publisher checks the catalog inventory, LLFX identity, CRC and SHA-256. It generates the [Sound Editor control index](EDITOR-EVENTS.md#sound-editor-control-descriptions-in-080-alpha) from those same packages. It refreshes the Basic Pack from the active catalog using the approved module IDs in `tools/basic-pack.json`, and regenerates `web/basic/manifest.json`, package copies, the manifest pin and published checksum list. To change the Basic Pack composition, edit only `tools/basic-pack.json` and refresh; the generated directory is not a second source of truth. To make those updates locally, run `node tools/llfx-distribution.mjs --refresh`. The unflagged command verifies the derived files without writing. Archived LLFX stay under `archive/llfx/` on `main`.

The publication workflow serializes updates. It preserves Pages-only preview and recovery URLs, mirrors `web/modules/` and `web/basic/` exactly, and overlays the rest of `web/`. It pushes both branches together without force and retries when another publisher advances either branch. The workflow explicitly requests a Pages build from `gh-pages` because a push made with `GITHUB_TOKEN` does not start one. Do not copy release assets from a local checkout directly to `gh-pages`.

The publisher runs `node tools/editor-offline.mjs` on the exported Pages tree. For a local server run it with the path to the served copy of `web/`, then use localhost or HTTPS. Run `python3 tests/editor_offline_browser.py` for offline launches and interrupted updates.

## Running checks

Run commands from the repo root with Python 3, Node 22+ and GNU Make. Use Clang for the host model (`CC=clang`), GCC for the BLE register model, the SHA-pinned [JieLi installer](../tools/setup-toolchain.sh) for native builds, Cargo for COMPUMULATOR, FFmpeg (including ffprobe) for cabinet impulse responses, and Playwright with Chromium for browser tests. CI installs dependencies for the selected route. All commands below write diagnostic/build output locally. The CI workflow has read-only repository permissions.

| Need | Command |
| --- | --- |
| Inspect the changed paths' plan | `python3 tools/agent_checks.py --plan --base origin/main` |
| Run checks for local tracked, deleted and new files | `python3 tools/agent_checks.py` |
| Host smoke and infrastructure tests | `python3 tools/agent_checks.py quick` |
| Targeted package, native regression and before/after sizes | `python3 tools/agent_checks.py --paths modules/pedal-effects/blackmesa.c` |
| Editor and Chromium without firmware builds | `python3 tools/agent_checks.py --paths web/editor.js` |
| Optimization under fixed firmware, input and DMA | `python3 tools/agent_checks.py --dsp --paths modules/pedal-effects/stereotool/stereotool.c` |
| All regression groups | `python3 tools/agent_checks.py full` |
| Pre-publication checks on an explicit build profile | `python3 tools/agent_checks.py release --profile m12-unified` |
| Extended catalog level and route measurements | `make gain-staging-test` |
| Infrastructure drift and review candidates | `python3 tools/agent_audit.py --report` |

System CI builds both native profiles on each side, compares performance by profile, and exercises NOR dump, cold NAM admission and cold USB negotiation. Legacy is the default profile for the longer topology and recovery scenarios. The old diagnostic `m12-nor-dump` targets a smaller, pre-LIB5 slot. When the layout or build scheme changes, check the workflow defaults, profile list in the runner, package staging, linker map and `tests/agent_checks.py` together.

The [module catalog](../web/modules/catalog.json) defines the active library. Match source IDs to Make's source and target paths. Check declared prebuilt IDs against the binary inventory. The New view uses the first catalog timestamp for each ID (`addedAt` in UTC). Keep that date on updates. Retired Legacy packages and their catalog live under `archive/llfx/legacy/`. The broad Make build goals also expose experimental and archived sources for explicit work. Use `make ettorebox-archive-test` for archived amp DSP or build a named package for older LLFX investigations. Historical binaries can remain inputs to compatibility tests.

The extended gain check uses the current LIB5 Legacy build. It compares recorded levels when the package identity and bytes match the original nominal sweep. For the phase-sensitive references, COMPUMULATOR aligns the capture using the number of silent frames already processed by the slot. All active packages are rendered and checked for execution, PCM output and clipping. The older M9 build targets its original Flash slot.

Selected builds write under `build/`. Firmware checks follow the newly produced manifest to the matching FWSC and app BIN. Keep the ELF from that build beside the package, or provide a matching `--elf` to COMPUMULATOR. For a clean repeat use a fresh Git worktree. The runner forces only the selected module recipes for byte comparisons, and subsequent Make tests reuse those artifacts when their dependencies are unchanged.

The default comparison uses the merge base with `origin/main`. For a committed change already on main, pass its parent with `--base HEAD^`. Use `--paths` for a deliberate subsystem exercise. For a new firmware build ID, select an equivalent base build with `--base-profile` and document the matching settings. Release verification checks the staged candidate against the fresh build and every previously shipped manifest and FWSC against the base. A normal PR uses Git's complete changed-path set, including both sides of a rename. SDK/shared-header or unclassified changes expand coverage. A new leaf LLFX with a matching manifest and C source follows Make's module rule. Register exceptional entry points in Make and check the selector test when adding a new family.

For the bypass transition comparison, release verification rebuilds the last pre-fix revision, verifies its package against the distributed bytes and uses the matching ELF symbols for both sides. A shallow clone fetches the pinned revision from GitHub.

The historical M6-only `make adaptive-test` still exercises its original admission contract. It rejects the current KENTAUR headroom package on the baseline. Use it for work on that historical profile and report its result separately. The current system suite exercises admission, protective recovery, module replacement and topology on the selected M12 binary.

For direct-call stack estimates run `python3 tests/pi32_stack.py build/m12-unified/compute.elf --indirect` and compare with COMPUMULATOR sampled stack peaks. Isolated editor and browser checks also build the native fixtures they consume.

Each comparative run prints its evidence directory in `build/agent-checks/`. Static deltas come from matching local toolchains and slots. Per-section SRAM totals include reserved pools and the linker verifies absolute region bounds. CPU0 firmware load is the guest's integer foreground measurement. The emulator measures CPU0 IRQ duty and CPU1 scheduled time over the capture counter window. Strict comparisons require positive deadline slack and matching DMA traces, clocks and emulator settings. Repeat an identical workload to measure spread. Compare default XIP timing first and use a separate cache-cost control to diagnose reproducible layout effects. Supply `--input` and `--scenario` for gesture-specific checks. Technical DSP comparisons require bit-identical PCM. For an intended sound change, pass `--allow-sound-change "reason and expected effect"` and exercise an independent tolerance for the affected behavior.

The [regression budgets](../tools/agent_limits.json) apply to both CI and the command line. They specify maximum **increases relative to the base** for deterministic model and static build measurements. CPU percentages are percentage-point deltas, peak IRQ is in microseconds, DMA and impulse latency in frames, and memory in bytes. DMA tracks both the largest observed block and the final block. Each SRAM section, each existing module's package and state allocations, the application and loss of Flash headroom are checked individually. New modules report absolute sizes. A missing required timing measurement fails the comparison. With a custom DI, supply a scenario with a known `latency_impulse_frame` and an audible impulse. The limits default to zero growth. For a workload with a justified allowance, pass e.g. `--limits budget.json` containing `{"cpu0_irq_percent":0.25,"stateBytes":16}`; omitted limits retain zero. Review `memory-limits.json` and `timing-limits.json` alongside the original captures. Small source changes still select one LLFX or a documentation audit. Full and release runs also exercise the M8 MIDI transport and verify the published LLFX inventory offline. [DSP profiling](DSP-PROFILE.md) · [Audio comparison implementation](../tools/compumulator/cli.py)

### Split/Merge regression

See [measurements and reproduction](SPLIT-MERGE.md) and [the strict matrix](../tests/split_merge.py). The normalized M7 `effect_chain_process` entry consumes only the 8- or 16-frame ALNK slices produced by `m3_transfer` and the admission probe. The unrolled PCM copy needs an even frame count. Use `effect_route_process` for general independent gains and arbitrary slice lengths within the original interface. The loader prepares a compact list in the inactive bank. Both lanes reuse the same 16-frame scratch across publications, while alignment history stays banked.

The native LLFX check uses the pinned COMPUMULATOR CPU for code with embedded pattern tables or FFT service calls. It requires Rust and Cargo. The two sides of the comparison share the host reference FFT. Native CAB tests run the software fallback because Linux cannot touch the physical FFT registers. The strict long-CAB fixture runs the accelerated firmware path.

## Handoff and maintenance

For a short effect or parameter change, the request, scoped tests and diff usually suffice. For a multi-stage investigation, keep the following JSON in the draft PR or task handoff and update it at checkpoints. Link durable findings in the existing build-specific engineering record. Use an evidence path, commit or Actions run that the next session can actually read.

```json
{"goal":"","base":"","head":"","constraints":[],"acceptance":[],"obligations":[{"check":"","status":"open","evidence":null}],"next":[]}
```

After compaction, compare the recorded SHAs with the branch, rerun the plan and resume open checks. For a GitHub-only assistant, read individual files at the same SHA, then inspect the PR diff and Actions diagnostics. A compact implementation brief gives the desired sound or behavior, stable contracts, likely reuse, relevant checks and physical acceptance. Use ordinary reasoning effort for a bounded parameter edit, and increase it for changes crossing timing, ABI or memory ownership boundaries. Record an explicit uncertainty if the connector cannot read a result.

When SDK, build targets, tests or release rules change, update their closest canonical document and the relevant skill link. Use the maintenance report to find stale paths and candidate tests without a caller. Investigate repeated DSP kernels against the index, CPU/SRAM deltas against the last comparable workload, and slow CI groups against their actual durations. Record recommendations and supporting paths before proposing a product edit.

The compact index, optional ledger and executable checks adapt the [engineering methodology](https://habr.com/ru/articles/1116592/) to this repository. Instruction discovery, selective skill loading and reviewer scope follow the official Codex guidance. [AGENTS.md](https://developers.openai.com/codex/guides/agents-md/) · [Skills](https://developers.openai.com/codex/skills/) · [Subagents](https://developers.openai.com/codex/subagents/) · [Context and verification](https://developers.openai.com/codex/learn/best-practices/)
