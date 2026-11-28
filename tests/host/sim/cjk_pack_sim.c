// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Two small packs for the simulator's Chinese input method (cjk_pack_sim.h): five syllables with nine candidates
// between them, and three two-character words. Enough for a candidate row, a word row and a commit, and small enough
// to build here rather than check 800 KB into the tree. The layout is the one docs/spec/cjk-pack.md 3 and 4 describe,
// so the radio reads it with no special case. The characters are ones the image's own table carries (the catalogs' own
// characters), so a simulated radio draws them whether or not a glyph pack is there.
#include <string.h>

#include "config.h"

#if CONFIG_LANG_ZH

#include "cjk_pack_sim.h"
#include "sim_flash.h"
#include "ui/cjk_font.h"
#include "ui/cjk_pack.h"

// The map: the read-only pack, then the one the input method writes. Whole erase units, as a board has them
#define CJK_ADDR	0x0000u
#define CJK_SIZE	0x3000u
#define IME_ADDR	0x3000u
#define IME_SIZE	0x2000u
#define SIM_FLASH_SIZE	(CJK_SIZE + IME_SIZE)

static const hal_flash_map_t map = {
	.cjk_addr = CJK_ADDR, .cjk_size = CJK_SIZE,
	.ime_addr = IME_ADDR, .ime_size = IME_SIZE,
};

// ---- pack A: the syllables and their candidates, sorted by their T9 digits ----

#define A_GLYPHS	1u
#define A_SYL		5u
#define A_CAND		12u
#define A_BYTES		(CJK_PACK_HEADER + A_GLYPHS * CJK_PACK_GLYPH_BYTES + 0x10000u / 8u + 256u * 2u + \
			 2u * A_CAND + CJK_PACK_SYL_BYTES * A_SYL)

static uint8_t pack_a[A_BYTES];

static const struct {
	const char *sym;		// the pinyin, whose digits are what the keypad sends
	uint16_t cps[8];		// its candidates, the common one first
	uint8_t n;
} syls[] = {
	{ "hao",   { 0x597D, 0, 0, 0 }, 1 },			// 好
	{ "ji",    { 0x673A, 0x7EA7, 0x96C6, 0x6025, 0x57FA, 0x8BA1, 0x8BB0 }, 7 },	// 机 级 集 急
	{ "ni",    { 0x4F60, 0, 0, 0 }, 1 },			// 你
	{ "shi",   { 0x4F7F, 0x5F0F, 0, 0 }, 2 },		// 使 式
	{ "zhong", { 0x4E2D, 0, 0, 0 }, 1 },			// 中
};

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

// The header both packs carry: magic, version, header size, pack letter, bytes in use, the two CRCs the writer owes
static void header(uint8_t *p, uint8_t pack, uint32_t used, const uint32_t counts[5],
		   const uint32_t (*sec)[2], unsigned nsec)
{
	memset(p, 0, CJK_PACK_HEADER);
	put32(&p[0x00], CJK_PACK_MAGIC);
	put16(&p[0x04], CJK_PACK_VERSION);
	put16(&p[0x06], CJK_PACK_HEADER);
	put16(&p[0x08], pack);
	put32(&p[0x0C], used);
	for (unsigned i = 0; i < 5u; i++)
		put32(&p[0x18 + 4u * i], counts[i]);
	for (unsigned i = 0; i < nsec; i++) {
		put32(&p[0x2Cu + 10u * i], sec[i][0]);
		put32(&p[0x30u + 10u * i], sec[i][1]);
	}
	put32(&p[0x10], cjk_pack_crc32(0, p, CJK_PACK_HEADER));		// the CRC fields are zero here
	put32(&p[0x14], cjk_pack_crc32(0, &p[CJK_PACK_HEADER], used - CJK_PACK_HEADER));
}

static uint32_t build_pack_a(void)
{
	uint32_t bits = CJK_PACK_HEADER;
	uint32_t bmp = bits + A_GLYPHS * CJK_PACK_GLYPH_BYTES;
	uint32_t rank = bmp + 0x10000u / 8u;
	uint32_t cand = rank + 256u * 2u;
	uint32_t syl = cand + 2u * A_CAND;
	uint32_t used = syl + CJK_PACK_SYL_BYTES * A_SYL;
	const uint32_t sec[6][2] = {
		{ bits, A_GLYPHS * CJK_PACK_GLYPH_BYTES }, { bmp, 0x10000u / 8u }, { rank, 256u * 2u },
		{ 0, 0 }, { cand, 2u * A_CAND }, { syl, CJK_PACK_SYL_BYTES * A_SYL },
	};
	const uint32_t counts[5] = { A_GLYPHS, A_CAND, A_SYL, 0, 0 };

	memset(pack_a, 0, sizeof pack_a);
	pack_a[bmp] |= 0x80u;			// one glyph, at U+0000, so the pack is a glyph pack
	uint16_t at = 0;
	for (unsigned i = 0; i < A_SYL; i++) {
		uint8_t *e = &pack_a[syl + i * CJK_PACK_SYL_BYTES];
		uint8_t n = (uint8_t)strlen(syls[i].sym);
		e[0] = n;			// letters
		e[1] = n;			// digits, one a letter
		memcpy(&e[2], syls[i].sym, n);
		put16(&e[8], at);		// first candidate
		put16(&e[10], syls[i].n);
		for (unsigned k = 0; k < syls[i].n; k++)
			put16(&pack_a[cand + 2u * (at + k)], syls[i].cps[k]);
		at = (uint16_t)(at + syls[i].n);
	}
	header(pack_a, CJK_PACK_PACK_A, used, counts, sec, 6);
	return used;
}

