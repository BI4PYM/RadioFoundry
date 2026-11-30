// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The CJK resource packs (docs/spec/cjk-pack.md): the header both carry, and the lookup of a glyph by code point.
// The data lives in the board's external flash, which does not map into the address space, so every read goes through
// the callback the caller gives: a flash read in the radio, a memory read in the host tests.
#ifndef CORE_UI_CJK_PACK_H
#define CORE_UI_CJK_PACK_H

#include <stdint.h>
#include <stdbool.h>

#define CJK_PACK_MAGIC		0x4A434652u	// "RFCJ", little endian
#if CONFIG_CJK_12PX
#define CJK_PACK_VERSION	4u	// 4: 12 px cell, 12x12 emoji, the four level fallback, pack B section 0 is the
					// extension glyphs pack A has no room for
#else
#define CJK_PACK_VERSION	2u	// 2: 16 px cell, 12x12 emoji
#endif
#define CJK_PACK_HEADER		128u
#define CJK_PACK_SECTIONS	8u
#if CONFIG_CJK_12PX
#define CJK_PACK_GLYPH_BYTES	24u		// a 12x12 one-bit cell: rows top to bottom, the MSB the left pixel
#else
#define CJK_PACK_GLYPH_BYTES	32u		// a 16x16 one-bit cell, the same layout
#endif
#define CJK_PACK_PACK_A		'A'
#define CJK_PACK_PACK_B		'B'
#define CJK_PACK_PACK_C		'C'		// the GBK reverse table, a pack of its own (cjk-pack.md 9)
// An emoji cell: 3 bits a pixel (16x16 = 96 bytes, 0 transparent and 1..5 a colour), then five RGB565 colours
#define CJK_PACK_EMOJI_BITS	54u	// 12x12 x 3 bits
#define CJK_PACK_EMOJI_COLOURS	5u
#define CJK_PACK_EMOJI_BYTES	(CJK_PACK_EMOJI_BITS + 2u * CJK_PACK_EMOJI_COLOURS)
// Pack A's sections (docs/spec/cjk-pack.md 3): 0 bits, 1 bmp, 2 rank, 3 gbk
#define CJK_PACK_A_GBK		3u
#define CJK_PACK_A_CAND	4u
#define CJK_PACK_A_SYL		5u
// The fallback for the glyphs the 12 px face does not draw: a sorted u16 code point list, then four level cells
#define CJK_PACK_A_GREY_CP	6u
#define CJK_PACK_A_GREY_BITS	7u
// Pack B's symbol pages (docs/spec/cjk-pack.md 10): the code points the panel offers, then a page a 4 byte entry
#define CJK_PACK_B_SYMBOLS	6u
#define CJK_PACK_B_SYMPAGES	7u
#define CJK_PACK_SYMBOL_PAGE	30u	// the characters a page holds, a text panel's row
#define CJK_PACK_SYMPAGES_ENTRY	4u	// a page: u16 first, u8 count, u8 kind
#define CJK_PACK_GREY_LEVELS	4u	// a pixel is 2 bits: 0 is the background, 3 the text
#define CJK_PACK_GREY_BYTES	36u	// 12 rows of 12 two-bit pixels, three bytes a row
// Pack B's sections (docs/spec/cjk-pack.md 4)
#define CJK_PACK_B_WORDS	0u
#define CJK_PACK_B_PAGES	1u
#define CJK_PACK_B_EKEYS	2u
#define CJK_PACK_B_EGLYPHS	3u
#define CJK_PACK_B_LEARN	4u
#define CJK_PACK_B_EORDER	5u	// the emoji's indices, sorted by code point: what the binary search walks

// Where one section of a pack is: the section with size 0 is absent
typedef struct {
	uint32_t off;
	uint32_t len;
} cjk_pack_section_t;

