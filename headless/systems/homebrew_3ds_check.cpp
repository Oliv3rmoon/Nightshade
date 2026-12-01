// SPDX-License-Identifier: GPL-3.0-or-later
#include "catalog.h"
#include "homebrew_3ds_exec.h"

#ifdef NIGHTSHADE_TEST_AZAHAR_DECODE
#include "core/arm/dyncom/arm_dyncom_dec.h"
#endif

#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string_view>
#include <vector>

namespace {

constexpr std::size_t kHeader = 0x2c, kRelocations = 3 * 8;
constexpr std::size_t kCode = kHeader + kRelocations, kCodeSize = 12;
constexpr std::size_t kReadOnlyData = kCode + kCodeSize;
constexpr std::size_t kWritableData = kReadOnlyData + 4;
constexpr std::size_t kAbsolute = kWritableData + 8, kRelative = kAbsolute + 4;
constexpr std::size_t kSmdh = kRelative + 4;
constexpr std::array<std::uint32_t, 3> kInstructions{
    0xe3a00007, // mov r0, #7
    0xe2800023, // add r0, r0, #35
    0xef000003, // svc #3 (ExitProcess)
};

void Put(std::span<std::uint8_t> image, std::size_t offset, std::uint32_t word, std::size_t size = 4) {
    for (std::size_t i = 0; i < size; ++i) {
        image[offset + i] = word & 0xff;
        word >>= 8;
    }
}

std::vector<std::uint8_t> MakeFixture() {
    std::vector<std::uint8_t> image(kSmdh + 0x36c0);
    std::memcpy(image.data(), "3DSX", 4);
    Put(image, 4, kHeader, 2);
    Put(image, 6, 8, 2);
    Put(image, 0x10, kCodeSize);
    Put(image, 0x14, 4);
    Put(image, 0x18, 16); // eight initialized bytes and eight BSS bytes
    Put(image, 0x1c, 8);
    Put(image, 0x20, kSmdh);
    Put(image, 0x24, 0x36c0);
    Put(image, kHeader + 16, 1); // one absolute data relocation
    Put(image, kHeader + 20, 1); // one relative data relocation
    for (std::size_t i = 0; i < kInstructions.size(); ++i)
        Put(image, kCode + i * 4, kInstructions[i]);
    Put(image, kReadOnlyData, 42);
    Put(image, kWritableData, 0x1000);
    Put(image, kWritableData + 4, 0x10002004);
    Put(image, kAbsolute + 2, 1, 2); // first data word
    Put(image, kRelative, 1, 2);
    Put(image, kRelative + 2, 1, 2); // second data word
    std::memcpy(image.data() + kSmdh, "SMDH", 4);
    constexpr std::u16string_view title = u"Lantern Grove";
    for (std::size_t i = 0; i < title.size(); ++i)
        Put(image, kSmdh + 8 + 0x200 + i * 2, title[i], 2);
    return image;
}

} // namespace

