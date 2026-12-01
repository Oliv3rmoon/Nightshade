// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "catalog.h"
#include "retro_session.h"
#include "miniz/miniz.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace Nightshade::Retro::Test {
inline Launch ArchiveLaunch(Launch launch, const std::filesystem::path& archive) {
    auto identity = Systems::ParseKey(launch.game_key).value();
    identity.relative = archive.filename().string();
    launch.game_key = Systems::Key(identity);
    launch.game_path = archive.string();
    launch.save_directory = (archive.parent_path() / (archive.filename().string() + "-saves")).string();
    launch.settings_directory = (archive.parent_path() / (archive.filename().string() + "-settings")).string();
    return launch;
}
inline bool OpenArchive(Session& session, const Api& api, const Launch& launch) {
    const bool ok = session.Open(api, launch);
    if (!ok) std::cerr << launch.game_path << ": " << session.Error() << '\n';
    return ok;
}
template<class TestHost>
void RunArchivedFrames(Session& session, TestHost& host) {
    const auto start = host.frames;
    for (int i = 0; i < 60; ++i) assert(session.Run());
    assert(host.frames > start);
}
template<class TestHost>
void Check7z(const Api& api, TestHost& host, const Launch& launch, const std::filesystem::path& archive) {
    const auto packed = ArchiveLaunch(launch, archive);
    {
        Session session(host);
        assert(OpenArchive(session, api, packed));
        RunArchivedFrames(session, host);
        assert(session.SaveState(3) && session.Close());
    }
    {
        Session session(host);
        assert(OpenArchive(session, api, packed));
        assert(session.LoadState(3) && session.Run() && session.Close());
    }
    assert(!std::filesystem::exists(archive.parent_path() / "cartridges"));
    std::cout << "PASS: " << archive.filename().string() << ", real core playback and state reload with no extraction to disk\n";
}
template<class TestHost>
void CheckZip(const Api& api, TestHost& host, Launch launch, const std::string& member,
              const std::vector<std::uint8_t>& content) {
    namespace fs = std::filesystem;
    const auto base = fs::path(launch.game_path).parent_path() / ("archive-" + fs::path(member).extension().string().substr(1));
    fs::create_directories(base);
    const auto archive = base / "packed.ZIP";
    const auto build = [&](unsigned level) {
        mz_zip_archive writer{};
        assert(mz_zip_writer_init_file(&writer, archive.c_str(), 0));
        assert(mz_zip_writer_add_mem(&writer, "__MACOSX/._noise.gb", "x", 1, 0));
        assert(mz_zip_writer_add_mem(&writer, "README.txt", "test", 4, 0));
        assert(mz_zip_writer_add_mem(&writer, ("subfolder/" + member).c_str(), content.data(), content.size(), level));
        assert(mz_zip_writer_finalize_archive(&writer) && mz_zip_writer_end(&writer));
    };
    const auto bytes = [&] {
        std::ifstream input(archive, std::ios::binary);
        return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(input), {});
    };
    build(6);

    const auto packed = ArchiveLaunch(launch, archive);
    const auto before = bytes();
    {
        Session session(host);
        assert(OpenArchive(session, api, packed));
        RunArchivedFrames(session, host);
        assert(session.SaveState(3) && session.Close());
    }
    assert(bytes() == before && !fs::exists(base / "subfolder") && !fs::exists(base / member));

    // Repacking an identical ROM must preserve its saved states and archive identity.
    build(0);
    assert(bytes() != before);
    {
        Session session(host);
        assert(OpenArchive(session, api, packed));
        assert(session.LoadState(3) && session.Run() && session.Close());
    }
    std::cout << "PASS: " << member << " in ZIP, real core playback, states survive repacking, source kept intact\n";
}
} // namespace Nightshade::Retro::Test
