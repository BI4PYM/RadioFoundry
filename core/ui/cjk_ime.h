// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The Chinese input method's engine (docs/spec/ui.md 3.3): the digits typed, the syllable they make, its candidates and
// the words that start with them. It draws nothing and calls no pack of its own: the screen above it asks what to show
// and tells it what was chosen, so the host tests run it without a display.
#ifndef UI_CJK_IME_H
#define UI_CJK_IME_H

#include <stdint.h>
#include <stdbool.h>

#include "config.h"

#if CONFIG_LANG_ZH

#include "ui/cjk_pack.h"

#define CJK_IME_DIGITS	24u		// syllables typed at once; past this the first digit is dropped
#define CJK_IME_WORDS	4u		// word cells a row holds: four short or three longer
#define CJK_IME_WORD_SCAN	24u		// how far into a syllable pair's words the rescan looks for a learned one

typedef struct {
	const cjk_pack_t *cands;	// pack A: the syllables and their candidates
	const cjk_pack_t *words;	// pack B: the word list, may be NULL
	char digits[CJK_IME_DIGITS];
	uint8_t len;			// digits typed
	uint8_t syl;			// how many of them the matched syllable took
	uint8_t cand_count;		// candidates the syllable has (0: none matched)
	uint8_t word_count;		// words whose key starts with the digits (0: the row is hidden)
	uint8_t focus;			// the candidate the screen highlights
	bool viable;			// the digits can still become a syllable (no candidate row yet)
	uint16_t first;			// the matched syllable's first candidate, kept so a redraw costs no search
	char sym[7];			// its letters, kept for the same reason
	uint16_t span_first;		// the run of syllables the digits mean (more than one: a choice to offer)
	uint16_t span_count;
	uint8_t span_at;		// which syllable of that run the candidates are from
	uint32_t word_index[CJK_IME_WORDS];	// the words the row shows, in the order it shows them: the learned ones
						// first (docs/spec/cjk-pack.md 7), the rest as the pack has them
} cjk_ime_t;

// A pack that is not open (a radio without the data flash) is fine: nothing matches and the screen draws only the
// characters it typed, which is what a build with no Chinese does anyway
void cjk_ime_init(cjk_ime_t *ime, const cjk_pack_t *pack_a, const cjk_pack_t *pack_b);

// A digit (2 to 9), or false when it cannot start or extend a syllable and the caller should ignore it
bool cjk_ime_type(cjk_ime_t *ime, char digit);

// One digit back; false when there was none, so the caller can let Back leave the field
bool cjk_ime_erase(cjk_ime_t *ime);

// What the screen draws
unsigned cjk_ime_candidate_count(const cjk_ime_t *ime);
bool cjk_ime_candidate(const cjk_ime_t *ime, unsigned index, uint32_t *cp);
unsigned cjk_ime_word_count(const cjk_ime_t *ime);
bool cjk_ime_word(const cjk_ime_t *ime, unsigned index, uint16_t chars[4], uint8_t *nchars);

// The syllable's letters, for the line that says what was typed ("zhong"): false when none matched
bool cjk_ime_syllable_text(const cjk_ime_t *ime, char out[8]);

// How many syllables these digits mean: more than one is a choice the screen offers ("64" is mi and ni,
// docs/spec/ui.md 3.3)
unsigned cjk_ime_syl_choices(const cjk_ime_t *ime);

// The letters of the choice at index, for the line that shows them
bool cjk_ime_syl_choice_text(const cjk_ime_t *ime, unsigned index, char out[8]);

// Choose another of them, wrapping: the candidate row follows. False when there is only one
bool cjk_ime_syl_choose(cjk_ime_t *ime, int delta);

// Move the highlight, wrapping: true when it moved
bool cjk_ime_focus(cjk_ime_t *ime, int delta);

// Commit the candidate at index (or the one in focus when index is negative). The digits the syllable took are dropped and
// what is left is matched again, so typing continues without starting over (docs/spec/ui.md 3.3). Returns the character,
// or 0 when there is nothing to commit
uint32_t cjk_ime_commit(cjk_ime_t *ime, int index);

// Commit the word at index: its characters go out in order and all the typed digits are dropped, since a word is the
// whole match. Returns how many characters it holds, or 0 when there is nothing to commit
unsigned cjk_ime_commit_word(cjk_ime_t *ime, unsigned index, uint16_t out[4]);

#endif	// CONFIG_LANG_ZH

#endif
