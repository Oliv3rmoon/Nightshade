// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "retro_session.h"
#include "retro_inspect_check.h"
#include "retro_archive_check.h"
#include "diagnostic_snes.h"
#include "../update_check/self_update_sha256.h"
#include <cassert>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numeric>
using namespace Nightshade::Retro;
namespace fs = std::filesystem;
struct TestHost : Host {
    unsigned buttons = 0;
    std::uint64_t frames = 0, samples = 0, audio_sum = 0, video_sum = 0;
    std::uint32_t backdrop = 0;
    void Message(const std::string& text) override { std::cerr << text << '\n'; }
    void Video(const Frame& frame) override {
        assert(frame.width == 256 && frame.height >= 208 && frame.height <= 240);
        assert(frame.format == RETRO_PIXEL_FORMAT_XRGB8888);
        const auto* pixels = static_cast<const std::uint8_t*>(frame.pixels);
        for (unsigned y = 0; y < frame.height; ++y) {
            const auto* row = pixels + y * frame.pitch;
            video_sum = std::accumulate(row, row + frame.width * 4, video_sum);
        }
        std::memcpy(&backdrop, pixels + frame.height / 2 * frame.pitch + frame.width / 2 * sizeof(backdrop), sizeof(backdrop));
        ++frames;
    }
    void Audio(std::span<const std::int16_t> audio, double rate) override {
        assert(rate >= 8000 && rate <= 384000); samples += audio.size()/2;
        for (auto value : audio) audio_sum += value < 0 ? -static_cast<int>(value) : value;
    }
    void PollInput() override {}
    std::int16_t Input(unsigned port, unsigned device, unsigned, unsigned id) override {
        if (port || device != RETRO_DEVICE_JOYPAD) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return static_cast<std::int16_t>(buttons);
        return id < 16 && ((buttons >> id) & 1);
    }
};
static void Write(const std::string& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream file(path,std::ios::binary); file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size()); assert(file.good());
}
static std::vector<std::uint8_t> Read(const std::string& path) {
    std::ifstream file(path,std::ios::binary); return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
static void Rehash(std::vector<std::uint8_t>& bytes) {
    assert(bytes.size() >= 72);
    self_update_sha256 hash;
    self_update_sha256_start(&hash);
    self_update_sha256_add(&hash,bytes.data()+72,bytes.size()-72);
    self_update_sha256_finish(&hash,bytes.data()+40);
}
static std::vector<std::uint8_t> Battery(Session& session) {
    assert(session.SaveRam());
    const auto bytes = Read(session.SaveBase()+".savefs"); assert(bytes.size() > 72);
    SaveFiles files; assert(files.Decode({bytes.begin()+72,bytes.end()}));
    const auto& ram = files.Files().at("diagnostic.srm"); assert(ram.size()==8192);
    return ram;
}
static void CheckPlayback(const Api& api, const fs::path& base, Launch launch) {
    const auto profile = base / "playback";
    fs::create_directories(profile);
    launch.game_path = (profile / "diagnostic.sfc").string();
    launch.settings_directory = (profile / "config").string();
    launch.save_directory = (profile / "saves").string();
    launch.save_profile_key = "playback-proof";
    auto program = Test::DiagnosticSNES(0x700000, 0x009100);
    // Mirror a WRAM frame counter into cartridge RAM so the frontend can read it
    // via the core's existing protected battery interface.
    constexpr std::uint8_t counter[]{0xe6, 3, 0xa5, 3, 0x8f, 3, 0, 0x70, 0x6b}; // INC $03; LDA $03; STA $700003; RTL
    std::copy(std::begin(counter), std::end(counter), program.begin() + 0x1100);
    std::fill_n(program.begin() + 0x7fdc, 4, 0);
    const auto checksum = std::accumulate(program.begin(), program.end(), 510u) & 0xffff;
    const auto complement = checksum ^ 0xffff;
    program[0x7fdc] = complement & 0xff; program[0x7fdd] = complement >> 8;
    program[0x7fde] = checksum & 0xff; program[0x7fdf] = checksum >> 8;
    Write(launch.game_path, program);
    TestHost host;
    Session session(host);
    assert(session.InspectOptions(api, launch) && !session.TimeControlsEnabled());
    assert(session.SaveOption("nightshade_time_controls", "on"));
    assert(session.Open(api, launch) && session.TimeControlsEnabled() && !session.RewindFrame());
    for (unsigned frame = 0; frame < 44; ++frame) assert(session.Run());
    const auto old_picture = host.backdrop;
    const auto old_samples = host.samples;
    const auto old_ram = Battery(session);
    const auto path = session.SaveBase() + ".savefs";
    const auto old_save = Read(path);
    assert(old_picture && old_samples && old_ram[1] == 0 && old_ram[4] == 0x6e);

    host.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_A;
    for (unsigned frame = 0; frame < 2; ++frame) assert(session.Run(Playback::fast_forward));
    for (unsigned frame = 0; frame < 2; ++frame) assert(session.Run(Playback::slow_motion));
    assert(host.backdrop != old_picture && host.samples == old_samples);
    const auto newer_ram = Battery(session);
    assert(newer_ram[1] == 1 && newer_ram[3] == std::uint8_t(old_ram[3] + 4));
    const auto newer_save = Read(path);
    assert(newer_save != old_save);

    const auto displayed = host.frames;
    assert(session.RewindFrame() && host.frames == displayed + 1 && host.backdrop == old_picture);
    assert(host.samples == old_samples && Read(path) == newer_save);
    assert(Battery(session) == old_ram && Read(path) == old_save);
    host.buttons = 0;
    assert(session.Run() && host.samples > old_samples);
    const auto resumed = Battery(session);
    assert(resumed[1] == 0 && resumed[3] == std::uint8_t(old_ram[3] + 1));
    const auto resumed_save = Read(path);
    assert(session.Close() && Read(path) == resumed_save);
    assert(session.Open(api, launch) && Battery(session) == resumed && session.Close());
    assert(Read(launch.game_path) == program);
    std::cout << "PASS: SNES opt-in playback, picture and WRAM rewind, protected battery saves and audio resume\n";
}
static void FilesCheck() {
    SaveFiles files; auto* vfs = files.Activate("/virtual");
    assert(!vfs->open("/virtual/missing",RETRO_VFS_FILE_ACCESS_READ,0));
    auto* h=vfs->open("/virtual/a.srm",RETRO_VFS_FILE_ACCESS_WRITE,0); assert(h);
    assert(vfs->write(h,"abc",3)==3 && vfs->close(h)==0);
    h=vfs->open("/virtual/a.srm",RETRO_VFS_FILE_ACCESS_READ,0); assert(h);
    char text[4]{}; assert(vfs->size(h)==3 && vfs->read(h,text,4)==3 && std::string(text)=="abc");
    assert(vfs->seek(h,-2,RETRO_VFS_SEEK_POSITION_END)==1 && vfs->read(h,text,1)==1 && text[0]=='b');
    assert(vfs->close(h)==0 && !files.Failed());
    auto bytes=files.Encode(); SaveFiles decoded; assert(decoded.Decode(bytes) && decoded.Files()==files.Files());
    bytes.pop_back(); assert(!decoded.Decode(bytes));
    std::vector<std::uint8_t> rom{1,2,3}; files.SetGame("/rom.sfc",rom);
    h=vfs->open("/rom.sfc",RETRO_VFS_FILE_ACCESS_READ,0); assert(h);
    assert(!files.Decode(files.Encode())); // a live handle's backing bytes cannot be replaced
    assert(vfs->write(h,"x",1)==-1 && vfs->truncate(h,0)==-1 && rom==std::vector<std::uint8_t>({1,2,3}));
    std::int32_t size=0; assert(vfs->stat("/rom.sfc",&size)==RETRO_VFS_STAT_IS_VALID && size==3);
    assert(vfs->close(h)==0 && !files.Failed());
    assert(!vfs->open("/virtual/../outside",RETRO_VFS_FILE_ACCESS_WRITE,0) && files.Failed());
    files.Reset(); vfs=files.Activate("/virtual");
    h=vfs->open("/virtual/large",RETRO_VFS_FILE_ACCESS_WRITE,0); assert(h);
    assert(vfs->seek(h,SaveFiles::kLimit,RETRO_VFS_SEEK_POSITION_START)==SaveFiles::kLimit);
    assert(vfs->write(h,"x",1)==-1 && vfs->close(h)==0 && files.Failed());
}
int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--write-archive-fixtures") {
        const fs::path directory = argv[2];
        fs::create_directories(directory);
        Write((directory / "diagnostic.sfc").string(), Test::DiagnosticSNES());
        return 0;
    }
    assert(argc == 3 || argc == 4); FilesCheck();
    void* library=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);
    if (!library) { std::cerr<<dlerror()<<'\n'; return 1; }
    Api api;
