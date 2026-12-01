#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""Build the CJK resource packs (docs/spec/cjk-pack.md).

A pack is what the radio reads out of its data flash: the glyphs, candidates and emoji the image cannot hold. This
script writes them from the same sources the image's own table comes from, and is deterministic: the same inputs give
the same bytes, so a release can carry their SHA-256.

    tools/cjkpack.py --font unifont-18.0.01.hex.gz --out build/pack
    tools/cjkpack.py --font unifont-18.0.01.hex.gz --out build/pack --verify

Pack A (docs/spec/cjk-pack.md 3):

    bits      the glyphs, 32 bytes each, in code point order
    bmp       one bit per code point below 0x10000: does the pack have it
    rank      the index of the first glyph of each 256 code point block, u16
    gbk       the slot to code point table of every double byte character
    cand      the candidates of the input method, u16 each, in syllable order
    syl       the syllables, count then the candidates' first index

The glyphs come from GNU Unifont (OFL-1.1), whose CJK designs are the WenQuanYi Bitmap Song ones. The candidate and
syllable tables are not in this version yet.
"""

import argparse
import gzip
import io
import os
import struct
import sys
import zlib

MAGIC = 0x4A434652          # "RFCJ", little endian
VERSION = 4          # 3: a 12 px cell, 12x12 emoji, the four level fallback; a 16 px cell writes 2
HEADER = 128
SECTIONS = 8
GLYPH_BYTES = 32          # the default; a font of another cell size sets it at load
EMOJI_CELL = 12           # the emoji cell, the height a character has (docs/spec/cjk-pack.md 8)
PACK_A = ord("A")
PACK_B = ord("B")
PACK_C = ord("C")         # the GBK reverse table (docs/spec/cjk-pack.md 9)

# Section order inside a pack (docs/spec/cjk-pack.md 3): the reader knows the numbers
SEC_BITS, SEC_BMP, SEC_RANK, SEC_GBK, SEC_CAND, SEC_SYL = 0, 1, 2, 3, 4, 5
SEC_GREY_CP, SEC_GREY_BITS = 6, 7	# the fallback: code points, then four level cells
SEC_SYMBOLS, SEC_SYMPAGES = 6, 7	# pack B's: the symbol pages, their code points, then a 4 byte entry a page


def crc32(data, start=0):
    return zlib.crc32(data, start) & 0xFFFFFFFF


# --------------------------------------------------------------------------------------------------------------------
# GNU Unifont's .hex: one line per glyph, "CODE:HEX", a 16x16 glyph as 64 hex digits (32 bytes). A glyph 8 pixels wide
# is 32 digits on a line of its own; one 24 pixels wide is two lines, the second starting with "<". Both are 16 pixel
# cells here: a half width glyph is centered in one
def load_bdf(path):
    """Fusion Pixel's BDF: one glyph a STARTCHAR block, its BBX width and height, then that many hex rows. A 12 px
    glyph is 12 rows of 2 bytes with the 12 bits at the top, the same shape the 16 px ones have, so the section code
    needs no special case; a glyph wider than the cell is cropped to it"""
    glyphs = {}
    enc = None
    rows = None
    w = h = xoff = 0
    for line in io.open(path, encoding="latin-1"):
        f = line.split()
        if not f:
            continue
        if f[0] == "STARTCHAR":
            enc, rows = None, None
        elif f[0] == "ENCODING":
            enc = int(f[1])
        elif f[0] == "BBX":
            w, h = int(f[1]), int(f[2])
            xoff = int(f[3]) if len(f) > 3 else 0	# the ink's own column inside the box
        elif f[0] == "BITMAP":
            rows = []
        elif f[0] == "ENDCHAR":
            if enc is not None and rows and enc <= 0xFFFF and h <= 12:
                # A cell is 12 rows whatever the glyph's own height: a shorter one sits on the baseline, at the bottom
                cell = bytearray(12 * 2)
                base = (12 - min(h, 12)) * 2
                for r, hexrow in enumerate(rows[:12]):
                    v = int(hexrow, 16)
                    bits = 4 * len(hexrow)	# a BDF row is padded to whole bytes, so its ink starts at the top of one
                    if w > 12:
                        # A box wider than the cell is squeezed into it: every cell column takes the ink of the source
                        # columns under it, so a thin stroke on the right survives instead of being cut away
                        out = 0
                        for c in range(12):
                            lo = c * w // 12
                            hi = max(lo + 1, (c + 1) * w // 12)
                            for sx in range(lo, min(hi, w)):
                                if sx < bits and v & (1 << (bits - 1 - sx)):
                                    out |= 0x8000 >> c
                                    break
                        v = out
                    else:
                        # The cell's left column is bit 15 and the ink's own left column is the row's highest bit, so
                        # the row moves to the top of the cell before BBX's x offset places it
                        v = v << (16 - bits) if bits < 16 else v >> (bits - 16)
                        if xoff > 0:
                            v >>= xoff	# how far into the cell the ink's own box starts
                        elif xoff < 0:
                            v <<= -xoff	# ink that starts left of the character's origin
                    cell[base + r * 2] = (v >> 8) & 0xFF
                    cell[base + r * 2 + 1] = v & 0xFF
                glyphs[enc] = bytes(cell)
            rows = None
        elif rows is not None and all(c in "0123456789ABCDEFabcdef" for c in f[0]):
            rows.append(f[0])
    return glyphs


def load_font(path):
    """GNU Unifont's .hex or a BDF: whichever the file is, the glyphs come out the same shape"""
    with open(path, "rb") as f:
        head = f.read(9)
    return load_hex(path) if not head.startswith(b"STARTFONT") else load_bdf(path)


