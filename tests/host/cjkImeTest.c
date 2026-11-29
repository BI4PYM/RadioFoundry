// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The Chinese input method's engine (core/ui/cjk_ime.c): digits into a syllable, its candidates, the word row, and a
// character committed without losing the digits typed after its syllable. The packs are fixtures built here, so the
// test runs on every build and the radio's own data is not needed.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "ui/cjk_ime.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

// ---- the fixtures: pack A with four syllables and six candidates, pack B with two words ----

#define GLYPHS	1u
#define BMP	8192u
#define RANK	512u
#define CANDS	8u		// ji 2, jia 1, mi 1, ni 1, shi 2, zhong 1

static uint8_t pack_a[CJK_PACK_HEADER + GLYPHS * 32 + BMP + RANK + 2 * 4 + 2 * CANDS + 6 * 12];
#define PB_SIZE	0x2000u		// the words, then the learning sector one erase unit in
static uint8_t pack_b[PB_SIZE];

static const struct { const char *sym; uint16_t cps[2]; uint8_t n; } syls[] = {
	{ "ji",    { 0x673A, 0x51E0 }, 2 },	// 机 几
	{ "jia",   { 0x5BB6, 0 }, 1 },
	{ "mi",    { 0x7C73, 0 }, 1 },		// the digits 64 are mi and ni: the engine offers the choice
	{ "ni",    { 0x4F60, 0 }, 1 },		// 家
	{ "shi",   { 0x662F, 0x4E8B }, 2 },	// 是 事
	{ "zhong", { 0x4E2D, 0 }, 1 },		// 中
};

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

static unsigned make_pack_a(void)
{
	memset(pack_a, 0, sizeof pack_a);
	uint32_t bits = CJK_PACK_HEADER;
	uint32_t bmp = bits + GLYPHS * 32u;
	uint32_t rank = bmp + BMP;
	uint32_t gbk = rank + RANK;
	uint32_t cand = gbk + 2u * 4u;
	uint32_t syl = cand + 2u * CANDS;
	uint32_t used = syl + 6u * 12u;

	pack_a[bmp + 0] |= 0x80u;			// one glyph at U+0000, so the pack opens
	// the candidates, in syllable order: ji(2), jia(1), shi(2), zhong(1)
	uint16_t all[] = { 0x673A, 0x51E0, 0x5BB6, 0x7C73, 0x4F60, 0x662F, 0x4E8B, 0x4E2D };
	unsigned at = 0;
	for (unsigned i = 0; i < 6; i++) {
		uint8_t *e = &pack_a[syl + i * 12u];
		e[0] = (uint8_t)strlen(syls[i].sym);
		uint8_t dg = 0;
		for (unsigned k = 0; k < strlen(syls[i].sym); k++) {
			e[2 + k] = (uint8_t)syls[i].sym[k];
			dg = (uint8_t)(dg + 1u);
		}
		e[1] = dg;
		put16(&e[8], (uint16_t)at);
		put16(&e[10], syls[i].n);
		for (unsigned k = 0; k < syls[i].n; k++)
			put16(&pack_a[cand + (at + k) * 2u], all[at + k]);
		at += syls[i].n;
	}
	put32(&pack_a[0x00], CJK_PACK_MAGIC);
	put16(&pack_a[0x04], CJK_PACK_VERSION);
	put16(&pack_a[0x06], CJK_PACK_HEADER);
	put16(&pack_a[0x08], CJK_PACK_PACK_A);
	put32(&pack_a[0x0C], used);
	put32(&pack_a[0x18], GLYPHS);			// glyphs
	put32(&pack_a[0x1C], CANDS);			// candidates
	put32(&pack_a[0x20], 6);			// syllables
	put32(&pack_a[0x2C + 0], bits);  put32(&pack_a[0x30 + 0], GLYPHS * 32u);
	put32(&pack_a[0x2C + 10], bmp);  put32(&pack_a[0x30 + 10], BMP);
	put32(&pack_a[0x2C + 20], rank); put32(&pack_a[0x30 + 20], RANK);
	put32(&pack_a[0x2C + 30], gbk);  put32(&pack_a[0x30 + 30], 2u * 4u);
	put32(&pack_a[0x2C + 40], cand); put32(&pack_a[0x30 + 40], 2u * CANDS);
	put32(&pack_a[0x2C + 50], syl);  put32(&pack_a[0x30 + 50], 6u * 12u);
	uint8_t copy[CJK_PACK_HEADER];
	memcpy(copy, pack_a, sizeof copy);
	memset(&copy[0x10], 0, 8);
	put32(&pack_a[0x10], cjk_pack_crc32(0, copy, CJK_PACK_HEADER));
	return used;
}

