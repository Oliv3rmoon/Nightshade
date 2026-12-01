// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "phone_store.h"

#include "../systems/directory_fd.h"
#include "../update_check/self_update_sha256.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <limits>
#include <string_view>
#include <sys/file.h>

namespace Nightshade::PhoneTransfer {
namespace {
constexpr std::size_t kMaxChunk = 1u << 20;
constexpr std::uint64_t kMaxSize = std::numeric_limits<off_t>::max();
constexpr char kStaging[] = ".nightshade-upload";
constexpr std::string_view kReceiptHeader = "nightshade-upload/1\n";
constexpr int kRead = O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC;
constexpr int kWrite = O_RDWR | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC;
constexpr int kNew = kWrite | O_CREAT | O_EXCL;

struct File {
    int fd = -1;
    ~File() { if (fd >= 0) ::close(fd); }
    File() = default;
    explicit File(int value) : fd(value) {}
    File(const File&) = delete;
    File& operator=(const File&) = delete;
};

Result Problem(int status, const char* message, std::uint64_t offset = 0, bool complete = false) {
    return {status, offset, complete, message};
}
Result Ok(std::uint64_t offset, bool complete = false) { return {200, offset, complete, {}}; }
Result Cancelled(std::uint64_t offset = 0) {
    return Problem(409, "The upload receiver stopped. Resume after restarting it.", offset);
}
Result StorageProblem(int error, const char* message, std::uint64_t offset = 0) {
    return Problem(error == ENOSPC || error == EDQUOT || error == EFBIG ? 507 : 500, message, offset);
}
bool Hex(std::string_view value, std::size_t length) {
    return value.size() == length && value.find_first_not_of("0123456789abcdef") == value.npos;
}
bool ValidId(std::string_view id) { return Hex(id, 32); }
bool ValidName(std::string_view name) {
    if (name.empty() || name.size() > 255 || name.front() == '.' || name.back() == ' ' || name.back() == '.')
        return false;
    return std::none_of(name.begin(), name.end(), [](unsigned char byte) {
        return byte < 32 || byte == 127 || byte == '/' || byte == '\\' || byte == ':';
    });
}
bool RegularOwned(const struct stat& info) {
    return S_ISREG(info.st_mode) && info.st_uid == ::geteuid() && !(info.st_mode & (S_IWGRP | S_IWOTH));
}
bool Sync(int fd) {
    int result;
    do { result = ::fsync(fd); } while (result < 0 && errno == EINTR);
    return result == 0;
}
bool ReadAt(int fd, std::span<std::uint8_t> bytes, std::uint64_t offset) {
    while (!bytes.empty()) {
        const auto received = ::pread(fd, bytes.data(), bytes.size(), static_cast<off_t>(offset));
        if (received < 0 && errno == EINTR) continue;
        if (received <= 0) return false;
        bytes = bytes.subspan(static_cast<std::size_t>(received));
        offset += static_cast<std::size_t>(received);
    }
    return true;
}
bool WriteAt(int fd, std::span<const std::uint8_t> bytes, std::uint64_t offset = 0) {
    while (!bytes.empty()) {
        const auto written = ::pwrite(fd, bytes.data(), bytes.size(), static_cast<off_t>(offset));
        if (written < 0 && errno == EINTR) continue;
        if (written == 0) errno = EIO;
        if (written <= 0) return false;
        bytes = bytes.subspan(static_cast<std::size_t>(written));
        offset += static_cast<std::size_t>(written);
    }
    return true;
}

struct Staging {
    File root, directory;
    Result result = Ok(0);
    explicit Staging(const std::string& path, bool create) {
        int error;
        root.fd = Systems::OpenDirectoryNoLinks(path, error, Systems::DirectoryRootAliases::darwin_temporary);
        if (root.fd < 0) {
            result = StorageProblem(error, "The configured game folder could not be opened safely.");
            return;
        }
        if (create && ::mkdirat(root.fd, kStaging, 0700) != 0 && errno != EEXIST) {
            result = StorageProblem(errno, "The private upload folder could not be created.");
            return;
        }
        directory.fd = ::openat(root.fd, kStaging, Systems::kDirectoryFlags);
        if (directory.fd < 0) {
            result = !create && errno == ENOENT ? Problem(404, "Unknown upload.") :
                StorageProblem(errno, "The private upload folder could not be opened safely.");
            return;
        }
        struct stat info{}, parent{};
        if (::fstat(root.fd, &parent) != 0 || ::fstat(directory.fd, &info) != 0 || !S_ISDIR(info.st_mode) ||
            info.st_dev != parent.st_dev || info.st_uid != ::geteuid() ||
            (info.st_mode & (S_IWGRP | S_IWOTH))) {
            result = Problem(500, "The private upload folder is unsuitable for atomic delivery.");
            return;
        }
        if (::flock(directory.fd, LOCK_EX | LOCK_NB) != 0) {
            result = errno == EWOULDBLOCK || errno == EAGAIN ? Problem(409, "Another upload operation is active. Retry.") :
                StorageProblem(errno, "The private upload folder could not be locked.");
        }
    }
};

struct Paths {
    std::string receipt, part, delivered;
    explicit Paths(const std::string& id) : receipt(id + ".receipt"), part(id + ".part"), delivered(id + ".done") {}
};
struct Receipt {
    std::string name, hash;
    std::uint64_t size = 0;
    bool operator==(const Receipt&) const = default;
};

Result ReadReceipt(const Staging& staging, const Paths& paths, Receipt& receipt) {
    const File file(::openat(staging.directory.fd, paths.receipt.c_str(), kRead));
    if (file.fd < 0) return errno == ENOENT ? Problem(404, "Unknown upload.") :
        StorageProblem(errno, "The upload receipt could not be opened safely.");
    struct stat info{};
    std::array<std::uint8_t, 384> buffer{};
    const auto invalid = [] { return Problem(500, "The stored upload receipt is invalid."); };
    if (::fstat(file.fd, &info) != 0 || !RegularOwned(info) || info.st_nlink != 1 ||
        info.st_size <= 0 || static_cast<std::uint64_t>(info.st_size) > buffer.size()) return invalid();
    const auto data = std::span(buffer).first(static_cast<std::size_t>(info.st_size));
    if (!ReadAt(file.fd, data, 0)) return invalid();
    auto text = std::string_view(reinterpret_cast<const char*>(data.data()), data.size());
    if (!text.starts_with(kReceiptHeader)) return invalid();
    text.remove_prefix(kReceiptHeader.size());
    const auto count_end = text.find('\n');
    if (count_end == text.npos) return invalid();
    const auto parsed = std::from_chars(text.data(), text.data() + count_end, receipt.size);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + count_end ||
        !receipt.size || receipt.size > kMaxSize) return invalid();
    text.remove_prefix(count_end + 1);
    const auto hash_end = text.find('\n');
    if (hash_end != 64 || !Hex(text.substr(0, hash_end), 64)) return invalid();
    receipt.hash = text.substr(0, hash_end);
    receipt.name = text.substr(hash_end + 1);
    return ValidName(receipt.name) ? Ok(0) : invalid();
}

Result PublishReceipt(const Staging& staging, const Paths& paths, const Receipt& receipt) {
    static std::atomic<unsigned> sequence{0};
    const auto temporary = paths.receipt + ".tmp-" + std::to_string(::getpid()) + "-" +
        std::to_string(sequence.fetch_add(1, std::memory_order_relaxed));
    const int directory = staging.directory.fd;
    const File file(::openat(directory, temporary.c_str(), kNew, 0600));
    if (file.fd < 0) return StorageProblem(errno, "The upload receipt could not be created.");
    const std::string data = std::string(kReceiptHeader) + std::to_string(receipt.size) + "\n" +
        receipt.hash + "\n" + receipt.name;
    const auto bytes = std::span(reinterpret_cast<const std::uint8_t*>(data.data()), data.size());
    // The private directory is locked and the receipt has already been checked for absence.
    if (!WriteAt(file.fd, bytes) || !Sync(file.fd) ||
        ::renameat(directory, temporary.c_str(), directory, paths.receipt.c_str()) != 0) {
        const auto error = errno;
        ::unlinkat(directory, temporary.c_str(), 0);
        return StorageProblem(error, "The upload receipt could not be stored.");
    }
    if (!Sync(directory) || !Sync(staging.root.fd))
        return StorageProblem(errno, "The upload receipt could not be synchronized.");
    return Ok(0);
}

bool NamesFile(const File& file, int directory, const std::string& name) {
    struct stat open{}, named{};
    return ::fstat(file.fd, &open) == 0 && ::fstatat(directory, name.c_str(), &named, AT_SYMLINK_NOFOLLOW) == 0 &&
        S_ISREG(open.st_mode) && S_ISREG(named.st_mode) && open.st_dev == named.st_dev && open.st_ino == named.st_ino;
}
Result Verify(const File& part, const Receipt& receipt, const std::atomic<bool>& cancelled) {
    self_update_sha256 hash{};
    self_update_sha256_start(&hash);
    std::array<std::uint8_t, 16384> buffer{};
    for (std::uint64_t offset = 0; offset < receipt.size;) {
        if (cancelled.load()) return Cancelled(receipt.size);
        auto bytes = std::span(buffer).first(static_cast<std::size_t>(std::min<std::uint64_t>(buffer.size(), receipt.size - offset)));
        if (!ReadAt(part.fd, bytes, offset))
            return Problem(500, "The staged game could not be verified.", receipt.size);
        self_update_sha256_add(&hash, bytes.data(), bytes.size());
        offset += bytes.size();
    }
    if (cancelled.load()) return Cancelled(receipt.size);
    std::array<std::uint8_t, 32> digest{};
    std::array<char, 65> encoded{};
    self_update_sha256_finish(&hash, digest.data());
    self_update_sha256_hex(digest.data(), encoded.data());
    return receipt.hash == encoded.data() ? Ok(receipt.size) :
        Problem(422, "The game's SHA-256 does not match.", receipt.size);
}
void ReleasePart(const Staging& staging, const Paths& paths, const Receipt& receipt, const File& part) {
    if (NamesFile(part, staging.root.fd, receipt.name) && NamesFile(part, staging.directory.fd, paths.part) &&
        ::unlinkat(staging.directory.fd, paths.part.c_str(), 0) == 0) (void)Sync(staging.directory.fd);
}
Result Complete(const Staging& staging, const Paths& paths, const Receipt& receipt, const File& part) {
    const int directory = staging.directory.fd;
    if (!Sync(staging.root.fd))
        return StorageProblem(errno, "The delivered game could not be synchronized.", receipt.size);
    const File marker(::openat(directory, paths.delivered.c_str(), kNew, 0600));
    if (marker.fd < 0 || !Sync(marker.fd) || !Sync(directory))
        return StorageProblem(errno, "Delivery occurred, but its receipt could not be synchronized. Retry.", receipt.size);
    // The final directory entry is independent of this staging name.
    ReleasePart(staging, paths, receipt, part);
    return Ok(receipt.size, true);
}

Result Inspect(const Staging& staging, const Paths& paths, const Receipt& receipt, File& part,
               const std::atomic<bool>& cancelled, bool writing = false) {
    const int directory = staging.directory.fd;
    struct stat info{};
    if (::fstatat(directory, paths.delivered.c_str(), &info, AT_SYMLINK_NOFOLLOW) == 0) {
        if (!RegularOwned(info) || info.st_nlink != 1 || info.st_size != 0)
            return Problem(500, "The delivery marker is invalid.");
        const File leftover(::openat(directory, paths.part.c_str(), kRead));
        if (leftover.fd >= 0 && !cancelled.load()) ReleasePart(staging, paths, receipt, leftover);
        return Ok(receipt.size, true);
    }
    if (errno != ENOENT) return StorageProblem(errno, "The delivery marker could not be read.");
    part.fd = ::openat(directory, paths.part.c_str(), writing ? kWrite : kRead);
    if (part.fd < 0) return errno == ENOENT ? Ok(0) : StorageProblem(errno, "The staged game could not be opened safely.");
    if (::fstat(part.fd, &info) != 0 || !RegularOwned(info) || info.st_size < 0 ||
        static_cast<std::uint64_t>(info.st_size) > receipt.size)
        return Problem(500, "The staged game has invalid storage metadata.");
    const auto offset = static_cast<std::uint64_t>(info.st_size);
    if (info.st_nlink == 1) return Ok(offset);
    // Recover a process restart between linking the game and recording delivery.
    if (info.st_nlink == 2 && offset == receipt.size && NamesFile(part, staging.root.fd, receipt.name)) {
        const auto checked = Verify(part, receipt, cancelled);
        if (checked.status != 200) return checked;
        if (cancelled.load()) return Cancelled(receipt.size);
        return Complete(staging, paths, receipt, part);
    }
    return Problem(409, "The staged game is linked outside its upload.", offset);
}
} // namespace

