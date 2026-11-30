// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The CJK resource packs: the header, and the lookup of a glyph by code point through a presence bitmap and its rank
// table (docs/spec/cjk-pack.md 5). No RTOS here: the host test runs it. Off with the Chinese text it serves, so a build
// without them carries none of this code.
#include <string.h>

#include "config.h"

#if CONFIG_LANG_ZH

#include "ui/cjk_pack.h"

uint32_t cjk_pack_crc32(uint32_t crc, const void *buf, uint32_t len)
{
	const uint8_t *p = buf;

	crc = ~crc;
	while (len-- > 0u) {
		crc ^= *p++;
		for (int k = 0; k < 8; k++)
			crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
	}
	return ~crc;
}

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t get16(const uint8_t *p)
{
	return (uint16_t)(p[0] | (p[1] << 8));
}

// The way back: the learning table is the one thing this module builds rather than reads
static void put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static uint8_t popcount8(uint8_t v)
{
	uint8_t n = 0;

	for (int i = 0; i < 8; i++)
		n = (uint8_t)(n + ((v >> i) & 1u));
	return n;
}

bool cjk_pack_open(cjk_pack_t *p, uint8_t pack, uint32_t size, bool (*read)(void *ctx, uint32_t offset, void *dst,
		   uint32_t len), void *ctx)
{
	uint8_t h[CJK_PACK_HEADER];

	memset(p, 0, sizeof(*p));
	if (read == NULL || size < CJK_PACK_HEADER)
		return false;
	if (!read(ctx, 0, h, sizeof h))
		return false;
	if (get32(&h[0x00]) != CJK_PACK_MAGIC || get16(&h[0x04]) != CJK_PACK_VERSION ||
	    get16(&h[0x06]) != CJK_PACK_HEADER || get16(&h[0x08]) != pack)
		return false;
	uint32_t used = get32(&h[0x0C]);
	if (used < CJK_PACK_HEADER || used > size)
		return false;
	uint32_t want = get32(&h[0x10]);
	uint8_t zeroed[CJK_PACK_HEADER];
	memcpy(zeroed, h, sizeof zeroed);
	memset(&zeroed[0x10], 0, 8);		// the header's CRC covers both CRC fields as zero
	if (cjk_pack_crc32(0, zeroed, sizeof zeroed) != want)
		return false;

	p->read = read;
	p->ctx = ctx;
	p->size = size;
	p->pack = pack;
	p->used = used;
	for (unsigned i = 0; i < 5; i++)
		p->count[i] = get32(&h[0x18u + 4u * i]);
	for (unsigned i = 0; i < CJK_PACK_SECTIONS; i++) {
		p->sec[i].off = get32(&h[0x2Cu + 10u * i]);
		p->sec[i].len = get32(&h[0x30u + 10u * i]);
		if (p->sec[i].len != 0u && (p->sec[i].off < CJK_PACK_HEADER || p->sec[i].off + p->sec[i].len > used))
			return false;
	}
	// The sections a glyph lookup needs: bits (0), bmp (1) and rank (2). Pack B holds words, pages and emoji there
	// instead, and its own sections are checked where they are used
	if (pack == CJK_PACK_PACK_A) {
		if (p->sec[0].len == 0u || p->sec[1].len == 0u || p->sec[2].len == 0u ||
		    p->sec[0].len < p->count[0] * CJK_PACK_GLYPH_BYTES || p->sec[1].len < 0x10000u / 8u ||
		    p->sec[2].len < 256u * 2u) {
			memset(p, 0, sizeof(*p));
			return false;
		}
		p->bits_off = p->sec[0].off;
		p->bmp_off = p->sec[1].off;
		p->rank_off = p->sec[2].off;
	}
	return true;
}

bool cjk_pack_glyph(const cjk_pack_t *p, uint32_t cp, uint8_t out[CJK_PACK_GLYPH_BYTES])
{
	uint8_t byte;
	uint8_t rank[2];
	uint8_t block[32];

	if (p->read == NULL || cp > 0xFFFFu)
		return false;
	uint32_t bit = cp & 7u;
	if (!p->read(p->ctx, p->bmp_off + (cp >> 3), &byte, 1))
		return false;
	if ((byte & (0x80u >> bit)) == 0u)
		return false;				// the bitmap says there is no glyph
	if (!p->read(p->ctx, p->rank_off + ((cp >> 8) << 1), rank, 2))
		return false;
	uint32_t index = get16(rank);
	// Every code point the bitmap marks before this one is a glyph, and the glyphs are stored in code point order,
	// so that count is the index: the bits in the blocks before this one, then the byte it falls in, masked
	if (!p->read(p->ctx, p->bmp_off + ((cp >> 8) << 5), block, sizeof block))
		return false;
	for (uint32_t i = 0; i < (cp & 0xFFu) >> 3; i++)
		index += popcount8(block[i]);
	uint8_t mask = bit ? (uint8_t)(0xFFu << (8u - bit)) : 0u;
	index += popcount8((uint8_t)(block[(cp & 0xFFu) >> 3] & mask));
	if (index >= p->count[0])
		return false;
	return p->read(p->ctx, p->bits_off + index * CJK_PACK_GLYPH_BYTES, out, CJK_PACK_GLYPH_BYTES);
}

