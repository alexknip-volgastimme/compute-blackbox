// SPDX-License-Identifier: GPL-3.0-only
// Build suffixes do not change the protocol version.
export function firmwareVersion(version) {
  if (typeof version!=="string") return null;
  const parts=/^(\d+)\.(\d+)\.(\d+)(?:(?:[A-Za-z][\w-]*|[-_][\w-]+)(?:\.[\w-]+)*)?(?:\+[\w-]+(?:\.[\w-]+)*)?$/.exec(version);
  if (!parts) return null;
  const numbers=parts.slice(1).map(Number);
  return numbers.every(Number.isSafeInteger) ? numbers : null;
}
