// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../update_check/self_update_sha256.h"
#include "directory_fd.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <fcntl.h>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <sys/file.h>
#include <sys/stat.h>
#include <utility>
#include <unistd.h>

namespace Nightshade::Retro::BatterySnapshot {

using Digest = std::array<std::uint8_t, 32>;
struct Identity {
    Digest content;
    Digest scope;
};

inline Digest ScopeDigest(std::string_view game_key, std::string_view profile_key) {
    constexpr std::string_view domain = "Nightshade battery snapshot scope";
    self_update_sha256 sha;
    self_update_sha256_start(&sha);
    self_update_sha256_add(&sha, domain.data(), domain.size());
    for (const auto field : {game_key, profile_key}) {
        std::array<std::uint8_t, 8> length{};
        for (unsigned i = 0; i < length.size(); ++i)
            length[i] = (std::uint64_t{field.size()} >> (8 * i)) & 255;
        self_update_sha256_add(&sha, length.data(), length.size());
        self_update_sha256_add(&sha, field.data(), field.size());
    }
    Digest digest;
    self_update_sha256_finish(&sha, digest.data());
    return digest;
}

struct Member {
    std::size_t bytes = 0;
    Digest hash{};
    bool operator==(const Member&) const = default;
    bool Present() const { return bytes != 0 || hash != Digest{}; }
};
using Members = std::array<Member, 3>;
inline constexpr std::array extensions{".srm", ".rtc", ".savefs"};
inline constexpr std::size_t kCollectionIndex = 2;
constexpr std::size_t kRamLimit = 64u << 20, kCollectionLimit = kRamLimit + 8192;
enum class Phase { before, after };
enum class Result { published, failed, directory_sync_failed };

namespace Detail {

struct File {
    int fd;
    explicit File(int descriptor) : fd(descriptor) {}
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    ~File() { Close(); }
    bool Close() { return fd < 0 || ::close(std::exchange(fd, -1)) == 0; }
};

constexpr int kDirectory = Systems::kDirectoryFlags;
constexpr int kRead = O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC;

inline int OpenSaveParent(const std::filesystem::path& base, int& failure) {
    const auto name = base.filename().native();
    if (name.empty() || name == "." || name == ".." || name.find('\0') != name.npos) {
        failure = EINVAL;
        return -1;
    }
    return Systems::OpenDirectoryNoLinks(base.parent_path().native(), failure,
                                         Systems::DirectoryRootAliases::darwin_temporary);
}

// Version, content digest, game/profile scope digest, then length (little-endian)
// and SHA-256 for each member. A zero length and digest record a missing live
// file. Present members follow in extension order, in their standard formats.
using Header = std::array<std::uint8_t, 8 + 2 * Digest{}.size() + extensions.size() * (8 + Digest{}.size())>;

inline Header Index(const Identity& identity, const Members& files) {
    Header header{};
    constexpr std::string_view magic = "NSBATTS2";
    auto at = std::copy(magic.begin(), magic.end(), header.begin());
    at = std::copy(identity.content.begin(), identity.content.end(), at);
    at = std::copy(identity.scope.begin(), identity.scope.end(), at);
    for (const auto& file : files) {
        for (unsigned i = 0; i < 8; ++i) *at++ = (std::uint64_t{file.bytes} >> (8 * i)) & 255;
        at = std::copy(file.hash.begin(), file.hash.end(), at);
    }
    return header;
}

inline bool ValidSize(int fd, std::size_t size) {
    struct stat info{};
    return ::fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && info.st_size >= 0 &&
           static_cast<std::uintmax_t>(info.st_size) == size;
}

inline bool Read(int fd, std::span<std::uint8_t> bytes) {
    while (!bytes.empty()) {
        const auto got = ::read(fd, bytes.data(), bytes.size());
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) return false;
        bytes = bytes.subspan(static_cast<std::size_t>(got));
    }
    return true;
}

inline bool Write(int fd, std::span<const std::uint8_t> bytes) {
    while (!bytes.empty()) {
        const auto wrote = ::write(fd, bytes.data(), bytes.size());
        if (wrote < 0 && errno == EINTR) continue;
        if (wrote <= 0) return false;
        bytes = bytes.subspan(static_cast<std::size_t>(wrote));
    }
    return true;
}

inline std::optional<Digest> HashData(int input, std::size_t bytes, int output = -1) {
    std::array<std::uint8_t, 16384> buffer;
    self_update_sha256 sha;
    self_update_sha256_start(&sha);
    std::size_t left = bytes;
    while (left) {
        const auto chunk = std::span{buffer}.first(std::min(left, buffer.size()));
        if (!Read(input, chunk) || (output >= 0 && !Write(output, chunk))) return {};
        self_update_sha256_add(&sha, chunk.data(), chunk.size());
        left -= chunk.size();
    }
    Digest digest;
    self_update_sha256_finish(&sha, digest.data());
    return digest;
}

inline bool MatchData(int input, const Member& member, int output = -1) {
    return HashData(input, member.bytes, output) == member.hash;
}

inline bool Verify(int fd, const Header& expected, const Members& files) {
    std::size_t length = expected.size();
    for (const auto& file : files) length += file.bytes;
    Header actual{};
    if (!ValidSize(fd, length) || ::lseek(fd, 0, SEEK_SET) != 0 || !Read(fd, actual) || actual != expected)
        return false;
    for (const auto& file : files) if (file.Present() && !MatchData(fd, file)) return false;
    return true;
}

inline bool OrdinaryOrAbsent(int directory, const char* name) {
    struct stat info{};
    if (::fstatat(directory, name, &info, AT_SYMLINK_NOFOLLOW) != 0) return errno == ENOENT;
    return S_ISREG(info.st_mode) && info.st_nlink == 1;
}

inline bool Sync(int fd) {
    int result;
    do { result = ::fsync(fd); } while (result < 0 && errno == EINTR);
    return result == 0;
}

} // namespace Detail

