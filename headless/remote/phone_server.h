// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../systems/catalog.h"
#include "../systems/battery_snapshot.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Nightshade::PhoneTransfer {

inline constexpr std::uint64_t kMaxGame = 128ull << 30;
inline constexpr std::uint64_t kChunkBytes = 1u << 20;
inline constexpr std::size_t kMaxSaveBackup = 32u << 20;

struct SaveBackup {
    std::string game, bytes;
};

struct SaveImport {
    std::string game;
    Retro::BatterySnapshot::Identity identity;
};

struct ServerConfig {
    Systems::System system = Systems::System::switch1;
    std::string game_directory;
    std::string page_directory;
    std::string address = "127.0.0.1";
    std::uint16_t port = 0;
    std::string hostname;
    std::string certificate;
    std::string private_key;
    std::string milestones_file;
    std::vector<std::string> recent_frames;
    // A save pairing serves only this verified, immutable copy over TLS.
    std::optional<SaveBackup> save_backup;
    // This pairing only stages a verified backup. It has no live save path.
    std::optional<SaveImport> save_import;
};

class Server {
public:
    explicit Server(ServerConfig);
    ~Server();

    // Binding is finished before the URL is returned. Serve owns the request loop.
    std::string Url() const;
    bool Serve();
    void Stop();
    bool HasSaveImport() const;
    std::string TakeSaveImport();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Nightshade::PhoneTransfer