void CheckHomebrew3dsExecutable(const std::filesystem::path& path) {
    using namespace Nightshade::Systems;
    using Homebrew3dsDetail::U32;
    std::filesystem::create_directories(path.parent_path());
    const auto fixture = MakeFixture();
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(fixture.data()), fixture.size());
    output.close();
    assert(output);

    std::ifstream source(path, std::ios::binary);
    assert(source);
    const std::vector<std::uint8_t> bytes{
        std::istreambuf_iterator<char>(source), std::istreambuf_iterator<char>()};
    const auto image = InspectHomebrew3dsExecutable(bytes);
    assert(image);
    assert(image->mapped_size == 0x3000);
    assert(image->segments[0].initialized_bytes.size() == kCodeSize);
    assert(image->segments[0].memory_offset == 0);
    assert(image->segments[1].memory_offset == 0x1000);
    assert(image->segments[2].memory_offset == 0x2000);
    assert(image->segments[2].memory_size == 16);
    assert(image->segments[2].initialized_bytes.size() == 8);
    assert(image->segments[2].relocation_tables[0].size() == 4);
    assert(image->segments[2].relocation_tables[1].size() == 4);
    assert(Read3dsxShortTitle(path) == "Lantern Grove");

    const std::vector<Root> roots{{System::n3ds, "usb", path.parent_path().string()}};
    const auto key = Key({System::n3ds, "usb", path.filename().string()});
    const auto prepared = PrepareHomebrew3ds(key, roots);
    assert(prepared && prepared->game.key == key && prepared->game.name == "Lantern Grove");
    assert(prepared->image == bytes);

    const auto invalid_path = path.parent_path() / "Unplayable.3dsx";
    std::ofstream invalid(invalid_path, std::ios::binary);
    invalid.write(reinterpret_cast<const char*>(fixture.data()), fixture.size() - 1);
    invalid.close();
    assert(invalid);
    const auto invalid_key = Key({System::n3ds, "usb", invalid_path.filename().string()});
    const auto invalid_game = Resolve(invalid_key, roots);
    assert(invalid_game && invalid_game->name == "Unplayable");
    assert(!PrepareHomebrew3ds(invalid_key, roots));

    for (std::size_t i = 0; i < kInstructions.size(); ++i) {
        const auto opcode = U32(image->segments[0].initialized_bytes.data() + i * 4);
        assert(opcode == kInstructions[i]);
#ifdef NIGHTSHADE_TEST_AZAHAR_DECODE
        int index = -1;
        assert(DecodeARMInstruction(opcode, &index) == ARMDecodeStatus::SUCCESS);
        assert(index >= 0);
#endif
    }

    constexpr std::size_t base_header = 0x20;
    std::vector<std::uint8_t> basic(bytes.begin(), bytes.begin() + base_header);
    basic.insert(basic.end(), bytes.begin() + kHeader, bytes.begin() + kSmdh);
    Put(basic, 4, base_header, 2);
    const auto basic_image = InspectHomebrew3dsExecutable(basic);
    assert(basic_image && basic_image->mapped_size == image->mapped_size);
    assert(U32(basic_image->segments[0].initialized_bytes.data()) == kInstructions.front());

    assert(!InspectHomebrew3dsExecutable(std::span(bytes).first(kHeader - 1)));
    assert(!InspectHomebrew3dsExecutable(std::span(bytes).first(bytes.size() - 1)));
    for (const auto& [offset, value, width] : std::array{
            std::array<std::uint32_t, 3>{0, 0, 4},
            std::array<std::uint32_t, 3>{4, 0x2a, 2},
            std::array<std::uint32_t, 3>{6, 12, 2},
            std::array<std::uint32_t, 3>{8, 1, 4},
            std::array<std::uint32_t, 3>{0x14, 0xffffffff, 4},
            std::array<std::uint32_t, 3>{0x1c, 17, 4},
            std::array<std::uint32_t, 3>{0x28, 0x8000, 4},
            std::array<std::uint32_t, 3>{kHeader + 16, 0xffffffff, 4},
            std::array<std::uint32_t, 3>{kAbsolute + 2, 3, 2},
            std::array<std::uint32_t, 3>{kRelative, 0, 2},
            std::array<std::uint32_t, 3>{kWritableData, 0x10001000, 4},
            std::array<std::uint32_t, 3>{kWritableData + 4, 0x14000000, 4},
        }) {
        auto malformed = bytes;
        Put(malformed, offset, value, width);
        assert(!InspectHomebrew3dsExecutable(malformed));
    }
    std::cout << "PASS: Lantern Grove 3DSX, SMDH, segmented data and bounded relocation tables";
#ifdef NIGHTSHADE_TEST_AZAHAR_DECODE
    std::cout << ", with pinned Azahar ARM decoder";
#endif
    std::cout << '\n';
}