Store::Store(const std::string& directory) : directory_(directory) {}
void Store::Cancel() { cancelled_.store(true); }

Result Store::Begin(const std::string& id, const std::string& name, std::uint64_t size, const std::string& sha256) {
    if (cancelled_.load()) return Cancelled();
    if (!ValidId(id) || !ValidName(name) || !size || size > kMaxSize || sha256.size() != 64)
        return Problem(400, "Invalid upload ID, filename, size or SHA-256.");
    Receipt requested{name, sha256, size};
    for (char& digit : requested.hash) if (digit >= 'A' && digit <= 'F') digit += 'a' - 'A';
    if (!Hex(requested.hash, 64))
        return Problem(400, "Invalid upload ID, filename, size or SHA-256.");
    const Staging staging(directory_, true);
    if (staging.result.status != 200) return staging.result;
    const Paths paths(id);
    Receipt existing;
    const auto found = ReadReceipt(staging, paths, existing);
    if (found.status == 200) {
        if (existing != requested) return Problem(409, "This upload ID already belongs to a different file.");
        File part;
        return Inspect(staging, paths, existing, part, cancelled_);
    }
    if (found.status != 404) return found;
    struct stat info{};
    if (::fstatat(staging.root.fd, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) == 0)
        return Problem(409, "A game with this filename already exists.");
    if (errno != ENOENT) return StorageProblem(errno, "The destination filename could not be checked.");
    for (const auto* file : {&paths.part, &paths.delivered}) {
        if (::fstatat(staging.directory.fd, file->c_str(), &info, AT_SYMLINK_NOFOLLOW) == 0)
            return Problem(409, "This upload ID conflicts with existing staged storage.");
        if (errno != ENOENT) return StorageProblem(errno, "The staging filename could not be checked.");
    }
    return cancelled_.load() ? Cancelled() : PublishReceipt(staging, paths, requested);
}

