# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
PS3DEV ?= /usr/local/ps3dev
PSL1GHT ?= $(PS3DEV)
BUILD_DIR ?= ../../build/ps3-diagnostic
PPU := $(PS3DEV)/ppu/bin/ppu-gcc
PPU_FLAGS := -O2 -Wall -Wextra -Werror -mhard-float -ffreestanding -fno-stack-protector \
  -nostdlib -I"$(PSL1GHT)/ppu/include" -Wl,--gc-sections

.PHONY: all panel
all: $(BUILD_DIR)/copper-relay.elf
panel: $(BUILD_DIR)/copper-panel.elf

$(BUILD_DIR)/copper-relay.elf: copper_start.S copper_relay.c Makefile
	mkdir -p "$(BUILD_DIR)"
	"$(PPU)" $(PPU_FLAGS) copper_start.S copper_relay.c -o "$@"

$(BUILD_DIR)/copper-panel.elf: copper_start.S copper_panel.c Makefile
	mkdir -p "$(BUILD_DIR)"
	"$(PPU)" $(PPU_FLAGS) copper_start.S copper_panel.c \
	  "$(PS3DEV)/ppu/powerpc64-ps3-elf/lib/lv2-sprx.o" -L"$(PSL1GHT)/ppu/lib" \
	  -lrsx -lgcm_sys -lsysutil -lio -lrt -llv2 -lc -o "$@.tmp"
	"$(PS3DEV)/bin/sprxlinker" "$@.tmp"
	mv "$@.tmp" "$@"
