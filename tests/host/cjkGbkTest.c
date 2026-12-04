// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Text the radio receives as GBK (docs/spec/cjk-pack.md 5, docs/spec/aprs.md 4.4): the slot map of pack A turned back
// into the characters the CJK face draws, and the sniff that tells a GBK text from a UTF-8 one on APRS. The pack here
// is built in RAM with the slots this test uses, so the layout is the one the generator writes.
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "ui/cjk_pack.h"
#include "aprs/aprs_fmt.h"

#if !CONFIG_LANG_ZH
#error "this test needs the Chinese text (CONFIG_LANG_ZH=1)"
#endif

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

// ---- the fixture: a pack A with a slot map, and the minimums cjk_pack_open asks for ----

#define GLYPHS	1u
#define BMP	8192u
#define RANK	512u
#define SLOTS	24066u		// the GBK space: 126 lead bytes, 191 trails each
#define PACK_BYTES	(CJK_PACK_HEADER + GLYPHS * CJK_PACK_GLYPH_BYTES + BMP + RANK + SLOTS * 2u)

static uint8_t pack[PACK_BYTES];

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

// A pair's slot: the lead byte's row of 191 plus the trail's offset in it, which is what the map is indexed by
static uint32_t slot_of(uint8_t lead, uint8_t trail)
{
	return (uint32_t)(lead - 0x81u) * 191u + (trail < 0x7Fu ? (uint32_t)(trail - 0x40u) : (uint32_t)(trail - 0x41u));
}

static void set_pair(uint8_t *gbk, uint8_t lead, uint8_t trail, uint16_t cp)
{
	put16(&gbk[slot_of(lead, trail) * 2u], cp);
}

static bool mem_read(void *ctx, uint32_t off, void *dst, uint32_t len)
{
	(void)ctx;
	if (off > sizeof pack || len > sizeof pack - off)
		return false;
	memcpy(dst, &pack[off], len);
	return true;
}

static cjk_pack_t pa;

// The reverse table's own pack: sorted by code point, four bytes a character
#define AUX_ROWS	3u
static uint8_t aux[CJK_PACK_HEADER + CJK_PACK_C_BYTES * AUX_ROWS];

static bool aux_read(void *ctx, uint32_t off, void *dst, uint32_t len)
{
	(void)ctx;
	if (off > sizeof aux || len > sizeof aux - off)
		return false;
	memcpy(dst, &aux[off], len);
	return true;
}

static void build_aux(void)
{
	const struct { uint16_t cp; uint8_t lead, trail; } rows[] = {
		{ 0x4E2D, 0xD6, 0xD0 },		// 中
		{ 0x4F60, 0xC4, 0xE3 },		// 你
		{ 0x597D, 0xBA, 0xC3 },		// 好
	};

	memset(aux, 0, sizeof aux);
	for (unsigned i = 0; i < AUX_ROWS; i++) {
		put16(&aux[CJK_PACK_HEADER + i * CJK_PACK_C_BYTES], rows[i].cp);
		put16(&aux[CJK_PACK_HEADER + i * CJK_PACK_C_BYTES + 2], (uint16_t)slot_of(rows[i].lead, rows[i].trail));
	}
	put32(&aux[0x00], CJK_PACK_MAGIC);
	put16(&aux[0x04], CJK_PACK_VERSION);
	put16(&aux[0x06], CJK_PACK_HEADER);
	put16(&aux[0x08], CJK_PACK_PACK_C);
	put32(&aux[0x0C], sizeof aux);
	put32(&aux[0x18], AUX_ROWS);				// characters
	put32(&aux[0x2C], CJK_PACK_HEADER);			// section 0: the table
	put32(&aux[0x30], CJK_PACK_C_BYTES * AUX_ROWS);
	put32(&aux[0x10], cjk_pack_crc32(0, aux, CJK_PACK_HEADER));
}