typedef struct {
	// Reads len bytes at offset from the pack's start into dst. False when the read failed
	bool (*read)(void *ctx, uint32_t offset, void *dst, uint32_t len);
	void *ctx;
	uint32_t size;			// the area the pack may use
	uint8_t pack;			// 'A' or 'B'
	uint32_t used;			// bytes in use, header included
	uint32_t count[5];		// glyphs, candidates, syllables, words, emoji
	cjk_pack_section_t sec[CJK_PACK_SECTIONS];
	// What a lookup needs from the header, kept here so a glyph costs the flash no more than it must
	uint32_t bmp_off;
	uint32_t rank_off;
	uint32_t bits_off;
} cjk_pack_t;

// The CRC-32 the packs carry: the reflected polynomial 0xEDB88320, the same one core/storage uses, so the generator
// (Python's zlib.crc32) and the writer agree with this without a second definition
uint32_t cjk_pack_crc32(uint32_t crc, const void *buf, uint32_t len);

// Reads and checks the header: magic, version, header size, the pack letter asked for, "bytes in use" inside the
// area, and the header's CRC. False means "no pack": the caller uses the table the image carries
bool cjk_pack_open(cjk_pack_t *p, uint8_t pack, uint32_t size, bool (*read)(void *ctx, uint32_t offset, void *dst,
		   uint32_t len), void *ctx);

// The glyph of a code point below 0x10000 into out (CJK_PACK_GLYPH_BYTES), or false when the pack has none
bool cjk_pack_glyph(const cjk_pack_t *p, uint32_t cp, uint8_t out[CJK_PACK_GLYPH_BYTES]);

// The fallback cell of a code point the face does not draw, four grey levels a pixel: false when the pack has
// none either (docs/spec/cjk-pack.md 3)
bool cjk_pack_glyph_grey(const cjk_pack_t *p, uint32_t cp, uint8_t out[CJK_PACK_GREY_BYTES]);

// Opens both packs from the board's data flash, once at boot (docs/spec/cjk-pack.md 1): A at the map's cjk area, B at
// its ime area. A pack that does not open is absent, never fatal, and the two are separate so a radio may carry the
// characters without the words: the table in the image still draws either way
void cjk_pack_init(bool (*read_a)(void *ctx, uint32_t offset, void *dst, uint32_t len), void *ctx_a, uint32_t size_a,
		   bool (*read_b)(void *ctx, uint32_t offset, void *dst, uint32_t len), void *ctx_b, uint32_t size_b);

// The packs cjk_pack_init() opened, NULL for one that is absent. The glyph cache reads A; the input method reads both
const cjk_pack_t *cjk_pack_a(void);
const cjk_pack_t *cjk_pack_b(void);

// The glyph pack A holds for a code point, through a small cache: the text layer redraws the same characters every
// frame, and an uncached one costs the bus four reads. False when A did not open or has no such glyph
bool cjk_pack_glyph_cached(uint32_t cp, uint8_t out[CJK_PACK_GLYPH_BYTES]);

// The number of glyphs a pack carries (0 when it is not open)
static inline uint32_t cjk_pack_glyph_count(const cjk_pack_t *p)
{
	return p->count[0];
}

// ---- pack A: the syllables and their candidates (docs/spec/cjk-pack.md 3) ----

#define CJK_PACK_SYL_BYTES	12u		// letters, digits, six letters, first candidate, count

typedef struct {
	uint8_t letters;			// how many of the six are used
	uint8_t digits;				// the T9 digits of those letters
	char sym[7];				// the syllable, NUL terminated for a caller that prints it
	uint16_t first;				// its first candidate's index
	uint16_t count;				// how many candidates it has
} cjk_pack_syl_t;

// How many syllables the pack carries (0 when it is not open or is not pack A)
uint32_t cjk_pack_syl_count(const cjk_pack_t *p);

// A syllable, or false past the end. They are sorted by their digits, then their letters
bool cjk_pack_syl(const cjk_pack_t *p, uint32_t index, cjk_pack_syl_t *syl);