// ---- the packs opened at boot (cjk_font_cell, the input method) ----

// Direct mapped, 16 entries: 16 * (4 + 32) = 576 B of RAM, which the text layer's redraws pay back. A pack glyph that
// is not here costs the bus four reads (a bitmap byte, two rank bytes, a 32 byte block, then the glyph)
#define CJK_CACHE	16
static struct {
	uint32_t cp;
	uint8_t data[CJK_PACK_GLYPH_BYTES];
} s_cache[CJK_CACHE];

static cjk_pack_t s_pack_a;
static cjk_pack_t s_pack_b;
static bool s_have_a;
static bool s_have_b;

void cjk_pack_init(bool (*read_a)(void *ctx, uint32_t offset, void *dst, uint32_t len), void *ctx_a, uint32_t size_a,
		   bool (*read_b)(void *ctx, uint32_t offset, void *dst, uint32_t len), void *ctx_b, uint32_t size_b)
{
	for (unsigned i = 0; i < CJK_CACHE; i++)
		s_cache[i].cp = 0xFFFFFFFFu;
	s_have_a = read_a != NULL && cjk_pack_open(&s_pack_a, CJK_PACK_PACK_A, size_a, read_a, ctx_a);
	s_have_b = read_b != NULL && cjk_pack_open(&s_pack_b, CJK_PACK_PACK_B, size_b, read_b, ctx_b);
}

const cjk_pack_t *cjk_pack_a(void)
{
	return s_have_a ? &s_pack_a : NULL;
}

const cjk_pack_t *cjk_pack_b(void)
{
	return s_have_b ? &s_pack_b : NULL;
}

bool cjk_pack_glyph_cached(uint32_t cp, uint8_t out[CJK_PACK_GLYPH_BYTES])
{
	if (!s_have_a)
		return false;
	unsigned i = cp & (CJK_CACHE - 1);
	if (s_cache[i].cp == cp) {
		memcpy(out, s_cache[i].data, CJK_PACK_GLYPH_BYTES);
		return true;
	}
	if (!cjk_pack_glyph(&s_pack_a, cp, out))
		return false;
	s_cache[i].cp = cp;
	memcpy(s_cache[i].data, out, CJK_PACK_GLYPH_BYTES);
	return true;
}


// ---- pack B: the emoji and the pages ----

uint32_t cjk_pack_emoji_count(const cjk_pack_t *p)
{
	if (p->read == NULL || p->pack != CJK_PACK_PACK_B)
		return 0;
	if (p->sec[CJK_PACK_B_EKEYS].len < p->count[4] * 4u ||
	    p->sec[CJK_PACK_B_EGLYPHS].len < p->count[4] * CJK_PACK_EMOJI_BYTES ||
	    p->sec[CJK_PACK_B_EORDER].len < p->count[4] * 2u)
		return 0;
	return p->count[4];
}

bool cjk_pack_emoji_key(const cjk_pack_t *p, uint32_t index, uint32_t *cp)
{
	uint8_t b[4];

	if (index >= cjk_pack_emoji_count(p))
		return false;
	if (!p->read(p->ctx, p->sec[CJK_PACK_B_EKEYS].off + index * 4u, b, sizeof b))
		return false;
	*cp = get32(b);
	return true;
}

// The index of the emoji at position i of the order table (section 5): the keys are stored in the panel's order, so the
// search walks the order table and compares the key it points at
static bool emoji_order(const cjk_pack_t *p, uint32_t i, uint32_t *index)
{
	uint8_t b[2];

	if (!p->read(p->ctx, p->sec[CJK_PACK_B_EORDER].off + i * 2u, b, sizeof b))
		return false;
	*index = (uint32_t)b[0] | ((uint32_t)b[1] << 8);
	return *index < p->count[4];
}