static void build_pack(void)
{
	uint32_t bits = CJK_PACK_HEADER;
	uint32_t bmp = bits + GLYPHS * CJK_PACK_GLYPH_BYTES;
	uint32_t rank = bmp + BMP;
	uint32_t gbk = rank + RANK;
	uint32_t used = gbk + SLOTS * 2u;

	memset(pack, 0, sizeof pack);
	pack[bmp] |= 0x80u;			// one glyph, at U+0000
	memset(&pack[gbk], 0xFF, SLOTS * 2u);	// no slot is set until the ones below are
	// 你 C4E3, 好 BAC3, 中 D6D0, 文 CEC4: GBK's codes for them, as a Chinese handheld sends a message
	set_pair(&pack[gbk], 0xC4, 0xE3, 0x4F60);
	set_pair(&pack[gbk], 0xBA, 0xC3, 0x597D);
	set_pair(&pack[gbk], 0xD6, 0xD0, 0x4E2D);
	set_pair(&pack[gbk], 0xCE, 0xC4, 0x6587);

	put32(&pack[0x00], CJK_PACK_MAGIC);
	put16(&pack[0x04], CJK_PACK_VERSION);
	put16(&pack[0x06], CJK_PACK_HEADER);
	put16(&pack[0x08], CJK_PACK_PACK_A);
	put32(&pack[0x0C], used);
	put32(&pack[0x18], GLYPHS);				// glyphs
	put32(&pack[0x2C + 0], bits);  put32(&pack[0x30 + 0], GLYPHS * CJK_PACK_GLYPH_BYTES);
	put32(&pack[0x2C + 10], bmp);  put32(&pack[0x30 + 10], BMP);
	put32(&pack[0x2C + 20], rank); put32(&pack[0x30 + 20], RANK);
	put32(&pack[0x2C + 30], gbk);  put32(&pack[0x30 + 30], SLOTS * 2u);
	put32(&pack[0x10], cjk_pack_crc32(0, pack, CJK_PACK_HEADER));
}

