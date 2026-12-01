// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "battery_snapshot.h"

namespace Nightshade::Retro::BatterySnapshot {

enum class RestoreResult {
    no_journal, restored, invalid_snapshot, snapshot_changed, journal_pending, live_conflict, storage_error
};

struct SnapshotToken {
    Digest digest{};
    bool operator==(const SnapshotToken&) const = default;
};

enum class RestorePoint { before, after, recovery };

namespace RestoreDetail {
using Detail::File;
using Detail::Header;

inline constexpr char kJournal[] = "restore-journal";
inline constexpr char kTarget[] = "restore-target";
inline constexpr char kOriginal[] = "restore-original";
inline constexpr char kRecovery[] = "recovery";
inline constexpr char kFrameResume[] = "frame-resume";
inline constexpr std::string_view kJournalMagic = "NSRSTOR1";

inline const char* SnapshotName(RestorePoint point) {
    switch (point) {
        case RestorePoint::before: return "before";
        case RestorePoint::after: return "after";
        case RestorePoint::recovery: return kRecovery;
    }
    return "";
}

inline RestorePoint PointForPhase(Phase phase) {
    return phase == Phase::before ? RestorePoint::before : RestorePoint::after;
}

struct Storage {
    std::filesystem::path base;
    std::string stem;
    int live_error = 0;
    File live;
    File snapshots;
    int open_error;

    explicit Storage(const std::string& save_base, bool create_snapshots = false)
        : base(save_base), stem(base.filename().string()),
          live(Detail::OpenSaveParent(base, live_error)),
          snapshots(live.fd < 0 ? -1 : OpenSnapshots(live.fd, stem + ".snapshots", create_snapshots)),
          open_error(live.fd < 0 ? live_error : snapshots.fd < 0 ? errno : 0) {}

    std::string LiveName(std::size_t member) const { return stem + extensions[member]; }

private:
    static int OpenSnapshots(int parent, const std::string& name, bool create) {
        int fd = ::openat(parent, name.c_str(), Detail::kDirectory);
        if (fd >= 0 || errno != ENOENT || !create) return fd;
        if (::mkdirat(parent, name.c_str(), 0700) != 0 && errno != EEXIST) return -1;
        return ::openat(parent, name.c_str(), Detail::kDirectory);
    }
};

inline bool Absent(int directory, const char* name) {
    struct stat status{};
    return ::fstatat(directory, name, &status, AT_SYMLINK_NOFOLLOW) != 0 && errno == ENOENT;
}

// Call under the save-base lock before a fresh start or verified restore.
// Unexpected file types cannot be loaded as a checkpoint and are left alone.
inline bool ForgetFrameResume(int directory) {
    struct stat status{};
    if (::fstatat(directory, kFrameResume, &status, AT_SYMLINK_NOFOLLOW) != 0) return errno == ENOENT;
    if (!S_ISREG(status.st_mode) || status.st_nlink != 1) return true;
    return ::unlinkat(directory, kFrameResume, 0) == 0 && Detail::Sync(directory);
}

inline Digest HashBytes(std::span<const std::uint8_t> bytes) {
    self_update_sha256 hash;
    self_update_sha256_start(&hash);
    self_update_sha256_add(&hash, bytes.data(), bytes.size());
    Digest result;
    self_update_sha256_finish(&hash, result.data());
    return result;
}

inline constexpr std::size_t MemberLimit(std::size_t member) {
    return member == kCollectionIndex ? kCollectionLimit : kRamLimit;
}

struct Bundle {
    Header header{};
    Members members{};

