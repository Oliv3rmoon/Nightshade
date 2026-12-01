// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <span>
#include <string_view>

namespace Nightshade::Systems::ParamSfo {

inline constexpr std::size_t kMaxBytes = 64u << 10;

inline std::uint32_t Little(std::span<const std::uint8_t> bytes) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i) value |= std::uint32_t{bytes[i]} << (i * 8);
    return value;
}

template <typename Visitor>
bool Visit(std::span<const std::uint8_t> bytes, Visitor&& visit) {
    constexpr std::size_t header_size = 20, entry_size = 16;
    if (bytes.size() < header_size || bytes.size() > kMaxBytes ||
        Little(bytes.first(4)) != 0x46535000u || Little(bytes.subspan(4, 4)) != 0x00000101u) return false;
    const auto key_offset = Little(bytes.subspan(8, 4));
    const auto value_offset = Little(bytes.subspan(12, 4));
    const auto count = Little(bytes.subspan(16, 4));
    if (!count || count > 256 || key_offset < header_size + entry_size * count ||
        value_offset < key_offset || value_offset > bytes.size()) return false;
    const std::string_view keys(reinterpret_cast<const char*>(bytes.data() + key_offset), value_offset - key_offset);
    const auto values = bytes.subspan(value_offset);
    for (unsigned i = 0; i < count; ++i) {
        const auto entry = bytes.subspan(header_size + entry_size * i, entry_size);
        const auto key = Little(entry.first(2));
        const auto size = Little(entry.subspan(4, 4));
        const auto capacity = Little(entry.subspan(8, 4));
        const auto offset = Little(entry.subspan(12, 4));
        if (key >= keys.size() || offset > values.size() || capacity > values.size() - offset || size > capacity)
            return false;
        const auto end = keys.find('\0', key);
        if (end == keys.npos || end == key || end - key > 63 ||
            !visit(keys.substr(key, end - key), Little(entry.subspan(2, 2)), values.subspan(offset, size))) return false;
    }
    return true;
}

} // namespace Nightshade::Systems::ParamSfo