int main(void)
{
	static const char ni_hao[] = "\xE4\xBD\xA0\xE5\xA5\xBD";		// 你好
	char out[32];
	uint32_t cp;

	build_pack();
	CHECK(cjk_pack_open(&pa, CJK_PACK_PACK_A, sizeof pack, mem_read, NULL));
	cjk_pack_init(mem_read, NULL, sizeof pack, NULL, NULL, 0);	// what a radio does at boot, for aprs_text_in()
	// The slot map: a pair becomes the code point the generator put there
	CHECK(cjk_pack_gbk(&pa, 0xC4, 0xE3, &cp) && cp == 0x4F60);
	CHECK(cjk_pack_gbk(&pa, 0xBA, 0xC3, &cp) && cp == 0x597D);
	// A slot the pack does not have, and a pair that is no GBK at all
	CHECK(!cjk_pack_gbk(&pa, 0xD6, 0xD1, &cp));
	CHECK(!cjk_pack_gbk(&pa, 0x80, 0x40, &cp));			// below the lead range
	CHECK(!cjk_pack_gbk(&pa, 0xC4, 0x7F, &cp));			// 0x7F is not a trail
	CHECK(!cjk_pack_gbk(NULL, 0xC4, 0xE3, &cp));

	// The text: a GBK message becomes the UTF-8 the face draws, and ASCII goes through
	memset(out, 0, sizeof out);
	CHECK(cjk_pack_gbk_text(&pa, (const uint8_t *)"\xC4\xE3\xBA\xC3", 4, out, sizeof out) == 6 && strcmp(out, ni_hao) == 0);
	memset(out, 0, sizeof out);
	CHECK(cjk_pack_gbk_text(&pa, (const uint8_t *)"A\xD6\xD0" "B", 4, out, sizeof out) == 5 &&
	      strcmp(out, "A\xE4\xB8\xAD" "B") == 0);
	// A pair the map does not know is one '?', not two; a lone lead byte is one '?' too
	memset(out, 0, sizeof out);
	CHECK(cjk_pack_gbk_text(&pa, (const uint8_t *)"\xD6\xD1", 2, out, sizeof out) == 1 && strcmp(out, "?") == 0);
	memset(out, 0, sizeof out);
	CHECK(cjk_pack_gbk_text(&pa, (const uint8_t *)"\xC4", 1, out, sizeof out) == 1 && strcmp(out, "?") == 0);
	// The cap keeps whole characters: room for one 3-byte character and its NUL only
	memset(out, 0, sizeof out);
	CHECK(cjk_pack_gbk_text(&pa, (const uint8_t *)"\xC4\xE3\xBA\xC3", 4, out, 4) == 3 && strcmp(out, "\xE4\xBD\xA0") == 0);

	// The sniff (aprs.md 4.4): ASCII and UTF-8 pass through, GBK is decoded, and nothing is left unterminated
	memset(out, 0, sizeof out);
	CHECK(aprs_text_in("Hello", 5, out, sizeof out) == 5 && strcmp(out, "Hello") == 0);
	memset(out, 0, sizeof out);
	CHECK(aprs_text_in(ni_hao, 6, out, sizeof out) == 6 && strcmp(out, ni_hao) == 0);
	memset(out, 0, sizeof out);
	CHECK(aprs_text_in("\xC4\xE3\xBA\xC3", 4, out, sizeof out) == 6 && strcmp(out, ni_hao) == 0);
	// A text cut at a whole UTF-8 character by the buffer's end, never in the middle of one
	memset(out, 0xFF, sizeof out);
	CHECK(aprs_text_in("AB", 2, out, 2) == 1 && strcmp(out, "A") == 0);

	// The reverse table (cjk-pack.md 3.5): a code point to its GBK pair, which is what a text going out as GBK needs.
	// It is a pack of its own, letter 'C', sorted by code point
	build_aux();
	cjk_pack_aux_init(aux_read, NULL, sizeof aux);
	uint8_t lead = 0, trail = 0;
	CHECK(cjk_pack_gbk_of(0x4F60, &lead, &trail) && lead == 0xC4 && trail == 0xE3);		// 你
	CHECK(cjk_pack_gbk_of(0x597D, &lead, &trail) && lead == 0xBA && trail == 0xC3);		// 好
	CHECK(cjk_pack_gbk_of(0x4E2D, &lead, &trail) && lead == 0xD6 && trail == 0xD0);		// 中
	// A character the table does not carry is refused, not guessed, and one above the BMP it cannot hold
	CHECK(!cjk_pack_gbk_of(0x6587, &lead, &trail));
	CHECK(!cjk_pack_gbk_of(0x1F600, &lead, &trail));
	// Round trip: the pair the table gives is the pair the receive side reads back as the character
	uint8_t written[2];
	CHECK(cjk_pack_gbk_of(0x4F60, &written[0], &written[1]));
	memset(out, 0, sizeof out);
	CHECK(cjk_pack_gbk_text(&pa, written, 2, out, sizeof out) == 3 && strcmp(out, "\xE4\xBD\xA0") == 0);
	// With no table (a radio the host has not written one to) every character is refused
	cjk_pack_aux_init(NULL, NULL, 0);
	CHECK(!cjk_pack_gbk_of(0x4F60, &lead, &trail));

	// Sending (aprs.md 4.4): the text as the wire bytes, UTF-8 by default and GBK when the setting says so, whole
	// characters only, and a character the encoding cannot carry refuses the text rather than cutting it
	cjk_pack_aux_init(aux_read, NULL, sizeof aux);
	size_t n = 0;
	CHECK(aprs_text_out("Hello", 0, out, sizeof out, &n) && n == 5 && strcmp(out, "Hello") == 0);
	CHECK(aprs_text_out(ni_hao, 0, out, sizeof out, &n) && n == 6 && strcmp(out, ni_hao) == 0);
	CHECK(aprs_text_out(ni_hao, APRS_TEXT_GBK, out, sizeof out, &n) && n == 4);
	CHECK((uint8_t)out[0] == 0xC4 && (uint8_t)out[1] == 0xE3 && (uint8_t)out[2] == 0xBA && (uint8_t)out[3] == 0xC3);
	// The reserved characters of a message become spaces, and only they
	CHECK(aprs_text_out("a|b~c{d", APRS_TEXT_ESCAPE, out, sizeof out, &n) && strcmp(out, "a b c d") == 0);
	// Room for one character of three bytes and no more: the text is cut there, not in the middle of it
	CHECK(aprs_text_out(ni_hao, 0, out, 3, &n) && n == 3 && memcmp(out, "\xE4\xBD\xA0", 3) == 0);
	// An emoji has no GBK slot: the whole text is refused, never sent as a guess
	CHECK(!aprs_text_out("\xF0\x9F\x98\x80", APRS_TEXT_GBK, out, sizeof out, &n));
	// The three builders put the encoded text in their own format
	CHECK(aprs_build_message("Q1ABC-9", ni_hao, NULL, APRS_TEXT_GBK, out, sizeof out) > 0);
	CHECK(memcmp(&out[11], "\xC4\xE3\xBA\xC3", 4) == 0);		// after ":Q1ABC-9 :"
	CHECK(aprs_build_status(ni_hao, APRS_TEXT_GBK, out, sizeof out) == 5 && (uint8_t)out[1] == 0xC4);
	// A status the encoding cannot carry is nothing to send
	CHECK(aprs_build_status("\xF0\x9F\x98\x80", APRS_TEXT_GBK, out, sizeof out) == 0);

	// A message's text: 67 characters, and APRS_MSG_TEXT_BYTES bytes on the air (APRS 1.2 chapter 14), the bytes counted
	// in the encoding it goes out in
	{
		static char many[300], wire[AX25_INFO_MAX + 1];
		unsigned chars = 0, widest = 0;
		size_t bytes = 0, total;

		CHECK(aprs_text_measure(ni_hao, 0, &chars, &bytes, &widest) && chars == 2 && bytes == 6 && widest == 3);
		CHECK(aprs_text_measure(ni_hao, APRS_TEXT_GBK, &chars, &bytes, &widest) && chars == 2 && bytes == 4 && widest == 2);

		// 67 Chinese characters are 201 bytes: the whole text and its identifier fit an information field of 256
		for (int i = 0; i < 67; i++)
			memcpy(&many[3 * i], "\xE4\xBD\xA0", 3);	// 你
		many[3 * 67] = '\0';
		CHECK(aprs_text_measure(many, 0, &chars, &bytes, &widest) && chars == 67 && bytes == 201);
		total = aprs_build_message("Q1ABC-9", many, "abc12", 0, wire, sizeof wire);
		CHECK(total == 11 + 201 + 6 && total <= AX25_INFO_MAX);

		// The same text as GBK is 134 bytes, and also fits; one character over the 67 is over the limit
		CHECK(aprs_text_measure(many, APRS_TEXT_GBK, &chars, &bytes, &widest) && chars == 67 && bytes == 134);
		memcpy(&many[3 * 67], "\xE4\xBD\xA0", 4);
		CHECK(aprs_text_measure(many, 0, &chars, &bytes, &widest) && chars == 68);

		// 67 emoji are 268 bytes, so the byte budget is what stops them: the builder cuts at a whole character
		for (int i = 0; i < 67; i++)
			memcpy(&many[4 * i], "\xF0\x9F\x98\x80", 4);	// 😀
		many[4 * 67] = '\0';
		CHECK(aprs_text_measure(many, 0, &chars, &bytes, &widest) && chars == 67 && bytes == 268);
		total = aprs_build_message("Q1ABC-9", many, "abc12", 0, wire, sizeof wire);
		CHECK(total == 11 + 59 * 4 + 6 && total <= AX25_INFO_MAX);
		for (size_t i = 11; i + 4 <= total - 6; i += 4)
			CHECK(memcmp(&wire[i], "\xF0\x9F\x98\x80", 4) == 0);	// every one whole, never a half
	}

	printf(failures ? "# cjkGbkTest FAILED (%d)\n" : "# cjkGbkTest PASSED\n", failures);
	return failures ? 1 : 0;
}