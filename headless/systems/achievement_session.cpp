// SPDX-License-Identifier: GPL-3.0-or-later
#include "achievement_session.h"
#include "../update_check/self_update_sha256.h"
#include <rc_consoles.h>
#include <rc_hash.h>
#include <rc_libretro.h>
#include <algorithm>
#include <limits>
#include <new>
#include <string_view>

namespace Nightshade::Achievements {
namespace {

constexpr std::size_t kMaxCoreMemory = 128u << 20;
constexpr std::size_t kMaxRead = 64u << 10;
constexpr std::string_view kProgressVersion = "NSACHV1\n";
constexpr std::size_t kIdentityEnd = kProgressVersion.size() + 3 * Digest{}.size();
constexpr std::size_t kProgressHeader = kIdentityEnd + 4 + Digest{}.size();
thread_local const CoreMemory* source;

bool ValidRange(const void* data, std::size_t offset, std::size_t size) {
    return data && size && offset <= kMaxCoreMemory && size <= kMaxCoreMemory - offset &&
        reinterpret_cast<std::uintptr_t>(data) <= std::numeric_limits<std::uintptr_t>::max() - offset - size;
}

void RC_CCONV CoreMemoryInfo(std::uint32_t id, rc_libretro_core_memory_info_t* info) {
    *info = {};
    if (!source || !source->data || !source->size) return;
    auto* data = static_cast<std::uint8_t*>(source->data(id));
    const auto size = source->size(id);
    if (ValidRange(data, 0, size)) *info = {data, size};
}

Digest Hash(std::span<const std::uint8_t> bytes) {
    self_update_sha256 hash;
    self_update_sha256_start(&hash);
    self_update_sha256_add(&hash, bytes.data(), bytes.size());
    Digest value{};
    self_update_sha256_finish(&hash, value.data());
    return value;
}

bool StartsWith(const Identity& identity, std::span<const std::uint8_t> section) {
    if (section.size() < kProgressHeader) return false;
    auto at = section.begin();
    if (!std::equal(kProgressVersion.begin(), kProgressVersion.end(), at)) return false;
    at += kProgressVersion.size();
    for (const auto* digest : {&identity.content, &identity.scope, &identity.set}) {
        if (!std::equal(digest->begin(), digest->end(), at)) return false;
        at += digest->size();
    }
    return true;
}

} // namespace

Session::Session(Evaluator& evaluator, unsigned console, Mode mode, std::optional<Identity> identity)
    : evaluator_(evaluator), console_(console), mode_(mode), identity_(identity), owner_(std::this_thread::get_id()) {}

bool Session::OnOwnerThread() const { return owner_ == std::this_thread::get_id(); }
bool Session::Ready() const { return OnOwnerThread() && running_ && healthy_ && !regions_ && !source; }

bool Session::SetMemoryMap(const retro_memory_map& map) {
    if (!Ready()) return false;
    descriptors_.clear();
    map_valid_ = false;
    if (map.num_descriptors > kMaxDescriptors || (map.num_descriptors && !map.descriptors)) return false;
    for (unsigned i = 0; i < map.num_descriptors; ++i) {
        const auto& desc = map.descriptors[i];
        if (desc.start > std::numeric_limits<std::uint32_t>::max() ||
            desc.start > std::numeric_limits<std::size_t>::max() - desc.len ||
            desc.offset > kMaxCoreMemory || desc.len > kMaxCoreMemory - desc.offset ||
            (desc.ptr && !ValidRange(desc.ptr, desc.offset, desc.len))) return false;
    }
    try {
        if (map.num_descriptors) descriptors_.assign(map.descriptors, map.descriptors + map.num_descriptors);
    } catch (const std::bad_alloc&) {
        return false;
    }
    map_valid_ = true;
    return true;
}

bool Session::BindIdentity(Identity identity) {
    if (!Ready() || identity_) return false;
    identity_ = identity;
    return true;
}

bool Session::EndFrame(CoreMemory core) {
    if (!Ready() || !identity_ || !map_valid_ || !SupportsConsole(console_)) return false;
    const retro_memory_map map{descriptors_.data(), static_cast<unsigned>(descriptors_.size())};
    rc_libretro_memory_regions_t regions{};
    source = &core;
    struct FrameEnd {
        const rc_libretro_memory_regions_t*& active;
        rc_libretro_memory_regions_t& regions;
        ~FrameEnd() { source = nullptr; active = nullptr; rc_libretro_memory_destroy(&regions); }
    } frame_end{regions_, regions};
    if (!rc_libretro_memory_init(&regions, descriptors_.empty() ? nullptr : &map, CoreMemoryInfo, console_) ||
        regions.total_size > kMaxCoreMemory) return false;
    source = nullptr;
    regions_ = &regions;
    evaluator_.Frame(*this);
    return true;
}

std::uint32_t Session::ReadMemory(std::uint32_t address, std::span<std::uint8_t> bytes) const {
    if (!OnOwnerThread() || !regions_ || bytes.empty() || bytes.size() > kMaxRead) return 0;
    return rc_libretro_memory_read(regions_, address, bytes.data(), static_cast<std::uint32_t>(bytes.size()));
}

void Session::Idle() { if (Ready() && identity_) evaluator_.Idle(); }
void Session::Reset() { if (Ready() && identity_) evaluator_.Reset(); }
void Session::Stop() {
    if (!OnOwnerThread() || regions_ || source) return;
    running_ = false;
    descriptors_.clear();
}
bool Session::Allows(Action action) const {
    if (!OnOwnerThread()) return false;
    return mode_ == Mode::softcore || action == Action::battery_save || action == Action::fast_forward;
}

std::optional<Bytes> Session::Capture() const {
    const auto bytes = evaluator_.ProgressSize();
    if (!bytes || bytes > kMaxProgress) return {};
    try {
        Bytes progress(bytes);
        if (!evaluator_.CaptureProgress(progress)) return {};
        return progress;
    } catch (const std::bad_alloc&) {
        return {};
    }
}

std::optional<Bytes> Session::SaveProgress() const {
    if (!Ready() || !identity_ || mode_ != Mode::softcore) return {};
    const auto progress = Capture();
    if (!progress) return {};
    Bytes result;
    try { result.resize(kProgressHeader + progress->size()); }
    catch (const std::bad_alloc&) { return {}; }
    auto at = std::copy(kProgressVersion.begin(), kProgressVersion.end(), result.begin());
    for (const auto* digest : {&identity_->content, &identity_->scope, &identity_->set})
        at = std::copy(digest->begin(), digest->end(), at);
    for (unsigned i = 0; i < 4; ++i) *at++ = (progress->size() >> (i * 8)) & 255;
    const auto digest = Hash(*progress);
    at = std::copy(digest.begin(), digest.end(), at);
    std::copy(progress->begin(), progress->end(), at);
    return result;
}

std::span<const std::uint8_t> Session::MatchingPayload(std::span<const std::uint8_t> section) const {
    if (!identity_ || section.size() > kMaxProgressSection || !StartsWith(*identity_, section)) return {};
    std::uint32_t size = 0;
    for (unsigned i = 0; i < 4; ++i) size |= std::uint32_t{section[kIdentityEnd + i]} << (i * 8);
    const auto payload = section.subspan(kProgressHeader);
    if (size != payload.size() || payload.empty()) return {};
    const auto digest = Hash(payload);
    if (!std::equal(digest.begin(), digest.end(), section.begin() + kIdentityEnd + 4)) return {};
    return payload;
}

bool Session::ProgressMatches(std::span<const std::uint8_t> section) const {
    return Ready() && mode_ == Mode::softcore && !MatchingPayload(section).empty();
}

ProgressResult Session::RestoreProgress(std::span<const std::uint8_t> section,
                                        std::span<const std::uint8_t> rollback) {
    if (!Ready() || !identity_ || mode_ != Mode::softcore) return ProgressResult::unavailable;
    const auto payload = MatchingPayload(section);
    if (payload.empty()) return ProgressResult::invalid;

    std::optional<Bytes> captured;
    if (rollback.empty()) {
        captured = Capture();
        if (!captured) return ProgressResult::unavailable;
        rollback = *captured;
    } else {
        rollback = MatchingPayload(rollback);
        if (rollback.empty()) return ProgressResult::unavailable;
    }
    if (evaluator_.ApplyProgress(payload)) return ProgressResult::restored;
    if (evaluator_.ApplyProgress(rollback)) return ProgressResult::rejected;
    healthy_ = false; // The emulator must not evaluate against partly restored progress.
    return ProgressResult::disabled;
}

bool SupportsConsole(unsigned console) {
    const auto* regions = rc_console_memory_regions(console);
    return regions && regions->num_regions;
}

std::string CartridgeHash(unsigned console, std::span<const std::uint8_t> bytes) {
    if (!console || bytes.empty() || bytes.size() > kMaxCoreMemory) return {};
    char hash[33]{};
    return rc_hash_generate_from_buffer(hash, console, bytes.data(), bytes.size()) ? std::string(hash) : std::string{};
}

} // namespace Nightshade::Achievements