bool cjk_pack_emoji_find(const cjk_pack_t *p, uint32_t cp, uint32_t *index)
{
	uint32_t lo = 0, hi = cjk_pack_emoji_count(p);

	while (lo < hi) {
		uint32_t mid = lo + (hi - lo) / 2u, at, key;
		if (!emoji_order(p, mid, &at) || !cjk_pack_emoji_key(p, at, &key))
			return false;
		if (key == cp) {
			if (index != NULL)
				*index = at;
			return true;
		}
		if (key < cp)
			lo = mid + 1u;
		else
			hi = mid;
	}
	return false;
}

bool cjk_pack_emoji_sorted(const cjk_pack_t *p, uint32_t pos, uint32_t *cp, uint32_t *index)
{
	uint32_t at;

	if (pos >= cjk_pack_emoji_count(p) || !emoji_order(p, pos, &at))
		return false;
	if (index != NULL)
		*index = at;
	return cjk_pack_emoji_key(p, at, cp);
}

bool cjk_pack_emoji_glyph(const cjk_pack_t *p, uint32_t index, uint8_t out[CJK_PACK_EMOJI_BYTES])
{
	if (index >= cjk_pack_emoji_count(p))
		return false;
	return p->read(p->ctx, p->sec[CJK_PACK_B_EGLYPHS].off + index * CJK_PACK_EMOJI_BYTES, out,
		       CJK_PACK_EMOJI_BYTES);
}

uint32_t cjk_pack_page_count(const cjk_pack_t *p)
{
	if (p->read == NULL || p->pack != CJK_PACK_PACK_B)
		return 0;
	return p->sec[CJK_PACK_B_PAGES].len / 4u;
}

bool cjk_pack_page(const cjk_pack_t *p, uint32_t index, cjk_pack_page_t *page)
{
	uint8_t b[4];

	if (index >= cjk_pack_page_count(p))
		return false;
	if (!p->read(p->ctx, p->sec[CJK_PACK_B_PAGES].off + index * 4u, b, sizeof b))
		return false;
	page->first = get16(&b[0]);
	page->count = b[2];
	page->kind = b[3];
	return true;
}

// ---- pack A: the syllables and their candidates ----

uint32_t cjk_pack_syl_count(const cjk_pack_t *p)
{
	if (p->read == NULL || p->pack != CJK_PACK_PACK_A)
		return 0;
	return p->sec[CJK_PACK_A_SYL].len / CJK_PACK_SYL_BYTES;
}

bool cjk_pack_syl(const cjk_pack_t *p, uint32_t index, cjk_pack_syl_t *syl)
{
	uint8_t b[CJK_PACK_SYL_BYTES];

	if (index >= cjk_pack_syl_count(p))
		return false;
	if (!p->read(p->ctx, p->sec[CJK_PACK_A_SYL].off + index * CJK_PACK_SYL_BYTES, b, sizeof b))
		return false;
	syl->letters = b[0];
	syl->digits = b[1];
	if (syl->letters > 6u)
		return false;
	memcpy(syl->sym, &b[2], 6);
	syl->sym[syl->letters] = '\0';
	syl->first = get16(&b[8]);
	syl->count = get16(&b[10]);
	return true;
}

bool cjk_pack_candidate(const cjk_pack_t *p, uint32_t index, uint32_t *cp)
{
	uint8_t b[2];

	if (p->read == NULL || p->pack != CJK_PACK_PACK_A || index >= p->count[1])
		return false;
	if (!p->read(p->ctx, p->sec[CJK_PACK_A_CAND].off + index * 2u, b, sizeof b))
		return false;
	*cp = get16(b);
	return true;
}

// The syllables are sorted by their digit string, so every syllable a prefix matches is one run: a binary search finds
// its start and a walk to the end of the run gives the longest of them, which is the one the input method uses while the
// digits typed are still a prefix (the last of the run is the longest)
static uint8_t digit_of(char c)
{
	static const char keys[8] = { 'a', 'd', 'g', 'j', 'm', 'p', 't', 'w' };
	uint8_t d = 2u;

	for (unsigned i = 0; i < 8u; i++)
		if (c >= keys[i] && (i == 7u ? c <= 'z' : c < keys[i + 1u]))
			d = (uint8_t)(2u + i);
	return d;
}

static void syl_digits(const cjk_pack_syl_t *s, char out[7])
{
	for (uint8_t i = 0; i < s->letters && i < 6u; i++)
		out[i] = (char)('0' + digit_of(s->sym[i]));
	out[s->letters] = '\0';
}

