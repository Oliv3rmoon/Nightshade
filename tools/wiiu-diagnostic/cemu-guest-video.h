// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace Nightshade::WiiU {

class GuestVideo {
public:
    GuestVideo();
    ~GuestVideo();
    GuestVideo(const GuestVideo&) = delete;
    GuestVideo& operator=(const GuestVideo&) = delete;

    // RGBA bytes in display row order. The native check presents the TV buffer.
    void Submit(unsigned display, std::span<const std::byte> rgba,
                std::uint32_t width, std::uint32_t height);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace Nightshade::WiiU
