// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "phone_store.h"
#include "../systems/battery_restore.h"

#include <mutex>
#include <atomic>

namespace Nightshade::PhoneTransfer {

// One resumable upload per pairing, held only in memory. After verification
// the approved bytes cannot be replaced by another request from the browser.
class SaveReceiver {
public:
    explicit SaveReceiver(Retro::BatterySnapshot::Identity identity) : identity_(identity) {}

    Result Status(const std::string& id) const {
        std::lock_guard lock(mutex_);
        return id == id_ && !consumed_ ? Result{200, bytes_.size(), ready_, {}} :
                                         Result{404, 0, false, "This save transfer has not started."};
    }

    Result Begin(const std::string& id, std::uint64_t size, const std::string& digest) {
        std::lock_guard lock(mutex_);
        if (consumed_ || (ready_ && id != id_)) return {409, 0, false, "A save backup is already pending on Nightshade."};
        if (digest.size() != 64 || digest.find_first_not_of("0123456789abcdef") != digest.npos)
            return {400, 0, false, "Send a valid SHA-256 for this backup."};
        if (id == id_) {
            if (size != size_ || digest != digest_) return {409, 0, false, "This save transfer no longer matches the file."};
            return {200, bytes_.size(), ready_, {}};
        }
        bytes_.clear();
        id_ = id;
        size_ = size;
        digest_ = digest;
        return {200, 0, false, {}};
    }

    Result Append(const std::string& id, std::uint64_t offset, std::span<const std::uint8_t> chunk) {
        std::lock_guard lock(mutex_);
        if (consumed_ || ready_ || id != id_ || offset != bytes_.size())
            return {409, 0, false, "Resume the selected save transfer before sending more bytes."};
        if (chunk.empty() || chunk.size() > size_ - offset)
            return {422, 0, false, "These bytes exceed the declared backup size."};
        bytes_.append(reinterpret_cast<const char*>(chunk.data()), chunk.size());
        return {200, bytes_.size(), false, {}};
    }

    Result Finish(const std::string& id) {
        using namespace Retro::BatterySnapshot;
        std::lock_guard lock(mutex_);
        if (consumed_ || id != id_ || bytes_.size() != size_)
            return {409, 0, false, "The backup transfer is incomplete."};
        if (ready_) return {200, bytes_.size(), true, {}};
        char actual[65]{};
        const auto digest = RestoreDetail::HashBytes(BackupBytes(bytes_));
        self_update_sha256_hex(digest.data(), actual);
        if (digest_ != actual || !ValidBackup(bytes_, identity_)) {
            bytes_.clear();
            id_.clear();
            return {422, 0, false, "This backup could not be verified for the selected game and player."};
        }
        ready_.store(true);
        return {200, bytes_.size(), true, {}};
    }

    bool Ready() const { return ready_.load(); }

    std::string Take() {
        std::lock_guard lock(mutex_);
        if (!ready_ || consumed_) return {};
        consumed_ = true;
        ready_.store(false);
        return std::move(bytes_);
    }

private:
    const Retro::BatterySnapshot::Identity identity_;
    mutable std::mutex mutex_;
    std::string id_, digest_, bytes_;
    std::uint64_t size_ = 0;
    std::atomic<bool> ready_ = false;
    bool consumed_ = false;
};

} // namespace Nightshade::PhoneTransfer
