// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "cover_art.h"
#include "remote/http.h"
#include "remote/service_origin.h"
#include "systems/catalog.h"
#include "systems/directory_fd.h"
#include "systems/file_stamp.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <thread>
#include <unordered_map>

namespace Nightshade::AutomaticCovers {

inline constexpr std::string_view kReference = "nightshade-cover:";
inline constexpr std::size_t kMaxResponse = 4u << 20;
inline constexpr std::uintmax_t kMaxMedia = 512u << 20;

struct Media {
    Systems::System system;
    std::string path;
    Systems::FileStamp stamp;
    std::uint64_t title_id = 0;
    bool operator==(const Media&) const = default;
};

inline std::optional<Media> DescribeMedia(Systems::System system, const std::string& path,
                                          std::uint64_t title_id = 0) {
    const auto stamp = Systems::FileStamp::Read(path);
    if (!stamp || !stamp->size || (system == Systems::System::switch1 && !title_id)) return {};
    if (system != Systems::System::switch1) {
        auto extension = std::filesystem::path(path).extension().string();
        for (auto& c : extension)
            if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        // Descriptors name other files. Their bytes alone do not identify the game.
        if (stamp->size > kMaxMedia || extension == ".cue" || extension == ".gdi" ||
            extension == ".ccd" || extension == ".mds" || extension == ".m3u") return {};
    }
    return Media{system, path, *stamp, title_id};
}

inline std::string Identity(const Media& media, const std::atomic<bool>& stop) {
    const auto& id = Systems::Describe(media.system).id;
    if (stop.load() || Systems::FileStamp::Read(media.path) != media.stamp) return {};
    if (media.system == Systems::System::switch1) {
        if (!media.title_id) return {};
        char title[17];
        std::snprintf(title, sizeof(title), "%016llx", static_cast<unsigned long long>(media.title_id));
        return std::string(id) + "/title-id/" + title;
    }
    if (!media.stamp.size || media.stamp.size > kMaxMedia) return {};
    const std::filesystem::path path(media.path);
    struct Close { int fd; ~Close() { if (fd >= 0) ::close(fd); } };
    int error = 0;
    const Close folder{Systems::OpenDirectoryNoLinks(path.parent_path().string(), error,
                                                     Systems::DirectoryRootAliases::darwin_temporary)};
    if (folder.fd < 0) return {};
    const Close file{::openat(folder.fd, path.filename().c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)};
    if (file.fd < 0) return {};
    const auto same_file = [&] {
        struct stat status{};
        return ::fstat(file.fd, &status) == 0 && Systems::FileStamp::FromStat(status) == media.stamp;
    };
    if (!same_file()) return {};
    self_update_sha256 hash;
    self_update_sha256_start(&hash);
    std::array<std::uint8_t, 65536> buffer;
    for (std::uintmax_t remaining = media.stamp.size; remaining;) {
        if (stop.load()) return {};
        const auto count = ::read(file.fd, buffer.data(), std::min<std::uintmax_t>(remaining, buffer.size()));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return {};
        self_update_sha256_add(&hash, buffer.data(), static_cast<std::size_t>(count));
        remaining -= static_cast<std::uintmax_t>(count);
    }
    if (!same_file() || stop.load()) return {};
    std::array<std::uint8_t, 32> digest;
    self_update_sha256_finish(&hash, digest.data());
    char hex[65];
    self_update_sha256_hex(digest.data(), hex);
    return std::string(id) + "/file-sha256/" + hex;
}

class Worker {
public:
    Worker(std::string origin, std::string cache)
        : origin_(Network::HttpsOrigin(origin)), cache_(std::move(cache)) {}

    ~Worker() {
        {
            const std::lock_guard lock(lock_);
            stop_ = true;
        }
        changed_.notify_all();
        if (thread_.joinable()) thread_.join();
    }

    bool Enabled() const { return !origin_.empty(); }

    std::string Remember(const std::string& game, Media media) {
        if (!Enabled() || game.empty() || game.size() > 4096) return {};
        const auto reference = std::string(kReference) + game;
        const std::lock_guard lock(lock_);
        auto found = entries_.find(reference);
        if (found == entries_.end()) {
            if (entries_.size() >= 16384) return {};
            entries_.emplace(reference, Entry{std::move(media), {}, {}, false});
        } else if (!(found->second.media == media)) {
            found->second = Entry{std::move(media), {}, {}, false};
        }
        return reference;
    }

