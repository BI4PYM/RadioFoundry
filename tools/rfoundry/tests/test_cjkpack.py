#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""The GBK reverse table (docs/spec/cjk-pack.md 9): every character the input method can produce, sorted by code point,
each with the GBK slot that carries it, in a pack of its own."""
import os
import struct
import sys
import tempfile
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import cjkpack


def slot_of(lead, trail):
    return (lead - 0x81) * 191 + (trail - 0x40 if trail < 0x7F else trail - 0x41)


def pair_of(slot):
    off = slot % 191
    return 0x81 + slot // 191, (0x40 + off if off <= 0x3E else 0x41 + off)


class CjkPackReverseTest(unittest.TestCase):
    def setUp(self):
        # The slot map with the two characters this test uses, rather than the 24,066 entries of the real one
        self.gbk = [0xFFFF] * (126 * 191)
        self.gbk[slot_of(0xC4, 0xE3)] = 0x4F60            # 你
        self.gbk[slot_of(0xBA, 0xC3)] = 0x597D            # 好

    def test_sorted_by_code_point(self):
        ranked = {"hao": [(1, 0x597D)], "ni": [(1, 0x4F60)]}
        rows, n, dropped = cjkpack.pack_reverse(ranked, self.gbk)
        self.assertEqual((n, dropped), (2, 0))
        cps = [struct.unpack_from("<H", rows, i * 4)[0] for i in range(n)]
        self.assertEqual(cps, [0x4F60, 0x597D])           # 你 before 好, whatever the syllables' order

    def test_slot_is_the_pair_the_map_has(self):
        rows, n, _ = cjkpack.pack_reverse({"ni": [(1, 0x4F60)]}, self.gbk)
        cp, slot = struct.unpack_from("<HH", rows, 0)
        self.assertEqual(cp, 0x4F60)
        self.assertEqual(pair_of(slot), (0xC4, 0xE3))

    def test_a_character_gbk_cannot_carry_is_left_out(self):
        ranked = {"ni": [(1, 0x4F60), (1, 0x1F600)]}       # the second is above the BMP: no GBK slot
        rows, n, dropped = cjkpack.pack_reverse(ranked, self.gbk)
        self.assertEqual((n, dropped), (1, 1))
        self.assertEqual(len(rows), 4)

    def test_the_pack_it_writes_is_letter_c(self):
        rows, n, _ = cjkpack.pack_reverse({"ni": [(1, 0x4F60)]}, self.gbk)
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "aux.bin")
            used = cjkpack.write_pack(path, cjkpack.PACK_C, [(0, rows)], [n, 0, 0, 0, 0])
            with open(path, "rb") as f:
                data = f.read()
        self.assertEqual(len(data), used)
        magic, version, hsize, letter, _ = struct.unpack_from("<IHHHH", data, 0)
        self.assertEqual((magic, version, hsize, letter), (cjkpack.MAGIC, cjkpack.VERSION, cjkpack.HEADER,
                                                           cjkpack.PACK_C))
        off, size = struct.unpack_from("<II", data, 0x2C)
        self.assertEqual((off, size), (cjkpack.HEADER, 4))
        # Both CRCs are what a reader recomputes: the header with its own two fields zeroed, then the body
        h = bytearray(data[:cjkpack.HEADER])
        struct.pack_into("<II", h, 0x10, 0, 0)
        self.assertEqual(struct.unpack_from("<I", data, 0x10)[0], cjkpack.crc32(bytes(h)))
        self.assertEqual(struct.unpack_from("<I", data, 0x14)[0], cjkpack.crc32(data[cjkpack.HEADER:]))


if __name__ == "__main__":
    unittest.main()
