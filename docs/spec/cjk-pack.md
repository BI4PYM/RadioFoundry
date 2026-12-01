<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->

# CJK resource packs

A CJK build draws every character above 0xFF from a 16x16 bitmap and needs a syllable table, candidate lists and an input
method's word list. A board may also carry the characters its catalogs use plus the reviewed name list
(`core/ui/cjk_font_data.c`, about 27 KB, `CONFIG_CJK_GLYPHS`): that table is the fallback a radio boots with when
there is no pack, and it is off where it does not fit. A 720 KB app region holds either the table or room to grow,
not both: a board with such a region turns it off in its `config.mk` with Chinese on and draws from the pack alone,
which is why the
Chinese image has 29 KB to spare where the table would leave 1.8 KB. Without a pack such a radio draws a box for every
Chinese character. Everything else lives in two packs in the board's external flash:

| Pack | Holds | Written by | Changes when |
|---|---|---|---|
| A | the glyphs, the code point index, the GBK decode table, the candidates and the syllables | the host tool, once | the font or the character set changes |
| B | the word list, the emoji and their pages, and the learning table | the host tool; the radio writes the learning sector | a word list or emoji set changes |

The split follows what may be written: A is read-only and nothing but a new pack touches it, while B carries the one
sector the radio itself rewrites. A radio whose B is missing or does not verify still draws every character and still
types with the whole candidate table; it loses the word list, the emoji and what it had learned.

| Section | Topic |
|---|---|
| 1 | Where the packs live |
| 2 | Header |
| 3 | Pack A |
| 4 | Pack B |
| 5 | Glyph lookup |
| 6 | Verification |
| 7 | What the radio writes |
| 8 | Generating, writing and testing |

## 1. Where the packs live

A board declares the areas in its `hal_flash_map_t` (`hal/hal_flash.h`), as it does the settings and the satellite data:
`cjk_addr` with `cjk_size` for A, `ime_addr` with `ime_size` for B, and `aux_addr` with `aux_size` for C, the reverse
table (section 9). A board with none of them runs from the image's table alone. Every area is a whole number of erase
units of the board's flash and no pack grows past its area.

The radio opens them once at boot (`cjk_pack_init`, `cjk_pack_aux_init`, `core/ui/cjk_pack.c`) and again only when a
writer installed one. An area whose header does not check is no pack: the table in the image draws, the input method
edits its digits with nothing behind them, and no text goes out as GBK.

On a radio whose flash also carries a stock firmware's own resources, A sits above everything that firmware writes and B
may share the space it does not use. A pack B that another writer overwrites costs the radio its word list and emoji and
nothing more: the characters it draws and the candidates it types with are in A.

## 2. Header

128 bytes at the start of each area, little endian.

| Offset | Size | Field |
|---|---|---|
| 0x00 | 4 | magic `'RFCJ'` (0x4A434652) |
| 0x04 | 2 | version, 1 |
| 0x06 | 2 | header size, 128 |
| 0x08 | 2 | pack, `'A'` (0x41), `'B'` (0x42) or `'C'` (0x43) |
| 0x0A | 2 | reserved, 0 |
| 0x0C | 4 | bytes in use, header included |
| 0x10 | 4 | CRC-32 of bytes 0x00 to 0x7F with this field and 0x14 zeroed |
| 0x14 | 4 | CRC-32 of bytes 0x80 to "bytes in use" |
| 0x18 | 4 x 5 | counts: glyphs, candidates, syllables, words, emoji |
| 0x2C | 80 | eight sections, in order: offset (4), size (4), reserved (2) |
| 0x7C | 4 | reserved, 0 |

A section with size 0 is absent, and a reader that needs it treats the pack as unusable.

## 3. Pack A

| # | Name | Contents |
|---|---|---|
| 1 | bits | glyphs, 32 bytes each, sorted by code point |
| 2 | bmp | presence bitmap over 0x0000 to 0xFFFF, 8,192 bytes, bit `cp` = MSB of byte `cp >> 3` |
| 3 | rank | 256 `u16`: the number of set bits in `bmp` before block `cp >> 8` |
| 4 | gbk | the GBK slot map: 24,066 `u16`, the code point of each slot or 0xFFFF, at `(hi - 0x81) * 191 + (lo - 0x40)` |
| 5 | cand | input method candidates, `u16` code points, grouped by syllable in syllable order, the common ones first |
| 6 | syl | syllables, 12 bytes each: `u8` letters, `u8` digits, six letters `a-z`, then `u16` first candidate and `u16` count |

