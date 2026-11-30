// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Pack B's extension glyphs (pack v4, section 0; docs/spec/cjk-pack.md 4): the characters pack A has no room for, the
// symbols among them. It runs on the real pack the build wrote, so a generator or a reader mistake shows here first.
//
//   make -C tests/host cjkExtTest && ./tests/host/cjkExtTest ../../build/pack/pack-b.bin
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cjk_pack.h"

static const uint8_t *pack;
static uint32_t pack_len;

static bool pack_read(void *ctx, uint32_t offset, void *dst, uint32_t len)
{
	(void)ctx;
	if ((uint64_t)offset + len > pack_len)
		return false;
	memcpy(dst, pack + offset, len);
	return true;
}

static bool has_ink(const uint8_t cell[CJK_PACK_GLYPH_BYTES])
{
	for (uint32_t i = 0; i < CJK_PACK_GLYPH_BYTES; i++)
		if (cell[i] != 0)
			return true;
	return false;
}

int main(int argc, char **argv)
{
	static cjk_pack_t p;
	uint8_t cell[CJK_PACK_GLYPH_BYTES];
	FILE *f;
	long n;
	int failures = 0;

	if (argc < 2) {
		printf("usage: cjkExtTest <pack-b.bin>\n");
		return 2;
	}
	f = fopen(argv[1], "rb");
	if (f == NULL) {
		printf("cjkExtTest: cannot open %s\n", argv[1]);
		return 2;
	}
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	pack = malloc((size_t)n);
	if (pack == NULL || fread((void *)pack, 1, (size_t)n, f) != (size_t)n) {
		printf("cjkExtTest: cannot read %s\n", argv[1]);
		fclose(f);
		return 2;
	}
	fclose(f);
	pack_len = (uint32_t)n;
	if (!cjk_pack_open(&p, 'B', pack_len, pack_read, NULL)) {
		printf("FAIL: pack B did not open\n");
		return 1;
	}
		uint8_t b2[2];

		if (pack_read(NULL, p.sec[0].off, b2, 2))
		uint32_t n = p.sec[0].len / (2u + CJK_PACK_GLYPH_BYTES), hits = 0;

		for (uint32_t k = 0; k < n; k++) {
			uint8_t b2[2];

			if (!pack_read(NULL, p.sec[0].off + 2u * k, b2, 2))
				break;
			if ((b2[0] | (b2[1] << 8)) == 0x2208)
				hits++;
		}
	// The characters the symbol pages carry and the 12 px face does not draw: the 16 px fallback put them here
	static const uint32_t want[] = { 0x2208, 0x2209, 0x222A, 0x2229, 0x2282, 0x2283, 0x2220, 0x22A5, 0x2225,
					 0x2260, 0x2264, 0x2265, 0x221E, 0x00B7, 0xFF0C };
	for (unsigned i = 0; i < sizeof want / sizeof want[0]; i++) {
		memset(cell, 0xFF, sizeof cell);
		if (!cjk_pack_ext_glyph(&p, want[i], cell)) {
			printf("FAIL: U+%04X is not in the extension section\n", (unsigned)want[i]);
			failures++;
		} else if (!has_ink(cell)) {
			printf("FAIL: U+%04X has an empty cell\n", (unsigned)want[i]);
			failures++;
		}
	}
	// A character it must not carry: a plain Latin letter, which is the image's own face
	if (cjk_pack_ext_glyph(&p, 'A', cell)) {
		printf("FAIL: 'A' answered from the extension section\n");
		failures++;
	}
	printf(failures ? "# cjkExtTest FAILED (%d)\n" : "# cjkExtTest PASSED\n", failures);
	return failures ? 1 : 0;
}
