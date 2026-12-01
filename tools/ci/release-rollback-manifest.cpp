// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "release_rollback.hpp"

#include <fcntl.h>
#include <iostream>
#include <unistd.h>

int main(int argc, char** argv) {
    if (argc != 4) return 2;
    const int directory = open(argv[1], O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (directory < 0) {
        std::cerr << "The staged application directory could not be opened.\n";
        return 1;
    }
    const auto manifest = Nightshade::ReleaseTransaction::BuildRollbackManifest(directory, argv[2], argv[3]);
    close(directory);
    if (manifest.empty()) {
        std::cerr << "The staged release could not be described safely.\n";
        return 1;
    }
    std::cout << manifest;
    return std::cout ? 0 : 1;
}
