// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "achievement_session.h"
#include "battery_restore.h"
#include <new>
#include <vector>

namespace Nightshade::Retro::FrameResume {

using BatterySnapshot::Digest;
using BatterySnapshot::Members;
struct Identity {
    BatterySnapshot::Identity game;
    Digest core;
};
enum class SaveResult { saved, unavailable, failed };
enum class LoadResult { restored, missing, mismatch, unreadable, rejected };
inline constexpr std::size_t kMaxFrame = BatterySnapshot::kRamLimit;
inline constexpr std::size_t kMaxProgress = Achievements::Session::kMaxProgressSection;

namespace Detail {
namespace Battery = BatterySnapshot::Detail;
namespace Restore = BatterySnapshot::RestoreDetail;
using Battery::File;
using Restore::Storage;
constexpr std::string_view kMagic = "NSRESUM1";
constexpr std::size_t kLengths = kMagic.size() + 4 * Digest{}.size();
constexpr std::size_t kChecksum = kLengths + 16;
using Header = std::array<std::uint8_t, kChecksum + Digest{}.size()>;

inline Header MakeHeader(const Identity& identity, const Members& battery, std::size_t state, std::size_t progress) {
    Header header{};
    auto at = std::copy(kMagic.begin(), kMagic.end(), header.begin());
    const auto battery_digest = Restore::HashBytes(Battery::Index(identity.game, battery));
    for (const auto& digest : {identity.game.content, identity.game.scope, identity.core, battery_digest})
        at = std::copy(digest.begin(), digest.end(), at);
    for (const auto count : {state, progress})
        for (unsigned i = 0; i < 8; ++i) *at++ = (std::uint64_t{count} >> (8 * i)) & 255;
    return header;
}

inline std::uint64_t Size(const Header& header, std::size_t offset) {
    std::uint64_t size = 0;
    for (unsigned i = 0; i < 8; ++i) size |= std::uint64_t{header[offset + i]} << (i * 8);
    return size;
}

inline self_update_sha256 HashHeader(const Header& header) {
    self_update_sha256 sha{};
    self_update_sha256_start(&sha);
    self_update_sha256_add(&sha, header.data(), kChecksum);
    return sha;
}

inline Digest Checksum(const Header& header, std::span<const std::uint8_t> state,
                       std::span<const std::uint8_t> progress = {}) {
    auto sha = HashHeader(header);
    self_update_sha256_add(&sha, state.data(), state.size());
    if (!progress.empty()) self_update_sha256_add(&sha, progress.data(), progress.size());
    Digest digest;
    self_update_sha256_finish(&sha, digest.data());
    return digest;
}

inline bool MatchesLive(const Storage& storage, const Members& battery) {
    for (std::size_t i = 0; i < battery.size(); ++i)
        if (Restore::LiveMember(storage, i) != battery[i]) return false;
    return true;
}

inline bool ReadBack(int fd, const Header& expected, std::size_t bytes) {
    Header header{};
    if (!Battery::ValidSize(fd, header.size() + bytes) || ::lseek(fd, 0, SEEK_SET) != 0 ||
        !Battery::Read(fd, header) || header != expected) return false;
    auto sha = HashHeader(header);
    std::array<std::uint8_t, 16384> buffer;
    while (bytes) {
        const auto chunk = std::span{buffer}.first(std::min(bytes, buffer.size()));
        if (!Battery::Read(fd, chunk)) return false;
        self_update_sha256_add(&sha, chunk.data(), chunk.size());
        bytes -= chunk.size();
    }
    Digest digest;
    self_update_sha256_finish(&sha, digest.data());
    return std::equal(digest.begin(), digest.end(), header.begin() + kChecksum);
}

inline bool Lock(const Storage& storage, int operation) {
    const auto directory = storage.snapshots.fd;
    return directory >= 0 && ::flock(directory, operation | LOCK_NB) == 0 &&
           Restore::Absent(directory, Restore::kJournal);
}
} // namespace Detail

// A cheap hint for the launcher. Load verifies the identity, current saves and
// checkpoint bytes again when the player explicitly uses this action.
inline bool Exists(const std::string& save_base) {
    using namespace Detail;
    const Storage storage(save_base);
    struct stat status{};
    return storage.snapshots.fd >= 0 &&
        ::fstatat(storage.snapshots.fd, Restore::kFrameResume, &status, AT_SYMLINK_NOFOLLOW) == 0 &&
        S_ISREG(status.st_mode) && status.st_nlink == 1;
}

inline bool Forget(const std::string& save_base) {
    using namespace Detail;
    const Storage storage(save_base);
    if (storage.snapshots.fd < 0) {
        // A linked directory or non-directory cannot hold a readable checkpoint.
        return storage.open_error == ENOENT || storage.open_error == ENOTDIR || storage.open_error == ELOOP;
    }
    return Lock(storage, LOCK_EX) && Restore::ForgetFrameResume(storage.snapshots.fd);
}

inline bool Publish(const std::string& save_base, const Identity& identity, const Members& battery,
                    std::span<const std::uint8_t> state, std::span<const std::uint8_t> progress) {
    using namespace Detail;
    if (state.empty() || state.size() > kMaxFrame || progress.size() > kMaxProgress) return false;
    const Storage storage(save_base, true);
    if (!Lock(storage, LOCK_EX) || !Restore::SyncStorage(storage) || !MatchesLive(storage, battery)) return false;
    auto header = MakeHeader(identity, battery, state.size(), progress.size());
    const auto checksum = Checksum(header, state, progress);
    std::copy(checksum.begin(), checksum.end(), header.begin() + kChecksum);
    Restore::StagedFile staged(storage.snapshots.fd, "frame-resume.pending");
    const int fd = staged.file.fd;
    return fd >= 0 && Battery::Write(fd, header) && Battery::Write(fd, state) && Battery::Write(fd, progress) &&
        Battery::Sync(fd) && ReadBack(fd, header, state.size() + progress.size()) && MatchesLive(storage, battery) &&
        staged.Publish(storage.snapshots.fd, Restore::kFrameResume);
}

// Keep the same read lock through application. Snapshot restore uses the
// exclusive lock and cannot change the save members while Continue applies.
template <typename Apply>
LoadResult Load(const std::string& save_base, const Identity& identity, const Members& battery, Apply&& apply) {
    using namespace Detail;
    const Storage storage(save_base);
    if (storage.snapshots.fd < 0)
        return storage.open_error == ENOENT ? LoadResult::missing : LoadResult::unreadable;
    if (!Lock(storage, LOCK_SH)) return LoadResult::unreadable;
    const auto directory = storage.snapshots.fd;
    const File file(::openat(directory, Restore::kFrameResume, Battery::kRead));
    if (file.fd < 0)
        return Restore::Absent(directory, Restore::kFrameResume) ? LoadResult::missing : LoadResult::unreadable;
    struct stat status{};
    Header header{};
    if (::fstat(file.fd, &status) != 0 || !S_ISREG(status.st_mode) || status.st_nlink != 1 ||
        !Battery::Read(file.fd, header) || !std::equal(kMagic.begin(), kMagic.end(), header.begin()))
        return LoadResult::unreadable;
    const auto state_size = Size(header, kLengths), progress_size = Size(header, kLengths + 8);
    if (!state_size || state_size > kMaxFrame || progress_size > kMaxProgress ||
        !Battery::ValidSize(file.fd, header.size() + state_size + progress_size)) return LoadResult::unreadable;
    const auto expected = MakeHeader(identity, battery, state_size, progress_size);
    if (!std::equal(expected.begin(), expected.begin() + kChecksum, header.begin()) || !MatchesLive(storage, battery))
        return LoadResult::mismatch;
    std::vector<std::uint8_t> bytes;
    try { bytes.resize(state_size + progress_size); }
    catch (const std::bad_alloc&) { return LoadResult::unreadable; }
    if (!Battery::Read(file.fd, bytes)) return LoadResult::unreadable;
    const auto checksum = Checksum(header, bytes);
    if (!std::equal(checksum.begin(), checksum.end(), header.begin() + kChecksum)) return LoadResult::unreadable;
    if (!MatchesLive(storage, battery)) return LoadResult::mismatch;
    const std::span<const std::uint8_t> body = bytes;
    return apply(body.first(state_size), body.subspan(state_size)) ? LoadResult::restored : LoadResult::rejected;
}

} // namespace Nightshade::Retro::FrameResume