// The syllables are sorted by their digit string. A syllable is complete when the digits typed start with it, so the
// search tries the longest of those first: a typed string can only begin with one of a handful of syllables
bool cjk_pack_syl_longest(const cjk_pack_t *p, const char *digits, uint8_t len, uint32_t *index)
{
	cjk_pack_syl_t syl;
	char key[7];

	for (uint8_t n = len > 6u ? 6u : len; n > 0u; n--) {
		uint32_t lo = 0, hi = cjk_pack_syl_count(p);
		while (lo < hi) {
			uint32_t mid = lo + (hi - lo) / 2u;
			if (!cjk_pack_syl(p, mid, &syl))
				return false;
			syl_digits(&syl, key);
			if (strncmp(key, digits, n) < 0)
				lo = mid + 1u;
			else
				hi = mid;
		}
		if (lo < cjk_pack_syl_count(p) && cjk_pack_syl(p, lo, &syl) && syl.digits == n) {
			syl_digits(&syl, key);
			if (strncmp(key, digits, n) == 0) {
				if (index != NULL)
					*index = lo;
				return true;
			}
		}
	}
	return false;
}

// The syllables these digits mean, the whole run of them: the digits may fit more than one syllable ("64" is mi and
// ni), and the radio offers the choice (docs/spec/ui.md 3.3). False when none matches
static bool syl_at_matches(const cjk_pack_t *p, uint32_t i, const char *digits, uint8_t d)
{
	cjk_pack_syl_t syl;
	char key[7];

	if (!cjk_pack_syl(p, i, &syl) || syl.digits != d)
		return false;
	syl_digits(&syl, key);
	return strncmp(key, digits, d) == 0;
}

bool cjk_pack_syl_span(const cjk_pack_t *p, const char *digits, uint8_t len, uint32_t *first, uint32_t *count)
{
	cjk_pack_syl_t syl;
	uint32_t at;

	if (!cjk_pack_syl_longest(p, digits, len, &at) || !cjk_pack_syl(p, at, &syl))
		return false;
	uint8_t d = syl.digits;
	uint32_t lo = at, hi = at;

	while (lo > 0u && syl_at_matches(p, lo - 1u, digits, d))
		lo--;
	while (hi + 1u < cjk_pack_syl_count(p) && syl_at_matches(p, hi + 1u, digits, d))
		hi++;
	if (first != NULL)
		*first = lo;
	if (count != NULL)
		*count = hi - lo + 1u;
	return true;
}

// Whether a syllable starts with these digits: what makes a digit worth keeping while no syllable is complete yet
bool cjk_pack_syl_viable(const cjk_pack_t *p, const char *digits, uint8_t len)
{
	cjk_pack_syl_t syl;
	char key[7];
	uint32_t lo = 0, hi = cjk_pack_syl_count(p);

	if (len == 0u)
		return true;
	while (lo < hi) {
		uint32_t mid = lo + (hi - lo) / 2u;
		if (!cjk_pack_syl(p, mid, &syl))
			return false;
		syl_digits(&syl, key);
		if (strncmp(key, digits, len) < 0)
			lo = mid + 1u;
		else
			hi = mid;
	}
	if (lo >= cjk_pack_syl_count(p) || !cjk_pack_syl(p, lo, &syl))
		return false;
	syl_digits(&syl, key);
	return strncmp(key, digits, len) == 0;
}

// ---- pack A: text the radio receives as GBK ----

bool cjk_pack_gbk(const cjk_pack_t *p, uint8_t lead, uint8_t trail, uint32_t *cp)
{
	uint8_t b[2];
	uint32_t slot;

	if (p == NULL || p->read == NULL || p->pack != CJK_PACK_PACK_A)
		return false;
	if (lead < 0x81u || lead > 0xFEu || trail < 0x40u || trail > 0xFEu || trail == 0x7Fu)
		return false;
	// The slot's index: a lead byte's row of 191, then the trail's offset in it (0x7F is not a trail)
	slot = (uint32_t)(lead - 0x81u) * 191u + (trail < 0x7Fu ? (uint32_t)(trail - 0x40u) : (uint32_t)(trail - 0x41u));
	if ((slot * 2u + 2u) > p->sec[CJK_PACK_A_GBK].len)
		return false;
	if (!p->read(p->ctx, p->sec[CJK_PACK_A_GBK].off + slot * 2u, b, sizeof b))
		return false;
	uint16_t v = get16(b);
	if (v == 0xFFFFu)
		return false;					// a slot this pack does not carry
	*cp = v;
	return true;
}

