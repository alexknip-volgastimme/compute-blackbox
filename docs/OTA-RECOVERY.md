# Recover an interrupted COMPUTE update

Keep power connected. A timeout or a missing progress bar cannot tell you whether Flash is still being written.

1. Close Sound Editor and any other MIDI client. Use the same computer, browser profile and [Installer](https://alexknip-volgastimme.github.io/compute-blackbox/) address as before. Keep just one Black Box connected.
2. Select **Connect** or **Reconnect**. If the loader is ready, choose **Resume update**. Installer selects the original package even when the default release has changed. Leave the tab open until the installed build is verified.
3. If the application returned, follow the message in Installer. **Check and cancel update** pauses audio, reads the device twice and verifies the installed application, library and staging area. A successful cancellation keeps the running firmware and user data. You can start a new install afterwards.
4. If the device is missing, two routes respond, or the package cannot be verified, keep power connected and check USB and MIDI permissions. Reconnect in the original browser. Avoid clearing site data or switching firmware versions. Use **Advanced Recovery** with the original backup for a layout conversion or restore. Never reset the library to solve an interrupted update.

The local update record contains the original FWSC SHA-256, source and destination builds, hardware profile, MIDI route, stage and a device identifier when available. It survives closing the page in a normal browser profile. Incognito mode may discard it. Resume never repeats Clean Install or replaces effects.

## Older versions

Use the current Installer even when installing an older supported release. The previous stable version remains the default. Older loaders report only their model and profile. Their saved MIDI route and exact package must match. A previous installer that did not save a record cannot establish package identity from a loader name alone.

An older application that restarted with an active update may report its library as unavailable. Only after confirming that the application has returned and no installer is transferring data, restart the pedal normally so the bootloader can find the staged request. Reconnect and use Resume. If the loader or the original package cannot be identified, preserve the device and backup for Advanced Recovery.

## Recovery safeguards

Starting with 0.9.9g the application distinguishes NOR access, library availability and update status. A valid unfinished UFS7 or UFS8 update permits reading a healthy library and playing presets. Finish or cancel the update before saving changes. [Sound Editor](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html) directs you to Installer.

Cancellation invalidates only the two checksum bytes of a verified ordinary request and reads them back. A damaged application, unknown pin, conflicting request or active migration blocks cancellation. A partially written application needs the original loader and package. Resume rechecks the staged loader before writing. The SPL, user layout and LLFX ABI are unchanged.
