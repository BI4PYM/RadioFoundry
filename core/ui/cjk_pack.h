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
#define CJK_PACK_VERSION	1u
#define CJK_PACK_HEADER		128u
#define CJK_PACK_SECTIONS	8u
#define CJK_PACK_GLYPH_BYTES	32u		// a 16x16 one-bit cell: rows top to bottom, the MSB the left pixel
#define CJK_PACK_PACK_A		'A'
#define CJK_PACK_PACK_B		'B'
// An emoji cell: 3 bits a pixel (16x16 = 96 bytes, 0 transparent and 1..5 a colour), then five RGB565 colours
#define CJK_PACK_EMOJI_BITS	96u
#define CJK_PACK_EMOJI_COLOURS	5u
#define CJK_PACK_EMOJI_BYTES	(CJK_PACK_EMOJI_BITS + 2u * CJK_PACK_EMOJI_COLOURS)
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

// The pack the text layer reads after the table the image carries (cjk_font_cell): the board attaches it at boot,
// with the data flash's read and the area hal_flash_map_t gives it. False leaves the table as the only source
bool cjk_pack_attach(bool (*read)(void *ctx, uint32_t offset, void *dst, uint32_t len), void *ctx, uint32_t size);

// The glyph the attached pack holds for a code point, through a small cache: the text layer redraws the same
// characters every frame, and an uncached one costs the bus four reads. False when no pack is attached or it has none
bool cjk_pack_glyph_cached(uint32_t cp, uint8_t out[CJK_PACK_GLYPH_BYTES]);

// The number of glyphs a pack carries (0 when it is not open)
static inline uint32_t cjk_pack_glyph_count(const cjk_pack_t *p)
{
	return p->count[0];
}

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

#endif
