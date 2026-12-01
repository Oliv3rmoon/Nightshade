// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../headless/systems/catalog.h"
#include <iostream>
#include <nlohmann/json.hpp>

int main(int argc, char** argv) {
    using namespace Nightshade::Systems;
    if (argc != 2 && argc != 3) return 2;
    const std::vector<Root> roots{{System::ps3, "local", argv[1]}};
    const auto launchable = [](const Game& game) {
        return game.system == System::ps3 && !game.folder && game.format == "ELF";
    };
    const auto object = [](const Game& game) {
        return nlohmann::json{{"key", game.key}, {"path", game.path}, {"name", game.name}};
    };
    if (argc == 3) {
        const auto game = Resolve(argv[2], roots);
        if (!game || !launchable(*game)) {
            std::cerr << "This PlayStation 3 homebrew selection is unavailable.\n";
            return 1;
        }
        std::cout << object(*game).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) << '\n';
        return 0;
    }
    auto result = nlohmann::json::array();
    const auto scan = Scan(roots);
    if (!scan.issues.empty()) {
        std::cerr << "The PlayStation 3 Library could not be read.\n";
        return 1;
    }
    for (const auto& game : scan.games) if (launchable(game)) result.push_back(object(game));
    std::cout << result.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) << '\n';
}
