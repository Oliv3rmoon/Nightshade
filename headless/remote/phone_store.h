// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <cstdint>
#include <span>
#include <string>

namespace Nightshade::PhoneTransfer {
struct Result {
    int status = 500;
    std::uint64_t offset = 0;
    bool complete = false;
    std::string message;
};

class Store {
public:
    explicit Store(const std::string& directory);
    Result Begin(const std::string& id, const std::string& name, std::uint64_t size, const std::string& sha256);
    Result Status(const std::string& id);
    Result Append(const std::string& id, std::uint64_t offset, std::span<const std::uint8_t> chunk);
    Result Finish(const std::string& id);
    // Stop new writes without waiting on an in-flight verification or storage lock.
    void Cancel();

private:
    std::string directory_;
    std::atomic<bool> cancelled_{false};
};
} // namespace Nightshade::PhoneTransfer
