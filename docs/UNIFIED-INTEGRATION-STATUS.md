# Unified v2.1 integration: incomplete

This branch is work in progress, not an installable release. It ports the LIB4
storage core and the original storage model test from 83e016a onto main
7149dc1. The build profile `m12-unified` is for local development only. Do not
install or publish its package: the migration and recovery paths below are not
integrated. The old experimental documents describe the historical branch,
not the current status of this integration.

## Verified locally

`make unified-store-test CC='gcc -Wno-attributes -Wno-logical-not-parentheses'`
passes 144 objects, fragmented NAM/IR, 108 interrupted writes and the storage
range checks. This is a host model, not a pedal migration test. The native
development profile builds against the current m12-dma-live-04 configuration;
its app binary is 239148 bytes within the 0x43740-byte slot. These sizes are
for this incomplete build and do not predict the final build's headroom.
`node tests/installer.mjs` and `python3 tests/rom_recovery.py` pass.

## Release blockers

* Port and adapt the 972-to-974 migration and its verified backup and resume
  protocol to the current installer and RAM services. Do not treat a snapshot
  modified by service staging as an unchanged original.
* Add a V20-specific migration plan and loader. The old migration's blank VM
  assumptions do not establish safety on running stock V20. Preserve the
  device-specific RF, BTIF, key_mac and required service records.
* Make full backup, legacy restore and stock restore layout-aware. LIB4 uses
  A4000 and A6000–B9FFF; the existing backup service protects that region,
  while the stock plan also uses B5000–B8FFF as temporary space. Validate the
  source layout and planned writes rather than disabling the checks.
* The Unified OTA guard accepts UFS3 normal loaders and RFS2 recovery services;
  the current Backup and Restore Stock services are not RFS2 and remain blocked.
  Adapt and verify the protocol before enabling any service.
* Integrate the complete `make unified-test`, OTA, stock, COMPUMULATOR and
  release checks, including interrupt/resume and old-package rejection. Stock
  model tests require the local official V20 and M-EFCS assets.
* Keep the installer default stable until pedal migration and rollback are
  accepted. The package still uses BlackBox_974: the existing OTA compares
  the package model with the V20 identity BlackBox. A COMPUTE product identity
  requires compatible model/identity handling and verified V20 OTA; do not
  conflate it with the LIB4/UFS3 layout and loader markers.
