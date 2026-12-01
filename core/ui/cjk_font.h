// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The CJK face (CONFIG_LANG_ZH): a 16x16 one-bit glyph for every character core/ui/lang/zh.po uses, which
// tools/cjkfont.py draws from GNU Unifont into cjk_font_data.c. The Latin fonts have no glyph for Chinese, so
// text is UTF-8 and the text layer (gfx.c) looks each character up here. The cell is 16 pixels square, the height of
// the 8x16 font, so a line with Chinese keeps that height (docs/spec/ui.md 2.5).
#ifndef UI_CJK_FONT_H
#define UI_CJK_FONT_H

#include <stdint.h>
#include <stdbool.h>
#include "config.h"
#include "hal_flash.h"
#include "cjk_pack.h"

#define CJK_FONT_W		16	// the bitmap row: two bytes, MSB the left of the 16
#if CONFIG_CJK_12PX
#define CJK_FONT_H		12	// Fusion Pixel 12px (docs/spec/cjk-pack.md 8)
// The pen's step for a CJK character: the face's own width, so a Chinese line is set solid instead of leaving four
// pixels of air after every character (docs/spec/ui.md 2.5)
#define CJK_FONT_ADVANCE	12
#else
#define CJK_FONT_H		16	// GNU Unifont, the face the rest of the tree uses
#define CJK_FONT_ADVANCE	16
#endif
#define CJK_FONT_ROW_BYTES	2
#define CJK_FONT_BYTES		(CJK_FONT_H * CJK_FONT_ROW_BYTES)

// The glyph of a code point: CJK_FONT_H rows of CJK_FONT_ROW_BYTES bytes, MSB the left of the 16, or NULL when the
// font has none (the text layer draws a box). Built only with CONFIG_CJK_GLYPHS; without it the call returns NULL
const uint8_t *cjk_font_glyph(uint32_t cp);

#if CONFIG_LANG_ZH
// The cell the text layer draws: the table above when it has the character (no copy), else the pack the board attached
// (docs/spec/cjk-pack.md, into buf), else NULL for a box. buf is written only when the pack answers, so a caller can
// pass a stack buffer of CJK_FONT_BYTES and use the return value as the glyph
const uint8_t *cjk_font_cell(uint32_t cp, uint8_t buf[CJK_FONT_BYTES]);

// The fallback cell of a code point the face does not draw, four grey levels a pixel (three bytes a row):
// NULL when neither the table nor the pack has it (docs/spec/cjk-pack.md 3)
const uint8_t *cjk_font_grey_cell(uint32_t cp, uint8_t buf[36u]);	// 12 rows of 3 bytes

// The cell of an emoji (docs/spec/cjk-pack.md 4): three bits a pixel then five RGB565 colours, which the text layer
// draws with gfx_emoji and the panel with the same call. NULL when the pack carries no such emoji, so a field holding
// one still has its box to draw
const uint8_t *cjk_font_emoji_cell(uint32_t cp, uint8_t buf[CJK_PACK_EMOJI_BYTES]);

// Open the packs in the data flash, once at boot after the driver is up: the table above stays the first source and the
// fallback, while pack A supplies the characters it lacks and pack B the words and emoji the input method uses. A board
// without either area (hal_flash_map_t), or an area without a pack, changes nothing
void cjk_font_init(const hal_flash_t *flash);
#endif	// CONFIG_LANG_ZH

#endif
