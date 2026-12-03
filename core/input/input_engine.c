// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Gestures from key masks (docs/ux/information-architecture.md section 2): PRESS on release before the long-press
// threshold, LONG once at the threshold, REPEAT while held after LONG for repeating keys, DOWN / UP for raw-edge keys,
// ENC_STEP (DOWN, value = detents) for the encoder. Several keys may be held at once; each is tracked on its own.
// A DTMF key (input_dtmf_digit) goes to the DTMF callback first; a hold it takes gives no gestures (radio-features.md
// 3.7).
#include <string.h>
#include "config.h"
#include "input/input_engine.h"

void input_engine_init(input_engine_t *e, const keymap_entry_t *keymap, uint8_t keymap_len, uint32_t now_ms)
{
	memset(e, 0, sizeof(*e));
	e->keymap = keymap;
	e->keymap_len = keymap_len > INPUT_KEYS_MAX ? INPUT_KEYS_MAX : keymap_len;
	e->last_activity_ms = now_ms;
}

void input_engine_set_timing(input_engine_t *e, uint16_t long_ms, uint16_t repeat_ms)
{
	e->long_ms = long_ms;
	e->repeat_ms = repeat_ms;
}

void input_engine_set_dtmf(input_engine_t *e, input_dtmf_t cb, void *ctx)
{
	e->dtmf = cb;
	e->dtmf_ctx = ctx;
}

#if CONFIG_IME_PAGE_KEYS
void input_engine_set_page_keys(input_engine_t *e, uint8_t up_bit, uint8_t down_bit)
{
	e->page_bits[0] = up_bit;
	e->page_bits[1] = down_bit;
}

void input_engine_set_paging(input_engine_t *e, bool on)
{
	e->paging = on;
}
#endif

#if CONFIG_IME_PAGE_KEYS
// The action a key's press sends: the two keys board.ime_page_bits names page a text field's candidates while one is
// up (docs/spec/ui.md 3.2), and their long press is left alone, so a hold function on such a key still runs
static uint8_t page_press(const input_engine_t *e, const keymap_entry_t *m, uint8_t action, uint8_t gesture)
{
	uint8_t page;

	if (!e->paging || m == NULL || m->bit == 0) {
		return action;
	}
	if (m->bit == e->page_bits[0]) {
		page = ACT_IME_PAGE_UP;
	} else if (m->bit == e->page_bits[1]) {
		page = ACT_IME_PAGE_DOWN;
	} else {
		return action;
	}
	if (gesture == GESTURE_PRESS) {
		return page;
	}
	if (gesture == GESTURE_DOWN && m->raw_edges) {
		return page;		// a raw-edge key has no PRESS: its down is the press
	}
	if (gesture == GESTURE_UP && m->raw_edges) {
		return ACT_NONE;	// and its release went with the page action the down sent
	}
	return action;			// LONG and REPEAT keep the assigned function
}
#endif

#if CONFIG_IME_PAGE_KEYS
static void send(input_engine_t *e, input_emit_t emit, void *ctx, const keymap_entry_t *m, uint8_t action,
		 uint8_t gesture, int8_t value)
{
	action = page_press(e, m, action, gesture);
	if (action == ACT_NONE) {
		return;
	}
	input_event_t ev = { .action = action, .gesture = gesture, .value = value };
	emit(&ev, ctx);
}
// The same call at every site, with what the page keys need: a build without them keeps the old signature, so its
// code is what it was
#define SEND(emit, ctx, m, action, gesture, value) send(e, emit, ctx, m, action, gesture, value)
#else
static void send(input_emit_t emit, void *ctx, uint8_t action, uint8_t gesture, int8_t value)
{
	if (action == ACT_NONE) {
		return;
	}
	input_event_t ev = { .action = action, .gesture = gesture, .value = value };
	emit(&ev, ctx);
}
#define SEND(emit, ctx, m, action, gesture, value) send(emit, ctx, action, gesture, value)
#endif

void input_engine_step(input_engine_t *e, uint32_t raw, int8_t enc, uint32_t now_ms, input_emit_t emit, void *ctx)
{
	if (!e->started) {
		e->started = true;
		e->raw_prev = raw;
		e->held = 0;
		e->ignore = raw;
	}
	uint32_t stable = ~(raw ^ e->raw_prev);
	e->raw_prev = raw;
	uint32_t held = (e->held & ~stable) | (raw & stable);
	e->ignore &= held;		// a start-up key counts again once it has been released
	if (held != e->held || held != 0 || enc != 0) {
		e->last_activity_ms = now_ms;
	}
	e->held = held;
	held &= ~e->ignore;
	uint32_t long_ms = e->long_ms != 0 ? e->long_ms : INPUT_LONG_MS;
	uint32_t repeat_ms = e->repeat_ms != 0 ? e->repeat_ms : INPUT_REPEAT_MS;

	for (uint8_t i = 0; i < e->keymap_len; i++) {
		const keymap_entry_t *m = &e->keymap[i];
		input_key_t *k = &e->keys[i];
		bool down = m->bit < 32 && (held & (1u << m->bit)) != 0;

		if (down && !k->down) {
			k->down = true;
			k->long_done = false;
			k->t_down = now_ms;
			char digit = e->dtmf != NULL ? input_dtmf_digit(m) : 0;
			k->dtmf = digit != 0 && e->dtmf(digit, true, e->dtmf_ctx);
			if (m->raw_edges) {
				SEND(emit, ctx, m, m->short_action, GESTURE_DOWN, 0);
			}
		} else if (k->dtmf) {
			// A DTMF hold: only its end, to the same callback (it took the down, so it is still set)
			if (!down) {
				k->down = false;
				k->dtmf = false;
				if (e->dtmf != NULL) {
					e->dtmf(input_dtmf_digit(m), false, e->dtmf_ctx);
				}
			}
		} else if (!down && k->down) {
			k->down = false;
			if (m->raw_edges) {
				// value 1: the key's long press ran before this release (a monitor key with a hold function)
				SEND(emit, ctx, m, m->short_action, GESTURE_UP, k->long_done ? 1 : 0);
			} else if (!k->long_done) {
				SEND(emit, ctx, m, m->short_action, GESTURE_PRESS, 0);
			}
		} else if (down && (!m->raw_edges || m->long_action != m->short_action)) {
			// A raw-edge key whose long action differs (a monitor key with a hold function, keyassign.c) gets its
			// long press too, marked with value 1, never repeated
			if (!k->long_done) {
				if (now_ms - k->t_down >= input_long_threshold(m->long_action, long_ms)) {
					k->long_done = true;
					k->t_next = now_ms + repeat_ms;
					SEND(emit, ctx, m, m->long_action, GESTURE_LONG, m->raw_edges ? 1 : 0);
				}
			} else if (m->repeat && !m->raw_edges && (int32_t)(now_ms - k->t_next) >= 0) {
				k->t_next += repeat_ms;
				if ((int32_t)(now_ms - k->t_next) >= 0) {	// fell behind: no burst of repeats
					k->t_next = now_ms + repeat_ms;
				}
				SEND(emit, ctx, m, m->long_action, GESTURE_REPEAT, 0);
			}
		}
	}

	if (enc != 0) {
		SEND(emit, ctx, NULL, ACT_ENC_STEP, GESTURE_DOWN, enc);
	}
}
