// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "release_transaction.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace Nightshade::ReleaseTransaction::Detail {

constexpr std::size_t kManifestLimit = 4u << 20;

struct ManifestEntry { std::string name, hash; };
struct Manifest { std::string version; std::vector<ManifestEntry> entries; };

bool ReadSignedContents(std::string_view contents, std::string_view title, Manifest& manifest);
enum class RollbackMode { inspect, apply };
Result VerifiedRollback(int target, int store, const Manifest& installed, const Manifest& previous, RollbackMode mode);

} // namespace Nightshade::ReleaseTransaction::Detail