The glyph cell is 12x12 one-bit (Fusion Pixel 12px), rows top to bottom, the most significant bit the left pixel: the
same layout as the
image's table (`core/ui/cjk_font.h`). A code point in the Glyph table but not in `bmp` is not addressable: the generator
writes the two from one list and the test of section 8 fails if they ever disagree.

The reference configuration, which is what the generator writes today:

| Section | Bytes |
|---|---|
| bits, 20,303 glyphs (GBK 21,791 less the 1,568 the 12 px face does not draw) | 487,272 |
| bmp | 8,192 |
| rank | 512 |
| gbk, 24,066 slots | 48,132 |
| cand, 19,502 (the whole face, 19,502 of the 20,303 it draws carry a reading) | 39,004 |
| grey, 1,520 code points and cells | 57,760 |
| syl, 410 | 4,920 |
| header | 128 |
| total | 645,920 |

A syllable's count is a `u16` because one of them (`yi`) has more than 255 candidates. The 12 px build offers every
character the face draws that has a reading (19,502 of 20,303; 410 syllables), the 16 px one the standard's set,
and both order a syllable by `tools/cjk_freq_zh.txt` before the standard's level, so `shi` opens with 是而非 世. Candidates inside a syllable come
in GB2312's two levels first (level 1 is the common characters) and then by code point. Neither is frequency order: the
tree carries no frequency list, so a syllable as common as `shi` offers its characters in the standard's order. Adding
one later changes the pack's bytes and nothing else.

### 3.1 The fallback for a character the face does not draw

Fusion Pixel 12px covers 20,271 of GBK's 21,791 positions: the 1,520 it leaves are 1,423 hanzi (only 36 of them in
GB2312) and 97 symbols. A 16 px glyph scaled to one bit at 12 px is unreadable, but the same glyph at four grey levels
keeps its shape, so those characters are carried as a second cell type:

| # | Name | Contents |
|---|---|---|
| 6 | grey_cp | the code points the fallback covers, a `u16` each, sorted: the reader binary searches it |
| 7 | grey_bits | a cell a code point, a different cell every 36 bytes |

A cell is 12 rows of 3 bytes: two bits a pixel, 0 the background and 3 the text, so a panel that can blend draws the
middle levels and a one bit panel keeps the pixels a character is made of. The tables come from the 16 px face the
pack is not built from, scaled down at generation time (`tools/cjkpack.py --fallback`), which is why a character the
12 px face lacks still draws as itself rather than as a box.

## 4. Pack B

**Version 4**: pack B's section 0 is the extension glyphs, not the words. An entry is the code point (`u16`) and then
its cell, `2 + CJK_PACK_GLYPH_BYTES` bytes, in ascending code point order, so the radio binary searches the entries and
reads the cell right after the code point it found; `count = section length / (2 + cell)`. It carries the characters
pack A has no room for - the input method's symbols, the simplified gaps, the name characters, the traditional grades
1-3 and the Cantonese ones - and the text layer looks them up after pack A (`cjk_pack_ext_glyph`). A radio running an
older version rejects the pack rather than misread it.

| # | Name | Contents |
|---|---|---|
| 0 | ext | the extension glyphs: a `u16` code point and its cell each, in code point order (version 4; the words before it) |
| 1 | pages | the emoji panel's pages: `u16` first index, `u8` count, `u8` kind |
| 2 | ekeys | emoji code points, `u32`, in the panel's order: the order of the pages, not ascending |
| 3 | eglyphs | emoji glyphs, 64 bytes each, in `ekeys` order |
| 4 | - | absent: the learning table is not in the file but in the erase unit the area ends with (section 7), which nothing writes now |
| 5 | eorder | `u16` per emoji: the `ekeys` indices in code point order, which is what the binary search walks |

A word entry is: a `u8` digit count, the digits two to a byte, a `u8` character count, then one `u16` per character. A
word is two or three characters (a row of the candidate area holds four short ones or three longer ones) and is filed
under the digits of all its syllables. The
digit key is the T9 digits of the word's pinyin, the same map the keypad uses (`2` = abc, `7` = pqrs), so a lookup is a
binary search over the index and a prefix match over the entries. A version 4 pack has no section 0 words: the word
row is off (`CONFIG_IME_WORDS`), and the section holds the extension glyphs instead.

An emoji glyph is 3 bits a pixel (96 bytes) then five RGB565 colours (10 bytes): 0 is transparent, 1 to 5 are the
colours. Three bits rather than two because a face needs five of them at this size, not three: a mouth's teeth, its
inside and its outline are three colours on top of the skin, and with fewer the teeth average away and the face is a
blank disc. A field that holds an emoji asks for the same cell (`cjk_font_emoji_cell`) and draws it with `gfx_emoji`,
so a name or a message shows the picture the panel offered, not a box.