Result Store::Status(const std::string& id) {
    if (!ValidId(id)) return Problem(400, "Invalid upload ID.");
    const Staging staging(directory_, false);
    if (staging.result.status != 200) return staging.result;
    const Paths paths(id);
    Receipt receipt;
    const auto found = ReadReceipt(staging, paths, receipt);
    if (found.status != 200) return found;
    File part;
    return Inspect(staging, paths, receipt, part, cancelled_);
}

Result Store::Append(const std::string& id, std::uint64_t offset, std::span<const std::uint8_t> chunk) {
    if (cancelled_.load()) return Cancelled();
    if (!ValidId(id) || chunk.empty() || chunk.size() > kMaxChunk)
        return Problem(400, "Invalid upload ID or chunk size.");
    const Staging staging(directory_, false);
    if (staging.result.status != 200) return staging.result;
    const Paths paths(id);
    Receipt receipt;
    const auto found = ReadReceipt(staging, paths, receipt);
    if (found.status != 200) return found;
    File part;
    const auto current = Inspect(staging, paths, receipt, part, cancelled_, true);
    if (current.status != 200) return current;
    if (current.complete || current.offset != offset)
        return Problem(409, "The upload position has changed.", current.offset, current.complete);
    if (chunk.size() > receipt.size - offset)
        return Problem(400, "The chunk extends beyond the declared game size.", offset);
    if (cancelled_.load()) return Cancelled(offset);
    const bool creating = part.fd < 0;
    if (creating) part.fd = ::openat(staging.directory.fd, paths.part.c_str(), kNew, 0600);
    if (part.fd < 0) return StorageProblem(errno, "The staged game could not be created.", offset);
    if (!WriteAt(part.fd, chunk, offset) || !Sync(part.fd) || (creating && !Sync(staging.directory.fd))) {
        const auto error = errno;
        if (::ftruncate(part.fd, static_cast<off_t>(offset)) == 0) (void)Sync(part.fd);
        struct stat info{};
        if (::fstat(part.fd, &info) == 0 && info.st_size >= 0) offset = static_cast<std::uint64_t>(info.st_size);
        return StorageProblem(error, "The staged chunk could not be stored.", offset);
    }
    return Ok(offset + chunk.size());
}

