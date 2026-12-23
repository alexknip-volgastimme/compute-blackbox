# COMPUTE LLFX library

LLFX is the native installable effects format for COMPUTE. Open the [editor library](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#library), connect a supported pedal, and check a compatible module to install/update it. Uncheck an installed module to uninstall. Add installed modules to the chain from the editor or pedal.

The [active catalog](../catalog.json) lists the available LLFX with their categories, origins, versions, filenames and SHA-256 digests. The [Basic Pack](../../basic/manifest.json) is a curated set of 18 modules. Its binaries are copied from the active catalog during publication.

## Compatibility and resources

- Use the module's required LLFX ABI and firmware host capabilities. The latest experimental builds are not stable releases.
- NAM supports the 48 kHz A2-Lite architecture only. Its dual-core worker is undergoing hardware diagnosis; a compatible capture can still fail CPU1 admission.
- CAB IR uses installed 48 kHz impulse resources ([IR files](ir/)); Long uses a CPU1 tail. CAB OPEN uses algorithmic speaker models on CPU0.
- REPEAT is a foot-first stereo rhythmic repeater (BPM/TIME, Momentary/Latch/Auto); [controls and memory tradeoffs](https://github.com/alexknip-volgastimme/compute-blackbox/blob/main/modules/pedal-effects/repeat.md).
- Current delays/reverbs support separate dry/wet and tails where declared. CPU1 modules compete for worker time, memory and admission; not every combination fits.
- Micro presets require compatible firmware and module data. Loading an effect's micro preset modifies that instance; saving the LLP stores the complete sound.

[Source and effect guides](https://github.com/alexknip-volgastimme/compute-blackbox/tree/main/modules) · [LLFX SDK](https://github.com/alexknip-volgastimme/compute-blackbox/tree/main/sdk/llfx) · [Firmware installer](https://alexknip-volgastimme.github.io/compute-blackbox/) · [Credits and licenses](https://github.com/alexknip-volgastimme/compute-blackbox/blob/main/NOTICE.md)

To verify the files in this directory locally, run `sha256sum -c SHA256SUMS`. Preserve the applicable module licenses, including [KENTAUR's license](KENTAUR-LICENSE.txt).

[BASS DRIVER](behswerk.llfx) adapts NoAmp Low Rider DI by Leigh Pierce and contributors and is covered by the [GNU Affero General Public License v3](BEHSWERK-LICENSE.txt). Its [corresponding source and build instructions](https://github.com/alexknip-volgastimme/compute-blackbox/tree/main/modules/pedal-effects/behswerk) are available in the COMPUTE repository.
