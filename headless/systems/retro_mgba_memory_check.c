// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Host check for mGBA's POSIX memory functions as the PS5 build compiles them. Built by
// tools/check-retro-mgba-config.py with -D__PROSPERO__ against mGBA's own
// src/platform/posix/memory.c, without sanitizers (AddressSanitizer would select the C
// allocator by itself). mmap aborts, so the run proves the PS5 build does not map memory.
#include <mgba-util/memory.h>

#include <sys/mman.h>

#ifndef __PROSPERO__
#error "Build this check with -D__PROSPERO__"
#endif

void* mmap(void* address, size_t size, int protection, int flags, int fd, off_t offset) {
	(void) address;
	(void) protection;
	(void) flags;
	(void) fd;
	(void) offset;
	fprintf(stderr, "FAIL: mGBA mapped %zu bytes of anonymous memory\n", size);
	abort();
}

int munmap(void* address, size_t size) {
	(void) address;
	fprintf(stderr, "FAIL: mGBA unmapped %zu bytes\n", size);
	abort();
}

int main(void) {
	// The largest single request in the libretro core: a GBA cartridge buffer (GBA_SIZE_ROM0).
	const size_t size = 0x02000000;
	unsigned char* memory = anonymousMemoryMap(size);
	if (!memory) {
		puts("FAIL: anonymousMemoryMap returned NULL");
		return 1;
	}
	for (size_t i = 0; i < size; i += 4093) {
		if (memory[i]) {
			puts("FAIL: anonymousMemoryMap returned memory that is not zero-filled");
			return 1;
		}
	}
	if (memory[size - 1]) {
		puts("FAIL: anonymousMemoryMap returned memory that is not zero-filled");
		return 1;
	}
	memory[0] = 1;
	memory[size - 1] = 2;
	mappedMemoryFree(memory, size);
	puts("PASS: mGBA's PS5 memory comes zero-filled from the C allocator, without mmap");
	return 0;
}
