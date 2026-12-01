// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Lookup in the generated CJK face: a sorted array of the code points it has, and a glyph per entry, so a character
// costs a binary search and no RAM. cjk_font_data.c is built by tools/cjkfont.py from the catalogs themselves; this
// file is the search, and stays small on purpose.
#include <stddef.h>
#include "cjk_font.h"
#include "cjk_pack.h"

const uint8_t *cjk_font_glyph(uint32_t cp)
{
#if CONFIG_CJK_GLYPHS
	// core/ui/cjk_font_data.c, built by tools/cjkfont.py
	extern const uint16_t cjk_font_cp[];
	extern const uint8_t cjk_font_bits[];
	extern const uint16_t cjk_font_count;
	if (cp > 0xFFFF)
		return NULL;			// the table holds the BMP only: every CJK block is below it
	uint16_t lo = 0, hi = cjk_font_count;
	while (lo < hi) {
		uint16_t mid = (uint16_t)((lo + hi) / 2u);
		uint16_t at = cjk_font_cp[mid];
		if (at == (uint16_t)cp)
			return cjk_font_bits + (size_t)mid * CJK_FONT_BYTES;
		if (at < (uint16_t)cp)
			lo = (uint16_t)(mid + 1u);
		else
			hi = mid;
	}
#endif
	return NULL;			// no table built (CONFIG_CJK_GLYPHS off): the text layer draws a box
}

#if CONFIG_LANG_ZH
const uint8_t *cjk_font_cell(uint32_t cp, uint8_t buf[CJK_FONT_BYTES])
{
	const uint8_t *g = cjk_font_glyph(cp);

	if (g != NULL)
		return g;		// in the image: no flash read, and the table is the fallback without a pack
	// The extension section first: its glyphs are the ones the input method's own face drew, while pack A's copy of a
	// symbol (GBK carries the Greek and Cyrillic letters too) is the coarser fallback face
	if (cjk_pack_ext_glyph(cjk_pack_b(), cp, buf))
		return buf;
	if (cjk_pack_glyph_cached(cp, buf))
		return buf;
	return NULL;
}

// The fallback: a character the 12 px face does not draw, its 16 px shape scaled to four grey levels
const uint8_t *cjk_font_grey_cell(uint32_t cp, uint8_t buf[CJK_PACK_GREY_BYTES])
{
	const cjk_pack_t *a = cjk_pack_a();

	if (a == NULL)
		return NULL;
	return cjk_pack_glyph_grey(a, cp, buf) ? buf : NULL;
}

// An emoji of pack B: its key table is searched for the code point, then its cell read from the section the panel draws
// from, so an emoji in a field is the same picture the panel showed (docs/spec/cjk-pack.md 4)
const uint8_t *cjk_font_emoji_cell(uint32_t cp, uint8_t buf[CJK_PACK_EMOJI_BYTES])
{
	const cjk_pack_t *b = cjk_pack_b();
	uint32_t index;

	if (b == NULL || !cjk_pack_emoji_find(b, cp, &index))
		return NULL;
	return cjk_pack_emoji_glyph(b, index, buf) ? buf : NULL;
}

// Each pack is a region of the data flash, which does not map into the address space: every read goes through the
// driver, and one past its region fails rather than reading the next area's bytes
static bool region_read(const hal_flash_t *f, uint32_t base, uint32_t size, uint32_t off, void *dst, uint32_t len)
{
	if (f->map == NULL || size == 0u || off > size || len > size - off)
		return false;
	return f->read(base + off, dst, len);
}

static bool pack_a_read(void *ctx, uint32_t off, void *dst, uint32_t len)
{
	const hal_flash_t *f = ctx;

	return f->map != NULL && region_read(f, f->map->cjk_addr, f->map->cjk_size, off, dst, len);
}

static bool pack_b_read(void *ctx, uint32_t off, void *dst, uint32_t len)
{
	const hal_flash_t *f = ctx;

	return f->map != NULL && region_read(f, f->map->ime_addr, f->map->ime_size, off, dst, len);
}

static bool pack_c_read(void *ctx, uint32_t off, void *dst, uint32_t len)
{
	const hal_flash_t *f = ctx;

	return f->map != NULL && region_read(f, f->map->aux_addr, f->map->aux_size, off, dst, len);
}

// The table lives in the last erase unit of pack B's area, which a re-flash never touches: it is not in pack B's file
static uint32_t learn_addr(const hal_flash_t *f)
{
	return f->map->ime_addr + f->map->ime_size - CJK_PACK_LEARN_UNIT;
}

static bool learn_read(void *ctx, uint32_t off, void *dst, uint32_t len)
{
	const hal_flash_t *f = ctx;

	return f->map != NULL && f->map->ime_size >= CJK_PACK_LEARN_UNIT &&
	       region_read(f, f->map->ime_addr, f->map->ime_size, learn_addr(f) - f->map->ime_addr + off, dst, len);
}

void cjk_font_init(const hal_flash_t *flash)
{
	if (flash == NULL || flash->map == NULL)
		return;
	cjk_pack_init(pack_a_read, (void *)flash, flash->map->cjk_size, pack_b_read, (void *)flash,
		      flash->map->ime_size);
	cjk_pack_aux_init(pack_c_read, (void *)flash, flash->map->aux_size);
	if (flash->map->ime_size >= CJK_PACK_LEARN_UNIT)
		cjk_pack_learn_open(learn_read, (void *)flash, CJK_PACK_LEARN_UNIT);
}
#endif	// CONFIG_LANG_ZH
