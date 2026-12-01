// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "release_rollback.hpp"

#include "release_manifest.hpp"
#include "update_ed25519.h"

#include <utility>

namespace Nightshade::ReleaseTransaction {
namespace {

bool authenticate(const PublisherKey& key, SignedManifest signed_manifest, std::string_view title,
                  Detail::Manifest& result) {
    const auto text = signed_manifest.text;
    return !text.empty() && text.size() <= Detail::kManifestLimit &&
        update_verify_ed25519(nullptr, key.data(), signed_manifest.signature.data(), text.data(), text.size()) == 1 &&
        Detail::ReadSignedContents(text, title, result);
}

} // namespace

RollbackOffer CheckSignedRollback(int target, int store, std::string_view title, std::string_view installed,
                                  const PublisherKey& key, SignedManifest live, SignedManifest previous) {
    Detail::Manifest active, backup;
    if (!authenticate(key, live, title, active) || active.version != installed ||
        !authenticate(key, previous, title, backup)) return {Result::unauthenticated, {}};
    const auto result = Detail::VerifiedRollback(target, store, active, backup, Detail::RollbackMode::inspect);
    return {result, result == Result::complete ? std::move(backup.version) : std::string{}};
}

Result ApplySignedRollback(int target, int store, std::string_view title, std::string_view installed,
                           std::string_view confirmed, const PublisherKey& key,
                           SignedManifest live, SignedManifest previous) {
    Detail::Manifest active, backup;
    if (!authenticate(key, live, title, active) || active.version != installed ||
        !authenticate(key, previous, title, backup)) return Result::unauthenticated;
    if (backup.version != confirmed) return Result::unavailable;
    return Detail::VerifiedRollback(target, store, active, backup, Detail::RollbackMode::apply);
}

} // namespace Nightshade::ReleaseTransaction
