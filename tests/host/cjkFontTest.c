// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The cell the text layer draws (cjk_font_cell, docs/spec/cjk-pack.md 5): the table in the image first, with no flash
// read, then pack A through its cache, and a box only when neither has the character. The pack here is built in RAM;
// the table is the real one, so the order and the fallback are both exercised.
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "ui/cjk_font.h"
#include "ui/cjk_pack.h"

#if !CONFIG_CJK_GLYPHS
#error "this test needs the table in the image (CONFIG_CJK_GLYPHS=1)"
#endif

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

// The table's own data, to pick characters it has and ones it has not
extern const uint16_t cjk_font_cp[];
extern const uint16_t cjk_font_count;

#define PACK_GLYPHS	8u
#define BMP_BYTES	8192u
#define RANK_BYTES	(256u * 2u)
#define PACK_BYTES	(CJK_PACK_HEADER + PACK_GLYPHS * CJK_PACK_GLYPH_BYTES + BMP_BYTES + RANK_BYTES)

static uint8_t pack[PACK_BYTES];
static uint16_t pack_cps[PACK_GLYPHS];
static unsigned reads;

static bool counting_read(void *ctx, uint32_t offset, void *dst, uint32_t len)
{
	(void)ctx;
	reads++;
	if (offset > sizeof pack || len > sizeof pack - offset)
		return false;
	memcpy(dst, &pack[offset], len);
	return true;
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static void put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

// A pack with the code points given, each glyph starting with its index so a wrong one is visible
static void build_pack(const uint16_t *cps, unsigned n)
{
	memset(pack, 0, sizeof pack);
	uint32_t bits = CJK_PACK_HEADER;
	uint32_t bmp = bits + PACK_GLYPHS * CJK_PACK_GLYPH_BYTES;
	uint32_t rank = bmp + BMP_BYTES;
	uint32_t used = rank + RANK_BYTES;

	for (unsigned i = 0; i < n; i++) {
		uint16_t cp = cps[i];
		pack[bmp + (cp >> 3)] |= (uint8_t)(0x80u >> (cp & 7u));
		uint8_t *g = &pack[bits + i * CJK_PACK_GLYPH_BYTES];
		g[0] = (uint8_t)i;
		g[1] = 0xA5;
	}
	uint32_t total = 0;
	for (uint32_t blk = 0; blk < 256u; blk++) {
		put16(&pack[rank + blk * 2], (uint16_t)total);
		for (uint32_t b = blk * 32u; b < blk * 32u + 32u; b++) {
			for (int k = 0; k < 8; k++)
				total += (pack[bmp + b] >> k) & 1u;
		}
	}
	put32(&pack[0x00], CJK_PACK_MAGIC);
	put16(&pack[0x04], CJK_PACK_VERSION);
	put16(&pack[0x06], CJK_PACK_HEADER);
	put16(&pack[0x08], CJK_PACK_PACK_A);
	put32(&pack[0x0C], used);
	put32(&pack[0x18], n);
	put32(&pack[0x2C + 0], bits);
	put32(&pack[0x2C + 4], PACK_GLYPHS * CJK_PACK_GLYPH_BYTES);
	put32(&pack[0x2C + 10], bmp);
	put32(&pack[0x2C + 14], BMP_BYTES);
	put32(&pack[0x2C + 20], rank);
	put32(&pack[0x2C + 24], RANK_BYTES);
	memset(&pack[0x10], 0, 8);
	put32(&pack[0x10], cjk_pack_crc32(0, pack, CJK_PACK_HEADER));
}

// A code point the table has not, in the BMP and outside the blocks of the ones it does
static uint16_t not_in_table(uint16_t start)
{
	for (uint32_t cp = start; cp <= 0xFFFFu; cp++) {
		bool in = false;
		for (uint16_t i = 0; i < cjk_font_count; i++)
			in = in || cjk_font_cp[i] == (uint16_t)cp;
		if (!in)
			return (uint16_t)cp;
	}
	return 0;
}

int main(void)
{
	uint8_t buf[CJK_FONT_BYTES];

	// Without a pack the table is the only source, exactly as before
	CHECK(cjk_pack_glyph_cached(0x4E00u, buf) == false);
	const uint8_t *table = cjk_font_cell(cjk_font_cp[0], buf);
	CHECK(table != NULL && table != buf);		// the table's own bytes: no copy

	// With a pack: a character the table lacks comes from the pack, into buf. The pack stores its glyphs in code point
	// order (the rank lookup depends on it), so the set is sorted before it is built
	uint16_t tbl_cp = cjk_font_cp[0];		// in both: the table must win
	uint16_t only_pack = not_in_table(0x4E00u);
	pack_cps[0] = tbl_cp;
	pack_cps[1] = only_pack;
	pack_cps[2] = not_in_table((uint32_t)only_pack + 1u);
	for (int a = 0; a < 3; a++)
		for (int b = a + 1; b < 3; b++)
			if (pack_cps[b] < pack_cps[a]) {
				uint16_t t = pack_cps[a];
				pack_cps[a] = pack_cps[b];
				pack_cps[b] = t;
			}
	unsigned only_index = 0;
	for (unsigned i = 0; i < 3; i++)
		if (pack_cps[i] == only_pack)
			only_index = i;
	build_pack(pack_cps, 3);
	cjk_pack_init(counting_read, NULL, sizeof pack, NULL, NULL, 0);
	CHECK(cjk_pack_a() != NULL && cjk_pack_b() == NULL);	// A opened, B absent: a radio with no words

	const uint8_t *cell = cjk_font_cell(tbl_cp, buf);
	CHECK(cell != NULL && cell != buf);		// the table answered, not the pack

	reads = 0;
	cell = cjk_font_cell(only_pack, buf);
	CHECK(cell == buf && cell != NULL);
	CHECK(buf[0] == (uint8_t)only_index && buf[1] == 0xA5);	// the pack's glyph for that code point
	CHECK(reads > 0);

	// The second look at the same character is a cache hit: no bus traffic
	reads = 0;
	cell = cjk_font_cell(only_pack, buf);
	CHECK(cell == buf && buf[0] == (uint8_t)only_index);
	CHECK(reads == 0);

	// A character neither has is a box
	CHECK(cjk_font_cell(not_in_table(0x7000u), buf) == NULL);

	// A pack without the character answers false, and nothing is cached for it
	reads = 0;
	CHECK(cjk_pack_glyph_cached(not_in_table(0x7000u), buf) == false);
	CHECK(reads > 0);				// it was looked up, and refused

	// Opening no pack at all leaves neither, and the text layer with the table alone
	cjk_pack_init(NULL, NULL, 0, NULL, NULL, 0);
	CHECK(cjk_pack_a() == NULL && cjk_pack_b() == NULL);
	CHECK(cjk_pack_glyph_cached(only_pack, buf) == false);

	printf(failures ? "# cjkFontTest FAILED (%d)\n" : "# cjkFontTest PASSED\n", failures);
	return failures ? 1 : 0;
}
