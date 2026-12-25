---
name: compute-release
description: Use for verified firmware or LLFX release, installer packaging, catalog integrity, rollback or a pre-publication rehearsal.
---

# Release and rehearsal

Choose the requested development profile in [the build script](../../../tools/build.sh). Build the LIB5 pair with `sh tools/build.sh m12-unified` and `sh tools/build.sh m12-modern`. When profiles change, reconcile staging, workflow, runner and profile tests. Compare each target to its own baseline slot. Resolve the current installer default in [the catalog](../../../web/catalog.js). Check the recommended build's history against main using the firmware skill. For a rehearsal stage the pair in an isolated checkout and run `python3 tools/agent_checks.py release --profile m12-unified` there. Keep rehearsal artifacts local. Check that any hardware acceptance still outstanding is explicit.

For a paired SemVer release follow [Firmware identity and publication](../../../docs/ENGINEERING.md#firmware-identity-and-publication). Verify both package digests on the live site.

Stage a unique immutable ID for each public pair. Keep one current release in `web/catalog.js` with its manifest SHA-256 and both profiles. Preserve previous files and their digests in `web/firmware-archive.js` for engineering and recovery. Public version links resolve to the current pair. Refresh the Basic Pack and browser imports with `node tools/llfx-distribution.mjs --refresh`. Push the verified inputs and artifacts together. Individual build workflows may verify and upload artifacts only.

Run `node tests/installer.mjs`. After committing the verified files under `web/`, follow [Web publication](../../../docs/ENGINEERING.md#web-publication), then fetch the live version-specific page, catalog, manifest and package. Compare the manifest digest with the catalog and package length and SHA-256 with the manifest. Report the direct `?version=<build>` link and verified checksum.

For a module-only release run the target LLFX check, stage its binary and update the catalog entry for the same stable ID. Refresh derived files with `node tools/llfx-distribution.mjs --refresh`, then run `node tests/agent_llfx.mjs` and the selected checks on the diff. Keep superseded packages in `archive/llfx/` if needed for compatibility or recovery. A firmware release applies to engine, pedal UI and device protocol changes. Follow the publication scope in the current request.

The Pages workflow publishes one snapshot from current `main` for firmware, editor, installer and LLFX releases. Use its manual dispatch to retry a publication. Keep the active library and Basic Pack in `main` and avoid direct edits to their mirrors on `gh-pages`.
