# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# DM-1701 feature defaults (config/features.mk lists them all). 720 KB for code and read-only data: flash sectors 3-9,
# 0x0800C000 to 0x080BFFFF; the codec runs in place in sectors 10 and 11, which the app never links into
# (boards/dm1701/memory.ld, docs/spec/codec-dm1701.md). docs/feature-matrix.md has the image's size
# 160x120 display. The fault trace, the large font and LTO follow the platform (platform/stm32f4/config.mk)
# Safe area: the lens hides about 5 px left and right (bench, 2026-10-09). Top and bottom are 0: the 5 px there were
# dead space on the radio (owner, 2026-10-11). Left and right stay 5 until checked on the radio the same way
CONFIG_DISPLAY_INSET ?= 5
CONFIG_DISPLAY_INSET_TOP ?= 0
CONFIG_DISPLAY_INSET_BOTTOM ?= 0
# APRS receive takes the HR_C6000's FM receive audio from the I2S stream (docs/spec/aprs.md 5.3). The iGate (RF to
# APRS-IS through tools/aprs_gate.py, 1.9 KB) is off by default
CONFIG_APRS_IGATE ?= n
MAXIMAL_VARS := LTO=1
# Left out of tools/ci.sh's maximal configuration: PPP stands in for the USB network adapter on UART-only radios
# (docs/spec/ppp.md), and this one has the adapter; the APRS iGate is off by default (above); French, off by
# default, so that the maximal build keeps satellite tracking and still fits the app region; Chinese, which fits
# only with Spanish off (below), stays out of it so the build keeps Spanish
MAXIMAL_SKIP := NET_PPP APRS_IGATE LANG_FR LANG_ZH LANG_DEFAULT_ZH

# What the radio's hardware can't do, one switch per line with the reason (tools/boards.py checks there is one;
# docs/build-config.md, "Unsupported, not written, unconfirmed"): ci's maximal configuration leaves these off
BOARD_UNSUPPORTED += FONT_XL	# the 160x120 panel is too small for the large font (it is for 240 px and wider)
BOARD_UNSUPPORTED += FONT_BIG	# the 9x18 font is drawn only on panels 220 px and wider; this one is 160x120
CONFIG_AM_RX ?= n
BOARD_UNSUPPORTED += AM_RX	# no air band receiver: the AT1846S is FM only (docs/spec/airband-and-broadcast.md)
CONFIG_BCAST_FM ?= n
BOARD_UNSUPPORTED += BCAST_FM	# no broadcast receiver (docs/spec/airband-and-broadcast.md)
BOARD_UNSUPPORTED += NAND_STORAGE	# the data flash is a 16 MB SPI NOR (docs/spec/hardware-dm1701.md, the overview)
BOARD_UNSUPPORTED += VIBRATE	# no vibration motor (docs/user/23-radios.md, What the DM-1701 lacks)
BOARD_UNSUPPORTED += FAULT_TRACE	# needs a host UART: the host port is USB, and the one UART is the GPS line
# GPS stays on: no module from the factory, but owners fit one on PA10 / PA9 (hardware-dm1701.md 14.2). Detected at run
# time in the background: a radio without one stops listening after 5 s of silence

# Chinese (CONFIG_LANG_ZH, docs/build-config.md): on this radio it is the 12 px cell below, which is the height of the
# 6x12 words, so no display class gives up a row for it and Home keeps its zone line (docs/spec/ui.md 2.5). Off by
# default like on every radio, and the `chinese` CI extra builds it beside the default build
#
# Chinese and Spanish don't both fit the 720 KB app region, and the region ends at 0x080C0000 (memory.ld): a build with
# Chinese on leaves Spanish out, which is why the maximal configuration above also leaves Chinese out: it keeps Spanish.
# docs/feature-matrix.md carries the measured sizes
ifneq ($(filter y,$(CONFIG_LANG_ZH)),)
CONFIG_LANG_ES := n
endif
# The Chinese glyph table in the image (CONFIG_CJK_GLYPHS) does not fit beside the rest: the radio draws from the pack in
# its data flash instead (docs/spec/cjk-pack.md), which carries 20,303 characters where the table carries the 803 its own
# catalog uses. A radio without the pack draws a box for every Chinese character, so installing one writes it
# (docs/user/02-installing.md)
ifneq ($(filter y,$(CONFIG_LANG_ZH)),)
CONFIG_CJK_GLYPHS := n
endif
#
#	make BOARD=dm1701 CONFIG_LANG_ZH=y CONFIG_LANG_DEFAULT_ZH=y
#
# board.toml's "chinese" ci extra builds exactly that, and the conditional above leaves Spanish out of it. The web
# flasher offers Chinese to a browser that asks for it (docs/user/02-installing.md)

# The 12 px Chinese face (Fusion Pixel, docs/spec/cjk-pack.md 8): the cell, its table and the packs
# this radio reads. No other board takes it yet.
CONFIG_CJK_12PX ?= y
# P1 and P2 page a text field's candidates while the row is up (docs/spec/ui.md 3.2): they sit where the thumbs are,
# and this radio has no left / right key for the row. board.c names them; no other board turns this on. It follows the
# Chinese text, which is the only field that has such a row on this radio
CONFIG_IME_PAGE_KEYS ?= $(CONFIG_LANG_ZH)
