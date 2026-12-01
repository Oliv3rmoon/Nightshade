# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later
export DEVKITPRO ?= /opt/devkitpro
BUILD_DIR ?= ../../build/wii-diagnostic
DEVKITPPC := $(abspath $(DEVKITPRO)/devkitPPC)
PPC := $(DEVKITPPC)/bin/powerpc-eabi-gcc
LIBOGC := $(abspath $(DEVKITPRO)/libogc)
ELF2DOL ?= $(DEVKITPRO)/tools/bin/elf2dol

.PHONY: all
all: $(BUILD_DIR)/cloud-marker.dol

$(BUILD_DIR)/cloud-marker.dol: $(BUILD_DIR)/cloud-marker.elf
	"$(ELF2DOL)" "$<" "$@"

$(BUILD_DIR)/cloud-marker.elf: cloud_marker.c
	mkdir -p "$(BUILD_DIR)"
	cd "$(DEVKITPPC)/powerpc-eabi/lib" && \
	  "$(PPC)" -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -Wall -Wextra -Werror \
	  -ffunction-sections -fdata-sections -fno-use-linker-plugin \
	  -I "$(LIBOGC)/include" -L "$(LIBOGC)/lib/wii" -L "$(DEVKITPPC)/powerpc-eabi/lib" \
	  -Wl,--gc-sections "$(abspath $<)" -lwiiuse -lbte -logc -lm -o "$(abspath $@)"
