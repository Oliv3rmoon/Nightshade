// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "libretro/libretro.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace Nightshade::Retro {
// A bounded, memory-only save filesystem, plus the already-validated ROM as a
// read-only view. Session commits all saves with one atomic write. No callback
// opens paths on the real filesystem.
class SaveFiles {
public:
    using Bytes = std::vector<std::uint8_t>;
    using Collection = std::map<std::string, Bytes>;
    static constexpr std::size_t kLimit = 64u << 20, kMaxFiles = 16;
    ~SaveFiles() { Reset(); }
    SaveFiles() = default;
    SaveFiles(const SaveFiles&) = delete;
    SaveFiles& operator=(const SaveFiles&) = delete;
    void Reset() {
        for (auto* handle : handles_) delete handle;
        handles_.clear(); files_.clear(); failed_ = false;
        game_ = nullptr; game_path_.clear();
        if (active_ == this) active_ = nullptr;
    }
    retro_vfs_interface* Activate(std::string directory) {
        directory_ = std::move(directory); active_ = this;
        return &interface_;
    }
    const Collection& Files() const { return files_; }
    void SetGame(const std::string& path, Bytes& bytes) { game_path_ = path; game_ = &bytes; }
    bool Failed() const { return failed_ || !handles_.empty(); }
    // Existing sizes are checked after the core loads and exports its initial
    // memory, before executing any game instruction or allowing a disk write.
    bool MatchesSizes(const Collection& previous) const {
        for (const auto& [name, bytes] : previous) {
            const auto found = files_.find(name);
            if (found == files_.end() || found->second.size() != bytes.size()) return false;
        }
        return !Failed();
    }
    static bool ValidName(const std::string& name) {
        if (name.empty() || name.size() > 255 || name == "." || name == "..") return false;
        for (unsigned char c : name) if (c < 32 || c == 127 || c == '/' || c == '\\') return false;
        return true;
    }
    Bytes Encode() const {
        Bytes bytes;
        auto integer = [&](std::uint64_t n) { for (unsigned i = 0; i < 8; ++i) bytes.push_back((n >> (8*i)) & 255); };
        integer(files_.size());
        for (const auto& [name, data] : files_) {
            integer(name.size()); integer(data.size());
            bytes.insert(bytes.end(), name.begin(), name.end()); bytes.insert(bytes.end(), data.begin(), data.end());
        }
        return bytes;
    }
    bool Decode(const Bytes& bytes) {
        if (!handles_.empty()) return false;
        Collection parsed;
        std::size_t pos = 0, total = 0;
        auto integer = [&](std::uint64_t& n) {
            if (bytes.size() - pos < 8) return false;
            n = 0; for (unsigned i = 0; i < 8; ++i) n |= std::uint64_t(bytes[pos++]) << (8*i);
            return true;
        };
        std::uint64_t count;
        if (!integer(count) || count > kMaxFiles) return false;
        for (std::uint64_t i = 0; i < count; ++i) {
            std::uint64_t namesize, size;
            if (!integer(namesize) || !integer(size) || namesize > 255 || size > kLimit - total ||
                namesize > bytes.size() - pos) return false;
            std::string name(bytes.begin()+pos, bytes.begin()+pos+namesize); pos += namesize;
            if (!ValidName(name) || parsed.contains(name) || size > bytes.size() - pos) return false;
            parsed[name] = Bytes(bytes.begin()+pos, bytes.begin()+pos+size); pos += size; total += size;
        }
        if (pos != bytes.size()) return false;
        files_ = std::move(parsed); return true;
    }
private:
    struct Handle { SaveFiles* owner; std::string path; Bytes* bytes; std::size_t at; unsigned mode; };
    static Handle* H(retro_vfs_file_handle* handle) { return reinterpret_cast<Handle*>(handle); }
    std::string Name(const char* path) {
        if (!path) return {};
        const std::string prefix = directory_ + "/", value = path;
        if (!value.starts_with(prefix)) return {};
        auto name = value.substr(prefix.size()); return ValidName(name) ? name : std::string{};
    }
    static retro_vfs_file_handle* Open(const char* path, unsigned mode, unsigned) {
        auto* s = active_; if (!s) return nullptr;
        const auto name = s->Name(path);
        if ((mode & ~7u) || !(mode & RETRO_VFS_FILE_ACCESS_READ_WRITE) || s->handles_.size() >= 16) {
            s->failed_ = true; return nullptr;
        }
        if (name.empty()) {
            if (mode == RETRO_VFS_FILE_ACCESS_READ) {
                if (!path || path != s->game_path_ || !s->game_) return nullptr;
                auto* h = new Handle{s,path,s->game_,0,mode}; s->handles_.insert(h);
                return reinterpret_cast<retro_vfs_file_handle*>(h);
            }
            s->failed_ = true; return nullptr;
        }
        auto found = s->files_.find(name);
        const bool write = mode & RETRO_VFS_FILE_ACCESS_WRITE;
        if (found == s->files_.end()) {
            if (!write || (mode & RETRO_VFS_FILE_ACCESS_UPDATE_EXISTING)) return nullptr;
            if (s->files_.size() >= kMaxFiles) { s->failed_ = true; return nullptr; }
            found = s->files_.emplace(name, Bytes{}).first;
        }
        if (write && !(mode & RETRO_VFS_FILE_ACCESS_UPDATE_EXISTING)) found->second.clear();
        auto* h = new Handle{s, path, &found->second, 0, mode}; s->handles_.insert(h);
        return reinterpret_cast<retro_vfs_file_handle*>(h);
    }
    static int Close(retro_vfs_file_handle* handle) {
        auto* h = H(handle); if (!h) return -1;
        h->owner->handles_.erase(h); delete h; return 0;
    }
    static std::int64_t Seek(retro_vfs_file_handle* handle, std::int64_t delta, int origin) {
        auto* h = H(handle); if (!h) return -1;
        if (origin < 0 || origin > 2 || delta < -std::int64_t(kLimit) || delta > std::int64_t(kLimit)) return -1;
        const auto base = origin == RETRO_VFS_SEEK_POSITION_START ? 0 :
            origin == RETRO_VFS_SEEK_POSITION_CURRENT ? h->at : h->bytes->size();
        const auto next = std::int64_t(base) + delta;
        if (next < 0 || next > std::int64_t(kLimit)) return -1;
        h->at = next; return next;
    }
    static std::int64_t Read(retro_vfs_file_handle* handle, void* data, std::uint64_t count) {
        auto* h = H(handle); if (!h || !(h->mode & RETRO_VFS_FILE_ACCESS_READ) || (!data && count)) return -1;
        const auto size = std::min<std::uint64_t>(count, h->bytes->size() - std::min(h->at, h->bytes->size()));
        if (size) std::memcpy(data, h->bytes->data()+h->at, size);
        h->at += size; return size;
    }
    static std::int64_t Write(retro_vfs_file_handle* handle, const void* data, std::uint64_t count) {
        auto* h = H(handle); if (!h || !(h->mode & RETRO_VFS_FILE_ACCESS_WRITE) || (!data && count)) return -1;
        std::size_t other = 0;
        for (const auto& [name, bytes] : h->owner->files_) if (&bytes != h->bytes) other += bytes.size();
        if (h->at > kLimit - other || count > kLimit - other - h->at) { h->owner->failed_ = true; return -1; }
        h->bytes->resize(std::max<std::size_t>(h->bytes->size(), h->at+count));
        if (count) std::memcpy(h->bytes->data()+h->at, data, count);
        h->at += count; return count;
    }
    static int Truncate(retro_vfs_file_handle* handle, std::int64_t length) {
        auto* h = H(handle); if (!h || !(h->mode & RETRO_VFS_FILE_ACCESS_WRITE) || length < 0) return -1;
        std::size_t other = 0;
        for (const auto& [name, bytes] : h->owner->files_) if (&bytes != h->bytes) other += bytes.size();
        if (std::uint64_t(length) > kLimit - other) { h->owner->failed_ = true; return -1; }
        h->bytes->resize(length); return 0;
    }
    static int Stat(const char* path, std::int32_t* size) {
        if (!active_) return 0;
        if (path && path == active_->game_path_ && active_->game_) {
            if (size) *size = active_->game_->size();
            return RETRO_VFS_STAT_IS_VALID;
        }
        auto found = active_->files_.find(active_->Name(path));
        if (found == active_->files_.end()) return 0;
        if (size) *size = found->second.size();
        return RETRO_VFS_STAT_IS_VALID;
    }
    Collection files_;
    std::set<Handle*> handles_;
    std::string directory_;
    std::string game_path_;
    Bytes* game_ = nullptr;
    bool failed_ = false;
    static inline SaveFiles* active_ = nullptr;
    static inline retro_vfs_interface interface_{
        [](retro_vfs_file_handle* h) -> const char* { return h ? H(h)->path.c_str() : nullptr; }, Open, Close,
        [](retro_vfs_file_handle* h) -> std::int64_t { return h ? H(h)->bytes->size() : -1; },
        [](retro_vfs_file_handle* h) -> std::int64_t { return h ? H(h)->at : -1; }, Seek, Read, Write,
        [](retro_vfs_file_handle*) { return 0; },
        [](const char*) { return -1; }, [](const char*, const char*) { return -1; },
        [](retro_vfs_file_handle* h, std::int64_t n) -> std::int64_t { return Truncate(h, n) < 0 ? -1 : n; },
        Stat,
        [](const char*) { return -1; },
        [](const char*, bool) -> retro_vfs_dir_handle* { return nullptr; },
        [](retro_vfs_dir_handle*) { return false; },
        [](retro_vfs_dir_handle*) -> const char* { return nullptr; },
        [](retro_vfs_dir_handle*) { return false; }, [](retro_vfs_dir_handle*) { return -1; }
    };
};
} // namespace Nightshade::Retro
