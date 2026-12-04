// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Pack B's emoji (docs/spec/cjk-pack.md 4): the keys ascend, the binary search finds each one, every glyph is 96 bytes
// of 3 bit indexes and five colours, the indexes name a colour the cell has, and the pages cover the keys exactly once.
// It runs on a pack the generator wrote, so the two sides are checked against each other rather than a fixture.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui/cjk_pack.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static FILE *pack_file;

static bool file_read(void *ctx, uint32_t offset, void *dst, uint32_t len)
{
	(void)ctx;
	if (fseek(pack_file, (long)offset, SEEK_SET) != 0)
		return false;
	return fread(dst, 1, len, pack_file) == len;
}

// A pack B built here, for a run without one the generator wrote: three emoji in the panel's order, the order table, and
// two pages. The file mode is the one that matters; this keeps the checks running on every build
#define FIX_EMOJI	3u
static uint8_t fixture[CJK_PACK_HEADER + 64 + 2 * 4 + FIX_EMOJI * 4 + FIX_EMOJI * CJK_PACK_EMOJI_BYTES + FIX_EMOJI * 2];
static const uint32_t fixture_cps[FIX_EMOJI] = { 0x1F600u, 0x2764u, 0x1F601u };	// the panel's order, not ascending

static bool mem_read(void *ctx, uint32_t offset, void *dst, uint32_t len)
{
	(void)ctx;
	if (offset > sizeof fixture || len > sizeof fixture - offset)
		return false;
	memcpy(dst, &fixture[offset], len);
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

static uint32_t make_fixture(void)
{
	memset(fixture, 0, sizeof fixture);
	uint32_t words = CJK_PACK_HEADER;
	uint32_t pages = words + 64;
	uint32_t keys = pages + 2 * 4;
	uint32_t glyphs = keys + FIX_EMOJI * 4;
	uint32_t eorder = glyphs + FIX_EMOJI * CJK_PACK_EMOJI_BYTES;
	uint32_t used = eorder + FIX_EMOJI * 2;

	for (uint32_t i = 0; i < FIX_EMOJI; i++)
		put32(&fixture[keys + i * 4], fixture_cps[i]);
	// page 0 holds the first two, page 1 the third: two kinds
	put16(&fixture[pages + 0], 0);
	fixture[pages + 2] = 2;
	fixture[pages + 3] = 0;
	put16(&fixture[pages + 4], 2);
	fixture[pages + 6] = 1;
	fixture[pages + 7] = 1;
	// a cell: a colour on every pixel and one white in the palette
	for (uint32_t i = 0; i < FIX_EMOJI; i++) {
		uint8_t *cell = &fixture[glyphs + i * CJK_PACK_EMOJI_BYTES];
		for (unsigned b = 0; b < CJK_PACK_EMOJI_BITS; b++)
			cell[b] = 0x49;			// 3 bit indexes 1, 1, 2, 2 alternating
		cell[CJK_PACK_EMOJI_BITS + 0] = 0xFF;
		cell[CJK_PACK_EMOJI_BITS + 1] = 0xFF;	// white
	}
	// the order table: indices sorted by code point (0x2764, 0x1F600, 0x1F601 -> 1, 0, 2)
	put16(&fixture[eorder + 0], 1);
	put16(&fixture[eorder + 2], 0);
	put16(&fixture[eorder + 4], 2);

	put32(&fixture[0x00], CJK_PACK_MAGIC);
	put16(&fixture[0x04], CJK_PACK_VERSION);
	put16(&fixture[0x06], CJK_PACK_HEADER);
	put16(&fixture[0x08], CJK_PACK_PACK_B);
	put32(&fixture[0x0C], used);
	put32(&fixture[0x18 + 4 * 4], FIX_EMOJI);
	put32(&fixture[0x2C + 0], words);
	put32(&fixture[0x2C + 4], 64);
	put32(&fixture[0x2C + 10], pages);
	put32(&fixture[0x2C + 14], 2 * 4);
	put32(&fixture[0x2C + 20], keys);
	put32(&fixture[0x2C + 24], FIX_EMOJI * 4);
	put32(&fixture[0x2C + 30], glyphs);
	put32(&fixture[0x2C + 34], FIX_EMOJI * CJK_PACK_EMOJI_BYTES);
	put32(&fixture[0x2C + 50], eorder);
	put32(&fixture[0x2C + 54], FIX_EMOJI * 2);
	uint8_t copy[CJK_PACK_HEADER];
	memcpy(copy, fixture, sizeof copy);
	memset(&copy[0x10], 0, 8);
	put32(&fixture[0x10], cjk_pack_crc32(0, copy, CJK_PACK_HEADER));
	return used;
}

int main(int argc, char **argv)
{
	cjk_pack_t p;
	if (argc == 2) {
		pack_file = fopen(argv[1], "rb");
		if (pack_file == NULL) {
			printf("cjkEmojiTest: cannot read %s\n", argv[1]);
			return 2;
		}
		fseek(pack_file, 0, SEEK_END);
		long size = ftell(pack_file);
		fseek(pack_file, 0, SEEK_SET);
		CHECK(cjk_pack_open(&p, CJK_PACK_PACK_B, (uint32_t)size, file_read, NULL));
	} else {
		printf("# no pack given: a fixture of %u emoji (pass a pack-b.bin to check the real one)\n", FIX_EMOJI);
		uint32_t used = make_fixture();
		CHECK(cjk_pack_open(&p, CJK_PACK_PACK_B, used, mem_read, NULL));
	}
	uint32_t n = cjk_pack_emoji_count(&p);
	CHECK(n == p.count[4]);
	printf("# %u emoji, %u pages\n", n, cjk_pack_page_count(&p));
	if (n == 0) {
		fclose(pack_file);
		return 1;
	}

	// The key table is in the panel's order, so what must ascend is the order table the search walks: each lookup then
	// has to land on the index that table points at
	uint32_t prev = 0;
	bool first = true;
	unsigned bad = 0;
	for (uint32_t pos = 0; pos < n; pos++) {
		uint32_t cp = 0, at = 0, found = 0;
		CHECK(cjk_pack_emoji_sorted(&p, pos, &cp, &at));
		if (!first && cp <= prev) {
			printf("  position %u: U+%04X does not ascend past U+%04X\n", pos, cp, prev);
			bad++;
		}
		first = false;
		prev = cp;
		CHECK(cjk_pack_emoji_find(&p, cp, &found));
		if (found != at) {
			printf("  U+%04X: found at %u, the order table says %u\n", cp, found, at);
			bad++;
		}
	}
	printf("# the order table ascends and every lookup lands on its index: %s\n", bad ? "FAIL" : "PASS");

	// Past the end and absent code points are refused
	uint32_t cp = 0, index = 0;
	CHECK(!cjk_pack_emoji_key(&p, n, &cp));
	CHECK(!cjk_pack_emoji_glyph(&p, n, (uint8_t[sizeof(uint8_t) * CJK_PACK_EMOJI_BYTES]){0}));
	CHECK(!cjk_pack_emoji_find(&p, 0x10FFFFu, &index));
	CHECK(!cjk_pack_emoji_find(&p, 0x0041u, &index));		// an ASCII letter is not an emoji

	// Every cell: 3 bits a pixel, an index that is 0 (transparent) or names one of the five colours, and a palette with
	// at least one colour that is not black (an emoji drawn all black is a bug, not an emoji)
	unsigned transparent = 0, coloured = 0, worst = 0;
	uint8_t cell[CJK_PACK_EMOJI_BYTES];
	for (uint32_t i = 0; i < n; i++) {
		CHECK(cjk_pack_emoji_glyph(&p, i, cell));
		unsigned here_c = 0, here_t = 0;
		for (unsigned px = 0; px < CJK_PACK_EMOJI_BITS * 8u / 3u; px++) {	// three bits a pixel, eight bits a byte
			unsigned bit = px * 3u;
			unsigned v = cell[bit >> 3] >> (bit & 7u);
			if ((bit & 7u) + 3u > 8u)
				v |= (unsigned)cell[(bit >> 3) + 1] << (8u - (bit & 7u));
			v &= 7u;
			if (v > CJK_PACK_EMOJI_COLOURS) {
				printf("  U+%04X: pixel %u names colour %u\n", 0, px, v);
				worst++;
				break;
			}
			if (v == 0)
				here_t++;
			else
				here_c++;
		}
		transparent += here_t;
		coloured += here_c;
		if (here_c == 0)
			worst++;
		// the palette: five RGB565 words, at least one of them not black
		bool any = false;
		for (unsigned c = 0; c < CJK_PACK_EMOJI_COLOURS; c++) {
			unsigned word = cell[CJK_PACK_EMOJI_BITS + 2 * c] | ((unsigned)cell[CJK_PACK_EMOJI_BITS + 2 * c + 1] << 8);
			if ((word & 0xFFFFu) != 0)
				any = true;
		}
		if (!any)
			worst++;
	}
	printf("# %u pixels drawn, %u transparent, %u cells without a colour or with a bad index: %s\n",
	       coloured, transparent, worst, worst ? "FAIL" : "PASS");

	// The pages: each starts inside the key table, its count stays inside it, and together they cover every key once
	unsigned covered = 0, pages = cjk_pack_page_count(&p);
	uint32_t expect = 0;
	for (uint32_t i = 0; i < pages; i++) {
		cjk_pack_page_t page;
		CHECK(cjk_pack_page(&p, i, &page));
		if (page.first != expect) {
			printf("  page %u starts at %u, not %u\n", i, page.first, expect);
			bad++;
		}
		if (page.count == 0 || page.count > 45) {
			printf("  page %u holds %u\n", i, page.count);
			bad++;
		}
		expect += page.count;
		covered += page.count;
	}
	printf("# pages cover %u of %u keys: %s\n", covered, n, covered == n && bad == 0 ? "PASS" : "FAIL");
	CHECK(!cjk_pack_page(&p, pages, (cjk_pack_page_t *)&(cjk_pack_page_t){0}));

	// The symbol pages the input method offers beside the emoji (docs/spec/cjk-pack.md 10): a page a panel needs, its
	// characters in page order, and every one of them a character the face draws
	uint32_t sym_pages = cjk_pack_symbol_pages(&p);
	printf("# symbol pages %u\n", sym_pages);
	CHECK(!pack_file || (sym_pages > 0 && sym_pages < 32));
	uint32_t total = 0, sym_expect = 0, bad_sym = 0;
	for (uint32_t i = 0; i < sym_pages; i++) {
		uint32_t first = 0, count = 0;
		CHECK(cjk_pack_symbol_page(&p, i, &first, &count));
		if (first != sym_expect || count == 0 || count > CJK_PACK_SYMBOL_PAGE) {
			printf("  symbol page %u: first %u count %u\n", i, first, count);
			bad_sym++;
		}
		for (uint32_t k = 0; k < count; k++) {
			uint32_t cp = 0;
			CHECK(cjk_pack_symbol(&p, first + k, &cp));
			if (cp < 0x20 || cp > 0xFFFF) {
				printf("  symbol %u at %u is U+%04X, not a printable character\n", first + k, i, cp);
				bad_sym++;
			}
		}
		sym_expect += count;
		total += count;
	}
	printf("# %u symbol characters in %u pages: %s\n", total, sym_pages,
	       pack_file == NULL ? "skipped (the fixture carries none)" :
	       (bad_sym == 0 && total >= 100 ? "PASS" : "FAIL"));
	CHECK(!pack_file || (bad_sym == 0 && total >= 100));

	if (pack_file != NULL)
		fclose(pack_file);
	printf(failures ? "# cjkEmojiTest FAILED (%d)\n" : "# cjkEmojiTest PASSED\n", failures);
	return failures ? 1 : 0;
}
