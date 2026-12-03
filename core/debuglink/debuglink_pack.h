// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// PACK (docs/spec/debuglink.md 3.31): info, read, erase, write and CRC of the data flash areas the CJK packs live in.
// Built with CONFIG_LANG_ZH, the feature the packs serve.
#ifndef DEBUGLINK_PACK_H
#define DEBUGLINK_PACK_H

#include <stdint.h>
#include <stddef.h>

size_t debuglink_cmd_pack(const uint8_t *req, uint16_t len, uint8_t *out, size_t cap);

#endif