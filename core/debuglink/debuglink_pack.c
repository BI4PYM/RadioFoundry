// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// PACK (docs/spec/debuglink.md 3.31): the data flash areas the CJK packs live in, so a host can install them
// (docs/spec/cjk-pack.md 8). The data flash is behind the MCU, which is why this exists: no other route the host has
// reaches it. Off with the Chinese text the packs serve.
#include <string.h>

#include "config.h"

#if CONFIG_LANG_ZH

#include "board.h"
#include "debuglink/debuglink.h"
#include "debuglink/debuglink_proto.h"
#include "storage/storage.h"
#include "ui/cjk_pack.h"

// The reply and request helpers every command module keeps its own copy of (debuglink.c, debuglink_air.c)
static size_t status_only(uint8_t *out, uint8_t st)
{
	out[0] = st;
	return 1;
}

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t get16(const uint8_t *p)
{
	return (uint16_t)(p[0] | (p[1] << 8));
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

#define PACK_OP_INFO	0u
#define PACK_OP_READ	1u
#define PACK_OP_ERASE	2u
#define PACK_OP_WRITE	3u
#define PACK_OP_CRC	4u

#define PACK_READ_MAX	1000u			// the reply payload's room: DL_REPLY_MAX less the status and the address
#define PACK_WRITE_MAX	(DL_REQ_MAX - 5u)	// the request payload's room, less the operation and the address
#define PACK_ERASE_MAX	16u			// units per request: sixteen erases is 0.5 s at most, so the link stays alive

// Inside the pack areas and nowhere else: a wrong address writes the codeplug or the calibration
static bool pack_area_ok(uint32_t addr, uint32_t len)
{
	const hal_flash_map_t *m = storage_map();

	if (m == NULL || board.flash == NULL)
		return false;
	if (m->cjk_size != 0u && addr >= m->cjk_addr && len <= m->cjk_size && addr - m->cjk_addr <= m->cjk_size - len)
		return true;
	if (m->ime_size != 0u && addr >= m->ime_addr && len <= m->ime_size && addr - m->ime_addr <= m->ime_size - len)
		return true;
	if (m->aux_size != 0u && addr >= m->aux_addr && len <= m->aux_size && addr - m->aux_addr <= m->aux_size - len)
		return true;		// the GBK reverse table's own area (cjk-pack.md 9)
	return false;
}

static size_t pack_info(uint8_t *out, size_t cap)
{
	const hal_flash_map_t *m = storage_map();

	if (cap < 25u)
		return status_only(out, DL_ST_UNAVAILABLE);
	out[0] = DL_ST_OK;
	put32(out + 1, m->cjk_addr);
	put32(out + 5, m->cjk_size);
	put32(out + 9, m->ime_addr);
	put32(out + 13, m->ime_size);
	put32(out + 17, m->aux_addr);
	put32(out + 21, m->aux_size);
	return 25;
}

static size_t pack_read(const uint8_t *req, uint16_t len, uint8_t *out, size_t cap)
{
	if (len != 7)
		return status_only(out, DL_ST_BAD_ARG);
	uint32_t addr = get32(req + 1);
	uint32_t n = get16(req + 5);
	if (n == 0u || n > PACK_READ_MAX || 5u + n > cap)
		return status_only(out, DL_ST_BAD_ARG);
	if (!pack_area_ok(addr, n))
		return status_only(out, DL_ST_REFUSED);
	storage_lock();
	bool ok = board.flash->read(addr, out + 5, n);
	storage_unlock();
	if (!ok)
		return status_only(out, DL_ST_UNAVAILABLE);
	out[0] = DL_ST_OK;
	put32(out + 1, addr);
	return 5u + n;
}

static size_t pack_erase(const uint8_t *req, uint16_t len, uint8_t *out)
{
	if (len != 6)
		return status_only(out, DL_ST_BAD_ARG);
	uint32_t addr = get32(req + 1);
	uint8_t units = req[5];
	if (units == 0u || units > PACK_ERASE_MAX)
		return status_only(out, DL_ST_BAD_ARG);
	if (!pack_area_ok(addr, (uint32_t)units * 4096u) || (addr & 4095u) != 0u)
		return status_only(out, DL_ST_REFUSED);
	storage_lock();
	for (uint8_t i = 0; i < units; i++) {
		if (!board.flash->erase(addr + (uint32_t)i * 4096u)) {
			storage_unlock();
			return status_only(out, DL_ST_UNAVAILABLE);
		}
	}
	storage_unlock();
	return status_only(out, DL_ST_OK);
}

static size_t pack_write(const uint8_t *req, uint16_t len, uint8_t *out)
{
	if (len < 6 || len > 1u + 4u + PACK_WRITE_MAX)	// the payload is the operation, the address and the data
		return status_only(out, DL_ST_BAD_ARG);
	uint32_t addr = get32(req + 1);
	uint32_t n = (uint32_t)len - 5u;
	if (!pack_area_ok(addr, n) || ((addr & 4095u) + n) > 4096u)
		return status_only(out, DL_ST_REFUSED);	// one unit at a time: a write never spans an erase boundary
	storage_lock();
	bool ok = board.flash->write(addr, req + 5, n);
	storage_unlock();
	return status_only(out, ok ? DL_ST_OK : DL_ST_UNAVAILABLE);
}

// The CRC-32 of a range, read back in chunks and never off the bus at once: the host compares it with the one it
// computed over the file, which is cheaper than reading 768 KB back
static size_t pack_crc(const uint8_t *req, uint16_t len, uint8_t *out)
{
	if (len != 9)
		return status_only(out, DL_ST_BAD_ARG);
	uint32_t addr = get32(req + 1);
	uint32_t n = get32(req + 5);
	if (!pack_area_ok(addr, n))
		return status_only(out, DL_ST_REFUSED);
	uint8_t chunk[64];
	uint32_t crc = 0, done = 0;
	storage_lock();
	while (done < n) {
		uint32_t take = n - done > sizeof chunk ? sizeof chunk : n - done;
		if (!board.flash->read(addr + done, chunk, take)) {
			storage_unlock();
			return status_only(out, DL_ST_UNAVAILABLE);
		}
		crc = cjk_pack_crc32(crc, chunk, take);
		done += take;
	}
	storage_unlock();
	out[0] = DL_ST_OK;
	put32(out + 1, crc);
	return 5;
}

size_t debuglink_cmd_pack(const uint8_t *req, uint16_t len, uint8_t *out, size_t cap)
{
	const hal_flash_map_t *m = storage_map();

	if (len < 1)
		return status_only(out, DL_ST_BAD_ARG);
	if (m == NULL || board.flash == NULL || (m->cjk_size == 0u && m->ime_size == 0u))
		return status_only(out, DL_ST_UNAVAILABLE);
	switch (req[0]) {
	case PACK_OP_INFO:
		return pack_info(out, cap);
	case PACK_OP_READ:
		return pack_read(req, len, out, cap);
	case PACK_OP_ERASE:
		return pack_erase(req, len, out);
	case PACK_OP_WRITE:
		return pack_write(req, len, out);
	case PACK_OP_CRC:
		return pack_crc(req, len, out);
	default:
		return status_only(out, DL_ST_BAD_ARG);
	}
}

#endif	// CONFIG_LANG_ZH