A page is one group of the Unicode data and starts where the last one ended; the first page is the ones in use, which
the radio orders itself (section 7). A page is a group, not a row: the radio splits it into the rows its panel holds
(`ui.md` 3.3), so the pack says which emoji belong together and a screen decides how many go on it. The groups come in
the order the panel shows them, the smileys first, and an emoji the Unicode data does not file is a generation error -
it would draw under another group's name.

The reference configuration:

| Section | Bytes |
|---|---|
| ext, 943 glyphs | 24,518 |
| pages, 8 | 32 |
| ekeys, 573 | 2,292 |
| eglyphs, 573 | 36,672 |
| eorder, 573 | 1,146 |
| symbols, 27 code points | 54 |
| sympages, 1 page | 4 |
| header | 128 |
| total | 64,846 |

The erase unit pack B's area ends with is not in that file: it is the learning table's (section 7), 4,096 bytes, and
nothing writes it now.

The emoji are Twemoji (CC-BY 4.0, its notice in the generated files and `LICENSES/CC-BY-4.0.txt`), not the emoji font a
desktop draws with: that one is proprietary and its bitmaps may not be redistributed. The list of them is a file in the
tree, in curation order, and the generator reads it rather than taking a list from the command line: an emoji a
reviewer pinned there cannot be lost by a rebuild. The Smileys kind is drawn from its 72 px PNGs with a different
sampling than the rest (section 8).

## 5. Glyph lookup

A code point below 0x10000:

1. bit `cp` of `bmp` clear: there is no glyph.
2. `index = rank[cp >> 8]` plus the count of set bits in the 32-byte block of `bmp` before bit `cp`.
3. the glyph is `bits + 32 * index`.

The count of step 2 is a byte-wide popcount of the bytes before the one holding the bit, plus that byte masked to the
bits before it. It costs one table lookup and at most 32 additions, and it is only correct when `bits` holds exactly the
code points `bmp` marks, in code point order.

Other code points are emoji: a binary search of `ekeys` for the code point, and `eglyphs + 70 * i` at the index it finds,
or no glyph.

Text the radio receives as GBK is decoded through the gbk section: the slot's index is `(lead - 0x81) * 191` plus the
trail's offset within a lead's row (`0x40` to `0x7E`, then `0x80` to `0xFE`, 0x7F skipped), its presence bit says whether
the slot is set, and its ordinal among the set slots gives the slot's `u16`, which is the code point. A slot inside GBK's
two-byte space that is not set is not text: the bytes are shown as `?`.

## 6. Verification

Launch reads the first 128 bytes of each pack and checks, in this order: magic, version, header size, the pack letter,
"bytes in use" within the area, the header's CRC. Anything else is "no pack" and the image's table is used.

That is all a radio can afford: a pack is hundreds of KB behind a serial flash and reading it to check a CRC takes over a
second. The sections' CRC is for the writer. The host tool that writes a pack reads it back and checks the second CRC
before it says it is installed, and the packs' SHA-256 goes in the release manifest beside the images'
(`docs/dev/release.md`).

A pack that stops matching its own header, from an interrupted write or another writer that took the area for
something else, is caught at launch by the header's CRC only if the header itself changed. A radio cannot tell whether
its glyphs were overwritten deep inside; the next host connection can, and rewrites the pack when its version or CRC
differs.

## 7. The learning table's unit

The learning table is no longer written: `ffe6cccf` took the writer and its `CONFIG_IME_LEARN` switch out, because it
spent the flash's cycles for an order that only moved a row of four candidate words. The format is still in
`core/ui/cjk_pack.h` (`CJK_PACK_LEARN_*`) and its reader still ranks what a session learned, so an older unit on a
radio is read rather than ignored; nothing writes one. The erase unit pack B's area ends with
(`ime_addr + ime_size - 4,096`) is therefore dead space, and pack B's file stops before it: its format was a 16 byte
header (magic `'IME1'` = 0x31454D49, a `u16` sequence number, a `u16` entry count, a CRC-32 of the entries, four
reserved bytes) and then up to 256 entries of 5 bytes - two `u16` code points and a `u8` weight, the heaviest first.

The radio writes nothing else in either pack.

## 8. Generating, writing and testing

