// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "remote/phone_server.h"

#include <charconv>
#include <iostream>
#include <string_view>

int main(int argc, char** argv) {
    using namespace Nightshade;
    std::string fixtures;
    if (argc >= 8 && std::string_view(argv[argc - 2]) == "--download-fixtures") {
        fixtures = argv[argc - 1];
        argc -= 2;
    }
    if (argc != 6 && argc != 9) {
        std::cerr << "Usage: phone-transfer-host <system> <game folder> <page folder> <listen IPv4> <port|0>"
                     " [<hostname> <certificate> <private key>] [--download-fixtures <folder>]\n";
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
        PhoneTransfer::Server server(config);
        std::cout << server.Url() << std::endl;
        return server.Serve() ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