// A candidate by index, or false past the end
bool cjk_pack_candidate(const cjk_pack_t *p, uint32_t index, uint32_t *cp);

// The longest syllable whose digits are a prefix of digits (len of them): true and its index when one matches
bool cjk_pack_syl_longest(const cjk_pack_t *p, const char *digits, uint8_t len, uint32_t *index);

// The whole run of syllables these digits mean: more than one when a digit string fits several ("64" is mi and ni,
// docs/spec/ui.md 3.3). False when none matches
bool cjk_pack_syl_span(const cjk_pack_t *p, const char *digits, uint8_t len, uint32_t *first, uint32_t *count);

// Whether some syllable starts with these digits: a digit that does is worth keeping before one is complete
bool cjk_pack_syl_viable(const cjk_pack_t *p, const char *digits, uint8_t len);

// ---- pack B: the words (their digit key is the digits of every syllable, in order) ----

// How many words the pack carries (0 when it is not open or is not pack B)
uint32_t cjk_pack_word_count(const cjk_pack_t *p);

// The word at an index: its digit key (as many as fit, NUL terminated) and its characters. False past the end
bool cjk_pack_word(const cjk_pack_t *p, uint32_t index, char key[9], uint16_t *chars, uint8_t *nchars);

// The first word whose digit key starts with digits (len of them), by binary search, or false when none does. The
// words are sorted by key, so the match at *index is the first of a run a caller can walk
bool cjk_pack_word_find(const cjk_pack_t *p, const char *digits, uint8_t len, uint32_t *index);

// ---- pack A: text the radio receives as GBK, through the slot map (docs/spec/cjk-pack.md 3, 5) ----

// A GBK pair as its code point, or false for a slot the pack does not carry. GBK is a byte-level superset of GB2312,
// so this one table serves both
bool cjk_pack_gbk(const cjk_pack_t *p, uint8_t lead, uint8_t trail, uint32_t *cp);

// GBK octets as the radio's own text (UTF-8, the CJK face): a pair the pack has becomes its character, anything else one
// '?'. Returns the bytes written, and never half a character
size_t cjk_pack_gbk_text(const cjk_pack_t *p, const uint8_t *in, size_t len, char *out, size_t cap);

// ---- the GBK reverse table: a pack of its own, letter 'C' (docs/spec/cjk-pack.md 9) ----

// The section: a u16 code point and its u16 GBK slot, 4 bytes a character, sorted by code point
#define CJK_PACK_C_REVERSE	0u
#define CJK_PACK_C_BYTES	4u

// Open the table the board's map gives (hal_flash_map_t.aux_addr). False leaves it absent, and no text can go out as GBK
void cjk_pack_aux_init(bool (*read)(void *ctx, uint32_t offset, void *dst, uint32_t len), void *ctx, uint32_t size);

// The GBK pair of a code point, or false when the table does not carry it: one binary search, no caching needed
bool cjk_pack_gbk_of(uint32_t cp, uint8_t *lead, uint8_t *trail);

// ---- the learning table: the erase unit pack B's area ends with, which the radio rewrites (cjk-pack.md 7) ----

#define CJK_PACK_LEARN_UNIT	4096u	// the erase unit it lives in: pack B's area's last one
#define CJK_PACK_LEARN_HEADER	16u	// magic, seq, count, CRC, four reserved
#define CJK_PACK_LEARN_MAGIC	0x31454D49u	// 'IME1', the same the writer in tools/rfoundry reads
#define CJK_PACK_LEARN_ENTRY	5u	// the pair's two code points, then its weight
#define CJK_PACK_LEARN_ENTRIES	256u	// what the radio keeps in RAM: the heaviest a unit can hold fit there

// Opens it: the header is checked (magic, count, the entries' CRC) and the entries are kept, heaviest first. A unit that
// does not verify leaves it empty, which is what a power cut mid-write costs - the learned order, nothing else
void cjk_pack_learn_open(bool (*read)(void *ctx, uint32_t offset, void *dst, uint32_t len), void *ctx, uint32_t size);