`tools/cjkpack.py` writes both packs from the same inputs as the image's table: GNU Unifont 18.0.01 for the glyphs
(OFL-1.1, its notice and copyright in the generated table and `LICENSES/OFL-1.1.txt`), Twemoji's 72 px PNGs for the
emoji (CC-BY 4.0), a pinyin table for the syllables and the candidates, a frequency list for their order, and a word
list. The output is deterministic: the same inputs give the same bytes, and the headers' CRCs and the release
manifest's SHA-256 say so.

The inputs are upstream releases and the tree does not carry them: `make packs` reads them from `CJK_INPUTS`
(`build/cjk-inputs` by default), which holds:

| File | Where it comes from |
|---|---|
| `unifont.hex` | GNU Unifont 18.0.01's `unifont-18.0.01.hex`, out of its `unifont-18.0.01.tar.gz` (`unifoundry.com/pub/unifont/`), OFL-1.1 |
| `Unihan_Readings.txt` | `Unihan.zip` from the Unicode release the readings come from (`unicode.org/Public/<version>/ucd/`) |
| `emoji-test.txt` | the same release's `emoji/emoji-test.txt`, the group of each emoji |
| `emoji/<cp>.svg` | Twemoji's SVGs (`github.com/jdecked/twemoji`), a code point in lower case hex a file, CC-BY 4.0 |
| `unifont12.bdf` | Fusion Pixel 12px monospaced `zh_hans`'s BDF, out of `fusion-pixel-font-12px-monospaced-bdf-v2026.11.10.zip` (`github.com/TakWolf/fusion-pixel-font`, OFL-1.1): the 12 px face |
| `Unihan_Variants.txt` | the same `Unihan.zip`'s variants file, the traditional to simplified pairs the frequency table folds with |
| `cmn_sentences.tsv.bz2` | Tatoeba's Chinese sentences (`downloads.tatoeba.org`, CC BY 2.0 FR): what `tools/cjkfreq.py` counts for the frequency table, the corpus' text never kept |

Rasterising an SVG is `resvg`'s work, so its version is part of what the packs' bytes depend on: a release pins it
with the inputs, or the same SVGs give a different cell.

The lists the generator also reads are in the tree: `tools/cjk_candidates_zh.txt` (the characters beyond GB2312
that the input method offers), `tools/cjk_names_zh.txt` (the reviewed channel names), `tools/cjk_words_zh.txt` (the
word list a version 4 pack no longer carries) and `tools/cjk_ext_zh.txt` (the characters pack B's extension section
carries), plus `tools/cjk_symbols_zh.txt` (the symbol pages). The emoji list, its curation order, is
`tools/cjk_emoji.txt`. `tools/cjk_ext_zh.txt` and the symbol list are what a reviewer edits when a symbol page or a
name character needs a glyph pack A has no room for: a character missing from both draws as a box.

`tools/fetch_cjk_inputs.py` fetches those four into `CJK_INPUTS` and checks them against `tools/cjk_inputs.txt`, one
line an input with its kind (`file`, `zip`, `zipdir`), its URL, the member to take and its SHA-256. A hash is `-` until a
maintainer's `--record` pins it, and `--verify` reports such a file instead of pretending it matches: the packs are
reproducible once every line is pinned, which is what a release should carry. Its `--self-test` makes up a file and an
archive of its own and checks the fetch, the pin, a tampered file and a missing one, so CI runs it without a network.

An emoji glyph goes through these steps, in this order; each one is there because leaving it out loses a feature at 12
px:

