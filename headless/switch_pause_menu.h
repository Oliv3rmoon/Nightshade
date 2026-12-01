// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "systems/pause_menu_access.h"
#include <atomic>
#include <cstdint>
#include <string>

namespace Eden::SwitchPause {

enum class Item : unsigned { resume = 1, library = 2 };

// The input owner publishes one ticket for each pause. Only the graphics worker
// acknowledges presentation, so a canceled menu cannot acknowledge a later one.
struct MenuSurface {
    enum class Result : unsigned { waiting, shown, failed };
    // Configured before the graphics worker starts.
    bool enabled = false;
    std::string title, font_path, confirm, back;
    Nightshade::Systems::PauseMenuAccess access;

    std::uint64_t Open() {
        const auto ticket = ++generation_ << 2;
        request_.store(ticket | static_cast<unsigned>(Item::resume), std::memory_order_release);
        return ticket;
    }
    void Select(std::uint64_t ticket, Item item) {
        request_.store(ticket | static_cast<unsigned>(item), std::memory_order_release);
    }
    void Hide() { request_.store(0, std::memory_order_release); }
    std::uint64_t Request() const { return request_.load(std::memory_order_acquire); }
    static std::uint64_t Ticket(std::uint64_t request) { return request & ~std::uint64_t{3}; }
    static Item Choice(std::uint64_t request) { return static_cast<Item>(request & 3); }

    void Report(std::uint64_t request, Result result) {
        response_.store((request << 2) | static_cast<unsigned>(result), std::memory_order_release);
    }
    Result Shown(std::uint64_t request) const {
        const auto response = response_.load(std::memory_order_acquire);
        return (response >> 2) == request ? static_cast<Result>(response & 3) : Result::waiting;
    }

private:
    std::uint64_t generation_ = 0;
    std::atomic<std::uint64_t> request_{0}, response_{0};
};

// Tracks raw edges for the menu and requires release of the closing button
// before forwarding controller input back to the guest.
class MenuInput {
public:
    void Capture(bool active, bool require_neutral = false) {
        if (active_ == active) return;
        active_ = active;
        release_ = true;
        pressed_ = 0;
        new_controller_ = active && require_neutral;
    }

    bool Filter(std::uint32_t buttons) {
        if (active_ && !new_controller_) pressed_ |= buttons & ~held_;
        if (!buttons) new_controller_ = false;
        held_ = buttons;
        if (!active_ && !buttons) release_ = false;
        return active_ || release_;
    }

    std::uint32_t TakePressed() {
        const auto pressed = pressed_;
        pressed_ = 0;
        return pressed;
    }

private:
    std::uint32_t held_ = 0, pressed_ = 0;
    bool active_ = false, release_ = false, new_controller_ = false;
};

} // namespace Eden::SwitchPause
