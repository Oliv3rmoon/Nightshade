// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "prosperoeden/pe/gfx/image.hpp"
#include "update_check/self_update_sha256.h"
#include <nlohmann/json.hpp>
#include <array>
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fcntl.h>
#include <mutex>
#include <span>
#include <sys/stat.h>
#include <unistd.h>

namespace Nightshade::CoverArt {
struct Selection { std::string path, error; bool custom = false; };
struct Result { bool ok = false; Selection selection; };
inline std::mutex mutex;
inline std::string Hash(std::span<const std::uint8_t> bytes) {
    self_update_sha256 hash; self_update_sha256_start(&hash);
    self_update_sha256_add(&hash, bytes.data(), bytes.size());
    std::array<std::uint8_t, 32> digest{}; self_update_sha256_finish(&hash, digest.data());
    char text[65]; self_update_sha256_hex(digest.data(), text); return text;
}
inline std::string Hash(const std::string& text) {
    return Hash({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
}
inline bool ImageName(const std::string& name) {
    const auto dot = name.find_last_of('.');
    auto ext = dot == name.npos ? std::string{} : name.substr(dot);
    for (auto& c : ext) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga";
}
inline bool Read(const std::string& path, std::size_t maximum, std::vector<std::uint8_t>& bytes) {
    bytes.clear();
    const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return false;
    struct Close { int fd; ~Close() { ::close(fd); } } close{fd};
    struct stat info{};
    if (::fstat(fd, &info) || !S_ISREG(info.st_mode) || info.st_size < 0 || static_cast<std::uint64_t>(info.st_size) > maximum) return false;
    bytes.resize(static_cast<std::size_t>(info.st_size));
    for (std::size_t at = 0; at < bytes.size();) {
        const auto n = ::read(fd, bytes.data() + at, bytes.size() - at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        at += static_cast<std::size_t>(n);
    }
    return true;
}
inline bool WriteAt(int directory, const std::string& path, std::span<const std::uint8_t> bytes) {
    const auto staged = path + ".pending";
    const int fd = ::openat(directory, staged.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    bool ok = true;
    for (std::size_t at = 0; at < bytes.size();) {
        const auto n = ::write(fd, bytes.data() + at, bytes.size() - at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { ok = false; break; }
        at += static_cast<std::size_t>(n);
    }
    if (ok && ::fsync(fd)) ok = false;
    if (::close(fd)) ok = false;
    if (ok && ::renameat(directory, staged.c_str(), directory, path.c_str())) ok = false;
    if (!ok) ::unlinkat(directory, staged.c_str(), 0);
    return ok;
}
inline bool Write(const std::string& path, std::span<const std::uint8_t> bytes) {
    return WriteAt(AT_FDCWD, path, bytes);
}
inline std::string Index(const std::string& root, const std::string& game) { return root + "/" + Hash(game) + ".json"; }
inline Selection ReadSelection(const std::string& root, const std::string& game) {
    Selection result;
    std::vector<std::uint8_t> bytes;
    const auto file = Index(root, game);
    errno = 0;
    if (!Read(file, 16384, bytes)) {
        if (errno == ENOENT) return result;
        result.error = "The saved cover selection cannot be read. Its original file was kept.";
        return result;
    }
    const auto doc = nlohmann::json::parse(bytes, nullptr, false);
    if (!doc.is_object() || doc.value("schema", nlohmann::json{}) != "nightshade-cover/1" ||
        doc.value("game", nlohmann::json{}) != game || !doc.contains("image") || !doc["image"].is_string()) {
        result.error = "The saved cover selection is invalid. Its original file was kept."; return result;
    }
    const auto name = doc["image"].get<std::string>();
    const auto prefix = Hash(game) + "-";
    if (name.size() != prefix.size() + 68 || name.substr(0, prefix.size()) != prefix || name.substr(name.size()-4) != ".tga" ||
        !std::all_of(name.begin()+prefix.size(), name.end()-4, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); })) {
        result.error = "The saved cover reference is invalid. Its original file was kept."; return result;
    }
    result.custom = true;
    result.path = root + "/" + name;
    return result;
}
inline Selection Current(const std::string& root, const std::string& game) {
    const std::lock_guard lock(mutex);
    return ReadSelection(root, game);
}
inline std::string Display(const std::string& root, const std::string& game, const std::string& automatic) {
    const auto current = Current(root, game);
    if (!current.custom) return automatic;
    struct stat info{};
    return ::stat(current.path.c_str(), &info) == 0 && S_ISREG(info.st_mode) ? current.path : automatic;
}
// Fit the full picture in a square with transparent padding. Bilinear sampling is
// alpha weighted, so transparent borders cannot introduce dark fringes.
inline std::vector<std::uint8_t> Encode(const pe::gfx::Image& image) {
    constexpr int side = 512;
    const auto scale = static_cast<double>(side) / std::max(image.width, image.height);
    const int w = std::max(1, static_cast<int>(std::lround(image.width * scale)));
    const int h = std::max(1, static_cast<int>(std::lround(image.height * scale)));
    std::vector<std::uint8_t> tga(18 + side * side * 4, 0);
    tga[2] = 2; tga[13] = tga[15] = 2; tga[16] = 32; tga[17] = 0x28;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const double sx = std::clamp((x + .5) / scale - .5, 0.0, static_cast<double>(image.width - 1));
        const double sy = std::clamp((y + .5) / scale - .5, 0.0, static_cast<double>(image.height - 1));
        const int ix = static_cast<int>(sx), iy = static_cast<int>(sy);
        double alpha = 0; std::array<double, 3> color{};
        for (int dy = 0; dy < 2; ++dy) for (int dx = 0; dx < 2; ++dx) {
            const auto at = (static_cast<std::size_t>(std::min(iy+dy, image.height-1)) * image.width + std::min(ix+dx, image.width-1)) * 4;
            const double weight = (dx ? sx-ix : 1-sx+ix) * (dy ? sy-iy : 1-sy+iy) * image.rgba[at+3];
            alpha += weight;
            for (int c = 0; c < 3; ++c) color[c] += weight * image.rgba[at+c];
        }
        const auto at = 18 + (static_cast<std::size_t>(y + (side-h)/2) * side + x + (side-w)/2) * 4;
        for (int c = 0; c < 3; ++c) tga[at+2-c] = alpha > 0 ? static_cast<std::uint8_t>(std::clamp(std::lround(color[c]/alpha), 0l, 255l)) : 0;
        tga[at+3] = static_cast<std::uint8_t>(std::clamp(std::lround(alpha), 0l, 255l));
    }
    return tga;
}
inline Result Set(const std::string& root, const std::string& game, const std::string& source, const std::atomic<bool>& stop) {
    const auto fail = [](const std::string& why) { return Result{false, {{}, why, false}}; };
    if (game.empty() || game.size() > 4096) return fail("This game has no usable cover identity.");
    if (stop.load()) return fail("Cover change cancelled.");
    std::vector<std::uint8_t> encoded;
    if (!source.empty()) {
        pe::gfx::Image image;
        if (!pe::gfx::load_cover_image(source, &image, &stop))
            return fail(stop.load() ? "Cover change cancelled." : "Choose a readable PNG, JPEG or TGA image, up to 16 MiB and 16 megapixels.");
        encoded = Encode(image);
    }
    const std::lock_guard lock(mutex);
    auto previous = ReadSelection(root, game);
    if (!previous.error.empty()) return {false, previous};
    if (stop.load()) return fail("Cover change cancelled.");
    if (source.empty()) {
        if (previous.custom && std::remove(Index(root, game).c_str()) != 0) return fail("The custom cover could not be removed. It was kept.");
        if (previous.custom) std::remove(previous.path.c_str());
        return {true, {}};
    }
    std::error_code ec; std::filesystem::create_directories(root, ec);
    if (ec) return fail("The cover folder is not writable. The previous cover was kept.");
    const auto name = Hash(game) + "-" + Hash(encoded) + ".tga";
    const auto path = root + "/" + name;
    std::vector<std::uint8_t> existing;
    errno = 0;
    const bool found = Read(path, (1u << 20) + 18, existing);
    const bool created = !found && errno == ENOENT;
    if ((!created && (!found || existing != encoded)) || (created && !Write(path, encoded)))
        return fail("The cover image could not be saved. The previous cover was kept.");
    const auto document = nlohmann::json{{"schema", "nightshade-cover/1"}, {"game", game}, {"image", name}}.dump(2);
    if (stop.load() || !Write(Index(root, game), {reinterpret_cast<const std::uint8_t*>(document.data()), document.size()})) {
        if (created) std::remove(path.c_str());
        return fail(stop.load() ? "Cover change cancelled." : "The cover selection could not be saved. The previous cover was kept.");
    }
    if (previous.custom && previous.path != path) std::remove(previous.path.c_str());
    return {true, {path, {}, true}};
}
}