// ---- pack B: the words, then the sector the radio rewrites ----

#define B_WORDS		3u
#define B_LEARN		0x1000u		// where the learning sector starts: one erase unit in
#define B_BYTES		(B_LEARN + 4096u)

static uint8_t pack_b[B_BYTES];

static uint32_t build_pack_b(void)
{
	static const struct { const char *key; uint16_t cp[2]; } words[] = {
		{ "42662",    { 0x53F7, 0x7801 } },	// 号码, hao ma
		{ "54744",    { 0x5373, 0x4F7F } },	// 即使, ji shi
		{ "94664486", { 0x4E2D, 0x56FD } },	// 中国, zhong guo
	};
	uint32_t words_off = CJK_PACK_HEADER;
	uint32_t body = 2u * B_WORDS;		// a u16 offset a word, then the entries the offsets point at
	const uint32_t counts[5] = { 0, 0, 0, B_WORDS, 0 };

	memset(pack_b, 0, B_LEARN);		// the header and the words, written below
	memset(&pack_b[B_LEARN], 0xFF, 4096u);	// the learning sector starts erased, as the radio expects it
	for (unsigned i = 0; i < B_WORDS; i++) {
		uint8_t n = (uint8_t)strlen(words[i].key);
		uint8_t *e = &pack_b[words_off + body];
		put16(&pack_b[words_off + 2u * i], (uint16_t)body);
		e[0] = n;
		for (unsigned k = 0; k < n; k++)
			e[1 + k / 2u] |= (uint8_t)((words[i].key[k] - '2') << (k % 2u == 0u ? 4 : 0));
		uint8_t *cp = &e[1 + (n + 1u) / 2u];
		*cp++ = 2;			// two characters
		put16(cp, words[i].cp[0]);
		put16(cp + 2, words[i].cp[1]);
		body += (uint32_t)(1 + (n + 1u) / 2u + 1 + 4);
	}
	// A page of symbols, so the field's symbol mode has something to show (docs/spec/cjk-pack.md 10)
	static const uint16_t syms[] = { 0xFF0C, 0x3002, 0x3001, 0xFF1B, 0xFF1A, 0xFF01, 0x2260, 0x2264 };
	uint32_t sym_off = words_off + body;	// body is the words' length, the pack's offsets are absolute
	for (unsigned i = 0; i < sizeof syms / sizeof syms[0]; i++)
		put16(&pack_b[sym_off + 2u * i], syms[i]);
	uint32_t pages_off = sym_off + 2u * (uint32_t)(sizeof syms / sizeof syms[0]);
	put16(&pack_b[pages_off], 0);			// first symbol
	pack_b[pages_off + 2] = (uint8_t)(sizeof syms / sizeof syms[0]);	// how many
	pack_b[pages_off + 3] = 0;			// kind: drawn as text
	// The header last: its CRC covers the section table, which now holds what the words and the symbol pages use
	const uint32_t sec[8][2] = {
		{ words_off, body - words_off }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { B_LEARN, 4096u }, { 0, 0 },
		{ sym_off, pages_off - sym_off }, { pages_off, 4u },
	};
	header(pack_b, CJK_PACK_PACK_B, B_BYTES, counts, sec, 8);
	return B_BYTES;
}

void sim_cjk_packs_install(void)
{
	if (cjk_pack_a() != NULL || cjk_pack_b() != NULL)
		return;				// already there: a reset does not build them twice
	uint32_t a = build_pack_a();
	uint32_t b = build_pack_b();

	sim_flash_create(SIM_FLASH_SIZE, &map);
	if (!sim_flash.write(CJK_ADDR, pack_a, a) || !sim_flash.write(IME_ADDR, pack_b, b))
		return;
	cjk_font_init(&sim_flash);		// the path a radio takes at boot
}

#endif	// CONFIG_LANG_ZH