    std::size_t Offset(std::size_t member) const {
        auto offset = header.size();
        for (std::size_t i = 0; i < member; ++i) offset += members[i].bytes;
        return offset;
    }
};

inline std::optional<Bundle> DecodeBundleIndex(const Header& header, const Digest& scope, const Digest* content,
                                              bool recovery = false) {
    Bundle bundle{header, {}};
    constexpr std::size_t content_offset = 8;
    constexpr std::size_t member_offset = content_offset + 2 * Digest{}.size();
    Identity identity{{}, scope};
    if (content) identity.content = *content;
    else std::copy_n(bundle.header.begin() + content_offset, identity.content.size(), identity.content.begin());
    const auto prefix = Detail::Index(identity, {});
    if (!std::equal(prefix.begin(), prefix.begin() + member_offset, bundle.header.begin())) return {};
    auto cursor = bundle.header.begin() + member_offset;
    const auto empty_hash = HashBytes({});
    for (std::size_t i = 0; i < bundle.members.size(); ++i) {
        std::uint64_t size = 0;
        for (unsigned byte = 0; byte < 8; ++byte) size |= std::uint64_t{*cursor++} << (byte * 8);
        if (size > MemberLimit(i)) return {};
        auto& member = bundle.members[i];
        member.bytes = static_cast<std::size_t>(size);
        std::copy_n(cursor, member.hash.size(), member.hash.begin());
        cursor += member.hash.size();
        // Only the recovery copy can contain an empty existing live file.
        if (!size && member.Present() && (!recovery || member.hash != empty_hash)) return {};
    }
    return bundle;
}

inline std::optional<Bundle> VerifyBackup(std::span<const std::uint8_t> bytes, const Identity& identity) {
    Header header;
    if (bytes.size() <= header.size()) return {};
    std::copy_n(bytes.begin(), header.size(), header.begin());
    const auto bundle = DecodeBundleIndex(header, identity.scope, &identity.content);
    if (!bundle) return {};
    const auto last = bundle->members.size() - 1;
    if (bytes.size() != bundle->Offset(last) + bundle->members[last].bytes) return {};
    for (std::size_t i = 0; i < bundle->members.size(); ++i) {
        const auto& member = bundle->members[i];
        if (member.Present() && HashBytes(bytes.subspan(bundle->Offset(i), member.bytes)) != member.hash) return {};
    }
    return bundle;
}

inline std::optional<Bundle> ReadBundleForScope(int fd, const Digest& scope, const Digest* content,
                                               bool recovery = false) {
    Header header;
    struct stat status{};
    if (fd < 0 || ::fstat(fd, &status) != 0 || !S_ISREG(status.st_mode) || status.st_nlink != 1 ||
        ::lseek(fd, 0, SEEK_SET) != 0 || !Detail::Read(fd, header)) return {};
    auto bundle = DecodeBundleIndex(header, scope, content, recovery);
    if (!bundle || !Detail::Verify(fd, bundle->header, bundle->members)) return {};
    return bundle;
}

inline std::optional<Bundle> ReadBundle(int fd, const Identity& identity, bool recovery = false) {
    return ReadBundleForScope(fd, identity.scope, &identity.content, recovery);
}

inline std::optional<Member> LiveMember(const Storage& storage, std::size_t i) {
    const auto name = storage.LiveName(i);
    File source(::openat(storage.live.fd, name.c_str(), Detail::kRead));
    if (source.fd < 0) {
        if (errno == ENOENT && Absent(storage.live.fd, name.c_str())) return Member{};
        return {};
    }
    struct stat status{};
    if (::fstat(source.fd, &status) != 0 || !S_ISREG(status.st_mode) || status.st_nlink != 1 ||
        status.st_size < 0 || static_cast<std::uintmax_t>(status.st_size) > MemberLimit(i)) return {};
    const auto size = static_cast<std::size_t>(status.st_size);
    const auto hash = Detail::HashData(source.fd, size);
    if (!hash || !Detail::ValidSize(source.fd, size)) return {};
    return Member{size, *hash};
}

// All names here are fixed, private to this save base, and used only under its directory lock.
struct StagedFile {
    const int directory;
    const char* name;
    File file;

    StagedFile(int directory, const char* name)
        : directory(directory), name(name), file(Create(directory, name)) {}
    ~StagedFile() { if (name && file.fd >= 0) ::unlinkat(directory, name, 0); }

