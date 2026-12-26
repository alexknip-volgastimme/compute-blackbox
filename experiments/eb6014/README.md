# Black Box V20 · EB6014 diagnostics

[Open the isolated preview](https://alexknip-volgastimme.github.io/compute-blackbox/previews/eb6014-27/) · [Engineering evidence](EVIDENCE.md) · [Issue 27](https://github.com/alexknip-volgastimme/compute-blackbox/issues/27)

**No EB6014 installation or restore is authorized by these results.** Keep the pedal on V20. The preview has no path to start OTA, publish an application, clear a request or change flash protection. The simulations use synthetic device data. No owner dump is needed.

## Owner instructions

1. Open the preview in desktop Chrome or Edge. Use **Check Backup** on your existing private `.compute-device` file. After loading the page this works offline without a pedal. No file is uploaded.
2. **Detect device** is optional. It checks MIDI identity. Stock V20 does not report JEDEC through that handshake. A direct Full Backup needs an existing NOR read interface. Starting factory OTA to get a staged backup changes NOR and may move calibration. This preview will not start it. A staged file contains the service and cannot recover overwritten bytes.
3. Save the original V20 FWSC and M-EFCS ZIP privately via **Check local return files**. Select them to verify both. A valid backup and valid files alone cannot prove recovery.
4. **Copy log** shares no raw calibration or key data. Review it before sharing. Keep archives, raw images, keys and vendor files private. Report a mismatch without changing the files.

## Recovery

If a service already answers, keep power connected and preserve the original operation's unmodified safety archive, exact package, service version and vendor files. Do not start a different installation. The public [Resume procedure](../../docs/RESTORE-STOCK.md#if-the-connection-is-interrupted) is for an already supported transaction. Return to current firmware can program VM and invalidate a request. It is unsafe after binding and disabled here. A future interrupted EB6014 installation would need matching Resume to finish installation before Restore Stock V20. No such EB6014 writer ships here.

If the application is missing, a working OTA service has priority. Otherwise check only whether WL82 UBOOT is **already** present. Do not format a disk, short pins or try V23. [USB ROM instructions](../../docs/RECOVERY.md) describe the pinned RAM loader and double-read backup. A command from a working COMPUTE application is a separate entry route. Independent entry on this board has not been demonstrated. Stop if neither transport responds.

For offline assessment, from the repository root use Node 22+ and Python 3.

```sh
python3 experiments/eb6014/build.py
node experiments/eb6014/rom.mjs current.compute-device own-direct.compute-device BlackBox_020.fwsc M-EFCS.zip
```

This reports sector **differences** and a predicted SHA-256. It has no USB access or write option. It requires local BD000 calibration, matching protected data and an intact direct V20 or clean 0.8.2-dma Legacy reference. It rejects active requests, changed OTA scratch, occupied extended VM, altered tail sectors and ambiguous journals. A damaged application alone can be assessed. A partially migrated pedal may be refused. The generic V21 writer remains bounded by A3000 and the CLI blocks EB6014 writes. Restore Stock uses factory sounds. It cannot reconstruct personal sounds from a staged snapshot or promise a byte-for-byte clone.

## Future bench protocol

**Blocked until NOR qualification, independently tested hardware recovery, new pinned RAM services and a reviewed write-enabled installer are available.** Use a lab board with independent recovery and stable power. Stop at the first discrepancy. Never deliberately interrupt an owner’s pedal.

1. Record board markings, voltage, JESD216 data if supported, JEDEC and stable status bytes, SPI/SFC mode and repeatable recovery entry. On a spare matching part check erase/program maxima, partial programs, repeated writes and the final two-byte publication. Verify readback after every operation. Never clear protection to make the test pass.
2. Verify two independent direct reads and private archive readback. Record local hashes of boot, RF, BTIF, settings and key_mac. Save and recheck exact V20, AM4, target and both services. Confirm a native V20 baseline, audio and Bluetooth identity.
3. Confirm Legacy Clean Install explicitly after reviewing data loss. Save the separate staged safety set, re-read it and validate VM and binding before writes. Exercise cancellation only in a separate unbound bench transaction. Check V20 boot and local journal after cancellation.
4. Complete installation. Check two cold boots, version, Legacy, LIB5, ABI 1.4 and unchanged boot and protected hashes. Test clean and bypass audio, both outputs, USB audio and Bluetooth pairing/reconnect. Save a preset, power-cycle and recall it.
5. Install and remove a small compatible LLFX. Verify persistence, Full Backup, same-device Restore Backup and a same-format update without data loss. Check the original safety set remains untouched.
6. Restore Stock V20 with verified originals. Verify 20 amps, 20 cabinets and 80 presets over MIDI, local RF at A5000, preserved BD000, BTIF and identity, no pending request, audio, Bluetooth and a subsequent native OTA on the lab board. Repeat the clean install and return. Independently qualify interruption recovery in each direction.

## Draft reply for issue 27

Thanks for separating the two failures. We verified the shared V20/V23 OTA payload and reproduced the V20 relocation at B8000 in COMPUMULATOR. Our host tests also model the preceding B7000 fragment. The [diagnostic preview](https://alexknip-volgastimme.github.io/compute-blackbox/previews/eb6014-27/) can check your existing Full Backup locally. Please keep V20 installed and do not upload the backup or firmware. If convenient, could you share only the diagnostic log and any already available chip marking or datasheet reference? We still need to confirm the exact part, protection and timing, repeated partial page programming and an independent recovery route. Simulated installation, return and interruption tests have not qualified physical writes.
