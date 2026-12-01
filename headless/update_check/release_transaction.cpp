// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "release_transaction.hpp"
#include "release_manifest.hpp"
#include "release_rollback.hpp"
#include "self_update_sha256.h"
#include "update_check.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace Nightshade::ReleaseTransaction {
#ifdef NIGHTSHADE_RELEASE_TRANSACTION_TEST
void release_transaction_test_checkpoint();
#endif
namespace {

constexpr int directory_flags = O_RDONLY | O_NOFOLLOW | O_DIRECTORY | O_CLOEXEC;
constexpr std::size_t max_entries = 8192;
constexpr std::uint64_t max_bytes = 8ull << 30;
constexpr std::size_t max_record = 4u << 20;
constexpr char header[] = "nightshade-release-1";
constexpr std::string_view manifest_header = "nightshade-rollback-manifest-1";

struct File {
    int fd = -1;
    explicit File(int value) : fd(value) {}
    ~File() { if (fd >= 0) close(fd); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
};

enum class Kind { absent, file, directory, invalid };

Kind kind(int parent, const std::string& name) {
    struct stat info{};
    if (fstatat(parent, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0)
        return errno == ENOENT ? Kind::absent : Kind::invalid;
    if (S_ISDIR(info.st_mode)) return Kind::directory;
    if (S_ISREG(info.st_mode) && info.st_nlink == 1) return Kind::file;
    return Kind::invalid;
}

bool component(std::string_view name) {
    return !name.empty() && name.size() <= 255 && name != "." && name != ".." &&
        std::none_of(name.begin(), name.end(), [](unsigned char c) {
            return c < 0x20 || c == 0x7f || c == '/' || c == '\\';
        });
}

bool version(std::string_view value, std::array<unsigned, 3>& parsed) {
    std::array<char, 11> text{};
    if (value.size() != text.size() - 1) return false;
    std::copy(value.begin(), value.end(), text.begin());
    return update_check_version_parse(text.data(), parsed.data()) == 1;
}

bool title_id(std::string_view value) {
    if (value.size() != 9) return false;
    return std::all_of(value.begin(), value.begin() + 4, [](char c) { return c >= 'A' && c <= 'Z'; }) &&
        std::all_of(value.begin() + 4, value.end(), [](char c) { return c >= '0' && c <= '9'; });
}

bool entries(int folder, std::vector<std::string>& names) {
    const int copy = openat(folder, ".", directory_flags);
    if (copy < 0) return false;
    DIR* directory = fdopendir(copy);
    if (!directory) { close(copy); return false; }
    bool ok = true;
    for (;;) {
        errno = 0;
        const auto* item = readdir(directory);
        if (!item) { ok = errno == 0; break; }
        std::string name(item->d_name);
        if (name == "." || name == "..") continue;
        if (names.size() == max_entries || !component(name)) { ok = false; break; }
        names.push_back(std::move(name));
    }
    closedir(directory);
    std::sort(names.begin(), names.end());
    return ok;
}

bool same_file(const struct stat& a, const struct stat& b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

bool contains(int folder, const struct stat& identity) {
    int current = openat(folder, ".", directory_flags);
    for (unsigned depth = 0; current >= 0 && depth < 128; ++depth) {
        const File node(current);
        struct stat info{}, up_info{};
        if (fstat(node.fd, &info) != 0 || same_file(info, identity)) return true;
        current = openat(node.fd, "..", directory_flags);
        if (current < 0) return true;
        if (fstat(current, &up_info) != 0 || same_file(info, up_info)) {
            close(current);
            return !same_file(info, up_info);
        }
    }
    if (current >= 0) close(current);
    return true;
}

bool selected_dirs(int target, int store, struct stat& identity) {
    struct stat work{};
    return fstat(target, &identity) == 0 && S_ISDIR(identity.st_mode) &&
        fstat(store, &work) == 0 && S_ISDIR(work.st_mode) && identity.st_dev == work.st_dev &&
        identity.st_uid == geteuid() && work.st_uid == geteuid() && (work.st_mode & 022) == 0 &&
        !contains(target, work) && !contains(store, identity);
}

bool sync(int file) {
    for (;;) {
        if (fsync(file) == 0) return true;
        if (errno != EINTR) return false;
    }
}

struct Budget { std::size_t nodes = max_entries; std::uint64_t bytes = max_bytes; };

struct Digest {
    Budget& budget;
    self_update_sha256 hash{};

    void field(std::string_view value) {
        number(value.size());
        self_update_sha256_add(&hash, value.data(), value.size());
    }

    void number(std::uint64_t value) {
        std::array<unsigned char, 8> encoded{};
        for (auto& byte : encoded) { byte = value & 0xff; value >>= 8; }
        self_update_sha256_add(&hash, encoded.data(), encoded.size());
    }

    bool add(int parent, const std::string& name, unsigned depth, bool flush) {
        if (depth > 32 || budget.nodes == 0) return false;
        --budget.nodes;
        const Kind type = kind(parent, name);
        if (type != Kind::file && type != Kind::directory) return false;
        const File file(openat(parent, name.c_str(), type == Kind::directory ? directory_flags :
                              O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
        struct stat before{}, after{};
        if (file.fd < 0 || fstat(file.fd, &before) != 0) return false;
        number(before.st_mode & 07777);
        if (type == Kind::directory) {
            if (!S_ISDIR(before.st_mode)) return false;
            field("directory");
            std::vector<std::string> names;
            if (!entries(file.fd, names)) return false;
            number(names.size());
            for (const auto& child : names) {
                field(child);
                if (!add(file.fd, child, depth + 1, flush)) return false;
            }
            return !flush || sync(file.fd);
        }
        if (!S_ISREG(before.st_mode) || before.st_nlink != 1 || (before.st_mode & (S_ISUID | S_ISGID)) != 0 ||
            before.st_size < 0 ||
            static_cast<std::uint64_t>(before.st_size) > budget.bytes) return false;
        field("file");
        number(before.st_size);
        std::array<char, 65536> buffer{};
        std::uint64_t left = before.st_size;
        while (left != 0) {
            const auto n = read(file.fd, buffer.data(), std::min<std::uint64_t>(left, buffer.size()));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            self_update_sha256_add(&hash, buffer.data(), static_cast<std::size_t>(n));
            left -= static_cast<std::uint64_t>(n);
        }
        budget.bytes -= static_cast<std::uint64_t>(before.st_size);
        return fstat(file.fd, &after) == 0 && before.st_size == after.st_size &&
            (!flush || sync(file.fd));
    }
};

std::string fingerprint(int folder, const std::string& name, Budget& budget, bool flush = false) {
    if (kind(folder, name) == Kind::absent) return "-";
    Digest digest{budget};
    self_update_sha256_start(&digest.hash);
    if (!digest.add(folder, name, 0, flush)) return {};
    unsigned char binary[32];
    char hex[65];
    self_update_sha256_finish(&digest.hash, binary);
    self_update_sha256_hex(binary, hex);
    return hex;
}

struct Entry { std::string name, old_hash, new_hash; };
struct Record {
    std::uintmax_t target = 0;
    std::string before, after;
    bool rollback = false;
    std::vector<Entry> managed;
};

bool digest_text(std::string_view value) {
    return value == "-" || (value.size() == 64 && value.find_first_not_of("0123456789abcdef") == value.npos);
}

std::string_view read_line(std::string_view& rest) {
    const auto at = rest.find('\n');
    if (at == rest.npos) { rest = {}; return {}; }
    const auto line = rest.substr(0, at);
    rest.remove_prefix(at + 1);
    return line;
}

std::string read_small(int folder, const char* name) {
    if (kind(folder, name) != Kind::file) return {};
    const File file(openat(folder, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    struct stat info{};
    if (file.fd < 0 || fstat(file.fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_nlink != 1 ||
        info.st_size <= 0 || static_cast<std::uintmax_t>(info.st_size) > max_record) return {};
    std::string data(static_cast<std::size_t>(info.st_size), '\0');
    for (std::size_t at = 0; at < data.size();) {
        const auto n = read(file.fd, data.data() + at, data.size() - at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return {};
        at += static_cast<std::size_t>(n);
    }
    return data;
}

bool read_record(int folder, std::uintmax_t target, Record& record) {
    const auto contents = read_small(folder, "release");
    std::string_view rest(contents);
    if (read_line(rest) != header) return false;
    const auto id = read_line(rest);
    if (id.empty()) return false;
    const auto parsed = std::from_chars(id.data(), id.data() + id.size(), record.target);
    if (parsed.ec != std::errc{} || parsed.ptr != id.data() + id.size() || record.target != target) return false;
    const auto direction = read_line(rest);
    if (direction != "install" && direction != "rollback") return false;
    record.rollback = direction == "rollback";
    record.before = read_line(rest);
    record.after = read_line(rest);
    std::array<unsigned, 3> before{}, after{};
    if (!version(record.before, before) || !version(record.after, after) || before == after ||
        (!record.rollback && before > after)) return false;
    while (!rest.empty()) {
        const auto entry_line = read_line(rest);
        const auto first = entry_line.find('\t'), last = entry_line.rfind('\t');
        if (first == entry_line.npos || first == last) return false;
        Entry entry{std::string(entry_line.substr(0, first)), std::string(entry_line.substr(first + 1, last - first - 1)),
                    std::string(entry_line.substr(last + 1))};
        if (record.managed.size() == max_entries || !component(entry.name) ||
            !digest_text(entry.old_hash) || !digest_text(entry.new_hash) ||
            (entry.old_hash == "-" && entry.new_hash == "-") ||
            (!record.managed.empty() && record.managed.back().name >= entry.name)) return false;
        record.managed.push_back(std::move(entry));
    }
    return !record.managed.empty();
}

bool write_record(int folder, const Record& record) {
    std::string data = std::string(header) + "\n" + std::to_string(record.target) + "\n" +
        (record.rollback ? "rollback\n" : "install\n") + record.before + "\n" + record.after + "\n";
    for (const auto& entry : record.managed)
        data += entry.name + '\t' + entry.old_hash + '\t' + entry.new_hash + '\n';
    if (data.size() > max_record) return false;
    const File file(openat(folder, "release", O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (file.fd < 0) return false;
    for (std::size_t at = 0; at < data.size();) {
        const auto n = write(file.fd, data.data() + at, data.size() - at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        at += static_cast<std::size_t>(n);
    }
    return sync(file.fd) && sync(folder);
}

// Persist both directory entries before the next mutation or a journal phase.
bool move(int from, int to, const std::string& source, const std::string& destination) {
    const auto source_kind = kind(from, source);
    if (source_kind == Kind::absent || source_kind == Kind::invalid ||
        kind(to, destination) != Kind::absent || renameat(from, source.c_str(), to, destination.c_str()) != 0)
        return false;
    const bool persisted = sync(from) && (from == to || sync(to));
#ifdef NIGHTSHADE_RELEASE_TRANSACTION_TEST
    if (persisted) release_transaction_test_checkpoint();
#endif
    return persisted;
}

bool remove_owned(int parent, const std::string& name, unsigned depth, std::size_t& remaining) {
    if (depth > 36 || remaining == 0) return false;
    --remaining;
    const Kind type = kind(parent, name);
    if (type == Kind::absent) return true;
    if (type == Kind::file) return unlinkat(parent, name.c_str(), 0) == 0;
    if (type != Kind::directory) return false;
    const File folder(openat(parent, name.c_str(), directory_flags));
    std::vector<std::string> names;
    if (folder.fd < 0 || !entries(folder.fd, names)) return false;
    for (const auto& child : names)
        if (!remove_owned(folder.fd, child, depth + 1, remaining)) return false;
    return sync(folder.fd) && unlinkat(parent, name.c_str(), AT_REMOVEDIR) == 0;
}

bool remove_owned(int store, const char* name) {
    const auto type = kind(store, name);
    if (type == Kind::absent) return true;
    std::size_t remaining = max_entries * 2 + 16;
    return type == Kind::directory && remove_owned(store, name, 0, remaining) && sync(store);
}

int incoming_folder(int store, bool rollback) {
    if (!rollback) return openat(store, "staged", directory_flags);
    const File previous(openat(store, "previous", directory_flags));
    return previous.fd < 0 ? -1 : openat(previous.fd, "saved", directory_flags);
}

bool recover_pending(int target, int store, std::uintmax_t identity) {
    const File pending(openat(store, "pending", directory_flags));
    Record record;
    if (pending.fd < 0 || !read_record(pending.fd, identity, record)) return false;
    const File saved(openat(pending.fd, "saved", directory_flags));
    const File incoming(incoming_folder(store, record.rollback));
    if (saved.fd < 0 || incoming.fd < 0) return false;

    struct Undo { bool return_incoming, restore_saved; };
    std::vector<Undo> undo;
    Budget live_budget, saved_budget, incoming_budget;
    for (const auto& entry : record.managed) {
        const auto live = fingerprint(target, entry.name, live_budget);
        const auto old = fingerprint(saved.fd, entry.name, saved_budget);
        const auto next = fingerprint(incoming.fd, entry.name, incoming_budget);
        if (entry.old_hash != "-" && old == entry.old_hash) {
            if (live == "-" && next == entry.new_hash) undo.push_back({false, true});
            else if (entry.new_hash != "-" && live == entry.new_hash && next == "-") undo.push_back({true, true});
            else return false;
        } else if (old == "-" && live == entry.old_hash && next == entry.new_hash) {
            undo.push_back({false, false});
        } else if (entry.old_hash == "-" && old == "-" && entry.new_hash != "-" &&
                   live == entry.new_hash && next == "-") {
            undo.push_back({true, false});
        } else {
            return false;
        }
    }
    for (std::size_t i = 0; i < undo.size(); ++i) {
        const auto& name = record.managed[i].name;
        if (undo[i].return_incoming && !move(target, incoming.fd, name, name)) return false;
        if (undo[i].restore_saved && !move(saved.fd, target, name, name)) return false;
    }
    // The restored layout is durable. Clearing the journal is the last rename.
    return move(store, store, "pending", "clearing") && remove_owned(store, "clearing");
}

bool finish_commit(int store, std::uintmax_t identity, int target) {
    const File committed(openat(store, "committed", directory_flags));
    Record record;
    if (committed.fd < 0 || !read_record(committed.fd, identity, record)) return false;
    const File saved(openat(committed.fd, "saved", directory_flags));
    if (saved.fd < 0) return false;
    Budget live_budget, saved_budget;
    for (const auto& entry : record.managed)
        if (fingerprint(target, entry.name, live_budget) != entry.new_hash ||
            fingerprint(saved.fd, entry.name, saved_budget) != entry.old_hash)
            return false;
    if (kind(store, "previous") != Kind::absent && !move(store, store, "previous", "retired")) return false;
    return move(store, store, "committed", "previous") && remove_owned(store, "retired");
}

Result restore(int target, int store, std::uintmax_t identity) {
    const auto pending = kind(store, "pending"), committed = kind(store, "committed");
    const auto previous = kind(store, "previous"), retired = kind(store, "retired");
    if ((pending != Kind::absent && committed != Kind::absent) ||
        (pending != Kind::absent && pending != Kind::directory) ||
        (committed != Kind::absent && committed != Kind::directory) ||
        (previous != Kind::absent && previous != Kind::directory) ||
        (retired != Kind::absent && retired != Kind::directory))
        return Result::recovery_required;
    if (!remove_owned(store, "preparing") || !remove_owned(store, "clearing")) return Result::recovery_required;
    if (pending == Kind::directory && !recover_pending(target, store, identity)) return Result::recovery_required;
    if (committed == Kind::directory && !finish_commit(store, identity, target)) return Result::recovery_required;
    return remove_owned(store, "retired") ? Result::complete : Result::recovery_required;
}

Result apply(int target, int store, int incoming, const Record& record) {
    if (mkdirat(store, "preparing", 0700) != 0) return Result::io_error;
    const File transaction(openat(store, "preparing", directory_flags));
    if (transaction.fd < 0 || mkdirat(transaction.fd, "saved", 0700) != 0) return Result::io_error;
    const File saved(openat(transaction.fd, "saved", directory_flags));
    if (saved.fd < 0 || !sync(saved.fd) || !sync(incoming) || !sync(target) || !write_record(transaction.fd, record) ||
        !move(store, store, "preparing", "pending")) return Result::recovery_required;
    for (const auto& entry : record.managed) {
        if (entry.old_hash != "-" && !move(target, saved.fd, entry.name, entry.name)) return Result::recovery_required;
        if (entry.new_hash != "-" && !move(incoming, target, entry.name, entry.name)) return Result::recovery_required;
    }
    if (!move(store, store, "pending", "committed")) return Result::recovery_required;
    return finish_commit(store, record.target, target) ? Result::complete : Result::recovery_required;
}

struct Lock {
    File app, file;
    Lock(int target, int store, bool create = true) : app(openat(target, ".", directory_flags)),
        file(openat(store, "lock", (create ? O_RDWR | O_CREAT : O_RDONLY) | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC,
                    0600)) {}
    Result acquire() {
        struct stat info{};
        if (app.fd < 0 || file.fd < 0 || fstat(file.fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_nlink != 1)
            return Result::io_error;
        if (flock(file.fd, LOCK_EX | LOCK_NB) == 0 && flock(app.fd, LOCK_EX | LOCK_NB) == 0)
            return Result::complete;
        return errno == EWOULDBLOCK ? Result::busy : Result::io_error;
    }
};

} // namespace

std::string BuildRollbackManifest(int directory, std::string_view title, std::string_view revision) {
    std::array<unsigned, 3> parsed{};
    std::vector<std::string> names;
    if (!title_id(title) || !version(revision, parsed) || !entries(directory, names) || names.empty()) return {};
    std::string contents(manifest_header);
    contents.append("\n").append(title).append("\n").append(revision).append("\n");
    Budget budget;
    for (const auto& name : names) {
        const auto hash = fingerprint(directory, name, budget);
        if (hash.empty() || hash == "-") return {};
        contents.append(name).append("\t").append(hash).append("\n");
    }
    return contents.size() <= Detail::kManifestLimit ? contents : std::string{};
}

bool Detail::ReadSignedContents(std::string_view contents, std::string_view title, Manifest& manifest) {
    std::array<unsigned, 3> parsed{};
    if (contents.size() > kManifestLimit || !title_id(title) || read_line(contents) != manifest_header ||
        read_line(contents) != title) return false;
    manifest.version = read_line(contents);
    if (!version(manifest.version, parsed)) return false;
    while (!contents.empty()) {
        const auto line = read_line(contents);
        const auto tab = line.find('\t');
        if (tab == line.npos || manifest.entries.size() == max_entries) return false;
        const auto name = line.substr(0, tab), hash = line.substr(tab + 1);
        if (!component(name) || !digest_text(hash) || hash == "-" ||
            (!manifest.entries.empty() && manifest.entries.back().name >= name)) return false;
        manifest.entries.push_back({std::string(name), std::string(hash)});
    }
    return !manifest.entries.empty();
}

Result Detail::VerifiedRollback(int target, int store, const Manifest& installed, const Manifest& previous,
                                RollbackMode mode) {
    struct stat identity{};
    std::array<unsigned, 3> current{}, older{};
    if (!selected_dirs(target, store, identity) || !version(installed.version, current) ||
        !version(previous.version, older) || current <= older || kind(store, "previous") == Kind::absent)
        return Result::unavailable;
    Lock lock(target, store, false);
    if (const auto result = lock.acquire(); result != Result::complete) return result;
    for (const auto* name : {"preparing", "pending", "committed", "retired", "clearing"})
        if (kind(store, name) != Kind::absent) return Result::recovery_required;

    const File saved_release(openat(store, "previous", directory_flags));
    Record record;
    if (saved_release.fd < 0 || !read_record(saved_release.fd, identity.st_ino, record) || record.rollback ||
        record.after != installed.version || record.before != previous.version) return Result::unavailable;
    if (record.managed.size() != installed.entries.size()) return Result::unauthenticated;
    const File incoming(openat(saved_release.fd, "saved", directory_flags));
    if (incoming.fd < 0) return Result::unavailable;
    std::vector<std::string> release_names, saved_names;
    if (!entries(saved_release.fd, release_names) ||
        release_names != std::vector<std::string>{"release", "saved"} || !entries(incoming.fd, saved_names))
        return Result::changed;

    const bool flush = mode == RollbackMode::apply;
    Budget live_budget, saved_budget;
    auto prior = previous.entries.begin();
    auto saved = saved_names.begin();
    for (std::size_t i = 0; i < record.managed.size(); ++i) {
        auto& entry = record.managed[i];
        const auto& selected = installed.entries[i];
        if (entry.name != selected.name || entry.new_hash != selected.hash) return Result::unauthenticated;
        while (prior != previous.entries.end() && prior->name < entry.name) {
            // An older-only entry was never moved by the update. It must still
            // match the previous manifest to offer an exact rollback.
            if (fingerprint(target, prior->name, live_budget) != prior->hash) return Result::changed;
            ++prior;
        }
        const std::string_view expected = prior != previous.entries.end() && prior->name == entry.name ?
            std::string_view(prior++->hash) : "-";
        if (entry.old_hash != expected) return Result::unauthenticated;
        if (entry.old_hash != "-") {
            if (saved == saved_names.end() || *saved != entry.name) return Result::changed;
            ++saved;
        }
        if (fingerprint(target, entry.name, live_budget, flush) != entry.new_hash ||
            fingerprint(incoming.fd, entry.name, saved_budget, flush) != entry.old_hash) return Result::changed;
        std::swap(entry.old_hash, entry.new_hash);
    }
    if (saved != saved_names.end()) return Result::changed;
    for (; prior != previous.entries.end(); ++prior)
        if (fingerprint(target, prior->name, live_budget) != prior->hash) return Result::changed;

    if (!flush) return Result::complete;
    std::swap(record.before, record.after);
    record.rollback = true;
    return apply(target, store, incoming.fd, record);
}

Result Recover(int target, int store) {
    struct stat identity{};
    if (!selected_dirs(target, store, identity)) return Result::unavailable;
    Lock lock(target, store);
    if (const auto result = lock.acquire(); result != Result::complete) return result;
    return restore(target, store, identity.st_ino);
}

Result Install(int target, int store, std::string_view installed, std::string_view offered) {
    struct stat identity{};
    std::array<unsigned, 3> before{}, after{};
    if (!selected_dirs(target, store, identity) || !version(installed, before) || !version(offered, after) ||
        before >= after) return Result::unavailable;
    Lock lock(target, store);
    if (const auto result = lock.acquire(); result != Result::complete) return result;
    if (const auto result = restore(target, store, identity.st_ino); result != Result::complete) return result;
    const File staged(incoming_folder(store, false));
    std::vector<std::string> names;
    if (staged.fd < 0 || !entries(staged.fd, names) || names.empty()) return Result::unavailable;
    Record record{identity.st_ino, std::string(installed), std::string(offered), false, {}};
    Budget old_budget, new_budget;
    for (const auto& name : names) {
        Entry entry{name, fingerprint(target, name, old_budget, true), fingerprint(staged.fd, name, new_budget, true)};
        if (entry.old_hash.empty() || entry.new_hash.empty() || entry.new_hash == "-") return Result::changed;
        record.managed.push_back(std::move(entry));
    }
    return apply(target, store, staged.fd, record);
}

Result Rollback(int target, int store, std::string_view installed) {
    struct stat identity{};
    std::array<unsigned, 3> current{};
    if (!selected_dirs(target, store, identity) || !version(installed, current)) return Result::unavailable;
    Lock lock(target, store);
    if (const auto result = lock.acquire(); result != Result::complete) return result;
    if (const auto result = restore(target, store, identity.st_ino); result != Result::complete) return result;
    const File previous(openat(store, "previous", directory_flags));
    Record record;
    if (previous.fd < 0 || !read_record(previous.fd, identity.st_ino, record) || record.after != installed)
        return Result::unavailable;
    const File incoming(incoming_folder(store, true));
    if (incoming.fd < 0) return Result::unavailable;
    std::swap(record.before, record.after);
    record.rollback = true;
    Budget old_budget, new_budget;
    for (auto& entry : record.managed) {
        std::swap(entry.old_hash, entry.new_hash);
        if (fingerprint(target, entry.name, old_budget, true) != entry.old_hash ||
            fingerprint(incoming.fd, entry.name, new_budget, true) != entry.new_hash)
            return Result::changed;
    }
    return apply(target, store, incoming.fd, record);
}

} // namespace Nightshade::ReleaseTransaction
