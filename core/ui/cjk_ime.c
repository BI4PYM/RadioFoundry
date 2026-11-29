// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The Chinese input method's engine: digits in, candidates and words out (docs/spec/ui.md 3.3, cjk-pack.md 3). The
// syllable is the longest one the digits can still be a prefix of, which is what makes typing past a syllable's end
// move on to the next one instead of refusing the digit.
#include <string.h>

#include "config.h"

#if CONFIG_LANG_ZH

#include "ui/cjk_ime.h"

// The weight each of the row's word cells was picked for, beside the indices: the rescan keeps the heaviest four
static uint8_t s_word_weight[CJK_IME_WORDS];

static void rescan(cjk_ime_t *ime)
{
	cjk_pack_syl_t syl;
	uint32_t index;

	ime->syl = 0;
	ime->cand_count = 0;
	ime->word_count = 0;
	memset(s_word_weight, 0, sizeof s_word_weight);
	ime->focus = 0;
	ime->viable = false;
	ime->first = 0;
	ime->sym[0] = '\0';
	if (ime->len == 0u)
		return;
	if (ime->cands != NULL)
		ime->viable = cjk_pack_syl_viable(ime->cands, ime->digits, ime->len);
	ime->span_first = 0;
	ime->span_count = 0;
	if (ime->cands != NULL && cjk_pack_syl_longest(ime->cands, ime->digits, ime->len, &index)) {
		// The digits may mean more than one syllable: the run is kept so the screen can offer the choice
		uint32_t first = 0, count = 0;

		if (cjk_pack_syl_span(ime->cands, ime->digits, ime->len, &first, &count) && count > 0u) {
			ime->span_first = (uint16_t)first;
			ime->span_count = (uint16_t)count;
		} else {
			ime->span_first = (uint16_t)index;
			ime->span_count = 1;
		}
		if (ime->span_at >= ime->span_count)
			ime->span_at = 0;
		index = ime->span_first + ime->span_at;
	}
	if (ime->cands != NULL && ime->span_count > 0u && cjk_pack_syl(ime->cands, index, &syl)) {
		ime->syl = syl.digits;		// the digits the syllable took
		ime->cand_count = syl.count > 255u ? 255u : (uint8_t)syl.count;
		// The search is the expensive part (six binary searches of flash reads at worst), so the row keeps what it
		// found: drawing eight candidates would otherwise repeat it eight times a frame
		ime->first = syl.first;
		memcpy(ime->sym, syl.sym, sizeof ime->sym);
	}
	// A word needs two syllables: with one typed, the candidate row is the whole panel. The run the digits match is
	// walked a bounded way so the learned pairs can come first: a word the operator committed often outranks the pack's
	// order, and the scan stays cheap because it happens once a keystroke, not once a frame (docs/spec/cjk-pack.md 7)
	if (ime->words != NULL && ime->len > ime->syl && cjk_pack_word_find(ime->words, ime->digits, ime->len, &index)) {
		char key[9];
		uint16_t chars[6];
		uint8_t n;
		uint8_t count = 0;

		for (uint32_t i = index; i < cjk_pack_word_count(ime->words) && count < CJK_IME_WORD_SCAN; i++) {
			if (!cjk_pack_word(ime->words, i, key, chars, &n) || strncmp(key, ime->digits, ime->len) != 0)
				break;
			if (n < 2u)		// a one character "word" is the candidate row's job
				continue;
			uint8_t weight = n >= 2u ? cjk_pack_learn_weight(chars[0], chars[1]) : 0u;
			uint8_t at = 0;

			// Where it goes: after the words that are at least as heavy, so an unlearned run keeps its order
			while (at < ime->word_count && s_word_weight[at] >= weight)
				at++;
			if (at >= CJK_IME_WORDS)
				continue;	// lighter than all four the row holds
			for (uint8_t k = (uint8_t)(ime->word_count < CJK_IME_WORDS ? ime->word_count : CJK_IME_WORDS - 1u);
			     k > at; k--) {
				ime->word_index[k] = ime->word_index[k - 1u];
				s_word_weight[k] = s_word_weight[k - 1u];
			}
			ime->word_index[at] = i;
			s_word_weight[at] = weight;
			if (ime->word_count < CJK_IME_WORDS)
				ime->word_count++;
		}
	}
}

void cjk_ime_init(cjk_ime_t *ime, const cjk_pack_t *pack_a, const cjk_pack_t *pack_b)
{
	memset(ime, 0, sizeof(*ime));
	ime->cands = pack_a;
	ime->words = pack_b;
}

bool cjk_ime_type(cjk_ime_t *ime, char digit)
{
	cjk_ime_t before = *ime;

	if (digit < '2' || digit > '9')
		return false;			// 0 and 1 keep their own meaning (a space and punctuation)
	if (ime->len == CJK_IME_DIGITS) {	// the oldest digit goes, the rest move down
		memmove(ime->digits, ime->digits + 1, CJK_IME_DIGITS - 1u);
		ime->len--;
	}
	ime->digits[ime->len++] = digit;
	ime->span_at = 0;		// the digits changed: the choice starts over at the first syllable they mean
	rescan(ime);
	// A digit that leaves nothing matched is refused: the buffer goes back as it was and the caller ignores the key
	if (ime->cand_count == 0u && ime->word_count == 0u && !ime->viable) {
		*ime = before;
		return false;
	}
	return true;
}

