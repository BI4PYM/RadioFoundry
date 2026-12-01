# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""Installing the CJK resource packs (docs/spec/cjk-pack.md, section 8).

A pack is written into the radio's data flash, not into its image, so this is not the DFU route: the device object here
is whatever writes that flash (a debug link over the serial port, a bootloader that exposes it, a fake in the tests).
The order matters, because pack B's last sector is the input method's learning table, which the radio has written and
must survive the install:

  1. read that sector and keep it when its header and CRC check out
  2. erase and write pack A
  3. erase and write pack B, its last sector included
  4. write the sector kept in 1 back over the one step 3 wrote
  5. read both packs back and check their headers, their CRCs and their sizes

A pack whose header does not check out is refused before anything is erased: half a pack on a radio draws boxes for
every character it does not hold.
"""
import struct
import time
import zlib

MAGIC = 0x4A434652          # "RFCJ", little endian
# The pack format versions the firmware writes (docs/spec/cjk-pack.md 2): 1, 2 (the 16 px cell, a 12x12 emoji cell) and
# 3 (the 12 px cell, a four level fallback). This tool copies a pack the generator wrote; the header layout is theirs
VERSION = 3
VERSIONS = (1, 2, 3, 4)
HEADER = 128
SECTIONS = 8
LEARN_MAGIC = 0x31454D49    # "IME1", little endian
LEARN_SIZE = 4096
ERASE = 4096
ERASE_BATCH = 16             # PACK_ERASE_MAX: what one erase request erases


class PackError(Exception):
    pass


def crc32_combine(crc1, crc2, len2):
    """The CRC-32 of two blocks appended, from their own CRCs: zlib's crc32_combine, which CPython's zlib does not
    have. The radio answers a range's CRC one 64 KB piece at a time (it holds the data flash's lock while it reads),
    and the pieces fold with this."""
    poly = 0xEDB88320

    def times(matrix, vector):
        out = 0
        for i in range(32):
            if vector & (1 << i):
                out ^= matrix[i]
        return out

    def square(matrix):
        return [times(matrix, matrix[i]) for i in range(32)]

    if len2 <= 0:
        return crc1
    odd = [poly] + [1 << (i - 1) for i in range(1, 32)]
    even = square(odd)
    odd = square(even)
    while True:
        even = square(odd)
        if len2 & 1:
            crc1 = times(even, crc1)
        len2 >>= 1
        if len2 == 0:
            break
        odd = square(even)
        if len2 & 1:
            crc1 = times(odd, crc1)
        len2 >>= 1
        if len2 == 0:
            break
    return crc1 ^ crc2


def crc32(data, start=0):
    return zlib.crc32(data, start) & 0xFFFFFFFF


class Pack:
    """A pack file: the header fields, the sections, and the bytes themselves"""

    def __init__(self, path, letter):
        self.path = path
        with open(path, "rb") as f:
            self.data = f.read()
        if len(self.data) < HEADER:
            raise PackError("%s is shorter than a pack header" % path)
        magic, version, header, self.letter = struct.unpack_from("<IHHH", self.data, 0)
        if magic != MAGIC or version not in VERSIONS or header != HEADER:
            raise PackError("%s is not a pack" % path)
        if self.letter != ord(letter):
            raise PackError("%s is pack %s, not %s" % (path, chr(self.letter), letter))
        self.used = struct.unpack_from("<I", self.data, 0x0C)[0]
        if self.used > len(self.data):
            raise PackError("%s says it uses %d bytes but holds %d" % (path, self.used, len(self.data)))
        covered = bytearray(self.data[:HEADER])
        covered[0x10:0x18] = b"\0" * 8
        if crc32(bytes(covered)) != struct.unpack_from("<I", self.data, 0x10)[0]:
            raise PackError("%s: the header's CRC does not match" % path)
        self.counts = struct.unpack_from("<5I", self.data, 0x18)
        self.sections = [struct.unpack_from("<II", self.data, 0x2C + 10 * i) for i in range(SECTIONS)]

    @property
    def size(self):
        return self.used

    def body_crc(self):
        return struct.unpack_from("<I", self.data, 0x14)[0]


def read_learning(device, addr):
    """The learning sector the radio wrote, or None when it holds none it can trust"""
    try:
        sector = device.read(addr, LEARN_SIZE)
    except Exception:
        return None
    if len(sector) != LEARN_SIZE:
        return None
    magic, = struct.unpack_from("<I", sector, 0)
    if magic != LEARN_MAGIC:
        return None
    stored, = struct.unpack_from("<I", sector, LEARN_SIZE - 4)
    if crc32(sector[:LEARN_SIZE - 4]) != stored:
        return None
    return sector


def install(device, pack_a, pack_b, cjk_addr, ime_addr, cjk_size, ime_size, log=None,
            pack_c=None, aux_addr=0, aux_size=0):
    """Steps 1 to 4 of the module's docstring. The packs are Pack objects; the addresses are the board's. Pack C, the
    GBK reverse table (cjk-pack.md 9), is optional: a radio with no area for it is left without one"""
    say = log or (lambda m: None)
    if pack_a.size > cjk_size:
        raise PackError("pack A is %d bytes, the area holds %d" % (pack_a.size, cjk_size))
    if pack_b.size > ime_size:
        raise PackError("pack B is %d bytes, the area holds %d" % (pack_b.size, ime_size))
    if pack_b.size < LEARN_SIZE:
        raise PackError("pack B is %d bytes: too short to hold the learning sector" % pack_b.size)
    if pack_c is not None:
        if aux_size == 0:
            raise PackError("pack C: this radio has no area for the reverse table")
        if pack_c.size > aux_size:
            raise PackError("pack C is %d bytes, the area holds %d" % (pack_c.size, aux_size))

    learn_addr = ime_addr + ime_size - LEARN_SIZE
    learning = read_learning(device, learn_addr)
    say("learning table: %s" % ("kept" if learning else "none the radio wrote"))

    areas = [(pack_a, cjk_addr, "A"), (pack_b, ime_addr, "B")]
    if pack_c is not None:
        areas.append((pack_c, aux_addr, "C"))
    for pack, addr, name in areas:
        say("pack %s: erasing %d bytes at 0x%06X" % (name, pack.size, addr))
        first = addr
        last = addr + ((pack.size + ERASE - 1) // ERASE) * ERASE
        units = (last - first) // ERASE
        for done in range(0, units, ERASE_BATCH):		# the command erases up to sixteen units at once
            device.erase(first + done * ERASE, min(ERASE_BATCH, units - done))
        say("pack %s: erased, writing %d bytes" % (name, pack.size))
        started = time.monotonic()
        report = max(1, (pack.size + ERASE - 1) // ERASE // 20)	# a line every 5 %
        for index, offset in enumerate(range(0, pack.size, ERASE)):
            device.write(addr + offset, pack.data[offset:offset + ERASE])
            if index % report == 0 or offset + ERASE >= pack.size:
                say("  %s: %d%% (%d/%d bytes, %.0f s)" % (name, 100 * min(offset + ERASE, pack.size) // pack.size,
                    min(offset + ERASE, pack.size), pack.size, time.monotonic() - started))

    if learning:
        say("learning table: writing the %d bytes kept back" % len(learning))
        device.write(learn_addr, learning)

    verify(device, pack_a, pack_b, cjk_addr, ime_addr, log=say, pack_c=pack_c, aux_addr=aux_addr)
    return learning is not None


def verify(device, pack_a, pack_b, cjk_addr, ime_addr, log=None, pack_c=None, aux_addr=0):
    """Step 5: the packs read back and checked, and the learning sector left where step 4 put it"""
    say = log or (lambda m: None)
    areas = [(pack_a, cjk_addr, "A"), (pack_b, ime_addr, "B")]
    if pack_c is not None:
        areas.append((pack_c, aux_addr, "C"))
    for pack, addr, name in areas:
        if hasattr(device, "crc"):
            want = crc32(pack.data[:pack.size])
            got = device.crc(addr, pack.size)
            if got != want:
                raise PackError("pack %s: the radio reads 0x%08X back, the file is 0x%08X" % (name, got, want))
            say("pack %s: %d bytes, CRC 0x%08X read back" % (name, pack.size, got))
            continue
        back = device.read(addr, pack.size)
        if back != pack.data[:pack.size]:
            raise PackError("pack %s did not read back as it was written" % name)
        covered = bytearray(back[:HEADER])
        covered[0x10:0x18] = b"\0" * 8
        magic, version, header, letter = struct.unpack_from("<IHHH", back, 0)
        if magic != MAGIC or version != VERSION or header != HEADER or letter != pack.letter:
            raise PackError("pack %s: its header does not read back" % name)
        if crc32(bytes(covered)) != struct.unpack_from("<I", back, 0x10)[0]:
            raise PackError("pack %s: its header's CRC does not read back" % name)
        body = back[HEADER:struct.unpack_from("<I", back, 0x0C)[0]]
        if crc32(body) != struct.unpack_from("<I", back, 0x14)[0]:
            raise PackError("pack %s: its body's CRC does not read back" % name)
        say("pack %s: %d bytes read back and checked" % (name, pack.size))

class DebugLinkDevice:
    """The data flash through the debug link's PACK command (docs/spec/debuglink.md 3.31).

    A request carries 64 bytes at most, so a write is 59 bytes of it and an erase is at most 16 units: a whole pack is
    a few thousand frames, which is slow enough to be a one-off install and not a way to run a radio."""

    CMD = 0x29
    OP_INFO, OP_READ, OP_ERASE, OP_WRITE, OP_CRC = 0, 1, 2, 3, 4
    UNIT = 4096
    WRITE_MAX = 58              # DL_REQ_MAX (64) less the operation, the address and the firmware's own bound
    READ_MAX = 1000
    ERASE_MAX = 16

    def __init__(self, link, log=None):
        self.link = link
        self.log = log or (lambda m: None)
        info = link.request(self.CMD, bytes([self.OP_INFO]))
        if len(info) < 16:
            raise PackError("the radio answered the pack info with %d bytes" % len(info))
        self.cjk_addr, self.cjk_size, self.ime_addr, self.ime_size = struct.unpack_from("<4I", info, 0)
        # A radio from before the reverse table answers with the four fields only, and then it has no area for it
        if len(info) >= 24:
            self.aux_addr, self.aux_size = struct.unpack_from("<2I", info, 16)
        else:
            self.aux_addr, self.aux_size = 0, 0

    def _op(self, op, tail=b"", timeout=None):
        return self.link.request(self.CMD, bytes([op]) + tail, timeout=timeout)

    def read(self, addr, length):
        out = bytearray()
        while len(out) < length:
            take = min(self.READ_MAX, length - len(out))
            answer = self._op(self.OP_READ, struct.pack("<IH", addr + len(out), take))
            if len(answer) < 4 + take:
                raise PackError("short read at 0x%06X: %d bytes" % (addr + len(out), len(answer) - 4))
            out += answer[4:4 + take]
        return bytes(out)

    def erase(self, addr, units=1):
        if addr % self.UNIT or not 1 <= units <= self.ERASE_MAX:
            raise PackError("erase at 0x%06X for %d units" % (addr, units))
        self._op(self.OP_ERASE, struct.pack("<IB", addr, units))

    def write(self, addr, data):
        done = 0
        while done < len(data):
            room = min(self.WRITE_MAX, self.UNIT - ((addr + done) % self.UNIT))
            take = min(room, len(data) - done)
            self._op(self.OP_WRITE, struct.pack("<I", addr + done) + data[done:done + take])
            done += take

    CRC_PIECE = 65536  # one CRC request covers 64 KB: the radio holds its data flash lock while it reads back,
                       # and a whole 646 KB pack in one request is past the link 1 s timeout

    def crc(self, addr, length):
        """CRC-32 of a range, a piece at a time: zlib folds the pieces the way one request over the whole range
        would, and no single request can outlast the link's timeout (a 646 KB pack is about 1.6 s of reading)"""
        crc = 0
        done = 0
        while done < length:
            take = min(self.CRC_PIECE, length - done)
            answer = self._op(self.OP_CRC, struct.pack("<II", addr + done, take), timeout=10.0)
            if len(answer) < 4:
                raise PackError("the radio answered the CRC with %d bytes" % len(answer))
            piece = struct.unpack_from("<I", answer, 0)[0]
            crc = piece if done == 0 else crc32_combine(crc, piece, take)
            done += take
        return crc