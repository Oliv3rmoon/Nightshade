# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
PS3DEV ?= /usr/local/ps3dev
PSL1GHT ?= $(PS3DEV)
BUILD_DIR ?= ../../build/ps3-diagnostic
PPU := $(PS3DEV)/ppu/bin/ppu-gcc

.PHONY: all
all: $(BUILD_DIR)/copper-relay.elf

$(BUILD_DIR)/copper-relay.elf: copper_start.S copper_relay.c Makefile
	mkdir -p "$(BUILD_DIR)"
	"$(PPU)" -O2 -Wall -Wextra -Werror -mhard-float -ffreestanding -fno-stack-protector \
	  -nostdlib -I"$(PSL1GHT)/ppu/include" -Wl,--gc-sections copper_start.S copper_relay.c -o "$@"
