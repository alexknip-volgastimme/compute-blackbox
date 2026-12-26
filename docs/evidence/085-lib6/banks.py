#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Host-only model of sparse STORE_PRESET_BANK. No disk/device writes."""

from binascii import crc32
from struct import pack_into, unpack_from

PAYLOAD = 3840
BASE = 160
BODY = 736
EMPTY = b"\xff" * 4096
MAXGEN = (1 << 64) - 1


def encode(uid, group, gen, values):
    assert 1 <= len(values) <= 5 and 0 <= group < 8 and 0 < gen <= MAXGEN
    buf = bytearray(EMPTY)
    pack_into("<4sIBBQ", buf, 0, b"BNK6", uid, group, len(values), gen)
    for i, (slot, data) in enumerate(sorted(values.items())):
        assert 0 <= slot < 40 and len(data) in (436, 444, 572, 700, 736)
        pack_into("<BHI", buf, 24 + i * 8, slot, len(data), crc32(data))
        start = BASE + i * BODY
        buf[start : start + len(data)] = data
    pack_into("<I", buf, 156, crc32(buf[:156]))
    return bytes(buf)


def decode(buf):
    if buf[:4] != b"BNK6" or crc32(buf[:156]) != unpack_from("<I", buf, 156)[0]:
        return
    _, uid, group, n, gen = unpack_from("<4sIBBQ", buf)
    if not uid or group >= 8 or not gen or not 1 <= n <= 5 or buf[PAYLOAD:] != EMPTY[PAYLOAD:]:
        return
    values = {}
    for i in range(n):
        slot, length, check = unpack_from("<BHI", buf, 24 + i * 8)
        start = BASE + i * BODY
        data = buf[start : start + length]
        if slot >= 40 or slot in values or length not in (436, 444, 572, 700, 736) or crc32(data) != check:
            return
        values[slot] = data
    return (uid, group), gen, values


def writes(old, new):
    # Simulate prefix tears in erase and every 256-byte Page Program.
    # Program the header page LAST. Never program a physical page twice.
    for n in (1, 8, 64, 156, 256, 1024, 3839, 4096):
        yield EMPTY[:n] + old[n:]
    state = bytearray(EMPTY)
    for p in [*range(256, PAYLOAD, 256), 0]:
        for length in (1, 8, 63, 156, 160, 192, 255, 256):
            state[p : p + length] = new[p : p + length]
            yield bytes(state)


class Full(Exception):
    pass


class Damaged(Exception):
    pass


class Store:
    """Catalog declares (UID, page number) keys and an unordered mutable arena.
    The two superblocks are abstract: copy-on-write publishes a complete old/new
    descriptor set. A separate fault test covers the CRC/commit boundary.
    """

    def __init__(self, indices):
        self.raw = {i: EMPTY for i in indices}
        self.arena = {min(indices)}
        self.keys = set()
        self.catalog_writes = self.saves = self.erases = self.cuts = 0
        self.highwater = 0

    def mount(self):
        winners = {}
        for i in self.arena:
            d = decode(self.raw[i])
            if not d:
                continue
            key, gen, values = d
            if key not in self.keys:
                continue
            if key in winners and gen == winners[key][0]:
                raise Damaged("duplicate generation")
            if key not in winners or gen > winners[key][0]:
                winners[key] = gen, i, values
        if winners.keys() != self.keys or len(self.arena) != len(self.keys) + 1:
            raise Damaged("incomplete directory")
        index = {}
        for (uid, g), (_, i, contents) in winners.items():
            for slot, data in contents.items():
                if (uid, slot) in index:
                    raise Damaged("duplicate slot")
                index[uid, slot] = data
        return index, winners

    def save(self, uid, slot, data, interrupt=False):
        before, w = self.mount()
        after = before.copy()
        key = next((k for k in w if k[0] == uid and slot in w[k][2]), None)
        if data is None and not key:
            return
        if not key:
            key = next((k for k in sorted(w) if k[0] == uid and len(w[k][2]) < 5), None)
        free = self.raw.keys() - self.arena
        growth = key is None
        if growth:
            if not free:
                raise Full
            key = next((uid, g) for g in range(8) if (uid, g) not in self.keys)
            target = min(free)
            values = {}
        else:
            (target,) = self.arena - {v[1] for v in w.values()}
            values = w[key][2].copy()
        if data is not None:
            values[slot] = after[uid, slot] = data
        else:
            del values[slot], after[uid, slot]
        if not values:
            # Drop the logical key and winner in one directory transaction.
            # Ignore a stale shadow with this key. An ID reuse must supersede it.
            self.keys.remove(key)
            self.arena.remove(w[key][1])
            self.catalog_writes += 1
        else:
            high = max([self.highwater] + [r[1] for i in self.arena if (r := decode(self.raw[i]))])
            if high == MAXGEN:
                raise OverflowError
            page = encode(*key, high + 1, values)
            old = self.raw[target]
            if interrupt:
                for partial in writes(old, page):
                    self.raw[target] = partial
                    at_cut = self.mount()[0]
                    assert at_cut == before or (not growth and at_cut == after)
                    assert partial[PAYLOAD:] == EMPTY[PAYLOAD:]
                    self.cuts += 1
            self.raw[target] = page
            assert decode(page)[2] == values
            self.erases += 1
            if growth:
                assert self.mount()[0] == before
                self.arena.add(target)
                self.keys.add(key)
                self.catalog_writes += 1
            self.highwater = high + 1
        self.saves += 1
        assert self.mount()[0] == after


