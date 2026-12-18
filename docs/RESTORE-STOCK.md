# COMPUTE · Migration Tool and Restore Guide

[**Open the installer and Migration Tool**](https://alexknip-volgastimme.github.io/compute-blackbox/)

Install COMPUTE, move between supported firmware versions, return to the original M-VAVE Black Box firmware, save a device backup or restore a compatible backup. Everything runs in the main browser installer; no separate migration application is required.

**Migration Tool 009:** the owner has confirmed V20 ↔ V23 in both directions on a physical Black Box, without a previously saved backup. Other hardware revisions and routes are subject to the compatibility checks below.

## Connect your pedal

1. Close the Sound Editor and any DAW using the pedal. Open the installer in desktop Chrome or Edge.
2. Connect one Black Box by USB and click **Connect**. Allow MIDI access, including SysEx.
3. The tool detects the device and selects a compatible route. The installed version is shown when known.
4. If automatic detection fails or finds several candidates, select the input and output belonging to the same pedal and click **Connect selected ports**. MIDI port names do not need to be Black Box or COMPUTE.

## Choose an operation

| Operation | What it does |
| --- | --- |
| **Install COMPUTE** | Installs or updates the current Legacy or Modern build, selected for the connected device. |
| **Restore Stock** | Restores original V20 or V23 and the complete factory sound bank. It changes the boot layout when the selected target requires it. |
| **Full Backup** | Saves a checked device snapshot in a private local folder. |
| **Restore Backup** | Restores a compatible snapshot of your own pedal. |

### Install COMPUTE

Click **Install COMPUTE** and follow the prompts. The tool chooses the firmware profile based on the compatible layout. Leave **Install basic modules** checked to install the selected 29-module set, or uncheck it to preserve installed modules when updating compatible storage. Under **Installation options**, use Clean install only if you intend to reset user data.

Choose a private backup folder if requested. Do not disconnect the pedal while the update is running. After the new firmware answers, open the [Sound Editor](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html).

### COMPUTE 0.5.1-memory

Switching to LIB5 requires **Clean install**. It deletes user modules, NAM captures, IRs, LLP presets and Micro Presets. Keep the verified device safety copy for Resume. Returning to 0.5.0-blefix also uses Clean install. Regular OTA within LIB5 preserves the library. Use the native stock target for Restore Stock from LIB5. [LIB5 compatibility and measurements](LIB5.md)

### Restore Stock (V20 or V23)

1. Under **Migration tool**, choose **Restore Stock** and the target stock version (V20 or V23).
2. Choose a private folder for the backup when prompted. The current tool creates the necessary backup in this operation; you do not need an old backup from COMPUTE.
3. The installer attempts to obtain and verify the original resources automatically. If a browser restriction prevents a download, it displays a link and file selection for exactly the missing original.
4. Review the confirmation. Factory restoration replaces firmware, customer sounds and installed modules. A change of boot layout also replaces the bootloader; interruption at that point can prevent the pedal from starting.
5. Keep USB and power connected. Wait for the target factory firmware to answer and for the factory bank verification to finish.

Successful verification checks **20 amplifiers, 20 cabinets and 80 presets** against the original M-EFCS resources. The stock application must answer after restarting. Check actual sound and controls on the pedal; this data verification is not an analog audio test.

After successful completion you can disconnect or power-cycle the pedal. To verify again, connect on V20 or V23 and click **Verify factory sounds** where available.

**You can migrate directly between V20 and V23 on a compatible layout.** There is no separate experimental migration switch or manual intermediate firmware installation for the current tool. A historical backup is not a prerequisite for ordinary Restore Stock.

### Full Backup

Click **Full Backup** and choose a private local folder. The installer checks the 1 MiB snapshot, saves a `.compute-device` archive, a raw `.bin` and its `.bin.sha256`, and reads the saved data back.

- **Direct backup:** firmware supports full NOR reads without changing Flash. On compatible current COMPUTE builds this is the preferred snapshot.
- **Staged backup:** if direct reads are unavailable, the installer launches a compatible temporary service first. The resulting `.staged.compute-device`, `.staged.bin` and checksum include that service and any journal relocation. They do not reconstruct the original bytes occupied by the service before staging. Factory staged backups are intended for diagnostics and resuming the same migration.

The installer returns to the original application after a successful backup-only operation. If the service is still running and no write has started, **Return to current firmware** may be available.

Keep these files local. They can contain device-specific calibration, pairing information, keys and personal settings. Do not upload a NOR image to GitHub issues or send it to other users. A matching SHA-256 confirms file integrity, not the authenticity of arbitrary code.

### Restore Backup

Select **Restore Backup**, then a compatible `.compute-device` archive from this pedal (or a raw BIN with its original SHA-256 file). Choose a backup folder for the current device state.

The tool verifies geometry, the supported layout, application/catalog checksums and protected device data. It will refuse a mismatched or unsupported archive. In particular:

- A LIB5 snapshot can restore firmware and user data on the same pedal and native profile with LIB5 installed.
- A direct compatible COMPUTE LIB4 snapshot can restore firmware and user data, including across supported boot layouts when the migration route is compatible.
- Such a restore preserves the current protected radio journal and settings; it is not an unrestricted byte-for-byte replacement of all Flash sectors.
- A factory staged snapshot is not a substitute for an original V20/V23 package. Use **Restore Stock** to return to stock, or use the staged archive to resume the same interrupted operation.
- A simple COMPUTE user-data backup (`.compute-backup`) is separate from Full Backup. Under **Advanced → COMPUTE user data**, use **Back up modules & user space** or **Restore user data** to work with presets, settings and modules without replacing firmware.

## If a download is blocked

The tool always attempts verified automatic retrieval first. Some vendor or archive servers do not permit cross-origin downloads from GitHub Pages. When automatic retrieval fails, use the links and file fields displayed by the installer. You do not need to install M-EFCS.

- [Original V20 FWSC from the archived vendor URL](https://web.archive.org/web/20260714131521id_/https://yms-file-store.oss-cn-hongkong.aliyuncs.com/software/firmware/BlackBox.fwsc)
- [Vendor firmware URL (V23 at verification time)](https://yms-file-store.oss-cn-hongkong.aliyuncs.com/software/firmware/BlackBox.fwsc)
- [Original M-EFCS ZIP](https://yms-file-store.oss-cn-hongkong.aliyuncs.com/software/pc/M-EFCS.zip)

The installer checks the exact target firmware and factory bank. It can also use the two original Black Box AM4 resource files in place of the ZIP when requested. Original proprietary firmware and factory resources are not hosted in this repository. See [verified package hashes and sources](MIGRATION-ENGINEERING.md#verified-originals).

## If the connection is interrupted

Keep the pedal powered. Reconnect USB, reopen the same installer and click **Connect**.

- If the original application answers and no update was written, start the intended operation again.
- If a temporary update service answers, use **Continue restore**, **Resume restore** or the matching Resume action. Keep the same target version and original resource files. Select the backup saved by that operation if requested; after a page reload the previous file selection may need to be restored.
- If restoring from a backup, select the same target backup again. The pre-operation safety snapshot and the target snapshot are different files; do not interchange them.
- Use **Return to current firmware** only if the service offers it. Cancellation is not safe once the source application is being replaced.
- If the target stock application already answers, run **Verify factory sounds**.
- If neither the application nor the update service exposes MIDI, stop ordinary flashing attempts. The separate [offline ROM recovery guide](RECOVERY.md#rom-probe) explains the engineering tools and their limitations. ROM recovery after bootloader damage is not established for all interruption scenarios.

A diagnostic message about an active OTA request or an unknown restart area is not an instruction to erase Flash manually. Preserve the operation's own backup and diagnostic text. If you need help, provide the text, not the private archive.

## Compatibility

COMPUTE targets compatible AC791N Black Box hardware with 1 MiB Flash. The Legacy profile uses an application start at `0x4000`; Modern uses `0x6000`. The current COMPUTE release has both profiles. The installer can recognize stock protocol IDs in the `BlackBox_001`–`BlackBox_099` range; recognition of a version is not proof of write compatibility.

| Source | Available route / validation |
| --- | --- |
| COMPUTE Legacy | Install/update COMPUTE; restore V20 or V23. Physical migration to both targets has been demonstrated. |
| COMPUTE Modern | Install/update COMPUTE; restore V23 or migrate to V20 on a compatible layout. Modern COMPUTE application and restore routes have model evidence; individual physical routes still need separate qualification. |
| Stock V20 | Restore V20/V23 or install compatible COMPUTE. V20 ↔ V23 with 009 has physical confirmation; direct installation of COMPUTE from V20 has model evidence. |
| Stock V23 | Restore V23/V20 or install compatible COMPUTE. Physical V23 → V20 confirmed; V23 → COMPUTE Modern → V23 is model-tested. |
| Other factory versions (including V21/V22) | Recognized by protocol. Operation is available when bootloader, VM and protocol checks establish compatibility. These routes have not been independently hardware-qualified. |
| OpenPocket for Black Box | OpenPocket → COMPUTE passed on the owner's Legacy pedal. To leave COMPUTE for OpenPocket, restore V20 first and then use the OpenPocket installer. A direct third-party installation over COMPUTE is not supported. |
| EttoreBox and compatible derivatives | Temporary service and supported protocol route tested with packages and MIDI models; separate physical acceptance is open. |
| Earlier COMPUTE builds | Compatible storage/update protocols can use the appropriate reader or service. |
| Other port names / unidentified firmware | A name is not a compatibility criterion. Verified read/OTA capabilities and physical layout determine admission. Unknown protocol or layout blocks writes. |

<a id="аппаратные-переходы--2026-12-15"></a>
<a id="переход-legacy--modern"></a>

<a id="physical-tests"></a>

## Physical tests — 15 December 2026

All results below are owner-reported on one physical Black Box.

| Route | Firmware or tool revision | Result |
| --- | --- | --- |
| COMPUTE 0.4.0 → stock V20 | Original Restore Stock | V20 answered; all 120 sounds matched M-EFCS (122.7 s). |
| Stock V20 → OpenPocket → COMPUTE 0.4.0 | OpenPocket installer, then COMPUTE installer | Both installations completed. An unknown installed-version display did not prevent the tested migration. Exact alpha suffix and OpenPocket version were not separately recorded. |
| COMPUTE Legacy → stock V23 | Earlier SPL migration revision | V23 answered; all 120 sounds matched (122.1 s). |
| Stock V23 → stock V20 | Earlier SPL migration revision | V20 answered; all 120 sounds matched (76.9 s). Required the earlier direct COMPUTE archive. |
| Stock V20 → stock V23 → stock V20 | Migration Tool 009 | Owner confirmed both directions on the pedal **without an old backup**. Timing for this later repeat was not separately recorded. |

These observations establish the successful physical boot/migration routes described above. They do not establish all board revisions, all third-party source versions, independently calibrated analog sound, Bluetooth behavior under load or recovery from arbitrary interruption during SPL programming. The tool remains development software.

For engineering-level records, protected regions, OTA lifecycle, checksum references and reproduction commands, see [Migration engineering](MIGRATION-ENGINEERING.md). For ordinary use, the procedures on this page are sufficient.

[Return to COMPUTE](../README.md) · [Open Migration Tool](https://alexknip-volgastimme.github.io/compute-blackbox/) · [Player's guide](LLP.md)