    // Called while drawing. Only resolve a cached result or queue the user's visible card.
    std::string Ready(const std::string& reference, bool first = false) {
        const std::lock_guard lock(lock_);
        const auto found = entries_.find(reference);
        if (found == entries_.end()) return {};
        auto& entry = found->second;
        if (first && Systems::FileStamp::Read(entry.media.path) != entry.media.stamp) {
            const auto item = std::make_pair(reference, entry.media);
            queue_.erase(std::remove(queue_.begin(), queue_.end(), item), queue_.end());
            entries_.erase(found);
            return {};
        }
        if (!entry.cached.empty()) return entry.cached;
        if (entry.queued) {
            if (first) {
                const auto queued = std::find_if(queue_.begin(), queue_.end(), [&](const auto& item) {
                    return item.first == reference && item.second == entry.media;
                });
                if (queued != queue_.end()) std::rotate(queue_.begin(), queued, std::next(queued));
            }
            // A running transfer is absent from the queue and needs no second request.
            return {};
        }
        if (Clock::now() < entry.retry) return {};
        if (queue_.size() >= 16) {
            if (!first) return {};
            const auto& [last_reference, last_media] = queue_.back();
            const auto last = entries_.find(last_reference);
            if (last != entries_.end() && last->second.media == last_media) last->second.queued = false;
            queue_.pop_back();
        }
        if (!thread_.joinable()) {
            try {
                thread_ = std::thread([this] { Run(); });
            } catch (...) {
                entry.retry = Clock::now() + std::chrono::minutes(3);
                return {};
            }
        }
        if (first) queue_.emplace_front(reference, entry.media);
        else queue_.emplace_back(reference, entry.media);
        entry.queued = true;
        changed_.notify_one();
        return {};
    }

private:
    using Clock = std::chrono::steady_clock;
    struct Entry {
        Media media;
        std::string cached;
        Clock::time_point retry;
        bool queued;
    };

    bool CanStore() const {
        std::error_code error;
        std::filesystem::directory_iterator files(cache_, error), end;
        for (std::size_t seen = 0, covers = 0; !error && files != end; files.increment(error)) {
            if (++seen > 2048) return false;
            const auto name = files->path().filename().string();
            if (name.starts_with("cover-") && name.ends_with(".tga") && ++covers >= 1024) return false;
        }
        return !error;
    }

    std::string Fetch(const Media& media) const {
        const auto identity = Identity(media, stop_);
        if (identity.empty()) return {};
        struct Close { int fd; ~Close() { if (fd >= 0) ::close(fd); } };
        int error = 0;
        const Close directory{Systems::OpenDirectoryNoLinks(cache_, error, Systems::DirectoryRootAliases::darwin_temporary,
                                                            Systems::DirectoryCreation::missing)};
        if (directory.fd < 0) return {};
        const auto filename = "cover-" + CoverArt::Hash(origin_ + "/" + identity) + ".tga";
        const auto path = cache_ + "/" + filename;
        struct stat status{};
        constexpr std::uintmax_t encoded_size = 18 + 512 * 512 * 4;
        if (::fstatat(directory.fd, filename.c_str(), &status, AT_SYMLINK_NOFOLLOW) == 0 &&
            S_ISREG(status.st_mode) && status.st_size == encoded_size) {
            return Systems::FileStamp::Read(media.path) == media.stamp ? path : std::string{};
        }
        if (!CanStore() || stop_.load()) return {};
        const auto url = origin_ + "/v1/covers/" + identity;
        struct Transfer {
            const std::atomic<bool>& stop;
            std::vector<std::uint8_t> bytes;
        } transfer{stop_, {}};
        remote_http_request request{};
        request.url = url.c_str();
        request.https_only = 1;
        request.no_redirects = 1;
        request.timeout_ms = 9000;
        request.user_agent = "Nightshade/1";
        request.user = &transfer;
        request.begin = [](void*, int status, std::uint64_t length) -> int {
            return status == 200 && length <= kMaxResponse;
        };
        request.stop = [](void* user) -> int { return static_cast<Transfer*>(user)->stop.load(); };
        request.sink = [](void* user, const void* data, std::size_t size) -> int {
            auto& work = *static_cast<Transfer*>(user);
            if (work.stop.load() || size > kMaxResponse - work.bytes.size()) return 0;
            const auto* first = static_cast<const std::uint8_t*>(data);
            try {
                work.bytes.insert(work.bytes.end(), first, first + size);
            } catch (...) {
                return 0;
            }
            return 1;
        };
        remote_http_result result{};
        if (remote_http_run(&request, &result) != 0 || result.status != 200 || stop_.load()) return {};
        const auto& bytes = transfer.bytes;
        if (bytes.size() < 8) return {};
        const auto extension = bytes[0] == 0xff && bytes[1] == 0xd8 ? ".jpg" : ".png";
        pe::gfx::Image image;
        if (!pe::gfx::decode_cover_image(bytes, extension, &image, &stop_)) return {};
        const auto encoded = CoverArt::Encode(image);
        if (stop_.load() || Systems::FileStamp::Read(media.path) != media.stamp) return {};
        return CoverArt::WriteAt(directory.fd, filename, encoded) ? path : std::string{};
    }

    void Run() {
        std::unique_lock lock(lock_);
        while (!stop_.load()) {
            changed_.wait(lock, [this] { return stop_.load() || !queue_.empty(); });
            if (stop_.load()) break;
            auto [reference, media] = std::move(queue_.front());
            queue_.pop_front();
            lock.unlock();
            std::string cached;
            try {
                cached = Fetch(media);
            } catch (...) {
                // Artwork is optional. File or allocation errors leave the placeholder visible.
            }
            lock.lock();
            const auto found = entries_.find(reference);
            if (found != entries_.end() && found->second.media == media) {
                found->second.queued = false;
                found->second.cached = std::move(cached);
                found->second.retry = Clock::now() + std::chrono::minutes(3);
            }
        }
    }

    const std::string origin_, cache_;
    std::atomic<bool> stop_ = false;
    std::mutex lock_;
    std::condition_variable changed_;
    std::deque<std::pair<std::string, Media>> queue_;
    std::unordered_map<std::string, Entry> entries_;
    std::thread thread_;
};

} // namespace Nightshade::AutomaticCovers