Result Store::Finish(const std::string& id) {
    if (cancelled_.load()) return Cancelled();
    if (!ValidId(id)) return Problem(400, "Invalid upload ID.");
    const Staging staging(directory_, false);
    if (staging.result.status != 200) return staging.result;
    const Paths paths(id);
    Receipt receipt;
    const auto found = ReadReceipt(staging, paths, receipt);
    if (found.status != 200) return found;
    File part;
    const auto current = Inspect(staging, paths, receipt, part, cancelled_);
    if (current.status != 200 || current.complete) return current;
    if (current.offset != receipt.size) return Problem(409, "The game is still incomplete.", current.offset);
    const auto checked = Verify(part, receipt, cancelled_);
    if (checked.status != 200) return checked;
    if (!NamesFile(part, staging.directory.fd, paths.part))
        return Problem(409, "The staged filename changed before delivery.", current.offset);
    if (cancelled_.load()) return Cancelled(current.offset);
    if (::linkat(staging.directory.fd, paths.part.c_str(), staging.root.fd, receipt.name.c_str(), 0) != 0) {
        if (errno == EEXIST) return Problem(409, "A game with this filename already exists.", current.offset);
        return StorageProblem(errno, "The game could not be delivered atomically to this folder.", current.offset);
    }
    return Complete(staging, paths, receipt, part);
}
} // namespace Nightshade::PhoneTransfer