inline Result Publish(const std::string& save_base, Phase phase, const Identity& identity, const Members& files) {
    using namespace Detail;
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (files[i].bytes > (i == kCollectionIndex ? kCollectionLimit : kRamLimit) ||
            (!files[i].bytes && files[i].hash != Digest{})) return Result::failed;
    }

    const std::filesystem::path base(save_base);
    const auto stem = base.filename().string();
    int directory_error = 0;
    File parent(OpenSaveParent(base, directory_error));
    if (parent.fd < 0) return Result::failed;
    const auto missing_members_are_absent = [&] {
        for (std::size_t i = 0; i < files.size(); ++i) {
            if (files[i].bytes) continue;
            // A core can leave another battery format at this save base. Never
            // record it as absent just because this session did not use it.
            const auto filename = stem + extensions[i];
            struct stat info{};
            if (::fstatat(parent.fd, filename.c_str(), &info, AT_SYMLINK_NOFOLLOW) == 0 || errno != ENOENT)
                return false;
        }
        return true;
    };
    if (!missing_members_are_absent()) return Result::failed;
    const auto folder = stem + ".snapshots";
    if (::mkdirat(parent.fd, folder.c_str(), 0700) != 0 && errno != EEXIST) return Result::failed;
    File directory(::openat(parent.fd, folder.c_str(), kDirectory));
    if (directory.fd < 0 || ::flock(directory.fd, LOCK_EX | LOCK_NB) != 0 ||
        !Sync(parent.fd) || !Sync(directory.fd)) return Result::failed;

    const char* name = phase == Phase::before ? "before" : "after";
    const char* pending = phase == Phase::before ? "before.pending" : "after.pending";
    // Only these reserved staging names are recovered, and only under the lock
    // for this save base. A symlink or other unexpected node is a collision.
    if (!OrdinaryOrAbsent(directory.fd, name) || !OrdinaryOrAbsent(directory.fd, pending))
        return Result::failed;
    if (::unlinkat(directory.fd, pending, 0) != 0 && errno != ENOENT) return Result::failed;
    File staged(::openat(directory.fd, pending, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (staged.fd < 0) return Result::failed;
    struct Pending {
        int directory;
        const char* name;
        ~Pending() { if (name) ::unlinkat(directory, name, 0); }
    } cleanup{directory.fd, pending};

    const auto header = Index(identity, files);
    if (!Write(staged.fd, header)) return Result::failed;
    for (std::size_t i = 0; i < files.size(); ++i) {
        const auto& file = files[i];
        if (!file.bytes) continue;
        const auto filename = stem + extensions[i];
        File source(::openat(parent.fd, filename.c_str(), kRead));
        if (source.fd < 0 || !ValidSize(source.fd, file.bytes) ||
            !MatchData(source.fd, file, staged.fd)) return Result::failed;
    }
    if (!Sync(staged.fd) || !Verify(staged.fd, header, files) || !staged.Close() ||
        !missing_members_are_absent() ||
        ::renameat(directory.fd, pending, directory.fd, name) != 0) return Result::failed;
    cleanup.name = nullptr;
    // The rename publishes only the confirmed bundle. A sync error after the
    // rename is distinct because the verified replacement is already visible.
    return Sync(directory.fd) ? Result::published : Result::directory_sync_failed;
}

} // namespace Nightshade::Retro::BatterySnapshot
