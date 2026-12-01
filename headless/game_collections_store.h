// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "game_collections.h"
#include "settings_store.h"
#include <filesystem>
#include <unordered_set>

namespace Eden::GameCollections {
using Nightshade::Collections::Group;
using Nightshade::Collections::Result;
using Settings::Json;
inline constexpr std::size_t kMaxGroups = 32, kMaxGames = 1024;

inline bool ValidName(std::string_view name) {
    if (name.empty() || name.size() > 128 || name.front() == ' ' || name.back() == ' ' ||
        std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32 || c == 127; })) return false;
    try { (void)Json(name).dump(); }
    catch (const Json::type_error&) { return false; } // Preserve the exact UTF-8 name.
    return true;
}
inline bool SameName(std::string_view a, std::string_view b) {
    const auto fold = [](char c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c; };
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [&](char x, char y) { return fold(x) == fold(y); });
}

inline std::optional<Json> ReadSettings(const std::string& file) {
    // The shared settings reader defaults unreadable data. Refuse collection
    // writes instead when an existing file or profile section is damaged.
    std::error_code ec;
    const auto status = std::filesystem::status(file, ec);
    if (std::filesystem::exists(status)) {
        std::string text;
        if (!std::filesystem::is_regular_file(status) || !Settings::ReadFile(file, text)) return {};
        auto whole = Json::parse(text, nullptr, false);
        if (!whole.is_object()) return {};
        const auto profile = Settings::ProfileAt(whole);
        if (!profile.empty()) {
            const auto settings = whole.find("profile_settings");
            if (settings != whole.end() && !settings->is_object()) return {};
            const Json::json_pointer at(profile);
            if (whole.contains(at) && !whole.at(at).is_object()) return {};
        }
        return Settings::ProfileView(std::move(whole));
    }
    if (ec && ec != std::errc::no_such_file_or_directory) return {};
    return Settings::Load(file);
}

inline std::optional<std::vector<Group>> Decode(const Json& document) {
    const Json::json_pointer at("/library/collections");
    if (const auto library = document.find("library"); library != document.end() && !library->is_object()) return {};
    std::vector<Group> groups;
    if (!document.contains(at)) return groups;
    const auto& entries = document.at(at);
    if (!entries.is_array() || entries.size() > kMaxGroups) return {};
    for (const auto& entry : entries) {
        if (!entry.is_object() || !entry.contains("name") || !entry.at("name").is_string() ||
            !entry.contains("games") || !entry.at("games").is_array() || entry.at("games").size() > kMaxGames) return {};
        Group group{entry.at("name").get<std::string>(), {}};
        if (!ValidName(group.name) || std::any_of(groups.begin(), groups.end(), [&](const auto& item) {
            return SameName(item.name, group.name);
        })) return {};
        std::unordered_set<std::string_view> keys;
        for (const auto& value : entry.at("games")) {
            if (!value.is_string()) return {};
            const auto& name = value.get_ref<const std::string&>();
            if (!ValidHistoryKey(name) || !keys.insert(name).second) return {};
            group.games.push_back(name);
        }
        groups.push_back(std::move(group));
    }
    return groups;
}

inline std::optional<std::vector<Group>> Load(const std::string& file = SettingsFile()) {
    const auto document = ReadSettings(file);
    return document ? Decode(*document) : std::nullopt;
}

inline Result Write(Json& document, const std::vector<Group>& groups, const std::string& file) {
    Json value = Json::array();
    for (const auto& group : groups) value.push_back({{"name", group.name}, {"games", group.games}});
    document["version"] = 1;
    document["library"]["collections"] = std::move(value);
    return Settings::Write(document, file) ? Result::saved : Result::unavailable;
}

inline Result Create(const std::string& name, const std::string& first_game = {}, const std::string& file = SettingsFile()) {
    if (!ValidName(name)) return Result::invalid_name;
    if (!first_game.empty() && !ValidHistoryKey(first_game)) return Result::unavailable;
    auto document = ReadSettings(file);
    auto groups = document ? Decode(*document) : std::nullopt;
    if (!groups) return Result::unavailable;
    if (std::any_of(groups->begin(), groups->end(), [&](const auto& item) { return SameName(item.name, name); }))
        return Result::duplicate;
    if (groups->size() == kMaxGroups) return Result::limit;
    Group group{name, {}};
    if (!first_game.empty()) group.games.push_back(first_game);
    groups->push_back(std::move(group));
    return Write(*document, *groups, file);
}

inline Result SetMembership(const std::string& name, const std::string& game, bool included, const std::string& file = SettingsFile()) {
    if (!ValidHistoryKey(game)) return Result::unavailable;
    auto document = ReadSettings(file);
    auto groups = document ? Decode(*document) : std::nullopt;
    if (!groups) return Result::unavailable;
    const auto group = std::find_if(groups->begin(), groups->end(), [&](const auto& item) { return item.name == name; });
    if (group == groups->end()) return Result::unavailable;
    const auto at = std::find(group->games.begin(), group->games.end(), game);
    if (included == (at != group->games.end())) return Result::saved;
    if (included) {
        if (group->games.size() == kMaxGames) return Result::limit;
        group->games.push_back(game);
    } else group->games.erase(at);
    return Write(*document, *groups, file);
}

} // namespace Eden::GameCollections