// Pack B: three words, "54744" twice (ji shi) and "9436458" (zheng ju), each two characters, sorted by
// their digit key as a pack's offset table is
static unsigned make_pack_b(void)
{
	memset(pack_b, 0, sizeof pack_b);
	uint32_t words = CJK_PACK_HEADER;
	uint32_t body = 3u * 2u;			// a u16 offset a word, then the entries the offsets point at
	uint32_t learn = 0x1000u;			// the sector the radio rewrites: one erase unit in
	uint32_t used = learn + 4096u;

	struct { const char *key; uint16_t chars[2]; } w[] = {
		{ "54744",   { 0x5373, 0x4F7F } },	// 即使, ji shi
		{ "54744",   { 0x6025, 0x4E8B } },	// 急事: the same digits, so learning has two to choose between
		{ "9436458", { 0x8BC1, 0x636E } },	// 证据, zheng ju
	};
	uint32_t off = body;
	for (unsigned i = 0; i < 3; i++) {
		put16(&pack_b[words + i * 2u], (uint16_t)off);
		uint8_t *e = &pack_b[words + off];
		uint8_t n = (uint8_t)strlen(w[i].key);
		e[0] = n;
		for (unsigned k = 0; k < n; k++)
			e[1 + k / 2u] |= (uint8_t)((w[i].key[k] - '2') << (k % 2u == 0u ? 4 : 0));
		uint8_t *cp = &e[1 + (n + 1u) / 2u];
		*cp++ = 2;
		put16(cp, w[i].chars[0]);
		put16(cp + 2, w[i].chars[1]);
		off += (uint32_t)(1 + (n + 1u) / 2u + 1 + 4);
	}

	put32(&pack_b[0x00], CJK_PACK_MAGIC);
	put16(&pack_b[0x04], CJK_PACK_VERSION);
	put16(&pack_b[0x06], CJK_PACK_HEADER);
	put16(&pack_b[0x08], CJK_PACK_PACK_B);
	put32(&pack_b[0x0C], used);
	put32(&pack_b[0x18 + 12], 3);			// words
	put32(&pack_b[0x2C + 0], words);  put32(&pack_b[0x30 + 0], off);
	put32(&pack_b[0x2C + 40], learn); put32(&pack_b[0x30 + 40], 4096u);
	uint8_t copy[CJK_PACK_HEADER];
	memcpy(copy, pack_b, sizeof copy);
	memset(&copy[0x10], 0, 8);
	put32(&pack_b[0x10], cjk_pack_crc32(0, copy, CJK_PACK_HEADER));
	return used;
}

static cjk_pack_t pa, pb;

static bool mem_a(void *ctx, uint32_t off, void *dst, uint32_t len)
{
	(void)ctx;
	if (off > sizeof pack_a || len > sizeof pack_a - off) return false;
	memcpy(dst, &pack_a[off], len);
	return true;
}

static bool mem_b(void *ctx, uint32_t off, void *dst, uint32_t len)
{
	(void)ctx;
	if (off > sizeof pack_b || len > sizeof pack_b - off) return false;
	memcpy(dst, &pack_b[off], len);
	return true;
}

static void open_packs(void)
{
	CHECK(cjk_pack_open(&pa, CJK_PACK_PACK_A, make_pack_a(), mem_a, NULL));
	CHECK(cjk_pack_open(&pb, CJK_PACK_PACK_B, make_pack_b(), mem_b, NULL));
}

// The learning table's reader: a unit of its own, which the test fills
static bool learn_read(void *ctx, uint32_t off, void *dst, uint32_t len)
{
	const uint8_t *unit = ctx;

	if (off > 4096u || len > 4096u - off)
		return false;
	memcpy(dst, &unit[off], len);
	return true;
}