size_t cjk_pack_gbk_text(const cjk_pack_t *p, const uint8_t *in, size_t len, char *out, size_t cap)
{
	size_t n = 0;

	if (cap == 0u)
		return 0;
	for (size_t i = 0; i < len && in[i] != 0u; ) {
		uint32_t cp;
		uint8_t c = in[i];
		uint8_t trail = (i + 1u < len) ? in[i + 1u] : 0u;
		int took = 1;

		if (c < 0x80u)
			cp = c;					// ASCII passes through
		else if (cjk_pack_gbk(p, c, trail, &cp))
			took = 2;
		else {
			cp = '?';
			if ((c >= 0x81u && c <= 0xFEu) && (trail >= 0x40u && trail <= 0xFEu && trail != 0x7Fu))
				took = 2;		// a pair the map does not know: one character, not two
		}
		if (cp < 0x80u) {
			if (n + 1u >= cap)
				break;
			out[n++] = (char)cp;
		} else {
			if (n + 3u >= cap)
				break;
			out[n++] = (char)(0xE0u | (cp >> 12));
			out[n++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
			out[n++] = (char)(0x80u | (cp & 0x3Fu));
		}
		i += (size_t)took;
	}
	out[n] = '\0';
	return n;
}

// ---- the GBK reverse table: a pack of its own (docs/spec/cjk-pack.md 9) ----

static cjk_pack_t s_aux;
static bool s_have_aux;

void cjk_pack_aux_init(bool (*read)(void *ctx, uint32_t offset, void *dst, uint32_t len), void *ctx, uint32_t size)
{
	s_have_aux = read != NULL && cjk_pack_open(&s_aux, CJK_PACK_PACK_C, size, read, ctx);
}

bool cjk_pack_gbk_of(uint32_t cp, uint8_t *lead, uint8_t *trail)
{
	uint32_t lo = 0, hi;
	uint8_t b[CJK_PACK_C_BYTES];

	if (!s_have_aux || cp > 0xFFFFu)
		return false;
	hi = s_aux.sec[CJK_PACK_C_REVERSE].len / CJK_PACK_C_BYTES;
	while (lo < hi) {
		uint32_t mid = lo + (hi - lo) / 2u;

		if (!s_aux.read(s_aux.ctx, s_aux.sec[CJK_PACK_C_REVERSE].off + mid * CJK_PACK_C_BYTES, b, sizeof b))
			return false;
		uint16_t at = get16(b);
		if (at == (uint16_t)cp) {
			// The slot back the way it was made: a lead byte's row of 191, then the trail's offset in it
			uint32_t slot = get16(&b[2]);
			uint32_t off = slot % 191u;
			*lead = (uint8_t)(0x81u + slot / 191u);
			*trail = (uint8_t)(off <= 0x3Eu ? 0x40u + off : 0x41u + off);
			return true;
		}
		if (at < (uint16_t)cp)
			lo = mid + 1u;
		else
			hi = mid;
	}
	return false;
}

// The fallback cell: the list of code points it covers is sorted, and the cells follow it in that order
bool cjk_pack_glyph_grey(const cjk_pack_t *p, uint32_t cp, uint8_t out[CJK_PACK_GREY_BYTES])
{
	uint32_t lo = 0, hi;
	uint8_t b[2];

	if (p == NULL || p->read == NULL || cp > 0xFFFFu)
		return false;
	if (p->sec[CJK_PACK_A_GREY_CP].len < 2u || p->sec[CJK_PACK_A_GREY_BITS].len < CJK_PACK_GREY_BYTES)
		return false;
	hi = p->sec[CJK_PACK_A_GREY_CP].len / 2u;
	while (lo < hi) {
		uint32_t mid = lo + (hi - lo) / 2u;

		if (!p->read(p->ctx, p->sec[CJK_PACK_A_GREY_CP].off + mid * 2u, b, sizeof b))
			return false;
		uint16_t at = get16(b);
		if (at == (uint16_t)cp)
			return p->read(p->ctx, p->sec[CJK_PACK_A_GREY_BITS].off + mid * CJK_PACK_GREY_BYTES, out,
				       CJK_PACK_GREY_BYTES);
		if (at < (uint16_t)cp)
			lo = mid + 1u;
		else
			hi = mid;
	}
	return false;
}

// The symbol pages: a 4 byte entry a page, the characters themselves u16 and in page order
uint32_t cjk_pack_symbol_pages(const cjk_pack_t *p)
{
	if (p == NULL || p->read == NULL || p->sec[CJK_PACK_B_SYMPAGES].len < CJK_PACK_SYMPAGES_ENTRY)
		return 0u;
	return p->sec[CJK_PACK_B_SYMPAGES].len / CJK_PACK_SYMPAGES_ENTRY;
}

// The page of the symbol list a page came from (0 is punctuation, then mathematics...): the title names it
uint8_t cjk_pack_symbol_page_kind(const cjk_pack_t *p, uint32_t index)
{
	uint8_t b[4];

	if (p == NULL || p->read == NULL || index >= cjk_pack_symbol_pages(p) ||
	    !p->read(p->ctx, p->sec[CJK_PACK_B_SYMPAGES].off + index * CJK_PACK_SYMPAGES_ENTRY, b, sizeof b))
		return 0u;
	return b[3];
}

bool cjk_pack_symbol_page(const cjk_pack_t *p, uint32_t index, uint32_t *first, uint32_t *count)
{
	uint8_t b[4];

	if (p == NULL || p->read == NULL || index >= cjk_pack_symbol_pages(p))
		return false;
	if (!p->read(p->ctx, p->sec[CJK_PACK_B_SYMPAGES].off + index * CJK_PACK_SYMPAGES_ENTRY, b, sizeof b))
		return false;
	if (first != NULL)
		*first = get16(b);
	if (count != NULL)
		*count = b[2];
	return true;
}

bool cjk_pack_symbol(const cjk_pack_t *p, uint32_t index, uint32_t *cp)
{
	uint8_t b[2];

	if (p == NULL || p->read == NULL || index * 2u + 2u > p->sec[CJK_PACK_B_SYMBOLS].len)
		return false;
	if (!p->read(p->ctx, p->sec[CJK_PACK_B_SYMBOLS].off + index * 2u, b, sizeof b))
		return false;
	if (cp != NULL)
		*cp = get16(b);
	return true;
}

// ---- the learning table: the erase unit pack B's area ends with (docs/spec/cjk-pack.md 7) ----
// A save erases and rewrites that unit, so the pairs wait for a batch or for a while: eight pairs, or ten minutes,
// whichever comes first. A power cut in between costs the learned order, never a table that does not verify
#define CJK_PACK_LEARN_SAVE_PAIRS	8u		// pairs learned before the unit is erased for them
#define CJK_PACK_LEARN_SAVE_MS		600000u		// ten minutes, for an operator who types one word a day

typedef struct {
	uint16_t a;
	uint16_t b;
	uint8_t weight;
} cjk_learn_t;

static struct {
	cjk_learn_t e[CJK_PACK_LEARN_ENTRIES];	// heaviest first, so the front is what ranks up
	uint16_t n;
	uint16_t seq;
	bool dirty;
	uint16_t unsaved;	// pairs learned since the last save, for the batch
	uint32_t saved_ms;	// when the last save happened, for the interval
	bool ever;		// a table was written at least once
} s_learn;

void cjk_pack_learn_open(bool (*read)(void *ctx, uint32_t offset, void *dst, uint32_t len), void *ctx, uint32_t size)
{
	uint8_t h[CJK_PACK_LEARN_HEADER];
	uint8_t buf[CJK_PACK_LEARN_ENTRY * 32u];

	memset(&s_learn, 0, sizeof s_learn);
	if (read == NULL || size < CJK_PACK_LEARN_HEADER + CJK_PACK_LEARN_ENTRY)
		return;
	if (!read(ctx, 0, h, sizeof h))
		return;
	if (get32(&h[0]) != CJK_PACK_LEARN_MAGIC)
		return;
	uint16_t n = get16(&h[6]);
	uint32_t want = get32(&h[8]);

	if (n > CJK_PACK_LEARN_ENTRIES || CJK_PACK_LEARN_HEADER + (uint32_t)n * CJK_PACK_LEARN_ENTRY > size)
		return;
	// The CRC covers the entries, in 32 at a time so the stack holds a handful rather than the whole unit
	uint32_t crc = 0, left = (uint32_t)n * CJK_PACK_LEARN_ENTRY, off = CJK_PACK_LEARN_HEADER;

	while (left != 0u) {
		uint32_t take = left < sizeof buf ? left : sizeof buf;

		if (!read(ctx, off, buf, take))
			return;
		crc = cjk_pack_crc32(crc, buf, take);
		off += take;
		left -= take;
	}
	if (crc != want)
		return;
	for (uint16_t i = 0; i < n; i++) {
		if (!read(ctx, CJK_PACK_LEARN_HEADER + (uint32_t)i * CJK_PACK_LEARN_ENTRY, buf, CJK_PACK_LEARN_ENTRY))
			return;
		s_learn.e[i].a = get16(buf);
		s_learn.e[i].b = get16(&buf[2]);
		s_learn.e[i].weight = buf[4];
	}
	s_learn.n = n;
	s_learn.seq = get16(&h[4]);
}

uint8_t cjk_pack_learn_weight(uint16_t a, uint16_t b)
{
	for (uint16_t i = 0; i < s_learn.n; i++) {
		if (s_learn.e[i].a == a && s_learn.e[i].b == b)
			return s_learn.e[i].weight;
	}
	return 0u;
}

// One heavier, and moved up past the pairs it now outweighs: the front of the table is the order the word row shows
static void learn_promote(uint16_t i)
{
	while (i > 0u && s_learn.e[i].weight > s_learn.e[i - 1u].weight) {
		cjk_learn_t t = s_learn.e[i];

		s_learn.e[i] = s_learn.e[i - 1u];
		s_learn.e[i - 1u] = t;
		i--;
	}
}

void cjk_pack_learn_note(uint16_t a, uint16_t b)
{
	for (uint16_t i = 0; i < s_learn.n; i++) {
		if (s_learn.e[i].a == a && s_learn.e[i].b == b) {
			if (s_learn.e[i].weight < 255u)
				s_learn.e[i].weight++;
			learn_promote(i);
			s_learn.dirty = true;
			if (s_learn.unsaved < 0xFFFFu)
				s_learn.unsaved++;
			return;
		}
	}
	if (s_learn.n >= CJK_PACK_LEARN_ENTRIES) {
		// Full: the lightest goes, which is the last one, and a new pair at weight 1 is lighter still
		if (s_learn.e[s_learn.n - 1u].weight > 1u)
			return;
		s_learn.n--;
	}
	// The new pair goes in front: at weight 1 it is as light as it gets, so the back is where its equal weights are
	uint16_t at = 0;

	while (at < s_learn.n && s_learn.e[at].weight > 1u)
		at++;
	for (uint16_t i = s_learn.n; i > at; i--)
		s_learn.e[i] = s_learn.e[i - 1u];
	s_learn.e[at].a = a;
	s_learn.e[at].b = b;
	s_learn.e[at].weight = 1u;
	s_learn.n++;
	s_learn.dirty = true;
	if (s_learn.unsaved < 0xFFFFu)
		s_learn.unsaved++;
}

bool cjk_pack_learn_save_due(uint32_t now_ms)
{
	if (!s_learn.dirty)
		return false;			// nothing learned, so no erase is spent
	if (!s_learn.ever || s_learn.unsaved >= CJK_PACK_LEARN_SAVE_PAIRS)
		return true;
	return (uint32_t)(now_ms - s_learn.saved_ms) >= CJK_PACK_LEARN_SAVE_MS;
}

uint32_t cjk_pack_learn_unit_len(void)
{
	if (!s_learn.dirty)
		return 0u;
	return CJK_PACK_LEARN_HEADER + (uint32_t)s_learn.n * CJK_PACK_LEARN_ENTRY;
}

// The header's CRC covers the entries, so it is computed from them whenever the header is asked for: a write copies the
// unit out in small chunks and never needs a buffer the size of the erase unit
static uint32_t learn_entries_crc(void)
{
	uint8_t e[CJK_PACK_LEARN_ENTRY];
	uint32_t crc = 0;

	for (uint16_t i = 0; i < s_learn.n; i++) {
		put16(e, s_learn.e[i].a);
		put16(&e[2], s_learn.e[i].b);
		e[4] = s_learn.e[i].weight;
		crc = cjk_pack_crc32(crc, e, sizeof e);
	}
	return crc;
}

bool cjk_pack_learn_unit_bytes(uint32_t off, uint8_t *dst, uint32_t len)
{
	uint32_t total = cjk_pack_learn_unit_len();

	if (dst == NULL || off > total || len > total - off)
		return false;
	if (off < CJK_PACK_LEARN_HEADER) {
		uint8_t h[CJK_PACK_LEARN_HEADER];
		uint32_t take = CJK_PACK_LEARN_HEADER - off;

		memset(h, 0, sizeof h);
		put32(h, CJK_PACK_LEARN_MAGIC);
		put16(&h[4], (uint16_t)(s_learn.seq + 1u));
		put16(&h[6], s_learn.n);
		put32(&h[8], learn_entries_crc());
		if (take > len)
			take = len;
		memcpy(dst, &h[off], take);
		off += take;
		dst += take;
		len -= take;
	}
	while (len != 0u) {
		uint32_t i = (off - CJK_PACK_LEARN_HEADER) / CJK_PACK_LEARN_ENTRY;
		uint32_t at = (off - CJK_PACK_LEARN_HEADER) % CJK_PACK_LEARN_ENTRY;
		uint8_t e[CJK_PACK_LEARN_ENTRY];
		uint32_t take = CJK_PACK_LEARN_ENTRY - at;

		if (i >= s_learn.n)
			return false;
		put16(e, s_learn.e[i].a);
		put16(&e[2], s_learn.e[i].b);
		e[4] = s_learn.e[i].weight;
		if (take > len)
			take = len;
		memcpy(dst, &e[at], take);
		off += take;
		dst += take;
		len -= take;
	}
	return true;
}

bool cjk_pack_learn_export(uint8_t *unit, uint32_t size)
{
	uint32_t total = cjk_pack_learn_unit_len();

	if (total == 0u || unit == NULL || size < total)
		return false;
	memset(unit, 0xFF, size);
	return cjk_pack_learn_unit_bytes(0, unit, total);
}

void cjk_pack_learn_saved(uint32_t now_ms)
{
	s_learn.seq++;
	s_learn.dirty = false;
	s_learn.unsaved = 0;
	s_learn.saved_ms = now_ms;
	s_learn.ever = true;
}

// ---- pack B: the words ----

static uint32_t word_off(const cjk_pack_t *p, uint32_t index)
{
	uint8_t b[2];

	if (!p->read(p->ctx, p->sec[CJK_PACK_B_WORDS].off + index * 2u, b, sizeof b))
		return 0xFFFFFFFFu;
	return (uint32_t)b[0] | ((uint32_t)b[1] << 8);
}

uint32_t cjk_pack_word_count(const cjk_pack_t *p)
{
	if (p->read == NULL || p->pack != CJK_PACK_PACK_B)
		return 0;
	return p->count[3];
}

// One entry: u8 digit count, the digits two to a byte, u8 character count, then a u16 per character
bool cjk_pack_word(const cjk_pack_t *p, uint32_t index, char key[9], uint16_t *chars, uint8_t *nchars)
{
	uint8_t b[24];

	if (index >= cjk_pack_word_count(p))
		return false;
	uint32_t at = word_off(p, index);
	if (at == 0xFFFFFFFFu || at >= p->sec[CJK_PACK_B_WORDS].len)
		return false;
	at += p->sec[CJK_PACK_B_WORDS].off;
	if (!p->read(p->ctx, at, b, sizeof b))
		return false;
	uint8_t nd = b[0];
	if (nd > 8u)
		return false;
	for (uint8_t i = 0; i < nd; i++) {
		uint8_t packed = b[1 + i / 2u];
		uint8_t d = (i % 2u == 0u) ? (packed >> 4) : (packed & 0x0Fu);
		key[i] = (char)('2' + d);
	}
	key[nd] = '\0';
	uint8_t nc = b[1 + (nd + 1u) / 2u];
	if (nc > 6u)
		return false;
	const uint8_t *cp = &b[2 + (nd + 1u) / 2u];
	for (uint8_t i = 0; i < nc; i++)
		chars[i] = get16(cp + i * 2u);
	*nchars = nc;
	return true;
}

bool cjk_pack_word_find(const cjk_pack_t *p, const char *digits, uint8_t len, uint32_t *index)
{
	uint32_t lo = 0, hi = cjk_pack_word_count(p);
	char key[9];
	uint16_t chars[6];
	uint8_t nchars;

	while (lo < hi) {
		uint32_t mid = lo + (hi - lo) / 2u;
		if (!cjk_pack_word(p, mid, key, chars, &nchars))
			return false;
		if (strncmp(key, digits, len) < 0)
			lo = mid + 1u;
		else
			hi = mid;
	}
	if (lo < cjk_pack_word_count(p) && cjk_pack_word(p, lo, key, chars, &nchars) && strncmp(key, digits, len) == 0) {
		if (index != NULL)
			*index = lo;
		return true;
	}
	return false;
}

// Pack B's extension glyphs (pack v4, section 0): the code points ascending, then one cell each. Pack A has no room for
// the symbols and the extras, so the radio looks them up here after it
bool cjk_pack_ext_glyph(const cjk_pack_t *b, uint32_t cp, uint8_t cell[CJK_PACK_GLYPH_BYTES])
{
	uint32_t n, lo, hi;

	if (b == NULL || b->read == NULL || cp > 0xFFFFu)
		return false;
	// An entry is the code point and its cell together, 2 + CJK_PACK_GLYPH_BYTES bytes each, in code point order
	n = b->sec[0].len / (2u + CJK_PACK_GLYPH_BYTES);
	if (n == 0u)
		return false;
	lo = 0u;
	hi = n;
	while (lo < hi) {
		uint32_t mid = lo + (hi - lo) / 2u, at = b->sec[0].off + (2u + CJK_PACK_GLYPH_BYTES) * mid, v;
		uint8_t c[2];

		if (!b->read(b->ctx, at, c, 2u))
			return false;
		v = (uint32_t)c[0] | ((uint32_t)c[1] << 8);
		if (v == cp)
			return b->read(b->ctx, at + 2u, cell, CJK_PACK_GLYPH_BYTES);
		if (v < cp)
			lo = mid + 1u;
		else
			hi = mid;
	}
	return false;
}
#endif	// CONFIG_LANG_ZH
