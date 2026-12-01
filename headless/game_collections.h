// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <vector>

namespace Nightshade::Collections {

struct Group {
    std::string name;
    std::vector<std::string> games;
};

enum class Result { saved, invalid_name, duplicate, limit, unavailable };

} // namespace Nightshade::Collections
