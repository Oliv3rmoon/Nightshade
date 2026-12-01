// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../third_party/miniz/miniz.h"
#include <cassert>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>

namespace Nightshade::Systems::Test {

// Original structural package fixtures. The boot member is an inert marker,
// never an executable or a copy of an existing title.
inline constexpr std::string_view kVitaBoot = "Nightshade catalog fixture";
using VitaField = std::pair<std::string_view, std::string_view>;

inline void VitaWord(std::string& data, std::size_t at, std::uint32_t value, unsigned bytes = 4) {
    for (unsigned i = 0; i < bytes; ++i) data.at(at + i) = static_cast<char>((value >> (8 * i)) & 255);
}

inline std::string VitaSfo(std::initializer_list<VitaField> fields) {
    std::string header(20 + 16 * fields.size(), '\0'), keys, values;
    VitaWord(header, 0, 0x46535000);
    VitaWord(header, 4, 0x101);
    VitaWord(header, 8, static_cast<std::uint32_t>(header.size()));
    VitaWord(header, 16, static_cast<std::uint32_t>(fields.size()));
    unsigned entry = 20;
    for (const auto& [key, value] : fields) {
        const auto capacity = (value.size() + 4) & ~std::size_t{3};
        VitaWord(header, entry, static_cast<std::uint32_t>(keys.size()), 2);
        VitaWord(header, entry + 2, 0x0204, 2);
        VitaWord(header, entry + 4, static_cast<std::uint32_t>(value.size() + 1));
        VitaWord(header, entry + 8, static_cast<std::uint32_t>(capacity));
        VitaWord(header, entry + 12, static_cast<std::uint32_t>(values.size()));
        keys.append(key).push_back('\0');
        values.append(value).append(capacity - value.size(), '\0');
        entry += 16;
    }
    while (keys.size() % 4) keys.push_back('\0');
    VitaWord(header, 12, static_cast<std::uint32_t>(header.size() + keys.size()));
    return header + keys + values;
}

inline std::string SampleVitaSfo(std::string_view title = "Paper Comet II") {
    return VitaSfo({{"CATEGORY", "gd"}, {"CONTENT_ID", "HB0001-NSHC00001_00-0000000000000000"},
                    {"PSP2_DISP_VER", "00.000"}, {"TITLE", title}, {"TITLE_ID", "NSHC00001"}});
}

inline std::string VitaZip(std::initializer_list<VitaField> members, mz_uint level = MZ_BEST_COMPRESSION) {
    mz_zip_archive zip{};
    assert(mz_zip_writer_init_heap(&zip, 0, 0));
    for (const auto& [name, contents] : members) {
        const std::string leaf(name);
        assert(mz_zip_writer_add_mem(&zip, leaf.c_str(), contents.data(), contents.size(), level));
    }
    void* data = nullptr;
    std::size_t size = 0;
    assert(mz_zip_writer_finalize_heap_archive(&zip, &data, &size));
    std::string output(static_cast<const char*>(data), size);
    mz_free(data);
    assert(mz_zip_writer_end(&zip));
    return output;
}

} // namespace Nightshade::Systems::Test