bool cjk_ime_erase(cjk_ime_t *ime)
{
	if (ime->len == 0u)
		return false;
	ime->len--;
	ime->span_at = 0;
	rescan(ime);
	return true;
}

unsigned cjk_ime_candidate_count(const cjk_ime_t *ime)
{
	return ime->cand_count;
}

bool cjk_ime_candidate(const cjk_ime_t *ime, unsigned index, uint32_t *cp)
{
	if (ime->cands == NULL || index >= ime->cand_count)
		return false;
	return cjk_pack_candidate(ime->cands, (uint32_t)ime->first + index, cp);
}

unsigned cjk_ime_word_count(const cjk_ime_t *ime)
{
	return ime->word_count;
}

// The words the rows show, in the order rescan() ranked them (the learned pairs first): the index is the cell, not the
// pack entry, so a redraw is one read
static bool word_at(const cjk_ime_t *ime, unsigned index, char key[9], uint16_t *chars, uint8_t *nchars)
{
	if (ime->words == NULL || index >= ime->word_count)
		return false;
	return cjk_pack_word(ime->words, ime->word_index[index], key, chars, nchars);
}

bool cjk_ime_word(const cjk_ime_t *ime, unsigned index, uint16_t chars[4], uint8_t *nchars)
{
	char key[9];
	uint16_t tmp[6];
	uint8_t n;

	if (!word_at(ime, index, key, tmp, &n) || n > 4u)		// the row draws at most four characters
		return false;
	memcpy(chars, tmp, n * sizeof tmp[0]);
	*nchars = n;
	return true;
}

bool cjk_ime_syllable_text(const cjk_ime_t *ime, char out[8])
{
	if (ime->cands == NULL || ime->cand_count == 0u)
		return false;
	memcpy(out, ime->sym, sizeof ime->sym);
	out[sizeof ime->sym - 1u] = '\0';
	return true;
}

unsigned cjk_ime_syl_choices(const cjk_ime_t *ime)
{
	return ime == NULL ? 0u : ime->span_count;
}

bool cjk_ime_syl_choice_text(const cjk_ime_t *ime, unsigned index, char out[8])
{
	cjk_pack_syl_t syl;

	if (ime == NULL || out == NULL || ime->cands == NULL || index >= ime->span_count ||
	    !cjk_pack_syl(ime->cands, ime->span_first + index, &syl))
		return false;
	memcpy(out, syl.sym, sizeof syl.sym);
	return true;
}

bool cjk_ime_syl_choose(cjk_ime_t *ime, int delta)
{
	if (ime == NULL || ime->span_count <= 1u || delta == 0)
		return false;
	int at = (int)ime->span_at + delta;
	at %= (int)ime->span_count;
	if (at < 0)
		at += (int)ime->span_count;
	ime->span_at = (uint8_t)at;
	rescan(ime);
	return true;
}

bool cjk_ime_focus(cjk_ime_t *ime, int delta)
{
	if (ime->cand_count == 0u)
		return false;
	int n = (int)ime->cand_count;
	int f = ((int)ime->focus + delta) % n;
	if (f < 0)
		f += n;
	ime->focus = (uint8_t)f;
	return true;
}

uint32_t cjk_ime_commit(cjk_ime_t *ime, int index)
{
	uint32_t cp = 0;

	if (ime->cand_count == 0u)
		return 0;
	if (index >= 0 && index < (int)ime->cand_count)
		ime->focus = (uint8_t)index;
	if (!cjk_ime_candidate(ime, ime->focus, &cp))
		return 0;
	// Continuing with the digits the syllable did not take: a name is typed without starting again each character
	uint8_t took = ime->syl;
	if (took > ime->len)
		took = ime->len;
	memmove(ime->digits, ime->digits + took, (size_t)(ime->len - took));
	ime->len = (uint8_t)(ime->len - took);
	rescan(ime);
	return cp;
}

unsigned cjk_ime_commit_word(cjk_ime_t *ime, unsigned index, uint16_t out[4])
{
	char key[9];
	uint16_t chars[6];
	uint8_t n;

	if (!word_at(ime, index, key, chars, &n) || n > 4u)
		return 0;
	memcpy(out, chars, n * sizeof chars[0]);
	// What the operator committed ranks up next time (docs/spec/cjk-pack.md 7): the table holds pairs, so a three
	// character word teaches its first two
	cjk_pack_learn_note(chars[0], chars[1]);
	ime->len = 0;			// a word is the whole match: nothing of it is left to type
	rescan(ime);
	return n;
}

#endif	// CONFIG_LANG_ZH