#define BIND(name) api.name=reinterpret_cast<decltype(api.name)>(dlsym(library,"retro_" #name)); assert(api.name)
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment); BIND(set_video_refresh);
    BIND(set_audio_sample); BIND(set_audio_sample_batch); BIND(set_input_poll); BIND(set_input_state);
    BIND(get_system_info); BIND(get_system_av_info); BIND(set_controller_port_device);
    BIND(load_game); BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    api.save_files=reinterpret_cast<decltype(api.save_files)>(dlsym(library,"retro_nightshade_save_files")); assert(api.save_files);
    const fs::path base=argv[2]; fs::create_directories(base/"bios");
    Launch launch{(base/"diagnostic.sfc").string(),"nightshade-system:snes:test:diagnostic.sfc",
        "bsnes","b51612a74c4ff4b91aa55eb094940d9d848e0e96",(base/"bios").string(),(base/"saves/player-one").string(),{}};
    Write(launch.game_path,Test::DiagnosticSNES()); TestHost host;
    Test::CheckInspection(api, launch);
    std::vector<std::uint8_t> stored; std::string path;
    {
        Session session(host);
        if (!session.Open(api,launch)) { std::cerr<<session.Error()<<'\n'; return 1; }
        for (unsigned i=0;i<120;++i) assert(session.Run());
        std::cerr<<"frames="<<host.frames<<" audio="<<host.audio_sum<<" video="<<host.video_sum<<'\n';
        assert(host.frames>100 && host.samples>30000 && host.audio_sum && host.video_sum);
        auto ram=Battery(session); assert(ram[1]==0 && ram[4]==0x6e);
        const auto blue=host.video_sum; assert(session.SaveState(0));
        host.buttons=1u<<RETRO_DEVICE_ID_JOYPAD_A;
        for (unsigned i=0;i<3;++i) assert(session.Run());
        ram=Battery(session); assert(ram[1]==1 && host.video_sum!=blue);
        assert(session.LoadState(0)); ram=Battery(session); assert(ram[1]==0);
        path=session.SaveBase()+".savefs"; stored=Read(path);
        Write(path+".pending",{5,6}); assert(!session.SaveRam() && Read(path)==stored);
        fs::remove(path+".pending"); assert(session.SaveRam() && session.Close()); stored=Read(path);
    }
    {
        Session session(host); assert(session.Open(api,launch));
        const auto before=Battery(session); host.buttons=0;
        for (unsigned i=0;i<3;++i) assert(session.Run());
        const auto after=Battery(session); assert(after[0]==std::uint8_t(before[0]+1) && after[1]==0);
        assert(session.LoadState(0) && session.Run() && session.Close());
    }
    stored=Read(path);
    {
        auto missing_api=api; missing_api.save_files=nullptr;
        Session session(host); assert(!session.Open(missing_api,launch) && Read(path)==stored);
    }
    const auto refuse = [&](const std::vector<std::uint8_t>& changed) {
        Write(path,changed);
        Session session(host); assert(!session.Open(api,launch));
        assert(session.Close() && Read(path)==changed); // unloading a failed launch must not repair/overwrite it
    };
    {
        auto damaged=stored; damaged.back()^=1; refuse(damaged);
        damaged=stored; damaged[8]^=1; refuse(damaged); // different ROM content
        // A correctly encoded collection with a short battery file must also fail,
        // before the first game instruction and before any write reaches disk.
        damaged=stored; damaged.pop_back(); damaged[88]=0xff; damaged[89]=0x1f;
        Rehash(damaged); refuse(damaged);
        damaged=stored; damaged[72]=2;
        damaged.insert(damaged.end(),stored.begin()+80,stored.end());
        Rehash(damaged); refuse(damaged); // duplicate filenames
        Write(path,stored);
        Session session(host); assert(session.Open(api,launch) && session.Close());
        assert(Read(path)==stored); // closing before frame one preserves the battery
    }
    Write(path,{7,8});
    {
        Session session(host); assert(!session.Open(api,launch) && Read(path)==std::vector<std::uint8_t>({7,8}));
        launch.save_directory=(base/"saves/player-two").string();
        assert(session.Open(api,launch) && !session.LoadState(0));
        for (unsigned i=0;i<3;++i) assert(session.Run());
        assert(session.Close() && Read(path)==std::vector<std::uint8_t>({7,8}));
    }
    assert(Read(launch.game_path)==Test::DiagnosticSNES());
    CheckPlayback(api, base, launch);
    {
        TestHost zip_host;
        Test::CheckZip(api, zip_host, launch, "diagnostic.sfc", Test::DiagnosticSNES());
        if (argc == 4) Test::Check7z(api, zip_host, launch, fs::path(argv[3]) / "diagnostic.sfc.7z");
    }
    dlclose(library);
    std::cout<<"PASS: bsnes original 65816/SPC700 video/audio/input, state restore, atomic file saves, battery reload, failed-save recovery, damaged-save preservation, profile isolation and repeat launch\n";
}