    bool Publish(int destination, const char* target) {
        if (!Detail::OrdinaryOrAbsent(destination, target)) return false;
        // Keep ownership of the staging name even if close or rename fails.
        if (!file.Close() || ::renameat(directory, name, destination, target) != 0) {
            ::unlinkat(directory, name, 0);
            return false;
        }
        name = nullptr;
        return Detail::Sync(destination) && (destination == directory || Detail::Sync(directory));
    }

private:
    static int Create(int directory, const char* name) {
        if (!Detail::OrdinaryOrAbsent(directory, name) ||
            (::unlinkat(directory, name, 0) != 0 && errno != ENOENT)) return -1;
        return ::openat(directory, name, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    }
};

template <typename Copy>
inline bool WriteBundle(const Storage& storage, const char* name, const char* stage,
                        const Bundle& bundle, Copy copy) {
    StagedFile staged(storage.snapshots.fd, stage);
    if (staged.file.fd < 0 || !Detail::Write(staged.file.fd, bundle.header)) return false;
    for (std::size_t i = 0; i < bundle.members.size(); ++i)
        if (bundle.members[i].Present() && !copy(i, staged.file.fd)) return false;
    return Detail::Sync(staged.file.fd) && Detail::Verify(staged.file.fd, bundle.header, bundle.members) &&
           staged.Publish(storage.snapshots.fd, name);
}

inline bool CopyMember(int source, const Bundle& bundle, std::size_t i, int destination) {
    return ::lseek(source, static_cast<off_t>(bundle.Offset(i)), SEEK_SET) >= 0 &&
           Detail::MatchData(source, bundle.members[i], destination);
}

// The journal commits both verified bundle indices, including each member hash,
// and the original content and scope identity. File names are never taken from it.
using Journal = std::array<std::uint8_t, 8 + 4 * Digest{}.size()>;

inline Journal MakeJournal(const Identity& identity, const Header& target, const Header& recovery) {
    Journal journal{};
    auto at = std::copy(kJournalMagic.begin(), kJournalMagic.end(), journal.begin());
    at = std::copy(identity.content.begin(), identity.content.end(), at);
    at = std::copy(identity.scope.begin(), identity.scope.end(), at);
    const auto target_hash = HashBytes(target);
    const auto recovery_hash = HashBytes(recovery);
    at = std::copy(target_hash.begin(), target_hash.end(), at);
    std::copy(recovery_hash.begin(), recovery_hash.end(), at);
    return journal;
}

inline bool WriteJournal(const Storage& storage, const Journal& journal) {
    StagedFile staged(storage.snapshots.fd, "restore-journal.pending");
    Journal actual{};
    const int fd = staged.file.fd;
    return fd >= 0 && Detail::Write(fd, journal) && Detail::Sync(fd) && Detail::ValidSize(fd, journal.size()) &&
           ::lseek(fd, 0, SEEK_SET) == 0 && Detail::Read(fd, actual) && actual == journal &&
           staged.Publish(storage.snapshots.fd, kJournal);
}

inline bool SyncStorage(const Storage& storage) {
    struct stat live{}, snapshots{};
    return ::fstat(storage.live.fd, &live) == 0 && ::fstat(storage.snapshots.fd, &snapshots) == 0 &&
           live.st_dev == snapshots.st_dev && Detail::Sync(storage.live.fd) && Detail::Sync(storage.snapshots.fd);
}

// Success is a synced journal. No live file changes until replay.
template <typename Copy>
inline std::optional<RestoreResult> PrepareBundle(const Storage& storage, const Identity& identity,
                                                  const Bundle& target, Copy copy) {
    if (!Absent(storage.snapshots.fd, kJournal)) return RestoreResult::journal_pending;
    if (!Detail::OrdinaryOrAbsent(storage.snapshots.fd, kRecovery) || !SyncStorage(storage))
        return RestoreResult::storage_error;

    Bundle recovery;
    for (std::size_t i = 0; i < recovery.members.size(); ++i) {
        const auto live_member = LiveMember(storage, i);
        if (!live_member) return RestoreResult::live_conflict;
        recovery.members[i] = *live_member;
    }
    recovery.header = Detail::Index(identity, recovery.members);
    // Keep the published recovery available until this transaction installs the
    // target. Both verified inputs must survive independently before committing.
    if (!WriteBundle(storage, kTarget, "restore-target.pending", target, copy) ||
        !WriteBundle(storage, kOriginal, "restore-original.pending", recovery, [&](std::size_t i, int fd) {
            const File live_source(::openat(storage.live.fd, storage.LiveName(i).c_str(), Detail::kRead));
            const auto& member = recovery.members[i];
            return live_source.fd >= 0 && Detail::ValidSize(live_source.fd, member.bytes) &&
                   Detail::MatchData(live_source.fd, member, fd);
        })) return RestoreResult::storage_error;

    for (std::size_t i = 0; i < recovery.members.size(); ++i)
        if (LiveMember(storage, i) != recovery.members[i]) return RestoreResult::live_conflict;
    if (!WriteJournal(storage, MakeJournal(identity, target.header, recovery.header)))
        return Absent(storage.snapshots.fd, kJournal) ? RestoreResult::storage_error : RestoreResult::journal_pending;
    return {};
}

inline std::optional<RestoreResult> Prepare(const Storage& storage, RestorePoint point, const Identity& identity,
                                            std::optional<SnapshotToken> selected = {}) {
    if (!Absent(storage.snapshots.fd, kJournal)) return RestoreResult::journal_pending;
    const File source(::openat(storage.snapshots.fd, SnapshotName(point), Detail::kRead));
    const auto target = ReadBundle(source.fd, identity, point == RestorePoint::recovery);
    if (!target) return RestoreResult::invalid_snapshot;
    if (selected && *selected != SnapshotToken{HashBytes(target->header)}) return RestoreResult::snapshot_changed;
    return PrepareBundle(storage, identity, *target, [&](std::size_t i, int fd) {
        return CopyMember(source.fd, *target, i, fd);
    });
}

inline RestoreResult Replay(const Storage& storage, const Digest& scope) {
    const int directory = storage.snapshots.fd;
    const File journal_file(::openat(directory, kJournal, Detail::kRead));
    Journal journal{};
    if (journal_file.fd < 0 || !Detail::ValidSize(journal_file.fd, journal.size()) ||
        !Detail::Read(journal_file.fd, journal) ||
        !std::equal(kJournalMagic.begin(), kJournalMagic.end(), journal.begin()))
        return RestoreResult::journal_pending;
    Identity identity{};
    const auto identity_at = journal.begin() + kJournalMagic.size();
    std::copy_n(identity_at, identity.content.size(), identity.content.begin());
    std::copy_n(identity_at + identity.content.size(), identity.scope.size(), identity.scope.begin());
    if (identity.scope != scope || !SyncStorage(storage)) return RestoreResult::journal_pending;

    if (!Detail::OrdinaryOrAbsent(directory, kRecovery)) return RestoreResult::journal_pending;
    const bool needs_promotion = !Absent(directory, kOriginal);
    const File target_file(::openat(directory, kTarget, Detail::kRead));
    // After promotion (or for journals from older builds), the committed
    // rollback copy is already at its published name. Verify it against the same journal.
    const File rollback_file(::openat(directory, needs_promotion ? kOriginal : kRecovery, Detail::kRead));
    const auto target = ReadBundle(target_file.fd, identity, true);
    const auto recovery = ReadBundle(rollback_file.fd, identity, true);
    if (!target || !recovery || MakeJournal(identity, target->header, recovery->header) != journal)
        return RestoreResult::journal_pending;

    for (std::size_t i = 0; i < target->members.size(); ++i) {
        const auto current = LiveMember(storage, i);
        if (current != target->members[i] && current != recovery->members[i]) return RestoreResult::live_conflict;
    }
    // An authorized restore starts from its battery save, even if its bytes
    // happen to equal the live save. Keep disabling older frame checkpoints on replay.
    if (!ForgetFrameResume(directory)) return RestoreResult::journal_pending;
    for (std::size_t i = 0; i < target->members.size(); ++i) {
        const auto& desired = target->members[i];
        const auto& original = recovery->members[i];
        const auto current = LiveMember(storage, i);
        if (current == desired) continue; // An earlier attempt installed this member.
        if (current != original) return RestoreResult::live_conflict;
        const auto name = storage.LiveName(i);
        if (!desired.Present()) {
            if (::unlinkat(storage.live.fd, name.c_str(), 0) != 0 || !Detail::Sync(storage.live.fd))
                return RestoreResult::journal_pending;
            continue;
        }
        StagedFile staged(directory, "restore-member.pending");
        const int fd = staged.file.fd;
        if (fd < 0 || !CopyMember(target_file.fd, *target, i, fd) || !Detail::Sync(fd) ||
            !Detail::ValidSize(fd, desired.bytes) || ::lseek(fd, 0, SEEK_SET) != 0 || !Detail::MatchData(fd, desired))
            return RestoreResult::journal_pending;
        if (LiveMember(storage, i) != original) return RestoreResult::live_conflict;
        if (!staged.Publish(storage.live.fd, name.c_str())) return RestoreResult::journal_pending;
    }
    for (std::size_t i = 0; i < target->members.size(); ++i)
        if (LiveMember(storage, i) != target->members[i]) return RestoreResult::live_conflict;
    if (!Detail::Sync(storage.live.fd)) return RestoreResult::journal_pending;
    if (needs_promotion && (!Detail::OrdinaryOrAbsent(directory, kRecovery) ||
                            ::renameat(directory, kOriginal, directory, kRecovery) != 0))
        return RestoreResult::journal_pending;
    if (!Detail::Sync(directory) || ::unlinkat(directory, kJournal, 0) != 0 ||
        !Detail::Sync(directory)) return RestoreResult::journal_pending;
    // The transaction is durable. A leftover target is harmless and can be
    // replaced by the next transaction. The independently verified recovery stays.
    ::unlinkat(directory, kTarget, 0);
    return RestoreResult::restored;
}
} // namespace RestoreDetail

inline std::span<const std::uint8_t> BackupBytes(std::string_view bytes) {
    return {reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()};
}

inline bool ValidBackup(std::string_view bytes, const Identity& identity) {
    return RestoreDetail::VerifyBackup(BackupBytes(bytes), identity).has_value();
}

// Pin the verified bundle before asking the user to confirm. The header covers
// its full contents through each member hash and includes the game/profile scope.
// Restore also requires the current content and firmware identity from a cold launch.
inline std::optional<SnapshotToken> ReadSnapshotToken(const std::string& save_base, RestorePoint point,
                                                      const Digest& scope) {
    const RestoreDetail::Storage storage(save_base);
    const int directory = storage.snapshots.fd;
    if (directory < 0 || ::flock(directory, LOCK_SH | LOCK_NB) != 0 ||
        !RestoreDetail::Absent(directory, RestoreDetail::kJournal)) return {};
    const RestoreDetail::File source(::openat(directory, RestoreDetail::SnapshotName(point), Detail::kRead));
    const auto bundle = RestoreDetail::ReadBundleForScope(source.fd, scope, nullptr, point == RestorePoint::recovery);
    if (!bundle) return {};
    return SnapshotToken{RestoreDetail::HashBytes(bundle->header)};
}

inline std::optional<SnapshotToken> ReadSnapshotToken(const std::string& save_base, Phase phase, const Digest& scope) {
    return ReadSnapshotToken(save_base, RestoreDetail::PointForPhase(phase), scope);
}

// The immutable response includes the ordinary snapshot index and members. Only
// verify bytes in the response itself before offering them to a browser.
inline std::string ReadLastSaveBackup(const std::string& save_base, const Identity& identity,
                                     std::size_t max_bytes) {
    using namespace RestoreDetail;
    const Storage storage(save_base);
    const int directory = storage.snapshots.fd;
    if (directory < 0 || ::flock(directory, LOCK_SH | LOCK_NB) != 0 || !Absent(directory, kJournal)) return {};
    const File source(::openat(directory, SnapshotName(RestorePoint::after), Detail::kRead));
    struct stat status{};
    Header header;
    if (source.fd < 0 || ::fstat(source.fd, &status) != 0 || !S_ISREG(status.st_mode) || status.st_nlink != 1 ||
        status.st_size <= static_cast<off_t>(header.size()) || static_cast<std::uintmax_t>(status.st_size) > max_bytes ||
        !Detail::Read(source.fd, header)) return {};
    const auto bytes = static_cast<std::size_t>(status.st_size);
    std::string result(bytes, '\0');
    auto response = std::span{reinterpret_cast<std::uint8_t*>(result.data()), result.size()};
    std::copy(header.begin(), header.end(), response.begin());
    if (!Detail::Read(source.fd, response.subspan(header.size())) || !Detail::ValidSize(source.fd, bytes)) return {};
    if (!ValidBackup(result, identity)) return {};
    return result;
}

// Call only outside a live game with the existing canonical save base, using
// the stable game/profile scope and the exact content identity of a normal launch.
inline RestoreResult Restore(const std::string& save_base, RestorePoint point, const Identity& identity,
                             std::optional<SnapshotToken> selected = {}) {
    const RestoreDetail::Storage storage(save_base);
    if (storage.snapshots.fd < 0) return storage.open_error == ENOENT ?
        RestoreResult::invalid_snapshot : RestoreResult::storage_error;
    if (::flock(storage.snapshots.fd, LOCK_EX | LOCK_NB) != 0) return RestoreResult::storage_error;
    if (const auto error = RestoreDetail::Prepare(storage, point, identity, selected)) return *error;
    return RestoreDetail::Replay(storage, identity.scope);
}

inline RestoreResult Restore(const std::string& save_base, Phase phase, const Identity& identity,
                             std::optional<SnapshotToken> selected = {}) {
    return Restore(save_base, RestoreDetail::PointForPhase(phase), identity, selected);
}

// Call after local confirmation and a fresh inspection of the selected title.
// The receiver does not have a save path and never calls this function.
inline RestoreResult RestoreBackup(const std::string& save_base, const Identity& identity, std::string_view backup) {
    using namespace RestoreDetail;
    const auto bytes = BackupBytes(backup);
    const auto target = VerifyBackup(bytes, identity);
    if (!target) return RestoreResult::invalid_snapshot;
    int failure = 0;
    const File parent(Systems::OpenDirectoryNoLinks(std::filesystem::path(save_base).parent_path().native(), failure,
        Systems::DirectoryRootAliases::darwin_temporary, Systems::DirectoryCreation::missing));
    if (parent.fd < 0) return RestoreResult::storage_error;
    const Storage storage(save_base, true);
    if (storage.snapshots.fd < 0 || ::flock(storage.snapshots.fd, LOCK_EX | LOCK_NB) != 0)
        return RestoreResult::storage_error;
    if (const auto error = PrepareBundle(storage, identity, *target, [&](std::size_t i, int fd) {
            return Detail::Write(fd, bytes.subspan(target->Offset(i), target->members[i].bytes));
        })) return *error;
    return Replay(storage, identity.scope);
}

// Resume an already-authorized transaction before loading any live save. The
// recorded content identity is checked against both immutable bundles; it does
// not require initialization of a new emulator session or firmware selection.
inline RestoreResult RecoverRestore(const std::string& save_base, const Digest& scope) {
    const RestoreDetail::Storage storage(save_base);
    if (storage.live.fd < 0) return storage.live_error == ENOENT ?
        RestoreResult::no_journal : RestoreResult::storage_error;
    if (storage.snapshots.fd < 0) return
        (storage.open_error == ENOENT || storage.open_error == ENOTDIR || storage.open_error == ELOOP) ?
        RestoreResult::no_journal : RestoreResult::storage_error;
    if (::flock(storage.snapshots.fd, LOCK_EX | LOCK_NB) != 0) return RestoreResult::storage_error;
    if (RestoreDetail::Absent(storage.snapshots.fd, RestoreDetail::kJournal)) return RestoreResult::no_journal;
    return RestoreDetail::Replay(storage, scope);
}

} // namespace Nightshade::Retro::BatterySnapshot