def bank_pages(strategy, items):
    """A fixed groups. B append-only 16-byte aligned records + 16 metadata.
    C five arbitrary slots. D best-fit variable bodies with eight descriptors.
    B is the initial append cost (no history), not a bound after churn.
    """
    if strategy == "A":
        return len({slot // 5 for slot, _ in items})
    if strategy == "C":
        return (len(items) + 4) // 5
    used = []
    for slot, n in items:
        if strategy == "B":
            n = (n + 15) // 16 * 16 + 16
            if not used or used[-1] + n > PAYLOAD:
                used.append(32)
            used[-1] += n
        elif strategy == "D":
            n = (n + 3) // 4 * 4
            best = max(
                [(taken, i) for i, (taken, count) in enumerate(used) if taken + n <= PAYLOAD and count < 8],
                default=(0, -1),
            )[1]
            if best < 0:
                used.append((BASE + n, 1))
            else:
                used[best] = (used[best][0] + n, used[best][1] + 1)
        else:
            raise ValueError(strategy)
    return len(used)


def journal_churn(n):
    # One page at a time, append then copy live rows to the common spare.
    record = ((n + 15) // 16) * 16 + 16
    pages = [[]]
    latest = {}
    gc = 0
    for j in range(1040):
        slot = j % 40
        if (len(pages[-1]) + 1) * record + 32 > PAYLOAD:
            if j < 40:
                pages.append([])
            else:
                victim = min(
                    range(len(pages)),
                    key=lambda i: sum(latest.get(k) == t and k != slot for k, t in pages[i]),
                )
                copy = [(k, t) for k, t in pages.pop(victim) if latest.get(k) == t and k != slot]
                if (len(copy) + 1) * record + 32 > PAYLOAD:
                    raise Full
                pages.append(copy)
                gc += 1
        pages[-1].append((slot, j))
        latest[slot] = j
        assert all(any((k, v) in p for p in pages) for k, v in latest.items())
    return gc


def exercise(samples):
    # A scattered arena, no contiguous extent, two full banks and only one spare.
    s = Store(range(3, 3 + 17 * 7, 7))
    for uid in (1, 2):
        for slot in range(40):
            s.save(uid, slot, samples[slot % len(samples)], interrupt=slot in (0, 1, 39))
    assert len(s.arena) == 17 and s.catalog_writes == 16
    old = s.mount()[0]
    try:
        s.save(3, 0, samples[0])
    except Full:
        pass
    else:
        raise AssertionError("borrowed reserve for growth")
    assert s.mount()[0] == old
    for k in range(1000):
        s.save(1 + k % 2, (17 * k) % 40, bytes([k % 256]) * 736, interrupt=k < 8)
    assert s.catalog_writes == 16
    for slot in range(40):
        s.save(2, slot, None, interrupt=slot < 10)
    assert len(s.arena) == 9 and s.catalog_writes == 24
    s.save(2, 0, samples[-1], interrupt=True)
    s.save(3, 39, samples[0], interrupt=True)
    # Verify a damaged record never becomes an accepted record with new data.
    test = bytearray(encode(1, 1, 2, {0: samples[0]}))
    for offset in (0, 8, 24, 156, 160, 3840):
        test[offset] ^= 1
        assert not decode(test)
        test[offset] ^= 1
    return {"saves": s.saves, "erases": s.erases, "catalog": s.catalog_writes, "power_cuts": s.cuts}
