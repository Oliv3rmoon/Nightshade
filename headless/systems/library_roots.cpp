// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "library_roots.h"

#include "config.h"
#include "discovery.h"
#include "../update_check/self_update_sha256.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <fcntl.h>
#include <filesystem>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace Nightshade::Systems {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
constexpr char kManualFile[] = "systems.json";
constexpr char kManagedFile[] = "library-roots.json";
constexpr std::string_view kManagedIdPrefix = "managed-";
constexpr std::size_t kMaxFolders = 64;
constexpr std::size_t kMaxConfigBytes = 64u << 10;
constexpr int kDirectoryFlags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;

class File {
public:
    explicit File(int fd = -1) : fd_(fd) {}
    File(File&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {}
    File& operator=(File&& other) noexcept {
        Close();
        fd_ = std::exchange(other.fd_, -1);
        return *this;
    }
    ~File() { Close(); }
    int get() const { return fd_; }
    explicit operator bool() const { return fd_ >= 0; }
    bool Close() { return fd_ < 0 || ::close(std::exchange(fd_, -1)) == 0; }

private:
    int fd_;
};

bool AbsoluteFolder(std::string_view path) {
    return path.size() <= 4096 && path.starts_with('/') && ValidRelativePath(path.substr(1));
}

bool KnownSystem(System system) {
    return system != System::switch1 && Describe(system).system == system;
}

// Open one directory component at a time. O_NOFOLLOW on only the final
// component would leave aliases in the parents of an auxiliary folder.
File OpenFolder(std::string_view path, int& failure) {
    failure = EINVAL;
    if (!AbsoluteFolder(path)) return File{};
    File directory(::open("/", kDirectoryFlags));
    if (!directory) {
        failure = errno;
        return directory;
    }
    path.remove_prefix(1);
    while (!path.empty()) {
        const auto slash = path.find('/');
        const std::string part(path.substr(0, slash));
        File next(::openat(directory.get(), part.c_str(), kDirectoryFlags));
        if (!next) {
            failure = errno;
            return next;
        }
        directory = std::move(next);
        if (slash == path.npos) break;
        path.remove_prefix(slash + 1);
    }
    failure = 0;
    return directory;
}

File OpenConfig(const std::string& data_directory, bool create, int& failure) {
    const auto data = OpenFolder(data_directory, failure);
    if (!data) return File{};
    File config(::openat(data.get(), "config", kDirectoryFlags));
    if (!config && errno == ENOENT && create) {
        if (::mkdirat(data.get(), "config", 0700) != 0 && errno != EEXIST) {
            failure = errno;
            return File{};
        }
        config = File(::openat(data.get(), "config", kDirectoryFlags));
    }
    failure = config ? 0 : errno;
    return config;
}

// An absent file and a present but empty file are different. The latter is
// invalid JSON and remains intact until the user repairs it.
std::optional<std::string> ReadFile(int config, const char* name, std::string& error) {
    // systems.json has historically allowed a link to a user's own config.
    // The app-managed list must be a plain file in the configuration directory.
    const auto link_flags = std::string_view(name) == kManualFile ? 0 : O_NOFOLLOW;
    File file(::openat(config, name, O_RDONLY | O_NONBLOCK | O_CLOEXEC | link_flags));
    if (!file) {
        if (errno != ENOENT) error = std::string("Could not open ") + name + " as a plain configuration file.";
        return {};
    }
    struct stat status{};
    if (::fstat(file.get(), &status) != 0 || !S_ISREG(status.st_mode) || status.st_size < 0) {
        error = std::string(name) + " must be a plain configuration file.";
        return {};
    }
    if (static_cast<std::uintmax_t>(status.st_size) > kMaxConfigBytes) {
        error = std::string(name) + " is too large (64 KiB maximum).";
        return {};
    }

    std::string text;
    text.reserve(static_cast<std::size_t>(status.st_size));
    std::array<char, 4096> buffer;
    for (;;) {
        const auto count = ::read(file.get(), buffer.data(), buffer.size());
        if (count < 0 && errno == EINTR) continue;
        if (count == 0) return text;
        if (count < 0 || static_cast<std::size_t>(count) > kMaxConfigBytes - text.size()) {
            error = std::string("Could not read ") + name + " within the 64 KiB limit.";
            return {};
        }
        text.append(buffer.data(), static_cast<std::size_t>(count));
    }
}

std::string PhysicalPath(const std::string& path) {
    std::error_code error;
    const auto absolute = fs::canonical(path, error);
    return error ? path : absolute.string();
}

bool Conflicts(const std::vector<Root>& roots, const Root& candidate, const std::string& physical) {
    return std::any_of(roots.begin(), roots.end(), [&](const Root& previous) {
        if (previous.system != candidate.system) return false;
        // An older root takes priority where it actually scans. A later
        // parent or a folder beyond its depth limit can add new games.
        return previous.id == candidate.id || RootScansFolder(candidate.path, previous.path) ||
               RootScansFolder(physical, PhysicalPath(previous.path));
    });
}

std::string ManagedId(System system, const std::string& path) {
    const auto name = Describe(system).id;
    self_update_sha256 hash;
    self_update_sha256_start(&hash);
    self_update_sha256_add(&hash, name.data(), name.size());
    // Absolute paths begin with '/', so the system/path boundary is unambiguous.
    self_update_sha256_add(&hash, path.data(), path.size());
    std::array<std::uint8_t, 32> digest;
    self_update_sha256_finish(&hash, digest.data());
    std::array<char, 65> hex;
    self_update_sha256_hex(digest.data(), hex.data());
    return std::string(kManagedIdPrefix) + std::string(hex.data(), 64 - kManagedIdPrefix.size());
}

std::vector<Root> ParseManaged(std::string_view text, std::string& error) {
    const auto document = Json::parse(text, nullptr, false);
    if (!document.is_object() || !document.contains("version") || document["version"] != 1 ||
        !document.contains("roots") || !document["roots"].is_array() || document["roots"].size() > kMaxFolders) {
        error = "library-roots.json needs version 1 and at most 64 game folders.";
        return {};
    }

    std::vector<Root> roots;
    for (const auto& entry : document["roots"]) {
        if (!entry.is_object() || !entry.contains("system") || !entry["system"].is_string() ||
            !entry.contains("id") || !entry["id"].is_string() || !entry.contains("path") || !entry["path"].is_string()) {
            error = "Each managed game folder needs system, id and path strings.";
            return {};
        }
        const auto* system = Find(entry["system"].get<std::string_view>());
        const auto id = entry["id"].get<std::string>();
        const auto path = entry["path"].get<std::string>();
        if (!system || !KnownSystem(system->system) || !AbsoluteFolder(path) ||
            !id.starts_with(kManagedIdPrefix) || !ValidRootId(id)) {
            error = "library-roots.json contains an invalid game folder.";
            return {};
        }
        if (std::any_of(roots.begin(), roots.end(), [&](const Root& root) {
                return root.system == system->system && (root.id == id || root.path == path);
            })) {
            error = "library-roots.json contains a duplicate game folder or ID.";
            return {};
        }
        roots.push_back({system->system, id, path});
    }
    return roots;
}

struct StoredRoots {
    LibraryRoots library;
    std::optional<std::string> manual_text;
    std::optional<std::string> managed_text;
};

StoredRoots ReadConfig(int config, const std::string& data) {
    StoredRoots stored;
    auto& result = stored.library;
    stored.manual_text = ReadFile(config, kManualFile, result.error);
    if (!result.error.empty()) return stored;
    if (stored.manual_text) {
        auto manual = ParseConfiguration(*stored.manual_text, data);
        result.roots = std::move(manual.roots);
        result.error = std::move(manual.error);
        if (!result.error.empty()) return stored;
    } else {
        result.roots = DefaultRoots(data);
    }
    stored.managed_text = ReadFile(config, kManagedFile, result.error);
    if (!result.error.empty() || !stored.managed_text) return stored;
    result.managed = ParseManaged(*stored.managed_text, result.error);
    if (!result.error.empty()) return stored;

    for (const auto& root : result.managed) {
        // Keep disconnected paths visible in the managed list. Recheck live
        // roots before exposing them to the catalog, which accepts aliases for
        // legacy manual configuration.
        int failure = 0;
        if (!OpenFolder(root.path, failure) && failure != ENOENT) continue;
        if (!Conflicts(result.roots, root, root.path)) result.roots.push_back(root);
    }
    return stored;
}

bool WriteManaged(int config, const StoredRoots& stored, std::string& error) {
    Json document{{"version", 1}, {"roots", Json::array()}};
    for (const auto& root : stored.library.managed)
        document["roots"].push_back({{"system", Describe(root.system).id}, {"id", root.id}, {"path", root.path}});
    std::string text;
    try {
        text = document.dump(2) + "\n";
    } catch (const Json::type_error&) {
        error = "Game folder names must use valid UTF-8.";
        return false;
    }
    if (text.size() > kMaxConfigBytes) {
        error = "The managed folder list would exceed 64 KiB.";
        return false;
    }

    static std::atomic<unsigned> sequence{0};
    std::string temporary;
    File file;
    for (unsigned attempt = 0; attempt < 64; ++attempt) {
        temporary = std::string(kManagedFile) + ".pending." + std::to_string(::getpid()) + "." +
                    std::to_string(sequence.fetch_add(1, std::memory_order_relaxed));
        file = File(::openat(config, temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
        if (file || errno != EEXIST) break;
    }
    if (!file) {
        error = "Could not create a temporary managed folder list.";
        return false;
    }

    bool written = true;
    for (std::size_t at = 0; at < text.size();) {
        const auto count = ::write(file.get(), text.data() + at, text.size() - at);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { written = false; break; }
        at += static_cast<std::size_t>(count);
    }
    if (written && ::fsync(file.get()) != 0) written = false;
    if (!file.Close()) written = false;
    if (written) {
        // The advisory directory lock serializes in-app edits. Also preserve a
        // manual file edit made while this replacement was written.
        const auto manual = ReadFile(config, kManualFile, error);
        if (error.empty()) {
            const auto managed = ReadFile(config, kManagedFile, error);
            if (error.empty() && (manual != stored.manual_text || managed != stored.managed_text))
                error = "The game folder list changed while it was being saved. Try again.";
        }
        if (error.empty() && ::renameat(config, temporary.c_str(), config, kManagedFile) == 0) {
            if (::fsync(config) != 0 && errno != EINVAL && errno != ENOTSUP) {
                error = "The game folder list may already have changed. Its directory could not be synchronized.";
                return false;
            }
            return true;
        }
    }
    ::unlinkat(config, temporary.c_str(), 0);
    if (error.empty()) error = "The managed game folder list could not be saved.";
    return false;
}
} // namespace

LibraryRoots ReadLibraryRoots(const std::string& data_directory) {
    int failure = 0;
    const auto config = OpenConfig(data_directory, false, failure);
    if (!config && failure == ENOENT) return {DefaultRoots(data_directory), {}, {}};
    if (!config) return {{}, {}, "Could not open the game folder configuration directory."};
    return ReadConfig(config.get(), data_directory).library;
}

bool ChangeLibraryRoot(const std::string& data_directory, System system, const std::string& path,
                       bool add, std::string& error) {
    error.clear();
    const auto fail = [&](const char* message) { error = message; return false; };
    if (!KnownSystem(system)) return fail("This system cannot use additional game folders.");
    if (!AbsoluteFolder(path)) return fail("Choose an absolute game folder below the drive root.");

    int failure = 0;
    std::string canonical = path;
    if (add) {
        const auto selected = OpenFolder(path, failure);
        if (!selected) return fail("The game folder must be an accessible directory without symbolic links.");
        canonical = PhysicalPath(path);
        const auto verified = OpenFolder(canonical, failure);
        struct stat first{}, last{};
        if (!verified || ::fstat(selected.get(), &first) != 0 || ::fstat(verified.get(), &last) != 0 ||
            first.st_dev != last.st_dev || first.st_ino != last.st_ino)
            return fail("The game folder changed while it was being opened. Try again.");
    }

    auto config = OpenConfig(data_directory, add, failure);
    if (!config) {
        if (!add && failure == ENOENT) return fail("This game folder is not managed by Nightshade.");
        return fail("Could not open the game folder configuration directory.");
    }
    int locked;
    do { locked = ::flock(config.get(), LOCK_EX); } while (locked != 0 && errno == EINTR);
    if (locked != 0) return fail("Could not lock the game folder list for editing.");

    auto stored = ReadConfig(config.get(), data_directory);
    if (!stored.library.error.empty()) {
        error = std::move(stored.library.error);
        return false;
    }
    auto& managed = stored.library.managed;
    if (add) {
        if (managed.size() >= kMaxFolders) return fail("Nightshade can manage at most 64 additional game folders.");
        Root candidate{system, ManagedId(system, canonical), canonical};
        const bool registered = std::any_of(managed.begin(), managed.end(), [&](const Root& root) {
            return root.system == system && (root.id == candidate.id || root.path == candidate.path);
        });
        if (registered || Conflicts(stored.library.roots, candidate, canonical))
            return fail("This game folder is already registered or covered by an earlier folder for this system.");
        managed.push_back(std::move(candidate));
    } else {
        const auto found = std::find_if(managed.begin(), managed.end(), [&](const Root& root) {
            return root.system == system && root.path == path;
        });
        if (found == managed.end()) return fail("This game folder is not managed by Nightshade.");
        managed.erase(found);
    }
    return WriteManaged(config.get(), stored, error);
}
} // namespace Nightshade::Systems
