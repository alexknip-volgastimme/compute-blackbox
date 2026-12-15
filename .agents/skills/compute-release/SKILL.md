---
name: compute-release
description: Use for verified firmware or LLFX release, installer packaging, catalog integrity, rollback or a pre-publication rehearsal.
---

# Release and rehearsal

Choose the requested development profile in [the build script](../../../tools/build.sh). The regular firmware development command is `make m9-ble`. Resolve the current installer default in [the catalog](../../../web/catalog.js). For a rehearsal run `python3 tools/agent_checks.py release --profile PROFILE` on the isolated branch and keep the artifacts in build. Check that any hardware acceptance still outstanding is explicit.

For a paired SemVer release follow [Firmware identity and publication](../../../docs/ENGINEERING.md#firmware-identity-and-publication). Verify both package digests on the live site.

For ordinary firmware publication under the project's standing release procedure, commit and push firmware changes to main and publish each installable build, including diagnostics, with a unique immutable ID. Put the package and manifest in `web/firmware/<build>/`, add its visible entry and manifest SHA-256 at the top of `web/catalog.js`, and update installer module URLs. Label experiments and retain older package files and catalog entries for engineering and rollback. The public browser installer exposes only the two newest non-link-only builds, supports explicit version links for those two, and defaults to the newest unless the user explicitly requests a diagnostic-build exception. Archived version links fall back to the public default.

Run `node tests/installer.mjs`. Publish the verified files and package at the root of gh-pages, then fetch the live version-specific page, catalog, manifest and package. Compare the manifest digest with the catalog and package length and SHA-256 with the manifest. Report the direct `?version=<build>` link and verified checksum.

For a module-only release build and publish the affected LLFX and catalog entry. Check the binary identity/version, stable layout, CRC, SHA-256 and catalog entry with the existing workflow for that effect. Firmware releases apply to engine, pedal UI and device protocol changes. Follow explicit branch and publication restrictions in the current request.
