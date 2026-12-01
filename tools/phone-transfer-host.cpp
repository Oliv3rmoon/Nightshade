// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "remote/phone_server.h"
#include "systems/battery_restore.h"

#include <charconv>
#include <iostream>
#include <string_view>
#include <thread>
#include <utility>

int main(int argc, char** argv) {
    using namespace Nightshade;
    std::string fixtures, save, import;
    while (argc >= 8) {
        const std::string_view option(argv[argc - 2]);
        if (option == "--download-fixtures" && fixtures.empty()) fixtures = argv[argc - 1];
        else if (option == "--save-fixture" && save.empty()) save = argv[argc - 1];
        else if (option == "--save-import-fixture" && import.empty()) import = argv[argc - 1];
        else break;
        argc -= 2;
    }
    if ((argc != 6 && argc != 9) || (!save.empty() && !import.empty())) {
        std::cerr << "Usage: phone-transfer-host <system> <game folder> <page folder> <listen IPv4> <port|0>"
                     " [<hostname> <certificate> <private key>] [--download-fixtures <folder>]"
                     " [--save-fixture <save base> | --save-import-fixture <save base>]\n";
        return 2;
    }
    const auto* system = Systems::Find(argv[1]);
    const std::string_view port_text = argv[5];
    unsigned port = 0;
    const auto converted = std::from_chars(port_text.data(), port_text.data() + port_text.size(), port);
    if (!system || port > 65535 || converted.ec != std::errc{} ||
        converted.ptr != port_text.data() + port_text.size()) {
        std::cerr << "Choose a known system and a valid port. Port 0 picks a free port.\n";
        return 2;
    }
    PhoneTransfer::ServerConfig config;
    config.system = system->system;
    config.game_directory = argv[2];
    config.page_directory = argv[3];
    config.address = argv[4];
    config.port = static_cast<std::uint16_t>(port);
    if (argc == 9) {
        config.hostname = argv[6];
        config.certificate = argv[7];
        config.private_key = argv[8];
    }
    if (!fixtures.empty()) {
        config.milestones_file = fixtures + "/result.tsv";
        config.recent_frames.push_back(fixtures + "/frame.tga");
    }
    try {
        using namespace Retro::BatterySnapshot;
        const auto content = std::string_view("Original Nightshade save fixture cartridge");
        const Identity identity{RestoreDetail::HashBytes(BackupBytes(content)),
            ScopeDigest("nightshade-system:nes:local:Fixture.nes", "fixture-player")};
        if (!save.empty())
            config.save_backup = PhoneTransfer::SaveBackup{"Fixture",
                ReadLastSaveBackup(save, identity, PhoneTransfer::kMaxSaveBackup)};
        if (!import.empty()) config.save_import = PhoneTransfer::SaveImport{"Fixture", identity};
        PhoneTransfer::Server server(std::move(config));
        std::cout << server.Url() << std::endl;
        if (!import.empty()) {
            // This host fixture's trusted local stdin stands in for console confirmation.
            auto listener = std::jthread([&] { (void)server.Serve(); });
            std::string command;
            if (std::getline(std::cin, command) && command == "confirm") {
                auto backup = server.TakeSaveImport();
                server.Stop();
                if (!backup.empty() && RestoreBackup(import, identity, backup) == RestoreResult::restored) {
                    std::cout << "restored\n";
                    return 0;
                }
                return 1;
            }
            server.Stop();
            return 0;
        }
        return server.Serve() ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
