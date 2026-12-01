// SPDX-License-Identifier: GPL-3.0-or-later

#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include "common/logging/log.h"
#include "core/loader/3dsx_program.h"
#include "core/loader/nightshade_3dsx.h"

// The standalone loader test needs no global log machinery or emulator services.
void Common::Log::FmtLogMessageImpl(Class, Level, const char*, unsigned int, const char*,
                                   fmt::string_view, const fmt::format_args&) {}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Pass the original Lantern Grove .3DSX fixture\n";
        return 1;
    }
    std::ifstream input(argv[1], std::ios::binary);
    const std::vector<u8> fixture((std::istreambuf_iterator<char>(input)), {});
    assert(!fixture.empty());
    assert(!Loader::Nightshade3dsxFile::Create(nullptr, fixture.size()));
    assert(!Loader::Nightshade3dsxFile::Create(fixture.data(),
                                             Nightshade::Systems::kMaxHomebrew3dsFileSize + 1));
    assert(!Loader::Nightshade3dsxFile::Create(fixture.data(), 24));
    auto caller_bytes = fixture;
    auto file = Loader::Nightshade3dsxFile::Create(caller_bytes.data(), caller_bytes.size());
    assert(file && file->Filename() == "homebrew.3dsx" && file->GetFd() == -1);
    std::fill(caller_bytes.begin(), caller_bytes.end(), 0);
    auto copy = file->OpenCopy();
    assert(!copy->GetType().HasCompressedType());
    assert(copy->GetType().to_string() == "MemoryIOFile");
    assert(file->Seek(-1, SEEK_END));
    assert(!file->Seek(std::numeric_limits<s64>::min(), SEEK_CUR));
    std::array<u8, 4> buffer{};
    assert(file->ReadArray(buffer.data(), buffer.size()) == 1);
    assert(file->ReadAtArray(buffer.data(), buffer.size(), 0) == 4);
    assert(std::memcmp(buffer.data(), "3DSX", 4) == 0);
    assert(copy->Tell() == 0 && file->WriteBytes(buffer.data(), buffer.size()) == 0);
    assert(!file->Resize(0) && file->Close() && !file->IsOpen());
    assert(file->ReadBytes(buffer.data(), buffer.size()) == 0);
    assert(file->Open() && file->Tell() == 0);

    constexpr u32 base = 0x00100000;
    Loader::ThreeDsxProgram program{};
    assert(Loader::ReadThreeDsxProgram(*copy, base, program));
    assert(program.memory.size() == 0x3000);
    for (std::size_t i = 0; i < program.segments.size(); ++i) {
        assert(program.segments[i].offset == i * 0x1000);
        assert(program.segments[i].address == base + i * 0x1000);
        assert(program.segments[i].size == 0x1000);
    }
    const auto word_at = [&program](std::size_t at) {
        return Nightshade::Systems::Homebrew3dsDetail::U32(program.memory.data() + at);
    };
    assert(word_at(0) == 0xe3a00007 && word_at(4) == 0xe2800023 && word_at(8) == 0xef000003);
    assert(word_at(0x1000) == 42 && word_at(0x2000) == base + 0x1000);
    assert(word_at(0x2004) == 0 && word_at(0x2008) == 0 && word_at(0x200c) == 0);
    std::cout << "PASS: exact Azahar 3DSX reader relocated the original 3-segment program\n";
}
