// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "libretro/libretro.h"
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

struct rc_libretro_memory_regions_t;

namespace Nightshade::Achievements {

using Bytes = std::vector<std::uint8_t>;
using Digest = std::array<std::uint8_t, 32>;
struct Identity {
    Digest content; // Same content identity as the emulator save state.
    Digest scope;   // The stable game and player profile identity.
    Digest set;     // The exact achievement set and progress format revision.
};

enum class Mode { softcore, hardcore };
enum class Action { save_state, load_state, undo_state, rewind, cheat, slow_motion, frame_advance, battery_save, fast_forward };
enum class ProgressResult { restored, unavailable, invalid, rejected, disabled };

struct CoreMemory {
    decltype(&retro_get_memory_data) data{};
    decltype(&retro_get_memory_size) size{};
};

class Session;
class Evaluator {
public:
    virtual ~Evaluator() = default;
    virtual void Frame(const Session& read_memory) = 0;
    virtual void Idle() = 0;
    virtual void Reset() noexcept = 0;
    virtual std::size_t ProgressSize() const noexcept = 0;
    virtual bool CaptureProgress(std::span<std::uint8_t> bytes) const noexcept = 0;
    virtual bool ApplyProgress(std::span<const std::uint8_t> bytes) noexcept = 0;
};

// Use on the emulation thread. The caller owns the evaluator and core; stop the
// achievement session before unloading either. Core RAM can be read only
// synchronously during EndFrame. The mode is fixed when the game starts.
class Session {
public:
    static constexpr std::size_t kMaxDescriptors = 512;
    static constexpr std::size_t kMaxProgress = 1u << 20;
    static constexpr std::size_t kMaxProgressSection = 8 + 3 * Digest{}.size() + 4 + Digest{}.size() + kMaxProgress;

    Session(Evaluator& evaluator, unsigned console, Mode mode, std::optional<Identity> identity = std::nullopt);
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    // A core can publish its memory map before firmware selection completes.
    bool SetMemoryMap(const retro_memory_map& map);
    bool BindIdentity(Identity identity);
    bool EndFrame(CoreMemory core);
    std::uint32_t ReadMemory(std::uint32_t address, std::span<std::uint8_t> bytes) const;
    void Idle();
    void Reset();
    void Stop();
    // Hardcore restrictions remain in force for the lifetime of the game.
    bool Allows(Action action) const;

    // This section belongs inside the emulator's atomic save state. The caller
    // must also roll back the core if applying either part of a state fails.
    std::optional<Bytes> SaveProgress() const;
    bool ProgressMatches(std::span<const std::uint8_t> section) const;
    // If the caller is restoring the core too, use its pre-mutation checkpoint.
    ProgressResult RestoreProgress(std::span<const std::uint8_t> section,
                                   std::span<const std::uint8_t> rollback = {});

private:
    bool OnOwnerThread() const;
    bool Ready() const;
    std::optional<Bytes> Capture() const;
    std::span<const std::uint8_t> MatchingPayload(std::span<const std::uint8_t> section) const;

    Evaluator& evaluator_;
    const unsigned console_;
    const Mode mode_;
    std::optional<Identity> identity_;
    const std::thread::id owner_;
    std::vector<retro_memory_descriptor> descriptors_;
    const rc_libretro_memory_regions_t* regions_ = nullptr;
    bool map_valid_ = true, running_ = true, healthy_ = true;
};

// The caller supplies the already selected cartridge bytes, including media
// extracted by the normal archive loader. Disc hashing needs its own reader.
std::string CartridgeHash(unsigned console, std::span<const std::uint8_t> bytes);
bool SupportsConsole(unsigned console);

} // namespace Nightshade::Achievements
