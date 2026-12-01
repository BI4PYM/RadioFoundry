#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""Installing the CJK packs into the data flash (docs/spec/cjk-pack.md 8): the order of the writes, what happens to the
learning sector the radio wrote, and what a pack that does not check out does to a radio that has one.

The device is a fake here: the real one is whatever writes the data flash, and the point of these tests is that the
order and the checks hold before any transport is trusted with them.
"""
import os
import struct
import sys
import unittest
import zlib

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "rfoundry"))
from rfoundry import packs                                        # noqa: E402

CJK_ADDR = 0xF40000
CJK_SIZE = 0xC0000
IME_ADDR = 0x120000
IME_SIZE = 0x18000
AUX_ADDR = 0x138000
AUX_SIZE = 0x10000
FLASH_SIZE = 0x1000000


class FakeFlash:
    """A data flash: erase units, bytes, and a log of what was done to it"""

    def __init__(self, size=FLASH_SIZE, fill=0xFF):
        self.mem = bytearray([fill]) * size
        self.log = []
        self.fail_reads = False

    def read(self, addr, length):
        if self.fail_reads:
            raise IOError("no answer")
        return bytes(self.mem[addr:addr + length])

    def erase(self, addr, units=1):
        self.log.append(("erase", addr, units))
        self.mem[addr:addr + units * packs.ERASE] = b"\xFF" * (units * packs.ERASE)

    def write(self, addr, data):
        self.log.append(("write", addr, len(data)))
        self.mem[addr:addr + len(data)] = data


def make_pack(letter, body, counts=(0, 0, 0, 0, 0)):
    """A pack file in memory: a header with its CRCs, then the body"""
    sections = [struct.pack("<II", packs.HEADER + 0, len(body))] + [struct.pack("<II", 0, 0)] * 7
    table = b"".join(sections)
    used = packs.HEADER + len(body)
    h = bytearray(packs.HEADER)
    struct.pack_into("<IHHH", h, 0, packs.MAGIC, packs.VERSION, packs.HEADER, ord(letter))
    struct.pack_into("<I", h, 0x0C, used)
    struct.pack_into("<5I", h, 0x18, *counts)
    h[0x2C:0x2C + len(table)] = table
    # both CRC fields are zero while the header's own CRC is computed, as the radio reads it
    struct.pack_into("<I", h, 0x14, 0)
    struct.pack_into("<I", h, 0x10, 0)
    header_crc = zlib.crc32(bytes(h)) & 0xFFFFFFFF
    struct.pack_into("<I", h, 0x14, zlib.crc32(body) & 0xFFFFFFFF)
    struct.pack_into("<I", h, 0x10, header_crc)
    return bytes(h) + body


class PacksTest(unittest.TestCase):
    def setUp(self):
        self.flash = FakeFlash()
        import tempfile
        self.tmp = tempfile.mkdtemp()

    def tearDown(self):
        import shutil
        shutil.rmtree(self.tmp, ignore_errors=True)

    def pack(self, letter, body, counts=(1, 0, 0, 0, 0)):
        path = os.path.join(self.tmp, "pack-%s.bin" % letter.lower())
        with open(path, "wb") as f:
            f.write(make_pack(letter, body, counts))
        return packs.Pack(path, letter)

    def learning_sector(self, seq=7, payload=b"\x11" * 64):
        sector = bytearray(b"\xFF" * packs.LEARN_SIZE)
        struct.pack_into("<II", sector, 0, packs.LEARN_MAGIC, seq)
        sector[8:8 + len(payload)] = payload
        struct.pack_into("<I", sector, packs.LEARN_SIZE - 4, zlib.crc32(bytes(sector[:packs.LEARN_SIZE - 4])) & 0xFFFFFFFF)
        return bytes(sector)

    def install(self, a, b, c=None, log=None):
        return packs.install(self.flash, a, b, CJK_ADDR, IME_ADDR, CJK_SIZE, IME_SIZE, log=log,
                             pack_c=c, aux_addr=AUX_ADDR, aux_size=AUX_SIZE)

    def test_writes_both_packs_and_verifies(self):
        a = self.pack("A", b"\xAA" * 20000)
        b = self.pack("B", b"\xBB" * 20000)
        kept = self.install(a, b)
        self.assertFalse(kept)                       # nothing was there to keep
        self.assertEqual(self.flash.read(CJK_ADDR, a.size), a.data[:a.size])
        self.assertEqual(self.flash.read(IME_ADDR, b.size), b.data[:b.size])
        # pack B's last sector belongs to the radio: the install leaves it erased, never with pack bytes in it
        self.assertEqual(self.flash.read(IME_ADDR + IME_SIZE - packs.LEARN_SIZE, 4), b"\xFF" * 4)

    def test_writes_the_reverse_table_too(self):
        a = self.pack("A", b"\xAA" * 20000)
        b = self.pack("B", b"\xBB" * 20000)
        c = self.pack("C", b"\xCC" * 5000)
        self.install(a, b, c)
        self.assertEqual(self.flash.read(AUX_ADDR, c.size), c.data[:c.size])

    def test_a_reverse_table_larger_than_its_area_is_refused(self):
        a = self.pack("A", b"\xAA" * 2000)
        b = self.pack("B", b"\xBB" * 2000)
        c = self.pack("C", b"\xCC" * 100)
        with self.assertRaises(packs.PackError):
            packs.install(self.flash, a, b, CJK_ADDR, IME_ADDR, CJK_SIZE, IME_SIZE,
                          pack_c=c, aux_addr=AUX_ADDR, aux_size=64)
        self.assertEqual(self.flash.log, [])          # refused before anything was erased

    def test_keeps_the_learning_sector_the_radio_wrote(self):
        sector = self.learning_sector()
        self.flash.mem[IME_ADDR + IME_SIZE - packs.LEARN_SIZE:IME_ADDR + IME_SIZE] = sector
        a = self.pack("A", b"\xAA" * 9000)
        b = self.pack("B", b"\xBB" * 9000)
        self.assertTrue(self.install(a, b))
        self.assertEqual(self.flash.read(IME_ADDR + IME_SIZE - packs.LEARN_SIZE, packs.LEARN_SIZE), sector)

    def test_a_learning_sector_that_does_not_check_out_is_not_written_back(self):
        sector = bytearray(self.learning_sector())
        sector[16] ^= 0xFF                          # the CRC no longer matches
        learn_addr = IME_ADDR + IME_SIZE - packs.LEARN_SIZE
        self.flash.mem[learn_addr:learn_addr + packs.LEARN_SIZE] = sector
        a = self.pack("A", b"\xAA" * 9000)
        b = self.pack("B", b"\xBB" * 9000)
        self.assertFalse(self.install(a, b))        # nothing it could trust
        self.assertFalse([e for e in self.flash.log if e[0] == "write" and e[1] == learn_addr])
        self.assertEqual(self.flash.read(learn_addr, packs.LEARN_SIZE), bytes(sector))   # left as it was

    def test_a_pack_that_does_not_check_out_is_refused_before_anything_is_erased(self):
        a = self.pack("A", b"\xAA" * 9000)
        bad = os.path.join(self.tmp, "bad.bin")
        data = bytearray(make_pack("B", b"\xBB" * 9000))
        data[0x10] ^= 0x01                          # the header's CRC no longer matches
        with open(bad, "wb") as f:
            f.write(data)
        self.assertRaises(packs.PackError, packs.Pack, bad, "B")
        self.assertEqual(self.flash.log, [])        # nothing was touched

    def test_a_pack_larger_than_its_area_is_refused(self):
        a = self.pack("A", b"\xAA" * (CJK_SIZE + packs.ERASE))
        b = self.pack("B", b"\xBB" * 9000)
        self.assertRaises(packs.PackError, self.install, a, b)
        self.assertEqual(self.flash.log, [])

    def test_verify_catches_a_write_that_did_not_land(self):
        a = self.pack("A", b"\xAA" * 9000)
        b = self.pack("B", b"\xBB" * 9000)
        self.install(a, b)
        # something erased a unit of pack A after the fact
        self.flash.erase(CJK_ADDR + packs.ERASE)
        self.assertRaises(packs.PackError, packs.verify, self.flash, a, b, CJK_ADDR, IME_ADDR)

    def test_the_order_is_read_learn_then_a_then_b_then_write_it_back(self):
        sector = self.learning_sector()
        self.flash.mem[IME_ADDR + IME_SIZE - packs.LEARN_SIZE:IME_ADDR + IME_SIZE] = sector
        a = self.pack("A", b"\xAA" * 9000)
        b = self.pack("B", b"\xBB" * 9000)
        self.install(a, b)
        first_a = next(i for i, e in enumerate(self.flash.log) if e[0] == "erase" and e[1] >= CJK_ADDR and e[1] < CJK_ADDR + CJK_SIZE)
        first_b = next(i for i, e in enumerate(self.flash.log) if e[0] == "erase" and e[1] >= IME_ADDR and e[1] < IME_ADDR + IME_SIZE)
        back = next(i for i, e in enumerate(self.flash.log)
                    if e[0] == "write" and e[1] == IME_ADDR + IME_SIZE - packs.LEARN_SIZE and e[2] == packs.LEARN_SIZE)
        self.assertLess(first_a, first_b)
        self.assertLess(first_b, back)              # the learning sector goes back after pack B, not before


if __name__ == "__main__":
    unittest.main()

class FakeLink:
    """A radio answering the PACK command (docs/spec/debuglink.md 3.31) over a byte array: the operations are the
    device's, so a test of the install above the transport meets the same code the cable will drive"""

    def __init__(self, flash, cjk=(CJK_ADDR, CJK_SIZE), ime=(IME_ADDR, IME_SIZE)):
        self.flash = flash
        self.cjk, self.ime = cjk, ime
        self.frames = []

    def _inside(self, addr, length):
        for base, size in (self.cjk, self.ime):
            if base <= addr and length <= size and addr - base <= size - length:
                return True
        return False

    def request(self, cmd, payload=b"", timeout=None):
        assert cmd == packs.DebugLinkDevice.CMD, "0x%02X" % cmd
        self.frames.append(payload)
        op = payload[0]
        if op == 0:
            return struct.pack("<4I", self.cjk[0], self.cjk[1], self.ime[0], self.ime[1])
        if op == 1:
            addr, length = struct.unpack_from("<IH", payload, 1)
            assert 1 <= length <= 1000 and self._inside(addr, length), "read 0x%06X+%d" % (addr, length)
            return struct.pack("<I", addr) + bytes(self.flash.mem[addr:addr + length])
        if op == 2:
            addr, units = struct.unpack_from("<IB", payload, 1)
            assert addr % 4096 == 0 and units <= 16 and self._inside(addr, units * 4096), "erase 0x%06X" % addr
            self.flash.erase(addr)
            return b""
        if op == 3:
            addr, = struct.unpack_from("<I", payload, 1)
            data = payload[5:]
            assert 0 < len(data) <= 59, "write of %d bytes" % len(data)
            assert (addr % 4096) + len(data) <= 4096, "a write crossed an erase unit"
            assert self._inside(addr, len(data)), "write 0x%06X+%d" % (addr, len(data))
            self.flash.write(addr, data)
            return b""
        if op == 4:
            addr, length = struct.unpack_from("<II", payload, 1)
            assert self._inside(addr, length)
            return struct.pack("<I", zlib.crc32(bytes(self.flash.mem[addr:addr + length])) & 0xFFFFFFFF)
        raise AssertionError("operation %d" % op)


