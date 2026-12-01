// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "release_transaction.hpp"

#include <array>
#include <span>
#include <string>

namespace Nightshade::ReleaseTransaction {

using PublisherKey = std::array<unsigned char, 32>;

struct SignedManifest {
    std::string_view text;
    std::span<const unsigned char, 64> signature;
};

struct RollbackOffer {
    Result result;
    std::string previous_version;
};

// Publisher tooling: serialize the exact staged app tree, including the modes
// that will be installed. Sign these bytes separately from the release ZIP.
// The directory must contain only the release's managed files.
std::string BuildRollbackManifest(int directory, std::string_view title, std::string_view revision);

// The caller supplies the app's expected title, current revision and pinned
// public key. Both receipts must authenticate against that key. The check is
// read-only and returns a version only when a downgrade can be offered.
RollbackOffer CheckSignedRollback(int target, int store, std::string_view title, std::string_view installed,
                                  const PublisherKey& key, SignedManifest live, SignedManifest previous);

// Confirm the exact revision shown to the user. Recheck both receipts, then
// verify the installation and backup under the write locks before mutation.
Result ApplySignedRollback(int target, int store, std::string_view title, std::string_view installed,
                           std::string_view confirmed, const PublisherKey& key,
                           SignedManifest live, SignedManifest previous);

} // namespace Nightshade::ReleaseTransaction