int main(void)
{
	cjk_ime_t ime;
	char sym[8];
	uint32_t cp;
	uint16_t word[4];
	uint8_t n;

	open_packs();
	cjk_ime_init(&ime, &pa, &pb);

	// A digit types a syllable: "54" is ji, two candidates, the first 机
	CHECK(cjk_ime_type(&ime, '5'));
	CHECK(cjk_ime_type(&ime, '4'));
	CHECK(cjk_ime_candidate_count(&ime) == 2);
	CHECK(cjk_ime_candidate(&ime, 0, &cp) && cp == 0x673A);
	CHECK(cjk_ime_candidate(&ime, 1, &cp) && cp == 0x51E0);
	CHECK(cjk_ime_syllable_text(&ime, sym) && strcmp(sym, "ji") == 0);

	// A third digit makes it jia (542), which has one candidate
	CHECK(cjk_ime_type(&ime, '2'));
	CHECK(cjk_ime_candidate_count(&ime) == 1);
	CHECK(cjk_ime_candidate(&ime, 0, &cp) && cp == 0x5BB6);
	CHECK(cjk_ime_syllable_text(&ime, sym) && strcmp(sym, "jia") == 0);

	// Back goes back to ji
	CHECK(cjk_ime_erase(&ime));
	CHECK(cjk_ime_candidate_count(&ime) == 2);

	// The digits 64 are mi and ni: the engine offers both, and choosing one moves the candidate row to it
	{
		cjk_ime_t two;

		cjk_ime_init(&two, &pa, &pb);
		CHECK(cjk_ime_type(&two, '6'));
		CHECK(cjk_ime_type(&two, '4'));
		CHECK(cjk_ime_syl_choices(&two) == 2);
		CHECK(cjk_ime_syl_choice_text(&two, 0, sym) && strcmp(sym, "mi") == 0);
		CHECK(cjk_ime_syl_choice_text(&two, 1, sym) && strcmp(sym, "ni") == 0);
		CHECK(cjk_ime_candidate_count(&two) == 1);
		CHECK(cjk_ime_candidate(&two, 0, &cp) && cp == 0x7C73);		// 米, mi first
		CHECK(cjk_ime_syl_choose(&two, 1));				// the next: ni
		CHECK(two.span_at == 1);
		CHECK(cjk_ime_syllable_text(&two, sym) && strcmp(sym, "ni") == 0);
		CHECK(cjk_ime_candidate(&two, 0, &cp) && cp == 0x4F60);		// 你
		CHECK(cjk_ime_syl_choose(&two, 1));				// wrapping back to mi
		CHECK(two.span_at == 0);
		CHECK(cjk_ime_candidate(&two, 0, &cp) && cp == 0x7C73);
		CHECK(cjk_ime_erase(&two));					// one digit left: no syllable yet, so no choice
		CHECK(cjk_ime_syl_choices(&two) == 0);
		CHECK(!cjk_ime_syl_choose(&two, 1));
	}

	// A digit no syllable can follow is refused and changes nothing
	CHECK(!cjk_ime_type(&ime, '1'));
	CHECK(ime.len == 2 && cjk_ime_candidate_count(&ime) == 2);

	// The focus wraps
	CHECK(cjk_ime_focus(&ime, 1) && ime.focus == 1);
	CHECK(cjk_ime_focus(&ime, 1) && ime.focus == 0);
	CHECK(cjk_ime_focus(&ime, -1) && ime.focus == 1);

	// A character committed keeps what was typed after its syllable: "547" is ji + the start of shi
	cjk_ime_init(&ime, &pa, &pb);
	CHECK(cjk_ime_type(&ime, '5'));
	CHECK(cjk_ime_type(&ime, '4'));
	CHECK(cjk_ime_type(&ime, '7'));
	CHECK(cjk_ime_candidate_count(&ime) == 2);		// ji still leads
	CHECK(cjk_ime_word_count(&ime) == 2);			// and two words start with 547
	CHECK(cjk_ime_word(&ime, 0, word, &n) && n == 2 && word[0] == 0x5373 && word[1] == 0x4F7F);
	cp = cjk_ime_commit(&ime, 0);
	CHECK(cp == 0x673A);					// 机
	CHECK(ime.len == 1 && ime.digits[0] == '7');		// the 5 and 4 went with it
	CHECK(cjk_ime_candidate_count(&ime) == 0);		// 7 is not a syllable yet: shi needs 744
	CHECK(ime.viable);					// but it is still on its way to one
	CHECK(!cjk_ime_syllable_text(&ime, sym));

	// A word commits whole and clears the digits
	cjk_ime_init(&ime, &pa, &pb);
	CHECK(cjk_ime_type(&ime, '5'));
	CHECK(cjk_ime_type(&ime, '4'));
	CHECK(ime.word_count == 0);				// one syllable: no word row yet
	CHECK(cjk_ime_type(&ime, '7'));
	CHECK(ime.word_count == 2);
	CHECK(cjk_ime_commit_word(&ime, 0, word) == 2 && word[0] == 0x5373 && word[1] == 0x4F7F);
	CHECK(cjk_pack_learn_weight(0x5373, 0x4F7F) == 1);	// committing it taught the table its pair
	CHECK(ime.len == 0 && cjk_ime_candidate_count(&ime) == 0);

	// With no pack at all nothing matches and nothing is committed: a radio without the data flash types nothing Chinese
	cjk_ime_init(&ime, NULL, NULL);
	CHECK(!cjk_ime_type(&ime, '5'));
	CHECK(ime.len == 0 && cjk_ime_commit(&ime, 0) == 0);

	// A learned word ranks up: 急事 and 即使 share the digits, and the one the operator committed comes first
	static uint8_t unit[4096];
	memset(unit, 0xFF, sizeof unit);
	cjk_pack_learn_open(learn_read, unit, sizeof unit);
	cjk_pack_learn_note(0x6025, 0x4E8B);
	cjk_ime_init(&ime, &pa, &pb);
	CHECK(cjk_ime_type(&ime, '5') && cjk_ime_type(&ime, '4') && cjk_ime_type(&ime, '7') &&
	      cjk_ime_type(&ime, '4') && cjk_ime_type(&ime, '4'));
	CHECK(cjk_ime_word_count(&ime) == 2);
	CHECK(cjk_ime_word(&ime, 0, word, &n) && word[0] == 0x6025 && word[1] == 0x4E8B);	// 急事, learned
	CHECK(cjk_ime_word(&ime, 1, word, &n) && word[0] == 0x5373 && word[1] == 0x4F7F);	// 即使, as the pack has it
	// Without a table the pack's order stands
	cjk_pack_learn_open(NULL, NULL, 0);
	cjk_ime_init(&ime, &pa, &pb);
	CHECK(cjk_ime_type(&ime, '5') && cjk_ime_type(&ime, '4') && cjk_ime_type(&ime, '7') &&
	      cjk_ime_type(&ime, '4') && cjk_ime_type(&ime, '4'));
	CHECK(cjk_ime_word(&ime, 0, word, &n) && word[0] == 0x5373);

	// Every syllable's digits are the digits of its own letters: the package's search must come back to it, which is
	// the firmware side of "the keys a reading types are the syllable it is filed under" (cjk-pack.md 9)
	{
		static const char *const t9[10] = { "", "", "abc", "def", "ghi", "jkl", "mno", "pqrs", "tuv", "wxyz" };
		uint32_t n = cjk_pack_syl_count(&pa), checked = 0, bad = 0;

		CHECK(n > 0);
		for (uint32_t i = 0; i < n; i++) {
			cjk_pack_syl_t s;
			char digits[8];
			uint8_t nd = 0;
			bool ok = true;

			CHECK(cjk_pack_syl(&pa, i, &s));
			for (uint8_t k = 0; k < s.letters && ok; k++) {
				int hit = -1;

				for (int d = 2; d < 10; d++)
					for (int c = 0; t9[d][c]; c++)
						if (t9[d][c] == s.sym[k])
							hit = d;
				if (hit < 0 || nd + 1u >= sizeof digits) {
					ok = false;
					break;
				}
				digits[nd++] = (char)('0' + hit);
			}
			digits[nd] = 0;
			uint32_t at = 0, first = 0, count = 0;
			// A digit string may fit more than one syllable (64 is mi and ni): the search lands on the run's
			// first, and this syllable has to be inside it
			if (!ok || nd != s.digits || !cjk_pack_syl_longest(&pa, digits, nd, &at) ||
			    !cjk_pack_syl_span(&pa, digits, nd, &first, &count) || i < first || i >= first + count) {
				printf("  syllable %u (%s) does not type its own digits\n", i, s.sym);
				bad++;
			}
			checked++;
		}
		printf("# %u syllables checked, %u wrong: %s\n", checked, bad, bad == 0 ? "PASS" : "FAIL");
		CHECK(bad == 0);
	}

	printf(failures ? "# cjkImeTest FAILED (%d)\n" : "# cjkImeTest PASSED\n", failures);
	return failures ? 1 : 0;
}