class DebugLinkDeviceTest(unittest.TestCase):
    def setUp(self):
        self.flash = FakeFlash()
        self.link = FakeLink(self.flash)
        self.dev = packs.DebugLinkDevice(self.link)
        import tempfile
        self.tmp = tempfile.mkdtemp()

    def tearDown(self):
        import shutil
        shutil.rmtree(self.tmp, ignore_errors=True)

    def pack(self, letter, body):
        path = os.path.join(self.tmp, "pack-%s.bin" % letter.lower())
        with open(path, "wb") as f:
            f.write(make_pack(letter, body, (1, 0, 0, 0, 0)))
        return packs.Pack(path, letter)

    def test_the_areas_come_from_the_radio(self):
        self.assertEqual((self.dev.cjk_addr, self.dev.cjk_size), (CJK_ADDR, CJK_SIZE))
        self.assertEqual((self.dev.ime_addr, self.dev.ime_size), (IME_ADDR, IME_SIZE))

    def test_a_read_of_more_than_one_frame_is_chunked(self):
        self.flash.mem[CJK_ADDR:CJK_ADDR + 2500] = bytes((i * 7) & 0xFF for i in range(2500))
        self.assertEqual(self.dev.read(CJK_ADDR, 2500), bytes(self.flash.mem[CJK_ADDR:CJK_ADDR + 2500]))
        self.assertEqual(sum(1 for f in self.link.frames if f[0] == 1), 3)     # 1000, 1000, 500

    def test_a_write_is_chunked_and_never_crosses_a_unit(self):
        data = bytes((i * 3) & 0xFF for i in range(5000))
        self.flash.erase(CJK_ADDR)
        self.flash.erase(CJK_ADDR + 4096)
        self.dev.write(CJK_ADDR + 4000, data)                                  # spans two units
        self.assertEqual(self.flash.read(CJK_ADDR + 4000, len(data)), data)
        writes = [f for f in self.link.frames if f[0] == 3]
        self.assertGreater(len(writes), 1)                                   # 5000 bytes cannot travel in one frame
        self.assertTrue(all(len(f) - 5 <= packs.DebugLinkDevice.WRITE_MAX for f in writes))

    def test_an_erase_that_is_not_on_a_unit_is_refused_here(self):
        self.assertRaises(packs.PackError, self.dev.erase, CJK_ADDR + 100)

    def test_crc_matches_the_one_the_host_computes(self):
        self.flash.mem[IME_ADDR:IME_ADDR + 300] = b"\x5A" * 300
        self.assertEqual(self.dev.crc(IME_ADDR, 300), zlib.crc32(b"\x5A" * 300) & 0xFFFFFFFF)

    def test_crc_of_a_whole_area_is_read_in_pieces(self):
        # A 646 KB pack takes the radio about 1.6 s to read, past the link's 1 s timeout: the device asks for 64 KB a
        # time and folds the answers, which must come out as the CRC of the whole area
        size = CJK_SIZE
        self.flash.mem[CJK_ADDR:CJK_ADDR + size] = bytes((i * 7 + 11) & 0xFF for i in range(size))
        self.assertEqual(self.dev.crc(CJK_ADDR, size),
                         zlib.crc32(bytes(self.flash.mem[CJK_ADDR:CJK_ADDR + size])) & 0xFFFFFFFF)
        asked = [struct.unpack_from("<II", f, 1) for f in self.link.frames
                 if f[0] == packs.DebugLinkDevice.OP_CRC]
        assert len(asked) == (size + packs.DebugLinkDevice.CRC_PIECE - 1) // packs.DebugLinkDevice.CRC_PIECE, asked
        assert all(n <= packs.DebugLinkDevice.CRC_PIECE for _, n in asked), asked

    def test_installing_through_the_link_keeps_the_learning_table_and_verifies_by_crc(self):
        learn_addr = IME_ADDR + IME_SIZE - packs.LEARN_SIZE
        sector = bytearray(b"\xFF" * packs.LEARN_SIZE)
        struct.pack_into("<II", sector, 0, packs.LEARN_MAGIC, 3)
        struct.pack_into("<I", sector, packs.LEARN_SIZE - 4, zlib.crc32(bytes(sector[:packs.LEARN_SIZE - 4])) & 0xFFFFFFFF)
        self.flash.mem[learn_addr:learn_addr + packs.LEARN_SIZE] = sector
        a = self.pack("A", b"\xA1" * 9000)
        b = self.pack("B", b"\xB2" * 9000)
        self.assertTrue(packs.install(self.dev, a, b, self.dev.cjk_addr, self.dev.ime_addr,
                                      self.dev.cjk_size, self.dev.ime_size))
        self.assertEqual(self.flash.read(learn_addr, packs.LEARN_SIZE), bytes(sector))
        self.assertEqual(self.flash.read(CJK_ADDR, a.size), a.data[:a.size])
        self.assertEqual(self.flash.read(IME_ADDR, b.size), b.data[:b.size])
        self.assertTrue([f for f in self.link.frames if f[0] == 4])            # the CRC operation was used

if __name__ == "__main__":
    unittest.main()