1. the SVG, rendered at 72 px (the size Twemoji's own PNGs are) and cropped to what it draws: the vector buys the
   edges, and the eye keeps the dot a 72 px render has; a directory of PNGs still works and is scaled down instead
2. premultiplied alpha, scaled down to the cell with LANCZOS: fair averaging and no dark fringe around the shape
3. alpha below 128 goes transparent: a crisp silhouette
4. edge-weighted k-means, five colours: the weighting keeps a thin eye or mouth from being averaged into the skin.
   Two of the five a hair apart are one, or a flat face is painted as a patchwork of near yellows, and the face's
   own yellow is snapped to Twemoji's #FFCC4D so two faces side by side are the same yellow
5. a colour of the face's own hue, darker than it but not black, is multiplied by 0.65: a mouth's inside and the
   shading that gives it shape
6. the darkest cluster becomes pure black
7. a pixel darker than 28% of white becomes black as well: this fills an eye that averaging left as a grey ring

Step 5 stays away from a colour of another hue (`0.65` applied to a red heart on a yellow face would blacken it) and
from a near-white one (a tooth). Step 7 stays under the brightness of a saturated red or blue, so an angry or cold face
keeps its colour.

The packs carry glyph data derived from the fonts, under the fonts' licenses, not MIT. The notices live with the
generated table and in `LICENSES/`; the packs are the same derived data in other containers.

The host tool writes them in this order, because pack B carries what the radio itself has written:

1. read pack B's learning unit and keep it, if its magic and CRC verify
2. write pack A over its whole area
3. write pack B, its last unit included
4. write the kept learning unit back, if there was one
5. read both packs and check the headers and every section's CRC

A learning unit that does not verify is not written back: the radio starts with an empty table instead of another
writer's bytes. A power cut at step 4 leaves a half-written unit, which the radio reads as empty for the same reason.

`tools/rfoundry/rfoundry/packs.py` does those five steps against a device object (read, erase and write of the data
flash) and `tools/rfoundry/tests/test_packs.py` runs them on a fake flash: a fresh install, a learned table kept, one
that does not verify left alone, a pack refused before anything is erased, and a write that did not land caught by step
5. A board whose data flash the debug link reaches uses `tools/rfoundry_packs.py` (the debug link's PACK command): it
installs those five steps and `--check` runs step 5 alone (read back and check, write nothing). The CRC of a range is
asked for 64 KB at a time and folded on the host: the radio holds the data flash's lock while it reads, at about
0.25 us a byte, so one request over a 646 KB pack takes 1.6 s and outlasts the link's 1 s timeout - which the operator
saw as "no answer to command 0x29" at the end of a write that had landed. A radio that resets during that read-back is
retried once on a fresh link, since the bytes are in place by then.

`tests/host/cjkRankTest.c` checks a pack exhaustively: all 65,536 code points against the sorted code point array the
generator also writes, then 200 random mutations of the bitmap and the rank table, each of which it must catch. It runs
on a fixture it builds itself and, given two files, on a pack the generator wrote:
`cjkRankTest pack-a.bin pack-a-cps.txt`. The generator's `--verify` re-reads a pack the same way before it reports
success.

## 10. The symbol pages

The input method offers symbols beside the characters, in pages like the emoji panel. There is one page now, the CJK
punctuation a Chinese message needs: 27 characters. Pack B carries them, in two sections of its own, because pack A's
header is full and a symbol page is the same kind of thing as an emoji page - a panel that inserts what it shows:

| # | Name | Contents |
|---|---|---|
| 6 | symbols | the code points, `u16` each, in page order |
| 7 | sympages | a page a 4 byte entry: `u16` first character, `u8` count, `u8` kind |

`tools/cjk_symbols_zh.txt` is the list a maintainer edits: `# page: NAME` starts a page and the characters after it fill
it, a line longer than 30 wrapping onto the next page. The reader is `cjk_pack_symbol_pages`, `cjk_pack_symbol_page` and
`cjk_pack_symbol`, and a symbol is drawn by the same cell a character is. A page removed from the list takes its
characters out of the panel and leaves the extension section as it was, so adding one back costs a line and a pack
write, not a firmware change.

## 9. The GBK reverse table

Text the radio sends as GBK (`aprs.md` 4.4) needs the way back from a code point to its GBK slot, and pack A's map only
goes one way. The table is therefore its own pack, letter `'C'`, written where the data the host writes lives
(`hal_flash_map_t.aux_addr`):

| # | Name | Contents |
|---|---|---|
| 0 | reverse | a `u16` code point and its `u16` GBK slot, four bytes a character, sorted by code point |

By default it carries every character the pack draws that GBK carries, 20,271 of them, because a status or a
beacon text is written on a computer, where a character the candidate list never reaches can still appear. A radio
told to keep the table to what the input method offers (`--reverse-candidates`, which the `CONFIG_CJK_12PX` builds do)
carries 7,825 instead: its texts go out as UTF-8, which needs no table at all, so its GBK path only serves what the
operator can type. A glyph GBK cannot carry is left out, and a text that needs it is refused rather than sent with a
guessed pair. The candidate-set table is 7,825 characters, 31,300 bytes plus the header; the whole glyph set is
20,271 and 81,084.

Reading is one binary search (`cjk_pack_gbk_of`) and one addition back to the pair: a lead byte is `0x81` plus the
slot's row of 191, and the trail the rest of it, `0x40` to `0x7E` then `0x80` to `0xFE` with `0x7F` skipped. A code point
above the BMP has no slot, and neither has one the table does not carry: both are refused.

`tests/host/cjkGbkTest.c` builds a table of three characters and checks the search, the pair it gives, the round trip
through `cjk_pack_gbk_text`, and that a radio with no table refuses everything.

