// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The learning table the radio rewrites (docs/spec/cjk-pack.md 7): the pairs an operator committed, heaviest first, in
// the erase unit pack B's area ends with. It is the only thing the radio writes in either pack, and a unit that does
// not verify reads as an empty table rather than an error.
//
//   make -C tests/host cjkLearnTest && ./tests/host/cjkLearnTest
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ui/cjk_pack.h"

static int failures;

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

// A unit of flash: the test writes into it and the pack reads out of it
#define UNIT	4096u
static uint8_t sector[UNIT];

static bool read_unit(void *ctx, uint32_t off, void *dst, uint32_t len)
{
	(void)ctx;
	if (off > sizeof sector || len > sizeof sector - off)
		return false;
	memcpy(dst, &sector[off], len);
	return true;
}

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

static uint16_t get16(const uint8_t *p)
{
	return (uint16_t)(p[0] | (p[1] << 8));
}

// A unit as the radio would have left it: a header over the given entries
static void write_unit(uint16_t n)
{
	uint32_t crc = cjk_pack_crc32(0, &sector[CJK_PACK_LEARN_HEADER], (uint32_t)n * CJK_PACK_LEARN_ENTRY);

	put32(&sector[0], CJK_PACK_LEARN_MAGIC);
	put16(&sector[4], 3);
	put16(&sector[6], n);
	put32(&sector[8], crc);
}

// One entry into the unit, at index i
static void entry(uint16_t i, uint16_t a, uint16_t b, uint8_t w)
{
	uint8_t *e = &sector[CJK_PACK_LEARN_HEADER + (uint32_t)i * CJK_PACK_LEARN_ENTRY];

	put16(e, a);
	put16(&e[2], b);
	e[4] = w;
}