// The weight of a pair, 0 when the operator never committed it
uint8_t cjk_pack_learn_weight(uint16_t a, uint16_t b);
// A pair the operator just committed: one heavier, at the front, the lightest dropped when the unit is full
void cjk_pack_learn_note(uint16_t a, uint16_t b);
// The unit to write back: how long it is (0 when nothing changed since the last save, and then nothing is erased), and
// its bytes at an offset, so a writer needs no buffer the size of a whole erase unit
uint32_t cjk_pack_learn_unit_len(void);
bool cjk_pack_learn_unit_bytes(uint32_t off, uint8_t *dst, uint32_t len);
// The same into one buffer: the header, the entries, and 0xFF after them
bool cjk_pack_learn_export(uint8_t *unit, uint32_t size);
// What the caller says once the unit is written
// Whether the table is to be written now: a save erases and rewrites pack B's last unit, so learned pairs wait for a
// batch (eight) or for a while (ten minutes), whichever comes first
bool cjk_pack_learn_save_due(uint32_t now_ms);

// The save finished at now_ms: the batch and the interval start again
void cjk_pack_learn_saved(uint32_t now_ms);

// ---- pack B: the emoji, by code point (a binary search over the ascending key table) ----

// How many emoji the pack carries (0 when it is not open or is not pack B)
uint32_t cjk_pack_emoji_count(const cjk_pack_t *p);

// The code point of the emoji at an index, or false past the end
bool cjk_pack_emoji_key(const cjk_pack_t *p, uint32_t index, uint32_t *cp);

// The emoji's index, or false when the pack does not carry it
bool cjk_pack_emoji_find(const cjk_pack_t *p, uint32_t cp, uint32_t *index);

// The emoji at a position in the code point order the search uses: its code point and its index in the key table
bool cjk_pack_emoji_sorted(const cjk_pack_t *p, uint32_t pos, uint32_t *cp, uint32_t *index);

// The emoji's cell at an index: CJK_PACK_EMOJI_BYTES of 3 bit indexes then five RGB565 colours
bool cjk_pack_emoji_glyph(const cjk_pack_t *p, uint32_t index, uint8_t out[CJK_PACK_EMOJI_BYTES]);

// One page of the emoji panel: where it starts in the key table, how many it holds, and its kind
typedef struct {
	uint16_t first;
	uint8_t count;
	uint8_t kind;
} cjk_pack_page_t;

// How many pages the pack carries (0 when it is not open or is not pack B)
uint32_t cjk_pack_page_count(const cjk_pack_t *p);

// A page, or false past the end
bool cjk_pack_page(const cjk_pack_t *p, uint32_t index, cjk_pack_page_t *page);

// The symbol pages: how many, one page's first character and count, and the characters themselves
uint32_t cjk_pack_symbol_pages(const cjk_pack_t *p);
bool cjk_pack_symbol_page(const cjk_pack_t *p, uint32_t index, uint32_t *first, uint32_t *count);

// The page of the input method's symbol list a page of the pack came from, for its title: 0 punctuation, 1 mathematics,
// 2 arrows, 3 box drawing, 4 Greek, 5 Cyrillic, 6 kana, 7 bopomofo, 8 fullwidth, 9 fullwidth continued (cjk-pack.md 10)
uint8_t cjk_pack_symbol_page_kind(const cjk_pack_t *p, uint32_t index);
bool cjk_pack_symbol(const cjk_pack_t *p, uint32_t index, uint32_t *cp);

#endif

// A glyph pack B's extension section carries (pack v4): pack A is full, so the symbols and the extras live there, one
// code point and one cell each. False when it has none
bool cjk_pack_ext_glyph(const cjk_pack_t *p, uint32_t cp, uint8_t cell[CJK_PACK_GLYPH_BYTES]);

