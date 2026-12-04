// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The exhaustive check of a pack's code point lookup (docs/spec/cjk-pack.md 5, 8): all 65,536 code points against the
// sorted code point array the bitmap and the rank table stand for, then random mutations of both, each of which the
// check must catch. A test that cannot fail proves nothing, so half of it is the mutations.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui/cjk_pack.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

// A pack big enough for the reference sizes: 4,000 glyphs (128,000 bytes), the 8 KB bitmap and the 512 byte rank table
#define TEST_GLYPHS	4000u
#define BMP_BYTES	8192u
#define RANK_BYTES	(256u * 2u)
#define TEST_BYTES	(CJK_PACK_HEADER + TEST_GLYPHS * CJK_PACK_GLYPH_BYTES + BMP_BYTES + RANK_BYTES)

static uint8_t pack[TEST_BYTES];
static uint16_t cps[TEST_GLYPHS];
static uint32_t nglyphs;

static bool mem_read(void *ctx, uint32_t offset, void *dst, uint32_t len)
{
	(void)ctx;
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

static volatile uint32_t rng = 0x12345678u;

static uint32_t next_random(void)
{
	rng = rng * 1664525u + 1013904223u;
	return rng >> 8;
}

// Build a pack from a set of code points: the glyph of index i carries i in its first two bytes, so a lookup can be
// checked against the array without keeping a copy of the glyphs
static void build_pack(void)
{
	memset(pack, 0, sizeof pack);
	uint32_t bits_off = CJK_PACK_HEADER;
	uint32_t bmp_off = bits_off + TEST_GLYPHS * CJK_PACK_GLYPH_BYTES;
	uint32_t rank_off = bmp_off + BMP_BYTES;
	uint32_t used = rank_off + RANK_BYTES;

	uint8_t *bmp = &pack[bmp_off];
	uint8_t *rank = &pack[rank_off];
	for (uint32_t i = 0; i < nglyphs; i++) {
		uint16_t cp = cps[i];
		bmp[cp >> 3] |= (uint8_t)(0x80u >> (cp & 7u));
		uint8_t *g = &pack[bits_off + i * CJK_PACK_GLYPH_BYTES];
		g[0] = (uint8_t)i;
		g[1] = (uint8_t)(i >> 8);
		for (uint32_t k = 2; k < CJK_PACK_GLYPH_BYTES; k++)
			g[k] = (uint8_t)(i * 32u + k);
	}
	uint32_t total = 0;
	for (uint32_t blk = 0; blk < 256; blk++) {
		put16(&rank[blk * 2], (uint16_t)total);
		for (uint32_t b = blk * 32u; b < blk * 32u + 32u; b++) {
			for (uint32_t k = 0; k < 8u; k++)
				total += (bmp[b] >> k) & 1u;
		}
	}
	CHECK(total == nglyphs);

	uint8_t *h = pack;
	put32(&h[0x00], CJK_PACK_MAGIC);
	put16(&h[0x04], CJK_PACK_VERSION);
	put16(&h[0x06], CJK_PACK_HEADER);
	put16(&h[0x08], CJK_PACK_PACK_A);
	put32(&h[0x0C], used);
	put32(&h[0x18], nglyphs);
	put32(&h[0x2C + 0], bits_off);
	put32(&h[0x2C + 4], TEST_GLYPHS * CJK_PACK_GLYPH_BYTES);
	put32(&h[0x2C + 10], bmp_off);
	put32(&h[0x2C + 14], BMP_BYTES);
	put32(&h[0x2C + 20], rank_off);
	put32(&h[0x2C + 24], RANK_BYTES);
	memset(&h[0x10], 0, 8);
	put32(&h[0x10], cjk_pack_crc32(0, h, CJK_PACK_HEADER));
	put32(&h[0x14], cjk_pack_crc32(0, &pack[CJK_PACK_HEADER], used - CJK_PACK_HEADER));
}

// The index of cp in the reference array, or -1
static int ref_index(uint32_t cp)
{
	int lo = 0, hi = (int)nglyphs;
	while (lo < hi) {
		int mid = lo + (hi - lo) / 2;
		if (cps[mid] == (uint16_t)cp)
			return mid;
		if (cps[mid] < (uint16_t)cp)
			lo = mid + 1;
		else
			hi = mid;
	}
	return -1;
}

// Every code point: the lookup finds exactly the glyphs the array holds, at the index the array gives
static int sweep(cjk_pack_t *p, int verbose)
{
	int bad = 0;
	uint8_t out[CJK_PACK_GLYPH_BYTES];
	for (uint32_t cp = 0; cp <= 0xFFFFu; cp++) {
		int want = ref_index(cp);
		bool got = cjk_pack_glyph(p, cp, out);
		if (want < 0) {
			if (got) {
				if (verbose && bad < 5)
					printf("  U+%04X: no glyph expected, the lookup returned one\n", cp);
				bad++;
			}
			continue;
		}
		if (!got) {
			if (verbose && bad < 5)
				printf("  U+%04X: glyph %d expected, the lookup found none\n", cp, want);
			bad++;
			continue;
		}
		uint32_t index = (uint32_t)out[0] | ((uint32_t)out[1] << 8);
		if (index != (uint32_t)want) {
			if (verbose && bad < 5)
				printf("  U+%04X: glyph %d expected, the lookup gave %u\n", cp, want, index);
			bad++;
		}
	}
	return bad;
}

// --------------------------------------------------------------------------------------------------------------------
// A pack written by tools/cjkpack.py, checked the same way: every code point against the list the tool wrote beside it,
// and each glyph against the bytes at the position the list gives. This is what makes the generator and the radio's
// reader agree on a real file and not only on a fixture built here.
static FILE *pack_file;

static bool file_read(void *ctx, uint32_t offset, void *dst, uint32_t len)
{
	(void)ctx;
	if (fseek(pack_file, (long)offset, SEEK_SET) != 0)
		return false;
	return fread(dst, 1, len, pack_file) == len;
}

static uint16_t list_cps[40000];
static unsigned list_count;

static int index_in_list(uint32_t cp)
{
	int lo = 0, hi = (int)list_count;
	while (lo < hi) {
		int mid = lo + (hi - lo) / 2;
		if (list_cps[mid] == (uint16_t)cp)
			return mid;
		if (list_cps[mid] < (uint16_t)cp)
			lo = mid + 1;
		else
			hi = mid;
	}
	return -1;
}

static int file_mode(const char *pack_path, const char *cps_path)
{
	FILE *f = fopen(cps_path, "r");
	if (f == NULL) {
		printf("cjkRankTest: cannot read %s\n", cps_path);
		return 1;
	}
	char line[32];
	while (list_count < sizeof list_cps / sizeof list_cps[0] && fgets(line, sizeof line, f) != NULL)
		list_cps[list_count++] = (uint16_t)strtoul(line, NULL, 16);
	fclose(f);

	pack_file = fopen(pack_path, "rb");
	if (pack_file == NULL) {
		printf("cjkRankTest: cannot read %s\n", pack_path);
		return 1;
	}
	fseek(pack_file, 0, SEEK_END);
	long size = ftell(pack_file);
	fseek(pack_file, 0, SEEK_SET);

	cjk_pack_t p;
	if (!cjk_pack_open(&p, CJK_PACK_PACK_A, (uint32_t)size, file_read, NULL)) {
		printf("cjkRankTest: %s is not a pack\n", pack_path);
		fclose(pack_file);
		return 1;
	}
	if (p.count[0] != list_count) {
		printf("cjkRankTest: the pack holds %u glyphs, the list %u\n", p.count[0], list_count);
		fclose(pack_file);
		return 1;
	}

	unsigned bad = 0;
	uint8_t out[CJK_PACK_GLYPH_BYTES], want[CJK_PACK_GLYPH_BYTES];
	for (uint32_t cp = 0; cp <= 0xFFFFu; cp++) {
		int at = index_in_list(cp);
		bool got = cjk_pack_glyph(&p, cp, out);
		if ((at >= 0) != got) {
			if (bad++ < 3)
				printf("  U+%04X: %s, the list says %s\n", cp, got ? "a glyph" : "none",
				       at >= 0 ? "a glyph" : "none");
			continue;
		}
		if (at < 0)
			continue;
		if (!file_read(NULL, p.bits_off + (uint32_t)at * CJK_PACK_GLYPH_BYTES, want, sizeof want) ||
		    memcmp(out, want, sizeof want) != 0) {
			if (bad++ < 3)
				printf("  U+%04X: the lookup gave another glyph\n", cp);
		}
	}
	fclose(pack_file);
	printf("# %s: %u glyphs, 65,536 code points, %u wrong\n", pack_path, list_count, bad);
	return bad == 0 ? 0 : 1;
}

// --------------------------------------------------------------------------------------------------------------------
static void open_pack(cjk_pack_t *p)
{
	CHECK(cjk_pack_open(p, CJK_PACK_PACK_A, sizeof pack, mem_read, NULL));
	CHECK(p->read == mem_read);
	CHECK(p->count[0] == nglyphs);
	CHECK(cjk_pack_glyph_count(p) == nglyphs);
}

int main(int argc, char **argv)
{
	if (argc == 3)
		return file_mode(argv[1], argv[2]);

	cjk_pack_t p;

	// A deterministic set of code points: the faces of the CJK blocks a pack holds, sorted
	nglyphs = TEST_GLYPHS;
	for (uint32_t i = 0; i < nglyphs; i++)
		cps[i] = 0;
	uint32_t n = 0;
	while (n < nglyphs) {
		uint32_t cp = 0x2000u + next_random() % 0xE000u;
		if (cp >= 0xD800u && cp <= 0xDFFFu)
			continue;		// surrogates are not text
		bool dup = false;
		for (uint32_t i = 0; i < n; i++) {
			if (cps[i] == cp) {
				dup = true;
				break;
			}
		}
		if (dup)
			continue;
		cps[n++] = (uint16_t)cp;
	}
	for (uint32_t i = 0; i < nglyphs; i++) {		// insertion sort: 4,000 entries, once
		uint16_t v = cps[i];
		int j = (int)i - 1;
		while (j >= 0 && cps[j] > v) {
			cps[j + 1] = cps[j];
			j--;
		}
		cps[j + 1] = v;
	}
	build_pack();

	open_pack(&p);
	int bad = sweep(&p, 1);
	printf("# exhaustive sweep over 65,536 code points: %s (%d mismatches)\n", bad ? "FAIL" : "PASS", bad);
	if (bad)
		return 1;

	// The header is checked: a wrong magic, a wrong pack letter, a wrong version and a broken CRC all mean no pack
	uint8_t save = pack[0];
	pack[0] ^= 0xFFu;
	CHECK(!cjk_pack_open(&p, CJK_PACK_PACK_A, sizeof pack, mem_read, NULL));
	pack[0] = save;

	CHECK(!cjk_pack_open(&p, CJK_PACK_PACK_B, sizeof pack, mem_read, NULL));

	uint8_t v = pack[0x04];
	pack[0x04] = (uint8_t)(v + 1);
	CHECK(!cjk_pack_open(&p, CJK_PACK_PACK_A, sizeof pack, mem_read, NULL));
	pack[0x04] = v;

	uint8_t c = pack[0x10];
	pack[0x10] = (uint8_t)(c ^ 0x01u);
	CHECK(!cjk_pack_open(&p, CJK_PACK_PACK_A, sizeof pack, mem_read, NULL));
	pack[0x10] = c;

	CHECK(!cjk_pack_open(&p, CJK_PACK_PACK_A, CJK_PACK_HEADER - 1u, mem_read, NULL));
	open_pack(&p);

	// A bitmap bit flipped inside the span the glyphs occupy: the presence of a code point and every rank above it
	// move, so the sweep must see it. A bit outside the span is not used for this: the lookup refuses an index past
	// the last glyph, which is the safe answer, and a mutation there changes nothing to catch.
	uint32_t bmp_off = CJK_PACK_HEADER + TEST_GLYPHS * CJK_PACK_GLYPH_BYTES;
	uint16_t first = cps[0], last = cps[nglyphs - 1];
	int missed = 0;
	for (int t = 0; t < 100; t++) {
		uint32_t cp = first + next_random() % (uint32_t)(last - first);
		pack[bmp_off + (cp >> 3)] ^= (uint8_t)(0x80u >> (cp & 7u));
		if (sweep(&p, 0) == 0)
			missed++;
		pack[bmp_off + (cp >> 3)] ^= (uint8_t)(0x80u >> (cp & 7u));
	}
	// A rank entry moved by one, in a block that holds glyphs: every glyph at or after it in that block is off by
	// one. An entry of an empty block is not used for this: the lookup reads the rank of a code point the bitmap marks,
	// so a block with no glyph in it has a rank nothing consults, and a mutation there changes no answer.
	uint32_t rank_off = bmp_off + BMP_BYTES;
	uint16_t used_blocks[256];
	uint32_t nused = 0;
	for (uint32_t blk = 0; blk < 256u; blk++) {
		bool any = false;
		for (uint32_t b = 0; b < 32u; b++)
			any = any || pack[bmp_off + blk * 32u + b] != 0;
		if (any)
			used_blocks[nused++] = (uint16_t)blk;
	}
	CHECK(nused > 0 && nused <= 256u);
	for (int t = 0; t < 100; t++) {
		uint32_t blk = used_blocks[next_random() % nused];
		uint8_t save0 = pack[rank_off + blk * 2], save1 = pack[rank_off + blk * 2 + 1];
		uint16_t val = (uint16_t)((save0 | (save1 << 8)) + 1u);
		pack[rank_off + blk * 2] = (uint8_t)val;
		pack[rank_off + blk * 2 + 1] = (uint8_t)(val >> 8);
		if (sweep(&p, 0) == 0)
			missed++;
		pack[rank_off + blk * 2] = save0;
		pack[rank_off + blk * 2 + 1] = save1;
	}
	printf("# random mutations (100 bitmap, 100 rank): %d missed\n", missed);
	if (missed)
		return 1;

	// Past the last glyph the lookup refuses: a damaged pack draws a box, never a wrong character
	uint8_t out[CJK_PACK_GLYPH_BYTES];
	CHECK(!cjk_pack_glyph(&p, 0, out));			// below the set: absent
	if (last < 0xFFFFu)
		CHECK(!cjk_pack_glyph(&p, (uint32_t)last + 1u, out));
	CHECK(!cjk_pack_glyph(&p, 0x1F600u, out));		// above the BMP: the glyph sections hold the BMP only

	printf(failures ? "# cjkRankTest FAILED (%d)\n" : "# cjkRankTest PASSED\n", failures);
	return failures ? 1 : 0;
}