int main(void)
{
	// An erased unit is an empty table, not an error
	memset(sector, 0xFF, sizeof sector);
	cjk_pack_learn_open(read_unit, NULL, sizeof sector);
	CHECK(cjk_pack_learn_weight(0x4F60, 0x597D) == 0);
	CHECK(!cjk_pack_learn_export(sector, sizeof sector));		// nothing changed, so nothing to write

	// A committed pair is learned once, then heavier
	cjk_pack_learn_note(0x4F60, 0x597D);				// 你好
	CHECK(cjk_pack_learn_weight(0x4F60, 0x597D) == 1);
	cjk_pack_learn_note(0x4F60, 0x597D);
	CHECK(cjk_pack_learn_weight(0x4F60, 0x597D) == 2);
	CHECK(cjk_pack_learn_weight(0x597D, 0x4F60) == 0);		// the order of the pair is part of what it is

	// What it hands back is a unit the reader takes, and the header says what it holds
	uint8_t unit[UNIT];
	CHECK(cjk_pack_learn_export(unit, sizeof unit));
	CHECK(get16(&unit[6]) == 1);
	CHECK(get16(&unit[CJK_PACK_LEARN_HEADER]) == 0x4F60);
	CHECK(get16(&unit[CJK_PACK_LEARN_HEADER + 2]) == 0x597D);
	CHECK(unit[CJK_PACK_LEARN_HEADER + 4] == 2);
	CHECK(unit[UNIT - 1] == 0xFF);					// the rest of the unit stays erased
	cjk_pack_learn_saved(0u);
	CHECK(!cjk_pack_learn_export(unit, sizeof unit));		// saved: no second erase for the same table

	// Read back: the same weight, and the sequence number moved on
	memcpy(sector, unit, sizeof sector);
	cjk_pack_learn_open(read_unit, NULL, sizeof sector);
	CHECK(cjk_pack_learn_weight(0x4F60, 0x597D) == 2);

	// Heaviest first: the new pair goes behind the one with two, in front of the ones with one
	cjk_pack_learn_note(0x4E2D, 0x6587);				// 中文, weight 1
	cjk_pack_learn_note(0x4E2D, 0x6587);
	cjk_pack_learn_note(0x4E2D, 0x6587);				// weight 3
	CHECK(cjk_pack_learn_export(unit, sizeof unit));
	CHECK(get16(&unit[6]) == 2);
	CHECK(get16(&unit[CJK_PACK_LEARN_HEADER]) == 0x4E2D);		// the heavier pair is first
	CHECK(get16(&unit[CJK_PACK_LEARN_HEADER + 2]) == 0x6587);
	CHECK(get16(&unit[CJK_PACK_LEARN_HEADER + CJK_PACK_LEARN_ENTRY]) == 0x4F60);	// then the one with two

	// A unit whose CRC does not cover its entries is no table at all
	memcpy(sector, unit, sizeof sector);
	sector[CJK_PACK_LEARN_HEADER + 4] ^= 0xFF;			// the first entry's weight
	cjk_pack_learn_open(read_unit, NULL, sizeof sector);
	CHECK(cjk_pack_learn_weight(0x4F60, 0x597D) == 0);
	CHECK(cjk_pack_learn_weight(0x4E2D, 0x6587) == 0);

	// A header whose count runs past the unit is refused too
	memset(sector, 0xFF, sizeof sector);
	put32(&sector[0], CJK_PACK_LEARN_MAGIC);
	put16(&sector[6], CJK_PACK_LEARN_ENTRIES + 1u);
	write_unit(CJK_PACK_LEARN_ENTRIES + 1u);			// the CRC of a table that cannot fit
	cjk_pack_learn_open(read_unit, NULL, sizeof sector);
	CHECK(cjk_pack_learn_weight(0x4F60, 0x597D) == 0);

	// The batch: a save erases the unit, so pairs wait for eight of them or ten minutes, whichever comes first
	memset(sector, 0xFF, sizeof sector);
	cjk_pack_learn_open(read_unit, NULL, sizeof sector);
	CHECK(!cjk_pack_learn_save_due(0u));				// nothing learned: no erase at all
	cjk_pack_learn_note(0x4F60, 0x597D);
	CHECK(cjk_pack_learn_save_due(1000u));				// the first table goes out at once
	cjk_pack_learn_saved(1000u);
	cjk_pack_learn_note(0x4E2D, 0x6587);
	CHECK(!cjk_pack_learn_save_due(2000u));				// one pair is not worth an erase
	for (uint8_t i = 1; i < 8; i++)
		cjk_pack_learn_note((uint16_t)(0x4E00u + i), 0x4E2Du);
	CHECK(cjk_pack_learn_save_due(3000u));				// eight of them are
	cjk_pack_learn_saved(3000u);
	cjk_pack_learn_note(0x9000, 0x9001);
	CHECK(!cjk_pack_learn_save_due(3000u + 600000u - 1u));
	CHECK(cjk_pack_learn_save_due(3000u + 600000u));		// ten minutes later: the interval

	// A full unit keeps the heaviest and drops what a new pair pushes out; nothing is learned past 512
	memset(sector, 0xFF, sizeof sector);
	for (uint16_t i = 0; i < CJK_PACK_LEARN_ENTRIES; i++)
		entry(i, (uint16_t)(0x4E00u + i), 0x4E2Du, (uint8_t)(i == 0 ? 255 : 1));	// the first is the heaviest
	write_unit(CJK_PACK_LEARN_ENTRIES);
	cjk_pack_learn_open(read_unit, NULL, sizeof sector);
	CHECK(cjk_pack_learn_weight(0x4E00, 0x4E2D) == 255);
	cjk_pack_learn_note(0x9000, 0x9001);				// a pair that is not there, at weight 1
	CHECK(cjk_pack_learn_weight(0x9000, 0x9001) == 1);
	CHECK(cjk_pack_learn_weight(0x4E00, 0x4E2D) == 255);		// the heaviest stays
	CHECK(cjk_pack_learn_weight((uint16_t)(0x4E00u + CJK_PACK_LEARN_ENTRIES - 1u), 0x4E2D) == 0);	// the last went

	printf(failures ? "# cjkLearnTest FAILED (%d)\n" : "# cjkLearnTest PASSED\n", failures);
	return failures ? 1 : 0;
}