def load_hex(path):
    glyphs = {}
    pending = None                       # a half width glyph, waiting to see whether its right half follows
    opener = gzip.open if path.endswith(".gz") else open
    with opener(path, "rt", encoding="ascii", errors="replace") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            if line.startswith("<"):    # the right half of the glyph on the previous line
                code, _, hexa = line[1:].partition(":")
                if pending is not None and hexa:
                    left_code, left = pending
                    right = bytes.fromhex(hexa)
                    if len(right) == 16:
                        glyphs[left_code] = left + right
                pending = None
                continue
            if pending is not None:     # a half width glyph with no right half follows: it stands on its own
                glyphs[pending[0]] = center_half(pending[1])
                pending = None
            code, _, hexa = line.partition(":")
            if not hexa:
                continue
            try:
                cp = int(code, 16)
                data = bytes.fromhex(hexa)
            except ValueError:
                continue
            if len(data) == GLYPH_BYTES:
                glyphs[cp] = data
            elif len(data) == 16:
                pending = (cp, data)
        if pending is not None:
            glyphs[pending[0]] = center_half(pending[1])
    return glyphs


def center_half(data):
    """An 8x16 half width glyph in a 16x16 cell: four blank pixels on each side, as tools/cjkfont.py draws it"""
    out = bytearray(GLYPH_BYTES)
    for row in range(16):
        wide = data[row] << 4          # 8 pixels into the middle of 16
        out[row * 2] = (wide >> 8) & 0xFF
        out[row * 2 + 1] = wide & 0xFF
    return bytes(out)


# --------------------------------------------------------------------------------------------------------------------
# The GBK slots: every double byte character Python's own codec decodes, so the table is the standard's and not a copy
# of somebody's. The radio looks a slot up as (hi - 0x81) * 191 + (lo - 0x40), which is what gbk_decode in the spec says
def gbk_table():
    table = [0xFFFF] * (126 * 191)
    for hi in range(0x81, 0xFF):
        for lo in range(0x40, 0xFF):
            slot = (hi - 0x81) * 191 + (lo - 0x40)
            try:
                ch = bytes([hi, lo]).decode("gbk")
            except UnicodeDecodeError:
                continue
            if len(ch) != 1:
                continue
            cp = ord(ch)
            if cp > 0xFFFF:
                continue
            table[slot] = cp
    return table


def read_chars(path):
    """The characters of a text file, one per line or all in one string, code points as 0xXXXX too"""
    out = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            for token in line.split():
                if token.startswith(("0x", "0X", "U+", "u+")):
                    out.append(chr(int(token[2:], 16)))
                else:
                    out.extend(token)
    return out


# --------------------------------------------------------------------------------------------------------------------
# The candidates of the input method: the GB2312 hanzi (the common ones, in the order the standard lists them, level 1
# before level 2) and the 通用规范汉字表 characters the standard lacks. Each is filed under its pinyin syllable, which
# Unihan's kMandarin field gives
T9 = {}
for _letters, _digit in (("abc", "2"), ("def", "3"), ("ghi", "4"), ("jkl", "5"),
                         ("mno", "6"), ("pqrs", "7"), ("tuv", "8"), ("wxyz", "9")):
    for _c in _letters:
        T9[_c] = _digit


def gb2312_hanzi():
    """The GB2312 hanzi with their level: 1 in 0xB0A1..0xD7F9, 2 in 0xD8A1..0xF7FE. Level 1 is the common set"""
    out = {}
    for hi in range(0xB0, 0xF8):
        for lo in range(0xA1, 0xFF):
            try:
                ch = bytes([hi, lo]).decode("gb2312")
            except UnicodeDecodeError:
                continue
            if len(ch) != 1 or not (0x4E00 <= ord(ch) <= 0x9FFF):
                continue
            out[ord(ch)] = 0 if hi < 0xD8 else 1
    return out


def load_pinyin(path):
    """kMandarin of Unihan_Readings.txt, tone stripped and ü written v, as the input method's syllables"""
    import unicodedata
    out = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            if line.startswith("#"):
                continue
            parts = line.rstrip("\n").split("\t")
            if len(parts) < 3 or parts[1] != "kMandarin":
                continue
            try:
                cp = int(parts[0][2:], 16)
            except ValueError:
                continue
            reading = parts[2].split()[0]                    # the first reading when Unihan lists several
            plain = "".join(c for c in unicodedata.normalize("NFD", reading)
                            if not unicodedata.combining(c))
            plain = plain.replace("ü", "v").replace("u:", "v").lower()
            if plain and all(c in T9 for c in plain) and len(plain) <= 6:
                out.setdefault(cp, plain)
    return out


def load_freq(path):
    """How used a character is: its rank in tools/cjk_freq_zh.txt, a lower number the more used (a table built by
    tools/cjkfreq.py). A character the table never saw ranks after every one it did."""
    out = {}
    with io.open(path, encoding="utf-8") as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            parts = line.split("\t")
            if len(parts) >= 2:
                out[int(parts[1], 16)] = int(parts[0])
    return out


def build_candidates(pinyin, extras, drawable, freq=None, full=False):
    """The candidates per syllable, in the order the panel should offer them: level 1, then level 2, then the rest.

    Only characters the pack can draw are candidates: one it cannot draw would be offered and commit as a box."""
    gb = gb2312_hanzi()
    ranked = {}
    for cp, level in gb.items():
        sym = pinyin.get(cp)
        if sym is not None and cp in drawable:
            ranked.setdefault(sym, []).append((level, cp))
    for cp in extras:
        sym = pinyin.get(cp)
        if sym is not None and cp in drawable:
            ranked.setdefault(sym, []).append((2, cp))
    if full:
        # Every character the pack can draw that has a reading, not just the standard's: a name or a place may need one
        # the standard never carried, and a character the panel cannot reach cannot be typed at all
        for cp in sorted(drawable):
            sym = pinyin.get(cp)
            if sym is not None:
                ranked.setdefault(sym, []).append((gb.get(cp, 2), cp))
    # A character in both the standard and the extra list would otherwise be offered twice, under one syllable: the
    # list keeps the first entry, whose level is the standard's
    for sym, lst in ranked.items():
        seen = set()
        uniq = []
        for entry in lst:
            if entry[1] not in seen:
                seen.add(entry[1])
                uniq.append(entry)
        ranked[sym] = uniq
    if freq:
        # Most used first, the way a candidate panel is read; a character the table did not see after every one it did.
        # A character outside the standard comes after every one inside it whatever the table says: the corpus carries
        # traditional and variant forms (缐 for 线), and they are not what a simplified input should offer first
        standard = set(gb)
        for sym in ranked:
            ranked[sym].sort(key=lambda e: (e[1] not in standard, freq.get(e[1], 1 << 20), e[0], e[1]))
    else:
        for sym in ranked:
            ranked[sym].sort()
    return ranked


