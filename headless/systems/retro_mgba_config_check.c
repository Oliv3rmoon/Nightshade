// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Host check for mGBA's configuration-folder code as the PS5 build compiles it. Built by
// tools/check-retro-mgba-config.py with -D__PROSPERO__ against mGBA's own config.c,
// directories.c and configuration sources. getcwd, getenv and every file/folder open
// below abort or are recorded, so the run proves which of them the PS5 build reaches.
#include <mgba/core/config.h>
#include <mgba/core/directories.h>
#include <mgba-util/vfs.h>

#include <signal.h>

#ifndef __PROSPERO__
#error "Build this check with -D__PROSPERO__"
#endif

// The PS5 has no HOME and its getcwd ended the process (Playtendoh's PS5 report). Calls from
// the objects linked into this check resolve to these definitions instead of the C library.
char* getcwd(char* buffer, size_t size) {
#ifdef NIGHTSHADE_ALLOW_GETCWD
	// Lets the unpatched source continue past getcwd, proving getenv is intercepted too.
	if (buffer && size > sizeof("/nightshade-no-such-folder")) {
		strcpy(buffer, "/nightshade-no-such-folder");
		return buffer;
	}
#endif
	(void) buffer;
	(void) size;
	fputs("FAIL: mGBA called getcwd\n", stderr);
	abort();
}

char* getenv(const char* name) {
	fprintf(stderr, "FAIL: mGBA called getenv(\"%s\")\n", name ? name : "(null)");
	abort();
}

const char* const binaryName = "mgba";
const char* const projectName = "mGBA";

static unsigned fileOpens;
static unsigned folderOpens;

// mGBA's VFS entry points used by the configuration code. A real open would mean a
// configuration path was built; record it and report "not found".
struct VFile* VFileOpen(const char* path, int flags) {
	(void) flags;
	++fileOpens;
	fprintf(stderr, "FAIL: mGBA opened file \"%s\"\n", path ? path : "(null)");
	return NULL;
}

struct VDir* VDirOpen(const char* path) {
	++folderOpens;
	fprintf(stderr, "FAIL: mGBA opened folder \"%s\"\n", path ? path : "(null)");
	return NULL;
}

bool VDirCreate(const char* path) {
	++folderOpens;
	fprintf(stderr, "FAIL: mGBA created folder \"%s\"\n", path ? path : "(null)");
	return false;
}

// Path helpers that only run once a configuration path exists; reaching one is a failure.
static void unexpected(const char* name, const char* path) {
	fprintf(stderr, "FAIL: mGBA reached %s(\"%s\")\n", name, path ? path : "(null)");
	abort();
}

struct VDir* VDirOpenArchive(const char* path) {
	unexpected("VDirOpenArchive", path);
	return NULL;
}

struct VFile* VDirFindFirst(struct VDir* dir, bool (*filter)(struct VFile*)) {
	(void) dir;
	(void) filter;
	unexpected("VDirFindFirst", NULL);
	return NULL;
}

void makeAbsolute(const char* path, const char* base, char* out) {
	(void) base;
	(void) out;
	unexpected("makeAbsolute", path);
}

void separatePath(const char* path, char* dirname, char* basename, char* extension) {
	(void) dirname;
	(void) basename;
	(void) extension;
	unexpected("separatePath", path);
}

static int failures;

static void check(bool condition, const char* what) {
	if (condition) {
		printf("PASS: %s\n", what);
	} else {
		printf("FAIL: %s\n", what);
		++failures;
	}
}

// A buffer filled with non-zero bytes and no terminator: a function that returns without
// writing its result leaves it unterminated, which the empty-string checks below detect.
static void poison(char* buffer, size_t size) {
	memset(buffer, 0x55, size);
}

int main(void) {
	char path[PATH_MAX + 1];

	poison(path, sizeof(path));
	mCoreConfigPortableIniPath(path, sizeof(path));
	check(path[0] == '\0', "mCoreConfigPortableIniPath gives an empty path without getcwd");

	poison(path, sizeof(path));
	mCoreConfigPortablePath(path, sizeof(path));
	check(path[0] == '\0', "mCoreConfigPortablePath gives an empty path");

	check(!mCoreConfigIsPortable(), "mCoreConfigIsPortable is false");

	poison(path, sizeof(path));
	mCoreConfigDirectory(path, PATH_MAX);
	check(path[0] == '\0', "mCoreConfigDirectory gives an empty path without getenv");

	// The libretro frontend's sequence (src/platform/libretro/libretro.c _reloadSettings and
	// the frameskip update), then mCoreLoadConfig's own steps (src/core/core.c) up to the
	// core-specific loadConfig callback.
	struct mCoreConfig config;
	mCoreConfigInit(&config, NULL);
	struct mCoreOptions frontend = {
		.useBios = true,
		.skipBios = false,
		.logLevel = 0,
		.volume = 0x100,
		.sampleRate = 32768,
		.audioBuffers = 1024,
	};
	mCoreConfigSetDefaultValue(&config, "gb.model", "Game Boy Color");
	mCoreConfigSetDefaultIntValue(&config, "sgb.borders", 1);
	mCoreConfigSetDefaultValue(&config, "idleOptimization", "detect");
	mCoreConfigLoadDefaults(&config, &frontend);
	mCoreConfigSetUIntValue(&config, "frameskip", 2);

	check(!mCoreConfigLoad(&config), "mCoreConfigLoad reports no configuration file");
	struct mCoreOptions mapped = { 0 };
	mCoreConfigMap(&config, &mapped);
	struct mDirectorySet dirs;
	mDirectorySetInit(&dirs);
	mDirectorySetMapOptions(&dirs, &mapped);

	const char* model = mCoreConfigGetValue(&config, "gb.model");
	check(model && strcmp(model, "Game Boy Color") == 0, "frontend default gb.model survives loading");
	int borders = 0;
	check(mCoreConfigGetIntValue(&config, "sgb.borders", &borders) && borders == 1,
	      "frontend default sgb.borders survives loading");
	check(mapped.frameskip == 2, "frontend frameskip reaches the core options");
	check(mapped.useBios && !mapped.skipBios, "frontend BIOS choices reach the core options");
	check(mapped.volume == 0x100 && mapped.sampleRate == 32768 && mapped.audioBuffers == 1024,
	      "frontend audio options reach the core options");
	check(!mapped.savegamePath && !mapped.savestatePath && !mapped.screenshotPath && !mapped.patchPath &&
	      !mapped.cheatsPath, "no configuration file supplied folder overrides");

	check(!mCoreConfigSave(&config), "mCoreConfigSave writes nothing");
	mCoreConfigMakePortable(&config, "portable-folder");

	check(fileOpens == 0, "no configuration or portable.ini file was opened");
	check(folderOpens == 0, "no configuration folder was opened or created");

	mDirectorySetDeinit(&dirs);
	mCoreConfigFreeOpts(&mapped);
	mCoreConfigDeinit(&config);
	if (failures) {
		printf("FAIL: %d mGBA configuration check(s) failed\n", failures);
		return 1;
	}
	puts("PASS: mGBA's PS5 configuration path needs no getcwd, getenv, HOME or configuration file");
	return 0;
}
