# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
export DEVKITPRO ?= /opt/devkitpro
BUILD_DIR ?= ../../build/wiiu-diagnostic
WUT := $(DEVKITPRO)/wut
PPC := $(DEVKITPRO)/devkitPPC/bin/powerpc-eabi-gcc

.PHONY: all
all: $(BUILD_DIR)/prism-crossing.rpx $(BUILD_DIR)/prism-crossing.wuhb

$(BUILD_DIR)/prism-crossing.wuhb: $(BUILD_DIR)/prism-crossing.rpx
	"$(DEVKITPRO)/tools/bin/wuhbtool" "$<" "$@" --name "Prism Crossing" --short-name "Prism"

$(BUILD_DIR)/prism-crossing.rpx: $(BUILD_DIR)/prism-crossing.elf
	"$(DEVKITPRO)/tools/bin/elf2rpl" "$<" "$@"

$(BUILD_DIR)/prism-crossing.elf: prism_crossing.c
	mkdir -p "$(BUILD_DIR)"
	"$(PPC)" -std=c17 -DESPRESSO -mcpu=750 -meabi -mhard-float -O2 \
	  -ffunction-sections -fdata-sections -Wall -Wextra -Werror -I "$(WUT)/include" \
	  -specs="$(WUT)/share/wut.specs" "$<" -L "$(WUT)/lib" -lwut -o "$@"