def t9_digits(letters):
    return "".join(T9[c] for c in letters)


def check_readings(pinyin, cand, syl):
    """Every candidate in the syllable its reading types: the digits a key press makes are the digits of that reading,
    so a candidate filed under another syllable would be offered under keys that cannot reach it (cjk-pack.md 9).
    Returns how many were checked and the ones that failed."""
    wrong = []
    seen = 0
    for off in range(0, len(syl), 12):
        block = syl[off:off + 12]
        sym = block[2:2 + block[0]].decode("ascii")
        first, count = struct.unpack_from("<HH", block, 8)
        want = t9_digits(sym)
        for i in range(count):
            cp = struct.unpack_from("<H", cand, (first + i) * 2)[0]
            have = pinyin.get(cp)
            seen += 1
            if have is None or t9_digits(have) != want:
                wrong.append((cp, sym, have))
    return seen, wrong


def pack_candidates(ranked):
    """The cand and syl sections: the candidates in syllable order, then a 12 byte entry per syllable"""
    syllables = sorted(ranked, key=lambda s: (t9_digits(s), s))
    cand = bytearray()
    syl = bytearray()
    first = 0
    for sym in syllables:
        entries = ranked[sym]
        block = bytearray(12)
        block[0] = len(sym)
        block[1] = len(t9_digits(sym))
        block[2:2 + len(sym)] = sym.encode("ascii")
        struct.pack_into("<HH", block, 8, first, len(entries))
        syl += block
        for _, cp in entries:
            cand += struct.pack("<H", cp)
        first += len(entries)
    return bytes(cand), bytes(syl), len(syllables), first


