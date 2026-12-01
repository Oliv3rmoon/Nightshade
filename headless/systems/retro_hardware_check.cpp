// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
// Contract failures and lifecycle ordering; real rendering is checked separately.
#include "retro_session.h"
#include "battery_restore.h"
#include "native_firmware.h"
#include "miniz/miniz.h"
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace Nightshade::Retro;
namespace fs = std::filesystem;
namespace {
retro_environment_t environment{};
retro_video_refresh_t video{};
retro_hw_render_callback request{};
bool current=false, fail_load=false, invalid_frame=false, duplicate_frame=false, request_hardware=true;
unsigned resets=0,destroys=0,deinits=0,unloads=0;
std::uint32_t game_state=1;
std::optional<std::uint32_t> rejected_state;
bool reject_every_state = false, expose_save_ram = false, expose_rtc = false;
std::uint8_t save_ram = 0, rtc = 0;
void Proc() {}
void Reset() {
    assert(current && request.get_current_framebuffer()==37 && request.get_proc_address("glTest")==Proc);
    ++resets;
}
void Destroy() { assert(current); ++destroys; }
Api Core() {
    Api a;
    a.api_version=[]()->unsigned{return RETRO_API_VERSION;};
    a.set_environment=[](retro_environment_t cb){environment=cb;};
    a.init=[]{}; a.deinit=[]{++deinits;};
    a.set_video_refresh=[](retro_video_refresh_t cb){video=cb;};
    a.set_audio_sample=[](retro_audio_sample_t){}; a.set_audio_sample_batch=[](retro_audio_sample_batch_t){};
    a.set_input_poll=[](retro_input_poll_t){}; a.set_input_state=[](retro_input_state_t){};
    a.get_system_info=[](retro_system_info* info){*info={"HW fixture","1","rom",false,false};};
    a.get_system_av_info=[](retro_system_av_info* av){*av={{160,120,320,240,4.0f/3},{60,44100}};};
    a.set_controller_port_device=[](unsigned,unsigned){};
    a.load_game=[](const retro_game_info*) {
        request={}; request.context_type=RETRO_HW_CONTEXT_OPENGL_CORE; request.context_reset=Reset;
        request.context_destroy=Destroy; request.version_major=3; request.version_minor=3;
        request.bottom_left_origin=true; request.depth=true;
        if (request_hardware && !environment(RETRO_ENVIRONMENT_SET_HW_RENDER,&request)) return false;
        return !fail_load;
    };
    a.unload_game=[]{++unloads;};
    a.run=[]{
        assert(!request_hardware || current); ++game_state;
        video(duplicate_frame ? nullptr : RETRO_HW_FRAME_BUFFER_VALID,invalid_frame ? 321 : 160,120,0);
    };
    a.reset=[]{}; a.serialize_size=[]{return sizeof(game_state);};
    a.serialize=[](void* data,std::size_t size){assert(current && size==sizeof(game_state)); std::memcpy(data,&game_state,size);return true;};
    a.unserialize=[](const void* data,std::size_t size) {
        assert(current && size==sizeof(game_state));
        std::memcpy(&game_state,data,size);
        if (!reject_every_state && rejected_state != game_state) return true;
        game_state = 0;
        if (reject_every_state) save_ram = 0;
        return false;
    };
    a.get_memory_data=[](unsigned id)->void* {
        if (expose_save_ram && id == RETRO_MEMORY_SAVE_RAM) return &save_ram;
        if (expose_rtc && id == RETRO_MEMORY_RTC) return &rtc;
        return nullptr;
    };
    a.get_memory_size=[](unsigned id) {
        return std::size_t{(expose_save_ram && id == RETRO_MEMORY_SAVE_RAM) || (expose_rtc && id == RETRO_MEMORY_RTC) ? 1u : 0u};
    };
    return a;
}
struct TestHost : Host {
    bool support=true, fail_open=false, fail_enter=false, fail_leave=false;
    unsigned opens=0,closes=0,frames=0;
    std::string message;
    void Message(const std::string& text) override { message = text; }
    void Video(const Frame&) override { assert(false); }
    void Audio(std::span<const std::int16_t>,double) override {}
    void PollInput() override {}
    std::int16_t Input(unsigned,unsigned,unsigned,unsigned) override { return 0; }
    bool SupportsHardware(const retro_hw_render_callback&) override { return support; }
    bool OpenHardware(const retro_hw_render_callback&,const retro_game_geometry&) override { ++opens; current=!fail_open; return current; }
    bool EnterHardware() override { current=!fail_enter; return current; }
    bool LeaveHardware() override { current=false; return !fail_leave; }
    void CloseHardware() override { ++closes; current=false; }
    std::uintptr_t HardwareFramebuffer() override { assert(current); return 37; }
    retro_proc_address_t HardwareProcAddress(const char*) override { assert(current); return Proc; }
    void HardwareVideo(unsigned w,unsigned h,bool origin) override { assert(current && w==160 && h==120 && origin); ++frames; }
};

std::string Bytes(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    assert(stream);
    return {std::istreambuf_iterator<char>(stream), {}};
}
void Put(const fs::path& path, std::string_view bytes) {
    std::ofstream stream(path, std::ios::binary);
    stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    assert(stream.good());
}
BatterySnapshot::Digest DigestOf(std::string_view bytes) {
    self_update_sha256 sha;
    self_update_sha256_start(&sha);
    self_update_sha256_add(&sha, bytes.data(), bytes.size());
    BatterySnapshot::Digest digest{};
    self_update_sha256_finish(&sha, digest.data());
    return digest;
}
BatterySnapshot::Members CheckBundle(const fs::path& path, const std::array<std::string, 3>& payloads,
                                     const Launch& launch) {
    const auto bytes = Bytes(path);
    constexpr std::size_t records = 8 + 32 + 32;
    constexpr std::size_t header = records + 3 * (8 + 32);
    const auto game = DigestOf("original fixture");
    const auto scope = BatterySnapshot::ScopeDigest(launch.game_key, launch.save_profile_key);
    assert(bytes.size() >= header && bytes.starts_with("NSBATTS2"));
    assert(std::memcmp(bytes.data() + 8, game.data(), game.size()) == 0);
    assert(std::memcmp(bytes.data() + 8 + game.size(), scope.data(), scope.size()) == 0);
    std::size_t at = header;
    BatterySnapshot::Members members{};
    for (std::size_t index = 0; index < payloads.size(); ++index) {
        const auto& payload = payloads[index];
        auto& member = members[index];
        member.bytes = payload.size();
        if (!payload.empty()) member.hash = DigestOf(payload);
        const auto record = records + index * 40;
        std::uint64_t stored = 0;
        for (unsigned i = 0; i < 8; ++i)
            stored |= std::uint64_t{static_cast<unsigned char>(bytes[record + i])} << (8 * i);
        assert(stored == payload.size());
        assert(std::memcmp(bytes.data() + record + 8, member.hash.data(), member.hash.size()) == 0);
        assert(bytes.compare(at, payload.size(), payload) == 0);
        at += payload.size();
    }
    assert(bytes.size() == at);
    return members;
}

std::uint8_t collection_byte;
void FlushGuestCollection() {
    const char* directory = nullptr;
    retro_vfs_interface_info vfs{3, nullptr};
    assert(environment(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &directory));
    assert(environment(RETRO_ENVIRONMENT_GET_VFS_INTERFACE, &vfs) && vfs.iface);
    const auto file = std::string(directory) + "/diagnostic.ram";
    const auto handle = vfs.iface->open(file.c_str(), RETRO_VFS_FILE_ACCESS_WRITE, 0);
    assert(handle && vfs.iface->write(handle, &collection_byte, 1) == 1);
    assert(vfs.iface->close(handle) == 0);
}

void BeginRestore(const std::string& save_base, BatterySnapshot::RestorePoint point,
                  const BatterySnapshot::Identity& identity) {
    using namespace BatterySnapshot;
    const RestoreDetail::Storage storage(save_base);
    assert(storage.snapshots.fd >= 0 && ::flock(storage.snapshots.fd, LOCK_EX | LOCK_NB) == 0);
    assert(!RestoreDetail::Prepare(storage, point, identity));
}

void CheckRestoreTransactions(const fs::path& base) {
    using namespace BatterySnapshot;
    const auto save_base = (base / "restore-fixture" / "original").string();
    fs::create_directories(fs::path(save_base).parent_path());
    const fs::path dir = save_base + ".snapshots";
    const Identity identity{DigestOf("standalone fixture"), ScopeDigest("game-key", "profile")};
    const auto srm = save_base + ".srm", rtc = save_base + ".rtc", savefs = save_base + ".savefs";
    assert(RecoverRestore(save_base, identity.scope) == RestoreResult::no_journal && !fs::exists(dir));

    const std::string wanted_ram = "restored SRAM", wanted_fs = "restored save collection";
    Put(srm, wanted_ram);
    Put(savefs, wanted_fs);
    const Members desired{{{wanted_ram.size(), DigestOf(wanted_ram)}, {},
                             {wanted_fs.size(), DigestOf(wanted_fs)}}};
    assert(Publish(save_base, Phase::before, identity, desired) == Result::published);
    const auto chosen = Bytes(dir / "before");
    Put(srm, "original SRAM");
    Put(rtc, "");
    fs::remove(savefs);

    auto wrong = identity;
    wrong.scope = ScopeDigest("game-key", "other-profile");
    assert(Restore(save_base, Phase::before, wrong) == RestoreResult::invalid_snapshot);
    wrong = identity;
    wrong.content = DigestOf("another game");
    assert(Restore(save_base, Phase::before, wrong) == RestoreResult::invalid_snapshot);
    auto damaged = chosen;
    damaged.back() ^= 1;
    Put(dir / "before", damaged);
    assert(Restore(save_base, Phase::before, identity) == RestoreResult::invalid_snapshot);
    auto oversized = chosen;
    oversized[79] = static_cast<char>(255);
    Put(dir / "before", oversized);
    assert(Restore(save_base, Phase::before, identity) == RestoreResult::invalid_snapshot);
    Put(dir / "before", chosen.substr(0, chosen.size() - 1));
    assert(Restore(save_base, Phase::before, identity) == RestoreResult::invalid_snapshot);
    assert(Bytes(srm) == "original SRAM" && Bytes(rtc).empty() && !fs::exists(savefs));
    assert(!fs::exists(dir / "restore-journal") && !fs::exists(dir / "recovery"));
    Put(dir / "before", chosen);

    assert(Restore(save_base, Phase::before, identity) == RestoreResult::restored);
    assert(Bytes(srm) == wanted_ram && !fs::exists(rtc) && Bytes(savefs) == wanted_fs);
    assert(RecoverRestore(save_base, identity.scope) == RestoreResult::no_journal);
    assert(!fs::exists(dir / "restore-target") && Bytes(dir / "before") == chosen);
    {
        const Detail::File copy(::open((dir / "recovery").c_str(), Detail::kRead));
        const auto recovery = RestoreDetail::ReadBundle(copy.fd, identity, true);
        assert(recovery && recovery->members[0].hash == DigestOf("original SRAM"));
        assert(recovery->members[1].Present() && recovery->members[1].bytes == 0);
        assert(recovery->members[1].hash == DigestOf("") && !recovery->members[2].Present());
        assert(!RestoreDetail::ReadBundle(copy.fd, identity));
    }

    Put(srm, "second current SRAM");
    Put(rtc, "second current clock");
    Put(savefs, "second current save collection");
    const auto prior_recovery = Bytes(dir / "recovery");
    BeginRestore(save_base, RestorePoint::before, identity);
    const auto journal = Bytes(dir / "restore-journal");
    const auto recovery = Bytes(dir / "restore-original");
    assert(Bytes(dir / "recovery") == prior_recovery);
    assert(Bytes(dir / "restore-target") == chosen);
    assert(Bytes(srm) == "second current SRAM" && Bytes(rtc) == "second current clock");
    // Simulate interruption after one installed member. Replay uses its
    // private target even if the original chosen phase was replaced.
    Put(srm, wanted_ram);
    Put(dir / "before", "different bundle");
    Put(dir / "restore-member.pending", "interrupted member write");
    Put(rtc, "user changed this during interruption");
    assert(RecoverRestore(save_base, identity.scope) == RestoreResult::live_conflict);
    assert(Bytes(dir / "restore-journal") == journal && Bytes(dir / "recovery") == prior_recovery);
    assert(Bytes(dir / "restore-original") == recovery);
    assert(Bytes(savefs) == "second current save collection");
    assert(Bytes(rtc) == "user changed this during interruption");
    assert(RecoverRestore(save_base, ScopeDigest("game-key", "other-profile")) == RestoreResult::journal_pending);
    Put(rtc, "second current clock");
    assert(RecoverRestore(save_base, identity.scope) == RestoreResult::restored);
    assert(Bytes(srm) == wanted_ram && !fs::exists(rtc) && Bytes(savefs) == wanted_fs);
    assert(Bytes(dir / "recovery") == recovery && !fs::exists(dir / "restore-member.pending"));
    assert(!fs::exists(dir / "restore-original"));
    assert(Bytes(dir / "before") == "different bundle");
    assert(RecoverRestore(save_base, identity.scope) == RestoreResult::no_journal);
}

void CheckRecoveryRestore(const fs::path& base) {
    using namespace BatterySnapshot;
    const auto save_base = (base / "recovery-fixture" / "original").string();
    fs::create_directories(fs::path(save_base).parent_path());
    const fs::path dir = save_base + ".snapshots";
    const auto srm = save_base + ".srm", rtc = save_base + ".rtc";
    const Identity identity{DigestOf("cartridge and firmware"), ScopeDigest("game-key", "profile")};
    const auto recovery = RestorePoint::recovery;
    assert(!ReadSnapshotToken(save_base, recovery, identity.scope));
    Put(srm, "checkpoint");
    const Members checkpoint{{{10, DigestOf("checkpoint")}, {}, {}}};
    assert(Publish(save_base, Phase::before, identity, checkpoint) == Result::published);
    Put(srm, "later progress");
    Put(rtc, "");
    assert(Restore(save_base, RestorePoint::before, identity) == RestoreResult::restored);
    assert(Bytes(srm) == "checkpoint" && !fs::exists(rtc));
    const auto selected = ReadSnapshotToken(save_base, recovery, identity.scope);
    assert(selected);
    const auto prior = Bytes(dir / "recovery");
    assert(Publish(save_base, Phase::after, identity, checkpoint) == Result::published);
    assert(Bytes(dir / "recovery") == prior);

    fs::rename(dir / "recovery", dir / "retained-copy");
    fs::create_symlink("retained-copy", dir / "recovery");
    assert(!ReadSnapshotToken(save_base, recovery, identity.scope));
    assert(Restore(save_base, RestorePoint::before, identity) == RestoreResult::storage_error);
    assert(Bytes(dir / "retained-copy") == prior && Bytes(srm) == "checkpoint");
    fs::remove(dir / "recovery");
    fs::rename(dir / "retained-copy", dir / "recovery");

    fs::create_directory(dir / "restore-original.pending");
    assert(Restore(save_base, recovery, identity, selected) == RestoreResult::storage_error);
    assert(Bytes(dir / "recovery") == prior && Bytes(srm) == "checkpoint");
    assert(!fs::exists(dir / "restore-journal") && !fs::exists(dir / "restore-original"));
    assert(ReadSnapshotToken(save_base, recovery, identity.scope) == selected);
    fs::remove(dir / "restore-original.pending");

    BeginRestore(save_base, recovery, identity);
    assert(Bytes(dir / "recovery") == prior && Bytes(dir / "restore-target") == prior);
    const auto rollback = Bytes(dir / "restore-original");
    const auto journal = Bytes(dir / "restore-journal");
    assert(!ReadSnapshotToken(save_base, recovery, identity.scope));
    // If the staged original becomes unavailable, the previously published
    // recovery does not match the journal's rollback copy.
    fs::rename(dir / "restore-original", dir / "retained-copy");
    assert(RecoverRestore(save_base, identity.scope) == RestoreResult::journal_pending);
    assert(Bytes(dir / "restore-journal") == journal && Bytes(srm) == "checkpoint");
    assert(Bytes(dir / "recovery") == prior && !fs::exists(rtc));
    fs::rename(dir / "retained-copy", dir / "restore-original");
    Put(srm, "later progress"); // Interruption after the first member was installed.
    assert(RecoverRestore(save_base, identity.scope) == RestoreResult::restored);
    assert(Bytes(srm) == "later progress" && fs::is_regular_file(rtc) && Bytes(rtc).empty());
    assert(Bytes(dir / "recovery") == rollback && !fs::exists(dir / "restore-original"));

    assert(Restore(save_base, recovery, identity, selected) == RestoreResult::snapshot_changed);
    assert(Bytes(srm) == "later progress" && !fs::exists(dir / "restore-journal"));
    BeginRestore(save_base, recovery, identity);
    Put(srm, "checkpoint");
    fs::remove(rtc);
    // Interruption after the revised rollback was promoted, before journal removal.
    fs::rename(dir / "restore-original", dir / "recovery");
    Put(dir / "restore-original", rollback);
    assert(RecoverRestore(save_base, identity.scope) == RestoreResult::journal_pending);
    assert(Bytes(dir / "recovery") == prior && Bytes(srm) == "checkpoint");
    fs::remove(dir / "restore-original");
    assert(RecoverRestore(save_base, identity.scope) == RestoreResult::restored);
    assert(Bytes(dir / "recovery") == prior && Bytes(srm) == "checkpoint" && !fs::exists(rtc));
    assert(!fs::exists(dir / "restore-target") && !fs::exists(dir / "restore-journal"));
    assert(ReadSnapshotToken(save_base, recovery, identity.scope) == selected);
    assert(Restore(save_base, recovery, identity, selected) == RestoreResult::restored);
    assert(Bytes(srm) == "later progress" && fs::is_regular_file(rtc) && Bytes(rtc).empty());
    assert(Bytes(dir / "recovery") == rollback && Bytes(dir / "before") == Bytes(dir / "after"));
}

void CheckSnapshotTokens(const fs::path& base) {
    using namespace BatterySnapshot;
    const auto save_base = (base / "snapshot-token-fixture" / "original").string();
    fs::create_directories(fs::path(save_base).parent_path());
    const fs::path dir = save_base + ".snapshots";
    const auto srm = save_base + ".srm";
    const Identity identity{DigestOf("cartridge and firmware"), ScopeDigest("game-key", "profile")};
    assert(!ReadSnapshotToken(save_base, Phase::before, identity.scope) && !fs::exists(dir));

    const auto publish = [&](std::string_view ram) {
        Put(srm, ram);
        const Members members{{{ram.size(), DigestOf(ram)}, {}, {}}};
        assert(Publish(save_base, Phase::before, identity, members) == Result::published);
    };
    publish("first snapshot");
    const auto selected = ReadSnapshotToken(save_base, Phase::before, identity.scope);
    assert(selected && !ReadSnapshotToken(save_base, Phase::after, identity.scope));
    assert(!ReadSnapshotToken(save_base, Phase::before, ScopeDigest("game-key", "other-profile")));
    publish("first snapshot");
    assert(ReadSnapshotToken(save_base, Phase::before, identity.scope) == selected);

    auto damaged = Bytes(dir / "before");
    damaged.back() ^= 1;
    Put(dir / "before", damaged);
    assert(!ReadSnapshotToken(save_base, Phase::before, identity.scope));
    publish("replacement snapshot");
    const auto replacement = ReadSnapshotToken(save_base, Phase::before, identity.scope);
    assert(replacement && replacement != selected);
    Put(srm, "current progress");
    assert(Restore(save_base, Phase::before, identity, selected) == RestoreResult::snapshot_changed);
    const Identity wrong_firmware{DigestOf("same cartridge and different firmware"), identity.scope};
    assert(Restore(save_base, Phase::before, wrong_firmware, replacement) == RestoreResult::invalid_snapshot);
    assert(Bytes(srm) == "current progress" && !fs::exists(dir / "recovery"));
    assert(!fs::exists(dir / "restore-journal") && !fs::exists(dir / "restore-target"));

    assert(Restore(save_base, Phase::before, identity, replacement) == RestoreResult::restored);
    assert(Bytes(srm) == "replacement snapshot");
    const Detail::File recovery(::open((dir / "recovery").c_str(), Detail::kRead));
    const auto original = RestoreDetail::ReadBundle(recovery.fd, identity, true);
    assert(original && original->members[0].hash == DigestOf("current progress"));
}

void CheckSnapshotDirectoryAnchors(const fs::path& base) {
    using namespace BatterySnapshot;
    const auto fixtures = base / "directory-anchors";
    const auto data = fixtures / "data" / "prosperoeden";
    const auto profiles = data / "systems" / "gb" / "profiles";
    const auto other_saves = profiles / "other" / "saves";
    fs::create_directories(other_saves);
    fs::create_directory_symlink(profiles / "other", profiles / "signed-in");
    fs::create_directory_symlink(data / "systems", fixtures / "var");
    const auto target = (other_saves / "fixture").string();
    const auto aliased = (profiles / "signed-in" / "saves" / "fixture").string();
    const auto nested = (fixtures / "var" / "gb" / "profiles" / "other" / "saves" / "fixture").string();
    const auto traversal = (data / "missing" / ".." / "systems" / "gb" / "profiles" / "other" /
                            "saves" / "fixture").string();
    const fs::path snapshots = target + ".snapshots";
    const Identity identity{DigestOf("directory fixture"), ScopeDigest("directory game", "signed-in")};
    Put(target + ".srm", "original");
    const Members original{{{8, DigestOf("original")}, {}, {}}};
    assert(Publish(target, Phase::before, identity, original) == Result::published);
    const auto original_bundle = Bytes(snapshots / "before");
    Put(target + ".srm", "current");
    const Members current{{{7, DigestOf("current")}, {}, {}}};
    BeginRestore(target, RestorePoint::before, identity);
    const auto journal = Bytes(snapshots / "restore-journal");

    for (const auto& bad : {aliased, nested, traversal}) {
        assert(Publish(bad, Phase::after, identity, current) == Result::failed);
        assert(Restore(bad, Phase::before, identity) == RestoreResult::storage_error);
        assert(RecoverRestore(bad, identity.scope) == RestoreResult::storage_error);
        assert(Bytes(target + ".srm") == "current" && !fs::exists(snapshots / "after"));
        assert(Bytes(snapshots / "before") == original_bundle && Bytes(snapshots / "restore-journal") == journal);
    }

    // A separate snapshot-directory link under a safely opened save parent
    // cannot replay the target's journal either.
    const auto linked = (other_saves / "linked").string();
    fs::create_directory_symlink(snapshots, linked + ".snapshots");
    assert(RecoverRestore(linked, identity.scope) == RestoreResult::no_journal);
    assert(Bytes(snapshots / "restore-journal") == journal);

    const auto media = fixtures / "original.rom";
    Put(media, "original launch fixture");
    Launch launch{media.string(), "directory-game", "testcore", "v1", (fixtures / "bios").string(),
                  (profiles / "signed-in" / "saves").string(), {}, {}, "signed-in"};
    TestHost host;
    Session session(host);
    const auto init_before = deinits;
    assert(!session.Open(Core(), launch) && session.Error().find("save folder") != std::string::npos);
    assert(deinits == init_before && Bytes(target + ".srm") == "current");
    assert(RecoverRestore(target, identity.scope) == RestoreResult::restored);
    assert(Bytes(target + ".srm") == "original" && !fs::exists(snapshots / "restore-journal"));
}

struct IdentityFixtureCore {
    bool cold = false, fullpath = false, loaded = false;
    unsigned memory_id = 0, inits = 0, deinits = 0, loads = 0, unloads = 0, firmware_reads = 0;
    std::vector<std::uint8_t> firmware, ram;
    std::string selected;
    retro_video_refresh_t video = nullptr;
    retro_audio_sample_t audio = nullptr;
    retro_audio_sample_batch_t audio_batch = nullptr;
    retro_input_poll_t poll = nullptr;
    retro_input_state_t input = nullptr;
};
IdentityFixtureCore identity_fixture;

Api IdentityCore() {
    Api api = Core();
    api.set_environment = [](retro_environment_t cb) {
        environment = cb;
        retro_variable options[]{{"fixture_region", "Region; default|alternate"}, {nullptr, nullptr}};
        assert(environment(RETRO_ENVIRONMENT_SET_VARIABLES, options));
    };
    api.set_video_refresh = [](retro_video_refresh_t cb) { identity_fixture.video = cb; };
    api.set_audio_sample = [](retro_audio_sample_t cb) { identity_fixture.audio = cb; };
    api.set_audio_sample_batch = [](retro_audio_sample_batch_t cb) { identity_fixture.audio_batch = cb; };
    api.set_input_poll = [](retro_input_poll_t cb) { identity_fixture.poll = cb; };
    api.set_input_state = [](retro_input_state_t cb) { identity_fixture.input = cb; };
    api.init = [] { ++identity_fixture.inits; };
    api.deinit = [] { ++identity_fixture.deinits; assert(!identity_fixture.loaded); };
    api.get_system_info = [](retro_system_info* info) {
        *info = {"Original identity fixture", "1", "", identity_fixture.fullpath, false};
    };
    api.load_game = [](const retro_game_info* info) {
        auto& fixture = identity_fixture;
        ++fixture.loads;
        assert(info && info->path && (info->data != nullptr) == !fixture.fullpath);
        retro_variable region{"fixture_region", nullptr};
        assert(environment(RETRO_ENVIRONMENT_GET_VARIABLE, &region) && region.value);
        fixture.selected = region.value;
        if (!fixture.firmware.empty()) fixture.firmware.front() = fixture.selected == "alternate" ? 0xb2 : 0xa1;
        if (fixture.cold) {
            const char* save = "sentinel";
            assert(!environment(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &save) && !save);
            retro_vfs_interface_info vfs{3, nullptr};
            assert(!environment(RETRO_ENVIRONMENT_GET_VFS_INTERFACE, &vfs) && !vfs.iface);
            retro_hw_render_callback hw{};
            hw.context_reset = Reset;
            assert(!environment(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw));
            retro_rumble_interface rumble{};
            assert(!environment(RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE, &rumble));
            retro_system_av_info av{{160, 144, 160, 144, 0}, {60, 44100}};
            assert(environment(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &av));
            const std::int16_t pixel[]{1, 2};
            fixture.video(pixel, 1, 1, sizeof(pixel));
            fixture.audio(1, 2);
            assert(fixture.audio_batch(pixel, 1) == 1);
            fixture.poll();
            assert(fixture.input(0, RETRO_DEVICE_JOYPAD, 0, 0) == 0);
        }
        fixture.loaded = true;
        return true;
    };
    api.unload_game = [] { ++identity_fixture.unloads; identity_fixture.loaded = false; };
    api.run = [] { assert(false && "identity fixture must not execute a frame"); };
    api.get_memory_data = [](unsigned id) -> void* {
        auto& fixture = identity_fixture;
        if (id && id == fixture.memory_id && fixture.loaded) {
            ++fixture.firmware_reads;
            return fixture.firmware.data();
        }
        assert(!fixture.cold && "a cold probe queried live-save memory");
        return id == RETRO_MEMORY_SAVE_RAM && !fixture.ram.empty() ? fixture.ram.data() : nullptr;
    };
    api.get_memory_size = [](unsigned id) -> std::size_t {
        auto& fixture = identity_fixture;
        if (id && id == fixture.memory_id && fixture.loaded) return fixture.firmware.size();
        assert(!fixture.cold && "a cold probe queried live-save size");
        return id == RETRO_MEMORY_SAVE_RAM ? fixture.ram.size() : 0;
    };
    return api;
}

struct IdentityTestHost : TestHost {
    void Audio(std::span<const std::int16_t>, double) override { assert(false && "cold probe emitted audio"); }
    void PollInput() override { assert(false && "cold probe polled input"); }
    std::int16_t Input(unsigned, unsigned, unsigned, unsigned) override {
        assert(false && "cold probe read host input");
        return 0;
    }
};

void WriteIdentityZip(const fs::path& path, const char* member, std::string_view bytes) {
    mz_zip_archive zip{};
    assert(mz_zip_writer_init_file(&zip, path.c_str(), 0));
    assert(mz_zip_writer_add_mem(&zip, member, bytes.data(), bytes.size(), 6));
    assert(mz_zip_writer_finalize_archive(&zip) && mz_zip_writer_end(&zip));
}

void CheckSnapshotIdentities(const fs::path& base) {
    using namespace BatterySnapshot;
    using Nightshade::Systems::Describe;
    using Nightshade::Systems::Key;
    using Nightshade::Systems::System;
    struct TestMedia {
        System system;
        const char* filename;
        bool streamed;
        unsigned firmware_memory = 0;
        std::size_t firmware_bytes = 0;
        std::size_t save_bytes = 1;
    };
    constexpr TestMedia cases[]{
        {System::gb, "original.gb", false}, {System::gb, "archive.zip", false},
        {System::ps1, "optical.chd", true, 0, 0, 128u << 10},
        {System::pcengine, "optical.chd", true},
        {System::segacd, "optical.chd", true, 0x10000, Nightshade::Systems::kSegaCdBiosSize, 8192},
        {System::neogeo, "original.neo", false, 0x10000, Nightshade::Systems::kNeoGeoFirmwareSize,
         Nightshade::Systems::kNeoGeoCardSize},
        {System::saturn, "optical.chd", true, 0x10001, Digest{}.size(), Nightshade::Systems::kSaturnBackupRamSize},
    };
    for (const auto& test : cases) {
        const auto& system = Describe(test.system);
        const auto folder = base / "identity" / system.id / test.filename;
        fs::create_directories(folder);
        const auto media = folder / test.filename;
        if (media.extension() == ".zip") WriteIdentityZip(media, "folder/game.gb", "original media");
        else Put(media, test.streamed ? "MComprHDsynthetic disc" : "original media");
        Launch launch{media.string(), Key({test.system, "fixture", test.filename}), std::string(system.core),
                      "fixture-core", (folder / "bios").string(), (folder / "saves").string(),
                      {}, (folder / "config").string(), "fixture-profile"};
        if (test.system == System::segacd) {
            fs::create_directories(launch.system_directory);
            Put(fs::path(launch.system_directory) / "bios_CD_U.bin", std::string(test.firmware_bytes, 0x11));
        } else if (test.system == System::neogeo) {
            fs::create_directories(launch.system_directory);
            WriteIdentityZip(fs::path(launch.system_directory) / "aes.zip", "original.txt", "fixture firmware archive");
        } else if (test.system == System::saturn) {
            fs::create_directories(launch.system_directory);
            Put(fs::path(launch.system_directory) / "mpr-17933.bin", std::string(Nightshade::Systems::kSaturnBiosSize, 0x11));
        } else if (test.system == System::pcengine) {
            fs::create_directories(launch.system_directory);
            Put(fs::path(launch.system_directory) / "syscard3.pce", std::string(Nightshade::Systems::kPceSystemCardSize, 0x11));
        }
        identity_fixture = {};
        identity_fixture.fullpath = test.streamed;
        identity_fixture.memory_id = test.firmware_memory;
        identity_fixture.firmware.resize(test.firmware_bytes);
        identity_fixture.ram.resize(test.save_bytes, 0x33);
        identity_fixture.cold = test.firmware_memory != 0;
        const auto api = IdentityCore();
        IdentityTestHost host;
        Session session(host);
        const auto with_bios = fs::exists(launch.system_directory);
        const auto first = session.InspectSnapshotIdentity(test.firmware_memory ? api : Api{}, launch);
        assert(first && first->scope == ScopeDigest(launch.game_key, launch.save_profile_key));
        if (test.system == System::gb) assert(first->content == DigestOf("original media"));
        assert(identity_fixture.inits == (test.firmware_memory ? 1u : 0u));
        assert(identity_fixture.inits == identity_fixture.deinits && identity_fixture.loads == identity_fixture.unloads);
        assert(identity_fixture.firmware_reads == (test.firmware_memory ? 1u : 0u));
        assert(!session.Run() && !fs::exists(launch.save_directory) && !fs::exists(launch.settings_directory));
        assert(fs::exists(launch.system_directory) == with_bios);

        identity_fixture.cold = false;
        auto expected = first;
        if (test.firmware_memory) {
            assert(session.InspectOptions(api, launch));
            assert(session.SaveOption("fixture_region", "alternate", OptionScope::system));
            identity_fixture.cold = true;
            expected = session.InspectSnapshotIdentity(api, launch);
            assert(expected && expected->scope == first->scope && expected->content != first->content);
            assert(identity_fixture.selected == "alternate");
            assert(session.SaveOption("fixture_region", "default"));
            const auto overridden = session.InspectSnapshotIdentity(api, launch);
            assert(overridden && overridden->content == first->content && identity_fixture.selected == "default");
            assert(session.ResetOptions());
            const auto inherited = session.InspectSnapshotIdentity(api, launch);
            assert(inherited && inherited->content == expected->content && identity_fixture.selected == "alternate");
            identity_fixture.cold = false;
        } else if (test.system == System::pcengine) {
            Put(fs::path(launch.system_directory) / "syscard3.pce",
                std::string(Nightshade::Systems::kPceSystemCardSize, 0x22));
            expected = session.InspectSnapshotIdentity({}, launch);
            assert(expected && expected->scope == first->scope && expected->content != first->content);
        }
        assert(session.Open(api, launch));
        const auto save_base = session.SaveBase();
        const fs::path snapshots = save_base + ".snapshots";
        {
            const Detail::File before(::open((snapshots / "before").c_str(), Detail::kRead));
            assert(RestoreDetail::ReadBundle(before.fd, *expected));
        }
        assert(session.Close());
        Put(save_base + ".srm", "currently damaged SRAM");
        Put(save_base + ".rtc", "existing clock");
        Put(save_base + ".savefs", "existing save collection");
        BeginRestore(save_base, RestorePoint::after, *expected);
        const auto journal = Bytes(snapshots / "restore-journal");
        const auto before = Bytes(snapshots / "before"), after = Bytes(snapshots / "after");
        identity_fixture.cold = test.firmware_memory != 0;
        const auto again = session.InspectSnapshotIdentity(test.firmware_memory ? api : Api{}, launch);
        assert(again && again->content == expected->content && again->scope == expected->scope);
        assert(Bytes(snapshots / "restore-journal") == journal);
        assert(Bytes(snapshots / "before") == before && Bytes(snapshots / "after") == after);
        assert(Bytes(save_base + ".srm") == "currently damaged SRAM" && Bytes(save_base + ".rtc") == "existing clock");
        assert(Bytes(save_base + ".savefs") == "existing save collection");
        assert(!fs::exists(folder / "folder"));

        auto wrong = launch;
        wrong.save_profile_key.clear();
        assert(!session.InspectSnapshotIdentity(test.firmware_memory ? api : Api{}, wrong) && !session.Error().empty());
        if (test.firmware_memory) {
            identity_fixture.firmware.clear();
            assert(!session.InspectSnapshotIdentity(api, launch) && !session.Error().empty());
            assert(identity_fixture.inits == identity_fixture.deinits && identity_fixture.loads == identity_fixture.unloads);
        }
    }
}

void CheckSnapshots(Launch launch, Api api, TestHost& host) {
    using namespace BatterySnapshot;
    launch.game_key = "snapshot-test-game";
    api.save_files = FlushGuestCollection;
    save_ram = 'A';
    rtc = 'B';
    collection_byte = 'C';
    Session session(host);
    assert(session.InspectOptions(api, launch));
    assert(!fs::exists(session.SaveBase() + ".snapshots"));
    assert(session.Open(api, launch));
    const auto save_base = session.SaveBase();
    const fs::path dir = save_base + ".snapshots";
    CheckBundle(dir / "before", {}, launch);
    assert(!fs::exists(dir / "after") && session.Run());
    assert(session.SaveRam() && !fs::exists(dir / "after"));
    assert(session.SaveRamForExit());
    const auto initial_file = Bytes(save_base + ".savefs");
    const std::array initial{std::string("A"), std::string("B"), initial_file};
    const auto members = CheckBundle(dir / "after", initial, launch);
    assert(session.Close());
    assert(session.Open(api, launch) && save_ram == 'A' && rtc == 'B');
    CheckBundle(dir / "before", initial, launch);

    // A process stopped during staging leaves its last published bundle intact.
    const auto original = Bytes(dir / "after");
    Put(dir / "after.pending", "interrupted");
    Put(dir / "before.pending", "other phase");
    Put(dir / "temporary notes", "unrelated");
    save_ram = 'D';
    assert(Bytes(dir / "after") == original && session.SaveRam());
    assert(Bytes(save_base + ".srm") == "D" && Bytes(dir / "after") == original);
    assert(Bytes(dir / "after.pending") == "interrupted");
    save_ram = 'A';
    assert(session.SaveRamForExit());
    assert(!fs::exists(dir / "after.pending") && Bytes(dir / "after") == original);
    assert(session.Run()); // A later exit save collects the next completed play period.
    assert(Bytes(dir / "before.pending") == "other phase" && Bytes(dir / "temporary notes") == "unrelated");

    // A same-size change in the source after it was captured fails SHA-256,
    // so neither the existing bundle nor the changed live save is overwritten.
    Put(save_base + ".rtc", "Z");
    const Identity identity{DigestOf("original fixture"), ScopeDigest(launch.game_key, launch.save_profile_key)};
    assert(Publish(save_base, Phase::after, identity, members) == Result::failed);
    assert(Bytes(dir / "after") == original && Bytes(save_base + ".rtc") == "Z");
    assert(!fs::exists(dir / "after.pending"));

    auto wrong_readback = original;
    wrong_readback.back() ^= 1;
    Put(dir / "corrupt fixture", wrong_readback);
    const auto expected = Detail::Index(identity, members);
    const Detail::File damaged(::open((dir / "corrupt fixture").c_str(), O_RDONLY));
    assert(damaged.fd >= 0 && !Detail::Verify(damaged.fd, expected, members));
    const Detail::File complete(::open((dir / "after").c_str(), O_RDONLY));
    assert(complete.fd >= 0 && Detail::Verify(complete.fd, expected, members));
    const Identity other_profile{identity.content, ScopeDigest(launch.game_key, "profile-two")};
    const Identity other_game{identity.content, ScopeDigest("another-test-game", launch.save_profile_key)};
    assert(!Detail::Verify(complete.fd, Detail::Index(other_profile, members), members));
    assert(!Detail::Verify(complete.fd, Detail::Index(other_game, members), members));
    auto oversized = members;
    oversized[0].bytes = kRamLimit + 1;
    assert(Publish(save_base, Phase::after, identity, oversized) == Result::failed);

    const fs::path target = dir / "temporary notes";
    fs::create_symlink(target, dir / "after.pending");
    save_ram = 'L';
    rtc = 'M';
    collection_byte = 'N';
    assert(session.SaveRamForExit() && session.SaveStatus() == SaveReadiness::current && session.Error().empty());
    assert(host.message.find("battery snapshot") != std::string::npos);
    assert(Bytes(save_base + ".srm") == "L" && Bytes(save_base + ".rtc") == "M");
    assert(Bytes(dir / "after") == original && Bytes(target) == "unrelated");
    assert(fs::is_symlink(dir / "after.pending") && session.Close());
    fs::remove(dir / "after.pending");

    // Another contender cannot publish or remove this save base's staging name.
    {
        const Detail::File lock(::open(dir.c_str(), Detail::kDirectory));
        assert(lock.fd >= 0 && ::flock(lock.fd, LOCK_EX | LOCK_NB) == 0);
        Put(dir / "after.pending", "owned by the other writer");
        assert(Publish(save_base, Phase::after, identity, members) == Result::failed);
        assert(Bytes(dir / "after.pending") == "owned by the other writer");
        assert(Bytes(dir / "after") == original);
    }

    assert(session.Open(api, launch) && save_ram == 'L' && rtc == 'M');
    const std::array updated{std::string("L"), std::string("M"), Bytes(save_base + ".savefs")};
    CheckBundle(dir / "before", updated, launch);
    assert(session.Close() && !fs::exists(dir / "after.pending"));
    const auto final = Bytes(dir / "after");
    const auto before = Bytes(dir / "before");
    const auto updated_members = CheckBundle(dir / "after", updated, launch);

    // Refuse false absence even for an existing empty file.
    auto unobserved = updated_members;
    unobserved[1] = {};
    Put(save_base + ".rtc", "");
    assert(Publish(save_base, Phase::after, identity, unobserved) == Result::failed);
    assert(Bytes(dir / "after") == final && Bytes(save_base + ".rtc").empty());
    Put(save_base + ".rtc", "M");

    expose_rtc = false;
    host.message.clear();
    assert(session.Open(api, launch) && Bytes(dir / "before") == before);
    assert(host.message.find("battery snapshot") != std::string::npos);
    save_ram = 'X';
    assert(session.Run() && session.SaveRamForExit() && session.Close());
    assert(Bytes(dir / "after") == final && Bytes(save_base + ".srm") == "X");
    assert(Bytes(save_base + ".rtc") == "M");
    expose_rtc = true;

    // An interrupted restore must be verified before normal .savefs loading.
    const auto live_collection = save_base + ".savefs";
    const auto good_collection = Bytes(live_collection);
    Put(live_collection, "damaged existing save");
    BeginRestore(save_base, RestorePoint::after, identity);
    const auto immutable_target = Bytes(dir / "restore-target");
    auto damaged_target = immutable_target;
    damaged_target.back() ^= 1;
    Put(dir / "restore-target", damaged_target);
    assert(!session.Open(api, launch) && session.Error().find("interrupted save restore") != std::string::npos);
    assert(Bytes(live_collection) == "damaged existing save" && fs::is_regular_file(dir / "restore-journal"));
    Put(dir / "restore-target", immutable_target);
    assert(session.Open(api, launch) && save_ram == 'L' && rtc == 'M');
    assert(Bytes(live_collection) == good_collection && !fs::exists(dir / "restore-journal"));
    assert(session.Close() && Bytes(dir / "after") == final);

    auto other = launch;
    other.save_directory += "-player-two";
    other.save_profile_key = "profile-two";
    assert(session.Open(api, other) && session.SaveBase() != save_base);
    const fs::path second = session.SaveBase() + ".snapshots";
    CheckBundle(second / "before", {}, other);
    assert(session.Close() && fs::is_regular_file(second / "after") && Bytes(dir / "after") == final);
    other = launch;
    other.game_key = "another-test-game";
    assert(session.Open(api, other) && session.SaveBase() != save_base);
    CheckBundle(session.SaveBase() + ".snapshots/before", {}, other);
    assert(session.Close() && Bytes(dir / "after") == final);
    auto moved = launch;
    moved.save_directory += "-moved";
    assert(session.Open(api, moved));
    CheckBundle(session.SaveBase() + ".snapshots/before", {}, launch);
    assert(session.Close());
}
}
int main(int argc,char** argv) {
    assert(argc==2); const std::filesystem::path base=argv[1]; std::filesystem::create_directories(base);
    {std::ofstream f(base/"test.rom"); f<<"original fixture";}
    Launch launch{(base/"test.rom").string(),"test-game","testcore","v1",(base/"bios").string(),(base/"saves").string(),{}};
    launch.save_profile_key = "profile-one";
    auto api=Core(); TestHost host; Session session(host);
    assert(session.InspectOptions(api,launch) && host.opens==0 && resets==0);
    assert(session.SaveStatus() == SaveReadiness::unavailable);
    assert(session.Open(api,launch) && resets==1 && !current);
    assert(!session.CanUndoLoadState() && !session.UndoLoadState());
    assert(session.Run() && host.frames==1 && !current);
    assert(session.SaveStatus() == SaveReadiness::unavailable);
    duplicate_frame=true; assert(session.Run() && host.frames==1); duplicate_frame=false;
    assert(session.SaveState(0) && !current); const auto saved=game_state;
    assert(session.Run() && game_state>saved);
    const auto before_load = game_state;
    assert(session.LoadState(0) && game_state==saved && session.CanUndoLoadState() && !current);
    assert(!session.LoadState(9) && game_state==saved && session.CanUndoLoadState());
    rejected_state = saved;
    assert(session.Run() && session.Run());
    const auto before_rejected_load = game_state;
    assert(!session.LoadState(0) && game_state==before_rejected_load && session.CanUndoLoadState() && !current);
    rejected_state = before_load;
    assert(!session.UndoLoadState() && game_state==before_rejected_load && session.CanUndoLoadState() && !current);
    rejected_state.reset();
    assert(session.UndoLoadState() && game_state==before_load && !session.CanUndoLoadState() && !current);
    assert(!session.UndoLoadState() && game_state==before_load);

    assert(session.LoadState(0) && game_state==saved && session.CanUndoLoadState());
    assert(session.Run() && session.Run() && session.Run());
    const auto before_latest_load = game_state;
    assert(session.LoadState(0) && game_state==saved && session.CanUndoLoadState());
    assert(session.UndoLoadState() && game_state==before_latest_load && !session.CanUndoLoadState());
    assert(session.LoadState(0) && game_state==saved && session.CanUndoLoadState());
    auto changed=request; assert(!environment(RETRO_ENVIRONMENT_SET_HW_RENDER,&changed));
    retro_system_av_info av{{160,120,640,480,4.0f/3},{60,44100}};
    assert(!environment(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO,&av) && session.AV().geometry.max_width==320);
    invalid_frame=true; assert(!session.Run() && session.ShutdownRequested()); invalid_frame=false;
    assert(session.Close() && destroys==1 && host.closes==1 && !current && !session.CanUndoLoadState());
    assert(session.Close() && destroys==1 && host.closes==1);
    host.support=false; assert(!session.Open(api,launch) && host.opens==1 && destroys==1); host.support=true;
    fail_load=true; assert(!session.Open(api,launch) && host.opens==1 && destroys==1); fail_load=false;
    host.fail_open=true; assert(!session.Open(api,launch) && host.closes==2 && destroys==1 && !current); host.fail_open=false;
    assert(session.Open(api,launch)); host.fail_enter=true; assert(!session.Run() && session.ShutdownRequested());
    host.fail_enter=false; assert(session.Close() && !current);
    assert(session.Open(api,launch)); host.fail_leave=true; assert(!session.Run() && session.ShutdownRequested());
    host.fail_leave=false; assert(session.Close() && !current);
    request_hardware=false; assert(session.Open(api,launch)); assert(!session.Run()); assert(session.Close()); request_hardware=true;
    assert(session.Open(api,launch) && session.Run() && session.Close());
    assert(unloads && deinits && resets==destroys);

    expose_save_ram = true;
    assert(session.Open(api,launch) && !session.CanUndoLoadState());
    save_ram = 0x7a;
    assert(session.Run() && session.SaveRamForExit() && session.Run() && session.LoadState(0) && session.CanUndoLoadState());
    reject_every_state = true;
    assert(!session.UndoLoadState() && session.ShutdownRequested() && !session.CanUndoLoadState());
    assert(save_ram == 0 && !session.SaveState(0) && !session.SaveRamForExit() && session.Close());
    std::ifstream previous_save(session.SaveBase() + ".srm", std::ios::binary);
    assert(previous_save.get() == 0x7a && previous_save.get() == EOF);
    CheckBundle(session.SaveBase() + ".snapshots/after", {"z", {}, {}}, launch);

    reject_every_state = false;
    expose_rtc = true;
    assert(session.Open(api,launch) && session.SaveStatus() == SaveReadiness::current);
    assert(session.Run() && session.SaveStatus() == SaveReadiness::pending);
    assert(session.SaveRam() && session.SaveStatus() == SaveReadiness::current);
    assert(session.LoadState(0) && session.SaveStatus() == SaveReadiness::pending);
    assert(session.SaveRam() && session.UndoLoadState() && session.SaveStatus() == SaveReadiness::pending);
    save_ram = 0xa5;
    rtc = 0x42;
    const auto saved_ram = session.SaveBase() + ".srm";
    const auto saved_rtc = session.SaveBase() + ".rtc";
    const auto guard = saved_rtc + ".pending";
    const fs::path updated_snapshot = session.SaveBase() + ".snapshots/after";
    const auto before_partial_write = Bytes(updated_snapshot);
    { std::ofstream pending(guard); pending << "staged"; }
    assert(!session.SaveRamForExit() && session.SaveStatus() == SaveReadiness::failed);
    assert(std::ifstream(saved_ram, std::ios::binary).get() == 0xa5); // the first file committed
    assert(std::ifstream(saved_rtc, std::ios::binary).get() == 0);
    assert(Bytes(updated_snapshot) == before_partial_write);
    assert(session.Error().find("preserved") == std::string::npos);
    assert(session.Run() && session.SaveStatus() == SaveReadiness::failed);
    std::filesystem::remove(guard);
    assert(session.SaveRamForExit() && session.SaveStatus() == SaveReadiness::current);
    assert(std::ifstream(saved_rtc, std::ios::binary).get() == 0x42);
    { std::ofstream pending(guard); pending << "new unrelated staging file"; }
    assert(session.Close() && session.SaveStatus() == SaveReadiness::unavailable); // exit committed once
    assert(std::filesystem::is_regular_file(guard));
    assert(Bytes(updated_snapshot) != before_partial_write);
    CheckSnapshots(launch, api, host);
    CheckRestoreTransactions(base);
    CheckRecoveryRestore(base);
    CheckSnapshotTokens(base);
    CheckSnapshotIdentities(base);
    CheckSnapshotDirectoryAnchors(base);

    std::cout<<"PASS: hardware negotiation, lifecycle, duplicate/invalid frames, fixed allocation, state context, failure cleanup and reopen\n";
    std::cout<<"PASS: single undo to exact pre-load state, replacement, recovered load/undo failures, session-local cleanup and durable save protection\n";
    std::cout<<"PASS: verified classic snapshots, exit-only publication, factual absence, collision recovery and game/profile scope\n";
    std::cout<<"PASS: verified cold restore, recovery copy, interruption replay, conflict protection and launch recovery\n";
    std::cout<<"PASS: snapshot confirmation, protected recovery, crash replay and repeated undo\n";
    std::cout<<"PASS: cold launch identity for cartridge, archive, streamed media and selected firmware with no save or runtime side effects\n";
    std::cout<<"PASS: snapshots and restore reject redirected save ancestors while regular paths still work\n";
    std::cout<<"PASS: game save readiness, restore/undo, partial writes, sticky failure, retry and single exit commit\n";
}
