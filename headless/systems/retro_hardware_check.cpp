// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
// Contract failures and lifecycle ordering; real rendering is checked separately.
#include "retro_session.h"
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

    std::cout<<"PASS: hardware negotiation, lifecycle, duplicate/invalid frames, fixed allocation, state context, failure cleanup and reopen\n";
    std::cout<<"PASS: single undo to exact pre-load state, replacement, recovered load/undo failures, session-local cleanup and durable save protection\n";
    std::cout<<"PASS: verified classic snapshots, exit-only publication, factual absence, collision recovery and game/profile scope\n";
    std::cout<<"PASS: game save readiness, restore/undo, partial writes, sticky failure, retry and single exit commit\n";
}
