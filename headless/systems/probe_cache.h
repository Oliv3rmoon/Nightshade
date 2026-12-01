// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "catalog.h"
#include "file_stamp.h"

#include <map>

namespace Nightshade::Systems {

// Advisory file classification only. Walks still enumerate live files and Resolve
// always inspects the file again before it can be handed to a game engine.
class ProbeCache {
public:
    struct Stats { std::size_t hits = 0, reads = 0; };

    bool load(const std::string& path);
    bool save(const std::string& path);
    bool dirty() const { return dirty_; }
    Stats stats() const { return stats_; }

    template <typename Probe>
    bool matches(System system, const std::string& path, const Probe& compute) {
        const auto stamp = FileStamp::Read(path);
        // A path can occur twice in one pass when roots overlap. The stamp and
        // console both matter, including when a previous lookup rejected it.
        const auto key = std::pair{system, path};
        if (stamp) {
            if (const auto found = seen_.find(key); found != seen_.end() && found->second.stamp == *stamp) {
                ++stats_.hits;
                return found->second.matches;
            }
            if (const auto found = known_.find(key); found != known_.end() && found->second.stamp == *stamp) {
                ++stats_.hits;
                if (seen_.size() < kMaxRecords) seen_[key] = found->second;
                return found->second.matches;
            }
        }
        ++stats_.reads;
        const bool matches = compute();
        if (stamp && stamp == FileStamp::Read(path) && seen_.size() < kMaxRecords)
            seen_[key] = {*stamp, matches};
        return matches;
    }

private:
    friend ScanResult Scan(const std::vector<Root>&, const ScanOptions&, ProbeCache*);

    struct Record {
        FileStamp stamp;
        bool matches = false;
        bool operator==(const Record&) const = default;
    };
    static constexpr std::size_t kMaxRecords = 50000;
    using Records = std::map<std::pair<System, std::string>, Record>;

    void begin() { seen_.clear(); stats_ = {}; }
    void finish(bool commit, bool preserve_unseen) {
        if (commit) {
            if (preserve_unseen) {
                // A depth-limited walk can use and remember what it reached.
                // Entries outside that walk remain subject to a live stamp check.
                for (const auto& [key, record] : known_) {
                    if (seen_.size() == kMaxRecords) break;
                    seen_.try_emplace(key, record);
                }
            }
            dirty_ = dirty_ || (known_ != seen_);
            known_.swap(seen_);
        }
        seen_.clear();
    }

    // The known/seen maps and header-read distinction come from PlayTendoh's
    // port/app/discovery.cpp at 2da3a423ebdd353d4c7eafa3acc7822686a70722.
    Records known_, seen_;
    Stats stats_;
    bool dirty_ = false;
};

} // namespace Nightshade::Systems
