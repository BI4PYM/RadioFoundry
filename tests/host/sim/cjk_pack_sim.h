// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The packs a CJK build of the simulator carries (docs/spec/cjk-pack.md): a real pack is 800 KB and comes from
// tools/cjkpack.py, so the simulator builds two small ones in RAM and programs them into its SPI flash, which the radio
// then opens through the same path a board does (core/ui/cjk_font.c, cjk_pack_init).
#ifndef SIM_CJK_PACK_SIM_H
#define SIM_CJK_PACK_SIM_H

// Program the packs into the simulated flash and open them. Call once, after the flash exists; a build without the
// Chinese text does nothing, since its input method has no mode to offer
void sim_cjk_packs_install(void);

#endif
