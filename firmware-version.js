// SPDX-License-Identifier: GPL-3.0-only
// Build suffixes do not change the protocol version.
export function firmwareVersion(version) {
  const parts=/^(\d+)\.(\d+)\.(\d+)(?:-[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?(?:\+[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?$/.exec(version);
  return parts ? parts.slice(1).map(Number) : null;
}
