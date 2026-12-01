// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string_view>

namespace Nightshade::ReleaseTransaction {

enum class Result { complete, unavailable, changed, busy, recovery_required, io_error, unauthenticated };

// Store and target are open, distinct, non-nested application-owned directories
// on the same filesystem. The caller owns both, and only that user may write
// the store. All writers must leave the installation and store
// alone during a transaction. The store holds only transaction data.
// Install takes the caller's already authenticated release from store/staged.
// Each operation manages only the top-level entries present in that release.
Result Install(int target, int store, std::string_view installed, std::string_view offered);
Result Rollback(int target, int store, std::string_view installed);
Result Recover(int target, int store);

} // namespace Nightshade::ReleaseTransaction