# --------------------------------------------------------------------------------------------------------------------
def bmp_and_rank(cps):
    """The presence bitmap of 8,192 bytes and the 512 byte rank table, from a sorted code point list"""
    bmp = bytearray(0x10000 // 8)
    for cp in cps:
        bmp[cp >> 3] |= 0x80 >> (cp & 7)
    rank = bytearray(256 * 2)
    total = 0
    for blk in range(256):
        struct.pack_into("<H", rank, blk * 2, total)
        for b in range(32):
            total += bin(bmp[blk * 32 + b]).count("1")
    return bytes(bmp), bytes(rank)


SYMBOL_PAGE = 30              # the characters a symbol page holds (CJK_PACK_SYMBOL_PAGE)
GREY_BYTES = 36               # 12 rows of 12 two-bit pixels, the fallback cell (docs/spec/cjk-pack.md 3)


def grey_cell(cell16):
    """A 16 px one-bit glyph as a 12 px cell of four grey levels: a character the 12 px face lacks keeps its shape,
    which one bit at 12 px does not (docs/spec/cjk-pack.md 3)"""
    from PIL import Image

    im = Image.new("L", (16, 16), 255)
    for r in range(len(cell16) // 2):
        w = (cell16[r * 2] << 8) | cell16[r * 2 + 1]
        for c in range(16):
            if (w >> (15 - c)) & 1:
                im.putpixel((c, r), 0)
    g = im.resize((12, 12), Image.LANCZOS)
    # 3 is the text and 0 the background, the way the reader draws them: dark is ink
    lev = [[3 if g.getpixel((x, y)) < 48 else 2 if g.getpixel((x, y)) < 128 else
            1 if g.getpixel((x, y)) < 208 else 0 for x in range(12)] for y in range(12)]
    cell = bytearray(GREY_BYTES)
    for y in range(12):
        for x in range(12):
            bit = y * 24 + x * 2
            v = lev[y][x]
            cell[bit >> 3] |= (v << (bit & 7)) & 0xFF
            if (bit & 7) + 2 > 8:
                cell[(bit >> 3) + 1] |= v >> (8 - (bit & 7))
    return bytes(cell)


def load_symbol_pages(path):
    """The symbol pages of the input method: a page a `# page: NAME` line, then the characters it holds. A page is
    what a text panel has room for; a longer line wraps onto the next one, and the name is for the reader of the
    file, not the radio (docs/spec/cjk-pack.md 10)"""
    pages = []
    with io.open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line.startswith("#"):
                if line.startswith("# page:"):
                    pages.append([])
                continue
            if not line or not pages:
                continue
            pages[-1].extend(ord(c) for c in line if c > " ")
    # A page is what a text panel has room for: a longer line wraps onto the next page
    out = []
    for kind, page in enumerate(pages):
        for i in range(0, len(page), SYMBOL_PAGE):
            out.append((kind, page[i:i + SYMBOL_PAGE]))
    return out


def load_unifont16(path):
    """A character's 16 px bitmap from a .hex file (code point: 32 hex digits, one 16 bit row each), as 12 rows of
    two bytes: every pixel taken from the nearest one of the 16, which keeps a missing glyph legible instead of a box."""
    out = {}
    with io.open(path, encoding="latin-1") as f:
        for line in f:
            if ":" not in line:
                continue
            cp, hexdata = line.split(":", 1)
            try:
                cp = int(cp, 16)
            except ValueError:
                continue
            if cp > 0xFFFF:
                continue
            rows = []
            data = hexdata.strip()
            # 16 rows, two hex digits a row for the 8 px wide glyphs and four for the 16 px ones
            wide = 16 if len(data) >= 64 else 8
            if len(data) < wide * 2:
                continue
            for y in range(12):
                ylo = y * 16 // 12
                yhi = max(ylo + 1, (y + 1) * 16 // 12)
                digits = wide // 4
                r = 0
                # An eight pixel glyph keeps its own width and sits in the middle of the cell, two blank columns each
                # side; a sixteen pixel one is sampled down to the twelve. A cell column one of whose source columns is
                # set is set, so a thin stroke survives the sampling
                left = 2 if wide == 8 else 0
                span = 12 - 2 * left
                for sy in range(ylo, min(yhi, 16)):
                    v = int(data[sy * digits: sy * digits + digits], 16)
                    for x in range(12):
                        if x < left or x >= left + span:
                            continue
                        lo = (x - left) * wide // span
                        hi = max(lo + 1, ((x - left) + 1) * wide // span)
                        for sx in range(lo, min(hi, wide)):
                            if v & (1 << (wide - 1 - sx)):
                                r |= 0x8000 >> x
                rows.append(struct.pack(">H", r))
            out[cp] = b"".join(rows)
    return out


def pack_ext_glyphs(chars, cells, fallback=None):
    """Pack B's extension glyphs: the characters pack A has no room for, a code point and its cell each, in code point
    order so the radio can binary search. A character the 12 px face does not draw takes the 16 px one sampled down,
    and only one neither has is left out (it would be a box)."""
    out = bytearray()
    n = 0
    for cp in sorted(set(ord(c) for c in chars if ord(c) > 0x7F)):
        cell = cells.get(cp)
        if cell is not None and fallback is not None:
            # A Latin or Greek letter in the 12 px face is eight rows tall, which leaves it small in a cell of twelve:
            # the 16 px face sampled down fills the cell, so it wins for anything whose ink is shorter than ten rows
            ink = sum(1 for r in range(12) if cell[2 * r] or cell[2 * r + 1])
            if ink < 10 and cp in fallback:
                cell = fallback[cp]
        elif cell is None and fallback is not None:
            cell = fallback.get(cp)
        if cell is None:
            sys.stderr.write("ext: no glyph for U+%04X\n" % cp)
            continue
        out += struct.pack("<H", cp)
        out += cell
        n += 1
    return bytes(out), n


def write_pack(path, letter, sections, counts):
    """A pack: the 128 byte header, then the sections in order. Sections are (index, bytes) pairs"""
    order = sorted(sections)
    body = b"".join(data for _, data in order)
    used = HEADER + len(body)
    h = bytearray(HEADER)
    struct.pack_into("<I", h, 0x00, MAGIC)
    struct.pack_into("<H", h, 0x04, VERSION)
    struct.pack_into("<H", h, 0x06, HEADER)
    struct.pack_into("<H", h, 0x08, letter)
    struct.pack_into("<I", h, 0x0C, used)
    for i in range(5):
        struct.pack_into("<I", h, 0x18 + 4 * i, counts[i] if i < len(counts) else 0)
    off = HEADER
    for index, data in order:
        struct.pack_into("<I", h, 0x2C + 10 * index, off)
        struct.pack_into("<I", h, 0x30 + 10 * index, len(data))
        off += len(data)
    # The header's CRC covers 0x00..0x7F with both CRC fields zero, so it is computed before either is written
    struct.pack_into("<I", h, 0x14, 0)
    struct.pack_into("<I", h, 0x10, 0)
    header_crc = crc32(bytes(h))
    struct.pack_into("<I", h, 0x14, crc32(body))
    struct.pack_into("<I", h, 0x10, header_crc)
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    with open(path, "wb") as f:
        f.write(h)
        f.write(body)
    return used


def verify(path, cps, gbytes=GLYPH_BYTES):
    """Read the pack back the way the radio does and check every glyph's index (docs/spec/cjk-pack.md 5)"""
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < HEADER:
        return "shorter than a header"
    magic, version, hsize, letter = struct.unpack_from("<IHHH", data, 0)
    if magic != MAGIC or version != VERSION or hsize != HEADER or letter != PACK_A:
        return "header mismatch"
    used = struct.unpack_from("<I", data, 0x0C)[0]
    if used > len(data):
        return "used past the file"
    covered = bytearray(data[:HEADER])
    covered[0x10:0x18] = b"\0" * 8
    if crc32(bytes(covered)) != struct.unpack_from("<I", data, 0x10)[0]:
        return "header CRC"
    count = struct.unpack_from("<I", data, 0x18)[0]
    sec = {}
    for i in range(SECTIONS):
        off, length = struct.unpack_from("<II", data, 0x2C + 10 * i)
        sec[i] = (off, length)
    bits_off = sec[SEC_BITS][0]
    bmp_off = sec[SEC_BMP][0]
    rank_off = sec[SEC_RANK][0]
    if sec[SEC_BITS][1] < count * gbytes or sec[SEC_BMP][1] < 0x2000 or sec[SEC_RANK][1] < 512:
        return "section too small"

    def lookup(cp):
        if data[bmp_off + (cp >> 3)] & (0x80 >> (cp & 7)) == 0:
            return None
        index = struct.unpack_from("<H", data, rank_off + (cp >> 8) * 2)[0]
        block = data[bmp_off + ((cp >> 8) << 5): bmp_off + (((cp >> 8) + 1) << 5)]
        index += sum(bin(block[i]).count("1") for i in range((cp & 0xFF) >> 3))
        mask = (0xFF << (8 - (cp & 7))) & 0xFF if cp & 7 else 0
        index += bin(block[(cp & 0xFF) >> 3] & mask).count("1")
        if index >= count:
            return None
        return data[bits_off + index * gbytes: bits_off + (index + 1) * gbytes]

    pos = {cp: i for i, cp in enumerate(cps)}
    bad = 0
    for cp in range(0x10000):
        got = lookup(cp)
        if (cp in pos) != (got is not None):
            bad += 1
            if bad <= 3:
                print("  U+%04X: expected %s" % (cp, "a glyph" if cp in pos else "none"), file=sys.stderr)
            continue
        if got is not None:
            at = pos[cp]
            if got != data[bits_off + at * gbytes: bits_off + (at + 1) * gbytes]:
                bad += 1
                if bad <= 3:
                    print("  U+%04X: the lookup gave another glyph" % cp, file=sys.stderr)
    return None if bad == 0 else "%d code points off" % bad


# --------------------------------------------------------------------------------------------------------------------
# Pack B (docs/spec/cjk-pack.md 4): the word list, the emoji and the pages of the emoji panel, then the one sector the
# radio rewrites. The words are two characters each and the input method looks them up by the digits of both syllables
def pack_words(words, pinyin):
    """The word section: a u16 offset per entry, then the entries, sorted by their digit key"""
    entries = []
    for word in words:
        chars = [ord(c) for c in word]
        if len(chars) < 2 or len(chars) > 3:      # what a word row can show: two or three characters
            continue
        syls = [pinyin.get(cp) for cp in chars]
        if any(s is None for s in syls):
            continue
        entries.append(("".join(t9_digits(s) for s in syls), chars))
    entries.sort(key=lambda e: e[0])
    index = bytearray()
    body = bytearray()
    for key, chars in entries:
        index += struct.pack("<H", len(body))
        body.append(len(key))
        packed = bytearray((len(key) + 1) // 2)
        for i, ch in enumerate(key):
            packed[i // 2] |= (int(ch) - 2) << (4 if i % 2 == 0 else 0)
        body += packed
        body.append(len(chars))
        for cp in chars:
            body += struct.pack("<H", cp)
    return bytes(index) + bytes(body), len(entries)


GROUP_ORDER = ["Smileys & Emotion", "People & Body", "Animals & Nature", "Food & Drink",
               "Travel & Places", "Activities", "Objects", "Symbols", "Flags"]


def pack_reverse(cps, gbk):
    """The reverse table (docs/spec/cjk-pack.md 9): a u16 code point and its u16 GBK slot, sorted by code point.
    The glyph set by default, so a status or beacon text written on a computer can go out as GBK; the input method's
    own set with --reverse-candidates, which is smaller and enough for a radio whose texts are UTF-8 (UTF-8 needs no
    table at all). One GBK cannot carry is left out, not guessed at. Returns the bytes, how many went in, how many
    could not."""
    slots = {cp: slot for slot, cp in enumerate(gbk) if cp != 0xFFFF}
    rows = bytearray()
    dropped = 0
    for cp in sorted(cps):
        if cp > 0xFFFF:
            dropped += 1
            continue
        slot = slots.get(cp)
        if slot is None:
            dropped += 1
            continue
        rows += struct.pack("<HH", cp, slot)
    return bytes(rows), len(rows) // 4, dropped


def load_emoji_groups(path):
    """The Unicode group of each emoji, from emoji-test.txt: what a page of the panel holds. A group is one page of the
    pack's (`pack_pages`), so a code point the file does not file would draw under another group's name."""
    out = {}
    group = None
    with open(path, encoding="utf-8") as f:
        for line in f:
            if line.startswith("# group:"):
                group = line.split(":", 1)[1].strip()
                continue
            if line.startswith("#") or not line.strip() or group is None:
                continue
            code, _, rest = line.partition(";")
            try:
                cps = [int(x, 16) for x in code.split()]
            except ValueError:
                continue
            # One code point an entry: the emoji above the BMP are the ones with a face on this panel, and filtering
            # them out put every one of the faces in an unnamed page (U+1F308 is U+1F308, not a BMP code point)
            if len(cps) == 1:
                out.setdefault(cps[0], group)
    return out


def pack_pages(emoji_cps, groups, curated):
    """The pages: one a Unicode group, in the order the panel shows them (GROUP_ORDER), the smileys first.

    A page is a group, not a row: the radio breaks a group into the rows its panel can show (docs/spec/ui.md 3.3), so
    the pack says which emoji belong together and the panel decides how many go on a screen. The curated order of the
    file survives inside a group, so the panel's order within a group is the one a reviewer chose. The first page the
    radio draws is not one of these: it is the emoji in recent use."""
    order = {g: i for i, g in enumerate(GROUP_ORDER)}
    pages = []
    for i, cp in enumerate(emoji_cps):
        kind = order.get(groups.get(cp))
        if kind is None:
            raise SystemExit("cjkpack: U+%04X has no group in the emoji data, so no page could name it" % cp)
        if pages and pages[-1][2] == kind:
            pages[-1][1] += 1
            if pages[-1][1] > 255:
                raise SystemExit("cjkpack: the emoji group %r holds more than 255, more than one page can count"
                                 % GROUP_ORDER[kind])
        else:
            pages.append([i, 1, kind])
    out = bytearray()
    for first, count, kind in pages:
        out += struct.pack("<HBB", first, count, kind)
    return bytes(out), len(pages)


# The emoji pipeline of docs/spec/cjk-pack.md 8, in order. Each step is there because leaving it out loses a feature at
# 16 pixels: the premultiplied scale keeps the edge clean, the edge weighted clusters keep a thin mouth, the shadow step
# gives it depth and the last one fills an eye that averaging left as a grey ring
def emoji_cell(path, shadow=0.65, force=0.28, colours=5, raster=72):
    from PIL import Image
    import colorsys
    import io

    if path.lower().endswith(".svg"):
        # Vector: rendered at the cell's own size, not scaled down from a bigger raster (docs/spec/cjk-pack.md 8)
        import resvg_py
        # 72 px is the size Twemoji's own PNGs are: the eye keeps the dot it has there, and the vector buys the
        # edges (docs/spec/cjk-pack.md 8)
        im = Image.open(io.BytesIO(bytes(resvg_py.svg_to_bytes(svg_path=path, width=raster, height=raster)))).convert("RGBA")
    else:
        im = Image.open(path).convert("RGBA")
    box = im.getbbox()
    if box is None:
        return None
    cell = im.crop(box).convert("RGBa").resize((EMOJI_CELL, EMOJI_CELL), Image.LANCZOS).convert("RGBA")
    px = cell.load()

    def lum(c):
        return 0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]

    pts = {}
    for y in range(EMOJI_CELL):
        for x in range(EMOJI_CELL):
            r, g, b, a = px[x, y]
            if a < 128:
                px[x, y] = (0, 0, 0, 0)
                continue
            px[x, y] = (r, g, b, 255)
            pts.setdefault((r & 0xF8, g & 0xFC, b & 0xF8), []).append((r, g, b))
    if not pts:
        return None

    uniq = list(pts)
    seeds = [min(uniq, key=lum), max(uniq, key=lambda c: len(pts[c]))]

    def far(c):
        return min((c[0] - s[0]) ** 2 + (c[1] - s[1]) ** 2 + (c[2] - s[2]) ** 2 for s in seeds)

    seeds.append(max(uniq, key=far))
    while len(seeds) < colours:
        seeds.append(max(uniq, key=lambda c: min((c[0] - s[0]) ** 2 + (c[1] - s[1]) ** 2 +
                                                 (c[2] - s[2]) ** 2 for s in seeds)))
    for _ in range(10):
        groups = [[] for _ in seeds]
        for colour, members in pts.items():
            best = min(range(len(seeds)), key=lambda i: (colour[0] - seeds[i][0]) ** 2 +
                       (colour[1] - seeds[i][1]) ** 2 + (colour[2] - seeds[i][2]) ** 2)
            groups[best] += members
        for i, members in enumerate(groups):
            if members:
                seeds[i] = tuple(round(sum(c[k] for c in members) / len(members)) for k in range(3))

    counts = {s: 0 for s in seeds}
    for y in range(EMOJI_CELL):
        for x in range(EMOJI_CELL):
            r, g, b, a = px[x, y]
            if a < 128:
                continue
            counts[min(seeds, key=lambda s: (r - s[0]) ** 2 + (g - s[1]) ** 2 + (b - s[2]) ** 2)] += 1
    face = max(counts.items(), key=lambda kv: kv[1])[0]

    def hue(c):
        return colorsys.rgb_to_hsv(c[0] / 255.0, c[1] / 255.0, c[2] / 255.0)[0] * 360.0

    def sat(c):
        return colorsys.rgb_to_hsv(c[0] / 255.0, c[1] / 255.0, c[2] / 255.0)[1]

    face_hue = hue(face)
    face_lum = lum(face)
    for i, s in enumerate(seeds):
        if s == face or sat(s) < 0.15:
            continue
        if min(abs(hue(s) - face_hue), 360 - abs(hue(s) - face_hue)) <= 30 and \
                0.45 <= lum(s) / face_lum <= 0.90:
            seeds[i] = tuple(int(c * shadow) for c in s)
    if min(lum(s) for s in seeds) < 110:
        seeds[[lum(s) for s in seeds].index(min(lum(s) for s in seeds))] = (0, 0, 0)

    palette = []
    for s in seeds:
        if s not in palette:
            palette.append(s)
    palette = palette[:colours]

    # Two clusters a hair apart (a face's own yellow and the rim averaging left of it) paint a flat face as a
    # patchwork of light and dark yellows: one of them is enough
    kept = []
    for s in palette:
        if all(sum(abs(s[k] - m[k]) for k in range(3)) >= 40 for m in kept):
            kept.append(s)
    palette = kept

    # One face colour for the whole pack: every cell is clustered on its own, so the same yellow lands a few units
    # apart from picture to picture and two faces side by side do not match (Twemoji's own is #FFCC4D)
    palette = [(255, 204, 77) if sum(abs(s[k] - c) for k, c in enumerate((255, 204, 77))) < 45 else s
               for s in palette]

    def index_of(c):
        return min(range(len(palette)), key=lambda i: (c[0] - palette[i][0]) ** 2 +
                   (c[1] - palette[i][1]) ** 2 + (c[2] - palette[i][2]) ** 2) + 1

    pixels = []
    for y in range(EMOJI_CELL):
        for x in range(EMOJI_CELL):
            r, g, b, a = px[x, y]
            if a < 128:
                pixels.append(0)
            elif lum((r, g, b)) < force * 255:
                pixels.append(index_of((0, 0, 0)))
            else:
                pixels.append(index_of((r, g, b)))
    bits = bytearray(54)                 # 12x12 x 3 bits
    for i, v in enumerate(pixels):
        bit = i * 3
        bits[bit >> 3] |= (v << (bit & 7)) & 0xFF
        if (bit & 7) + 3 > 8:
            bits[(bit >> 3) + 1] |= v >> (8 - (bit & 7))
    rgb565 = b"".join(struct.pack("<H", ((c[0] >> 3) << 11) | ((c[1] >> 2) << 5) | (c[2] >> 3))
                      for c in (palette + [(0, 0, 0)] * colours)[:colours])
    return bytes(bits) + rgb565


def pack_emoji(emoji, groups, directory):
    """The ekeys and eglyphs sections: the code points ascending, then a glyph each.

    Ascending because the radio finds an emoji by binary search (cjk_pack_emoji_find); the order the file gives is what
    the pages are built from, not what the key table is."""
    keys = bytearray()
    glyphs = bytearray()
    kept = []
    for cp in dict.fromkeys(emoji):
        path = os.path.join(directory, "%x.svg" % cp)
        if not os.path.exists(path):
            path = os.path.join(directory, "%x.png" % cp)		# a directory of rasters still works
        if not os.path.exists(path):
            continue
        cell = emoji_cell(path)
        if cell is None:
            continue
        keys += struct.pack("<I", cp)
        glyphs += cell
        kept.append(cp)
    return bytes(keys), bytes(glyphs), kept


# --------------------------------------------------------------------------------------------------------------------
def main():
    ap = argparse.ArgumentParser(description="Build the CJK resource packs (docs/spec/cjk-pack.md)")
    ap.add_argument("--font", required=True, help="GNU Unifont's .hex, gzipped or not")
    ap.add_argument("--fallback", help="a face of a bigger cell to scale down for the characters --font lacks")
    ap.add_argument("--out", required=True, help="directory for pack-a.bin and the lists it was built from")
    ap.add_argument("--pinyin", help="Unicode's Unihan_Readings.txt, for the candidates' syllables")
    ap.add_argument("--freq", help="a character frequency table (tools/cjk_freq_zh.txt): the order to offer them in")
    ap.add_argument("--symbols", help="a symbol page list (tools/cjk_symbols_zh.txt): what the panel offers besides characters")
    ap.add_argument("--all-drawable", action="store_true", help="offer every character the pack can draw, not only the standard's")
    ap.add_argument("--reverse-candidates", action="store_true",
                    help="the reverse table covers only the characters the input method offers, not every glyph")
    ap.add_argument("--extra", action="append", default=[],
                    help="a text file of characters the pack should carry beyond the GBK set (repeatable)")
    ap.add_argument("--ext-chars", help="a file of characters whose glyphs pack B carries: the symbols and the extras pack A has no room for")
    ap.add_argument("--words", help="a word list, one two or three character word a line: pack B")
    ap.add_argument("--emoji", help="the emoji to carry, in the order the panel shows them: pack B")
    ap.add_argument("--emoji-dir", default="build/emoji", help="the Twemoji 72x72 PNGs, named by code point")
    ap.add_argument("--groups", help="Unicode's emoji-test.txt, for the group each emoji belongs to")
    ap.add_argument("--verify", action="store_true", help="read the pack back and check every code point")
    args = ap.parse_args()

    print("reading %s" % args.font)
    unifont = load_font(args.font)
    gbytes = len(next(iter(unifont.values()))) if unifont else GLYPH_BYTES
    global VERSION
    VERSION = 4 if gbytes == 24 else 2	# 4: pack B section 0 is the extension glyphs; the reader takes one version a build (core/ui/cjk_pack.h)
    print("  %d bytes a glyph" % gbytes)
    print("  %d glyphs" % len(unifont))

    gbk = gbk_table()
    slots = sum(1 for cp in gbk if cp != 0xFFFF)
    print("  %d GBK double byte characters" % slots)

    wanted = {cp for cp in gbk if cp != 0xFFFF}
    extra_cps = set()
    for path in args.extra:
        extra = read_chars(path)
        extra_cps |= {ord(ch) for ch in extra}
        print("  %s: %d characters, %d new to the pack" % (path, len(extra), len(extra_cps - wanted)))
        wanted |= extra_cps

    missing = sorted(cp for cp in wanted if cp not in unifont)
    if missing:
        print("  no Unifont glyph for %d of them: %s" %
              (len(missing), " ".join("U+%04X" % cp for cp in missing[:8])), file=sys.stderr)
        wanted -= set(missing)

    cps = sorted(wanted)
    bits = b"".join(unifont[cp] for cp in cps)
    bmp, rank = bmp_and_rank(cps)
    gbk_bytes = b"".join(struct.pack("<H", cp) for cp in gbk)
    print("  %d glyphs, %d bytes of bits, %d of GBK slots" % (len(cps), len(bits), slots))

    # The characters this face does not draw but GBK has, from the fallback font at four grey levels: their shape
    # survives the smaller cell, which a one-bit cell would lose (docs/spec/cjk-pack.md 3)
    grey_cps, grey_bits = [], bytearray()
    if args.fallback:
        fb = load_font(args.fallback)
        for cp in gbk:
            if cp in unifont or cp not in fb:
                continue
            grey_cps.append(cp)
            grey_bits += grey_cell(fb[cp])
        print("  %d characters the face lacks, %.0f bytes of four level cells" % (len(grey_cps), len(grey_bits)))

    sections = [
        (SEC_BITS, bits),
        (SEC_BMP, bmp),
        (SEC_RANK, rank),
        (SEC_GBK, gbk_bytes),
    ]
    counts = [len(cps), 0, 0, 0, 0]
    if args.pinyin:
        pinyin = load_pinyin(args.pinyin)
        print("  %s: %d readings" % (args.pinyin, len(pinyin)))
        freq = load_freq(args.freq) if args.freq else None
        ranked = build_candidates(pinyin, extra_cps, wanted, freq, args.all_drawable)
        cand, syl, nsyll, ncand = pack_candidates(ranked)
        print("  %d candidates in %d syllables, %d bytes of syllables" % (ncand, nsyll, len(syl)))
        seen, wrong = check_readings(pinyin, cand, syl)
        if wrong:
            for cp, sym, have in wrong[:8]:
                print("  %s U+%04X is filed under %s and reads %s" % (chr(cp), cp, sym, have), file=sys.stderr)
            print("  %d of %d candidates sit in the wrong syllable" % (len(wrong), seen), file=sys.stderr)
            return 1
        print("  %d of them checked: each sits in the syllable its reading types" % seen)
        sections += [(SEC_CAND, cand), (SEC_SYL, syl)]
    if grey_cps:
        sections += [(SEC_GREY_CP, b"".join(struct.pack("<H", cp) for cp in grey_cps)), (SEC_GREY_BITS, bytes(grey_bits))]
        counts[1] = ncand
        counts[2] = nsyll
    else:
        print("  no --pinyin: the pack has no candidates (the input method needs them)")

    path = os.path.join(args.out, "pack-a.bin")
    used = write_pack(path, PACK_A, sections, counts)
    print("wrote %s: %d bytes of %d" % (path, used, 0xC0000))

    cps_path = os.path.join(args.out, "pack-a-cps.txt")
    with open(cps_path, "w", encoding="ascii") as f:
        for cp in cps:
            f.write("%04X\n" % cp)
    print("wrote %s: the %d code points it carries, for tests/host/cjkRankTest" % (cps_path, len(cps)))

    if args.verify:
        err = verify(path, cps, gbytes)
        if err:
            print("verify FAILED: %s" % err, file=sys.stderr)
            return 1
        print("verify: 65,536 code points, every one where the list says")

    # The reverse table (docs/spec/cjk-pack.md 9): every character the input method can produce, sorted, each with
    # the GBK slot that carries it, so a text the operator typed can go out as the GBK Chinese handhelds read. A
    # candidate GBK cannot carry is left out rather than mapped to a guess: the radio refuses that text instead
    if args.pinyin:
        std_cps = (set(extra_cps) | set(gb2312_hanzi())) & set(cps)
        rev_cps = sorted(std_cps) if args.reverse_candidates else cps
        rows, nrev, dropped = pack_reverse(rev_cps, gbk)
        aux_path = os.path.join(args.out, "pack-c.bin")
        aux_used = write_pack(aux_path, PACK_C, [(0, rows)], [nrev, 0, 0, 0, 0])
        print("wrote %s: %d characters with a GBK slot (%d bytes of %d, %d the pack draws that GBK cannot carry)" %
              (aux_path, nrev, aux_used, 0x20000, dropped))

    if args.emoji:
        if not args.pinyin:
            print("pack B needs --pinyin: the words are looked up by the digits of their syllables", file=sys.stderr)
            return 1
        pinyin = load_pinyin(args.pinyin)
        word_bytes, nwords = b"", 0
        if args.words:
            with open(args.words, encoding="utf-8") as f:
                words = [line.strip() for line in f if line.strip() and not line.startswith("#")]
            word_bytes, nwords = pack_words(words, pinyin)
            print("words: %d of %d" % (nwords, len(words)))
        ext_bytes = b""
        if args.ext_chars:
            with open(args.ext_chars, encoding="utf-8") as f:
                chars = [c for c in f.read() if c >= "\u0080"]
            cells = load_bdf(args.font) if args.font else {}
            fallback = load_unifont16(args.fallback) if args.fallback else {}
            print("ext: chars %d, 12px %d, 16px %d" % (len(chars), len(cells), len(fallback)))
            ext_bytes, next_chars = pack_ext_glyphs(chars, cells, fallback)
            print("extension glyphs: %d characters, %d bytes" % (next_chars, len(ext_bytes)))

        with open(args.emoji, encoding="utf-8") as f:
            text = f.read()
        text = "".join(dict.fromkeys(ch for ch in text if not (0xFE00 <= ord(ch) <= 0xFE0F)))
        emoji = [ord(ch) for ch in text]
        groups = load_emoji_groups(args.groups) if args.groups else {}
        # File the emoji by their Unicode group, keeping the file's order inside a group: the panel's pages follow the
        # list, so a kind must be contiguous in it
        rank = {g: i for i, g in enumerate(GROUP_ORDER)}
        emoji.sort(key=lambda cp: rank.get(groups.get(cp), len(GROUP_ORDER)))
        keys, glyphs, kept = pack_emoji(emoji, groups, args.emoji_dir)
        page_bytes, npages = pack_pages(kept, groups, emoji)
        order = sorted(range(len(kept)), key=lambda i: kept[i])
        eorder = b"".join(struct.pack("<H", i) for i in order)
        print("emoji: %d of %d, %d pages" % (len(kept), len(emoji), npages))

        # No section 4: the learning table is the erase unit pack B's area ends with, which the radio rewrites and a
        # re-flash leaves alone (docs/spec/cjk-pack.md 7). Section 4 stays absent, its length 0 in the header
        # Section 0 is the extension glyphs pack A has no room for (pack v4); the words are gone
        b_sections = [(0, ext_bytes), (1, page_bytes), (2, keys), (3, glyphs), (5, eorder)]
        if args.symbols:
            # The symbol pages of the input method (docs/spec/cjk-pack.md 10): pack B has the room, pack A's header
            # is full, and they are the same kind of thing as the emoji pages - a panel that inserts what it shows
            pages = load_symbol_pages(args.symbols)
            flat = [cp for _kind, page in pages for cp in page]
            rows = bytearray()
            first = 0
            for kind, page in pages:
                rows += struct.pack("<HBB", first, len(page), kind)	# the byte says which page of the list it is
                first += len(page)
            b_sections += [(SEC_SYMBOLS, b"".join(struct.pack("<H", cp) for cp in flat)), (SEC_SYMPAGES, bytes(rows))]
            print("symbol pages: %d pages, %d characters" % (len(pages), len(flat)))
        b_counts = [0, 0, 0, nwords, len(kept)]
        b_path = os.path.join(args.out, "pack-b.bin")
        b_used = write_pack(b_path, PACK_B, b_sections, b_counts)
        print("wrote %s: %d bytes of %d" % (b_path, b_used, 0x18000))
    return 0


if __name__ == "__main__":
    sys.exit(main())
