// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "retro_session.h"
#include "retro_inspect_check.h"
#include "ds_prelaunch_options.h"
#include "diagnostic_ds.h"
#include <cassert>
#include <algorithm>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace Nightshade::Retro;
namespace fs = std::filesystem;
struct TestHost : Host {
    unsigned buttons=0, width=0, height=0;
    std::int16_t pointer_x=0, pointer_y=16384, stick_x=0, stick_y=0;
    bool touching=false;
    std::uint64_t frames=0, samples=0, audio_sum=0;
    std::uint32_t top=0, bottom=0;
    void Message(const std::string& text) override { std::cerr<<text<<'\n'; }
    void Video(const Frame& frame) override {
        assert(frame.format==RETRO_PIXEL_FORMAT_XRGB8888);
        width=frame.width; height=frame.height;
        const auto* pixels=static_cast<const std::uint32_t*>(frame.pixels);
        top=pixels[20*frame.pitch/4+20];
        bottom=pixels[(frame.height-20)*frame.pitch/4+20];
        ++frames;
    }
    void Audio(std::span<const std::int16_t> audio, double rate) override {
        assert(rate>=8000 && rate<=384000); samples+=audio.size()/2;
        for (auto value:audio) audio_sum+=value<0 ? -static_cast<int>(value) : value;
    }
    void PollInput() override {}
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (port) return 0;
        if (device==RETRO_DEVICE_JOYPAD) {
            if (id==RETRO_DEVICE_ID_JOYPAD_MASK) return static_cast<std::int16_t>(buttons);
            return id<16 && ((buttons>>id)&1);
        }
        if (device==RETRO_DEVICE_ANALOG && index==RETRO_DEVICE_INDEX_ANALOG_RIGHT)
            return id==RETRO_DEVICE_ID_ANALOG_X ? stick_x : id==RETRO_DEVICE_ID_ANALOG_Y ? stick_y : 0;
        if (device==RETRO_DEVICE_POINTER && index==0) {
            if (id==RETRO_DEVICE_ID_POINTER_X) return pointer_x;
            if (id==RETRO_DEVICE_ID_POINTER_Y) return pointer_y;
            if (id==RETRO_DEVICE_ID_POINTER_PRESSED) return touching;
            if (id==RETRO_DEVICE_ID_POINTER_COUNT) return touching ? 1 : 0;
        }
        return 0;
    }
};
static void Write(const std::string& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream f(path,std::ios::binary); f.write(reinterpret_cast<const char*>(bytes.data()),bytes.size()); assert(f.good());
}
static std::vector<std::uint8_t> Read(const std::string& path) {
    std::ifstream f(path,std::ios::binary); return {std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>()};
}
int main(int argc, char** argv) {
    assert(argc==3 || argc==4);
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
    const fs::path base=argv[2]; fs::create_directories(base/"bios");
    Launch launch{(base/"diagnostic.nds").string(),"nightshade-system:ds:test:diagnostic.nds",
        "melondsds","f394adbacb5722ee97c1b37c8064da9a25818310",(base/"bios").string(),(base/"saves/player-one").string(),{
            {"melonds_console_mode","ds"}, {"melonds_sysfile_mode","builtin"},
            {"melonds_boot_mode","direct"}, {"melonds_network_mode","disabled"},
            {"melonds_screen_layout1","top-bottom"}, {"melonds_screen_gap","0"},
            {"melonds_touch_mode","auto"}, {"melonds_show_cursor","disabled"},
            {"melonds_number_of_screen_layouts","2"}, {"melonds_screen_layout2","left-right"}
        }};
    if (argc==4) {
        assert(std::string(argv[3])=="enabled" || std::string(argv[3])=="disabled");
        launch.options["melonds_jit_enable"]=argv[3];
        launch.options["melonds_jit_fast_memory"]="disabled";
    }
    Write(launch.game_path,Test::DiagnosticDS()); TestHost host;
    Test::CheckInspection(api, launch);
    Session session(host);
    if (!session.Open(api,launch)) { std::cerr<<session.Error()<<'\n'; return 1; }
    for (const auto& expected : DSPrelaunchOptions()) {
        const auto all = session.Options();
        const auto found = std::find_if(all.begin(), all.end(), [&](const auto& option) { return option.key == expected.key; });
        assert(found != all.end() && found->default_value == expected.default_value && found->values.size() == expected.values.size());
        for (const auto& value : expected.values)
            assert(std::any_of(found->values.begin(), found->values.end(), [&](const auto& actual) { return actual.value == value.value; }));
    }
    if (argc==4) assert(session.SetOption("melonds_jit_enable",argv[3]));
    const auto run=[&](unsigned count) { for (unsigned i=0;i<count;++i) assert(session.Run()); };
    run(90);
    const auto* ram=static_cast<const std::uint32_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
    assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM)>=4*1024*1024);
    const auto value=[&](unsigned offset) { return ram[(0xff000+offset)/4]; };
    std::cerr<<"DS diagnostic frames="<<host.frames<<" geometry="<<host.width<<'x'<<host.height
        <<" audio="<<host.audio_sum<<" colors="<<std::hex<<host.top<<','<<host.bottom<<std::dec
        <<" guest_frames="<<value(16)<<" boot="<<value(20)<<" touch="<<value(0)<<','<<value(4)<<','<<value(8)<<'\n';
    assert(host.frames>=80 && host.width==256 && host.height==384 && host.audio_sum && host.samples>30000);
    assert(host.top!=host.bottom && value(16)>60 && value(20)==1 && value(0)==0);
    const auto original=host.top;
    assert(session.SaveState(0)); const auto saved_frames=value(16);
    host.buttons=1u<<RETRO_DEVICE_ID_JOYPAD_A; run(3);
    assert((value(12)&1) && host.top!=original);
    host.buttons=0; assert(session.LoadState(0)); assert(value(16)==saved_frames); run(3);
    assert(!(value(12)&1) && host.top==original);
    host.touching=true; run(3);
    std::cerr<<"pointer ADC="<<value(0)<<','<<value(4)<<','<<value(8)<<'\n';
    assert(value(0)==1 && value(4)>1500 && value(4)<2600 && value(8)>1000 && value(8)<2200);
    const auto old_x=value(4); host.pointer_x=16384; run(3); assert(value(4)>old_x+500);
    host.touching=false; run(3); assert(value(0)==0);
    host.stick_x=-32767; host.buttons=1u<<RETRO_DEVICE_ID_JOYPAD_R2; run(15);
    assert(value(0)==1 && value(4)<old_x);
    host.stick_x=0; host.buttons=0; run(3); assert(value(0)==0);
    assert(session.SaveRam()); const auto path=session.SaveBase()+".srm"; auto stored=Read(path);
    assert(stored.size()==8192 && stored[0]==1);
    Write(path+".pending",{9}); assert(!session.SaveRam() && Read(path)==stored);
    fs::remove(path+".pending"); assert(session.SaveRam());
    host.buttons=1u<<RETRO_DEVICE_ID_JOYPAD_R3; run(1); host.buttons=0; run(3);
    assert(host.width==512 && host.height==192);
    assert(session.Close());
    assert(session.Open(api,launch)); run(10);
    ram=static_cast<const std::uint32_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
    assert(value(20)==2 && session.SaveRam() && Read(path)[0]==2);
    assert(session.Close());
    stored=Read(path);
    auto invalid=Test::DiagnosticDS(); invalid[0x8000]=0;
    Write(launch.game_path,invalid);
    assert(!session.Open(api,launch) && session.Close() && Read(path)==stored);
    Write(launch.game_path,Test::DiagnosticDS());
    Write(path,{7,8}); assert(!session.Open(api,launch) && Read(path)==std::vector<std::uint8_t>({7,8}));
    launch.save_directory=(base/"saves/player-two").string(); assert(session.Open(api,launch)); run(10);
    ram=static_cast<const std::uint32_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
    assert(value(20)==1 && !session.LoadState(0) && session.Close());
    assert(Read(path)==std::vector<std::uint8_t>({7,8}) && Read(launch.game_path)==Test::DiagnosticDS());
    dlclose(library);
    if (argc==4) std::cout<<"PASS: explicit DS JIT option "<<argv[3]<<'\n';
    std::cout<<"PASS: melonDS DS original ARM9/ARM7 dual-screen video, PSG audio, buttons, pointer and analog touch, layout switching, state restore, EEPROM reload, failed-save retry, damaged-save preservation and profile isolation\n";
}
