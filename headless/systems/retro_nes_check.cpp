// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "retro_session.h"
#include "retro_inspect_check.h"
#include "retro_archive_check.h"
#include "diagnostic_nes.h"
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
    bool hd = false;
    std::uint64_t frames = 0, samples = 0, audio_sum = 0, video_sum = 0;
    std::array<unsigned, 2> replacements{};
    std::vector<std::string> messages;
    void Message(const std::string& text) override { messages.push_back(text); }
    void Video(const Frame& frame) override {
        assert(frame.width == (hd ? 512u : 256u) && frame.height == (hd ? 480u : 240u));
        assert(frame.format == RETRO_PIXEL_FORMAT_XRGB8888);
        const auto* pixels = static_cast<const std::uint8_t*>(frame.pixels);
        video_sum += std::accumulate(pixels, pixels + frame.height * frame.pitch, std::uint64_t{0});
        if (hd) {
            replacements.fill(0);
            for (unsigned y = 0; y < frame.height; ++y) {
                for (unsigned x = 0; x < frame.width; ++x) {
                    std::uint32_t pixel;
                    std::memcpy(&pixel, pixels + y * frame.pitch + x * sizeof(pixel), sizeof(pixel));
                    const auto rgb = pixel & 0xffffffu;
                    if (rgb == 0x5ab257u) ++replacements[0];
                    if (rgb == 0xc83a85u) ++replacements[1];
                }
            }
        }
        ++frames;
    }
    void Audio(std::span<const std::int16_t> audio, double rate) override {
        assert(rate >= 8000 && rate <= 384000);
        samples += audio.size() / 2;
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
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    assert(file.good());
}
static std::vector<std::uint8_t> Read(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
static std::vector<std::uint8_t> OriginalTilePng() {
    std::vector<std::uint8_t> scanlines;
    for (unsigned y = 0; y < 16; ++y) {
        scanlines.push_back(0);
        for (unsigned x = 0; x < 16; ++x) {
            const std::array<std::uint8_t, 3> color = x < 8 ?
                std::array<std::uint8_t, 3>{0x5a, 0xb2, 0x57} : std::array<std::uint8_t, 3>{0xc8, 0x3a, 0x85};
            scanlines.insert(scanlines.end(), color.begin(), color.end());
        }
    }
    mz_ulong length = mz_compressBound(scanlines.size());
    std::vector<std::uint8_t> compressed(length);
    assert(mz_compress(compressed.data(), &length, scanlines.data(), scanlines.size()) == MZ_OK);
    compressed.resize(length);
    std::vector<std::uint8_t> png{137, 80, 78, 71, 13, 10, 26, 10};
    const auto word = [&](std::uint32_t value) {
        for (unsigned byte : {24, 16, 8, 0}) png.push_back(static_cast<std::uint8_t>(value >> byte));
    };
    const auto chunk = [&](std::string_view type, std::span<const std::uint8_t> data) {
        word(static_cast<std::uint32_t>(data.size()));
        const auto start = png.size();
        png.insert(png.end(), type.begin(), type.end());
        png.insert(png.end(), data.begin(), data.end());
        word(mz_crc32(0, png.data() + start, png.size() - start));
    };
    constexpr std::uint8_t header[]{0, 0, 0, 16, 0, 0, 0, 16, 8, 2, 0, 0, 0};
    chunk("IHDR", header);
    chunk("IDAT", compressed);
    chunk("IEND", {});
    return png;
}

static void CheckHdPack(const Api& api, Launch launch, const fs::path& base) {
    const auto folder = base / "nes-hd";
    const auto pack = folder / "pattern.hdpack";
    const auto art = pack / "texture" / "original.png";
    fs::create_directories(art.parent_path());
    launch.game_path = (folder / "pattern.nes").string();
    launch.game_key = "nightshade-system:nes:test:pattern.nes";
    launch.save_directory = (folder / "saves").string();
    launch.settings_directory = (folder / "settings").string();
    const auto rom = Test::DiagnosticNES();
    Write(launch.game_path, rom);
    const auto original = OriginalTilePng();
    Write(art.string(), original);
    std::ofstream(pack / "hires.txt") << "<ver>109\n<scale>2\n<img>texture\\original.png\n<tile>0,0,0F211630,0,0,1,Y\n";

    TestHost host;
    Session session(host);
    assert(session.InspectOptions(api, launch));
    const auto options = session.Options();
    const auto available = std::find_if(options.begin(), options.end(), [](const auto& option) {
        return option.key == NesHdPack::kOption;
    });
    if (available == options.end()) {
        std::cout << "SKIP: this FCEUmm build does not include the HD pack renderer\n";
        return;
    }
    assert(available->next_launch == "disabled");
    const auto play = [&](bool hd) {
        host.hd = hd;
        host.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_A;
        host.replacements.fill(0);
        assert(session.Open(api, launch));
        for (unsigned frame = 0; frame < 24; ++frame) assert(session.Run());
        const auto* work = static_cast<const std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        assert(work && work[2] == 1 && session.Close());
        if (hd) assert(host.replacements[0] > 100 && host.replacements[1] > 100);
    };
    play(false);
    assert(session.SaveOption(std::string(NesHdPack::kOption), "enabled"));
    play(true);
    assert(Read(art.string()) == original);

    const auto external = folder / "outside.png";
    fs::rename(art, external);
    fs::create_symlink(external, art);
    play(false);
    assert(fs::remove(art) && Read(external.string()) == original);
    fs::rename(external, art);
    fs::resize_file(art, 9u << 20);
    play(false);
    Write(art.string(), original);
    play(true);
    assert(Read(launch.game_path) == rom);

    const auto archive = folder / "pattern.zip";
    mz_zip_archive writer{};
    assert(mz_zip_writer_init_file(&writer, archive.c_str(), 0));
    assert(mz_zip_writer_add_mem(&writer, "nested/cart.nes", rom.data(), rom.size(), 6));
    assert(mz_zip_writer_finalize_archive(&writer) && mz_zip_writer_end(&writer));
    const auto archived_rom = Read(archive.string());
    launch = Test::ArchiveLaunch(launch, archive);
    assert(session.InspectOptions(api, launch));
    assert(session.SaveOption(std::string(NesHdPack::kOption), "enabled"));
    play(true);
    assert(Read(archive.string()) == archived_rom && Read(art.string()) == original && !fs::exists(folder / "nested"));
    std::cout << "PASS: FCEUmm sibling HD pack renders original 2x replacement tiles for loose NES and ZIP, verifies guest input and falls back to SD for linked or oversized assets\n";
}

static void CheckFrameResume(const Api& api, Launch launch, const fs::path& base) {
    namespace Resume = Nightshade::Retro::FrameResume;
    launch.save_profile_key = "frame-resume-player";
    launch.save_directory = (base / "resume-player").string();
    TestHost host;
    Session game(host);
    const auto input = [&] {
        return static_cast<const std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM))[2];
    };
    const auto frame = [&](unsigned buttons, unsigned count) {
        host.buttons = buttons;
        for (unsigned i = 0; i < count; ++i) assert(game.Run());
    };
    assert(game.Open(api, launch));
    const auto checkpoint = game.SaveBase() + ".snapshots/frame-resume";
    const auto battery = game.SaveBase() + ".srm";
    const auto manual = game.SaveBase() + ".state9";
    frame(0, 30);
    assert(input() == 0 && game.SaveState(9));
    const auto manual_bytes = Read(manual);
    frame(1u << RETRO_DEVICE_ID_JOYPAD_A, 4);
    assert(input() == 1 && game.SaveRam() && game.SaveFrameResume() == Resume::SaveResult::unavailable);
    Write(battery + ".pending", {1});
    assert(!game.SaveRamForExit() && game.SaveFrameResume() == Resume::SaveResult::unavailable);
    assert(!fs::exists(checkpoint) && fs::remove(battery + ".pending"));
    assert(game.SaveRamForExit());
    const auto actual_battery = Read(battery);
    auto other_battery = actual_battery;
    other_battery.back() ^= 1; // independently updated battery from another device
    Write(battery, other_battery);
    assert(game.SaveFrameResume() == Resume::SaveResult::failed && !fs::exists(checkpoint));
    Write(battery, actual_battery);
    assert(game.SaveFrameResume() == Resume::SaveResult::saved && game.Close());
    const auto exact_frame = Read(checkpoint);

    const auto frames_before = host.frames;
    assert(game.OpenForContinue(api, launch) && input() == 1 && host.frames == frames_before);
    assert(!game.CanUndoLoadState() && Read(manual) == manual_bytes);
    assert(game.Close());
    auto wrong = launch;
    wrong.save_profile_key = "other-frame-resume-player";
    assert(!game.OpenForContinue(api, wrong));
    wrong = launch;
    wrong.core_revision += "-different";
    assert(!game.OpenForContinue(api, wrong));
    wrong = launch;
    wrong.game_path = (base / "different-content.nes").string();
    auto other_rom = Test::DiagnosticNES();
    other_rom.back() ^= 1;
    Write(wrong.game_path, other_rom);
    assert(!game.OpenForContinue(api, wrong));
    assert(Read(manual) == manual_bytes && Read(checkpoint) == exact_frame && host.frames == frames_before);

    auto damaged = exact_frame;
    damaged.back() ^= 1;
    Write(checkpoint, damaged);
    assert(!game.OpenForContinue(api, launch));
    Write(checkpoint, exact_frame);
    Write(battery, other_battery);
    assert(!game.OpenForContinue(api, launch) && Read(battery) == other_battery);
    Write(battery, actual_battery);
    for (const auto* other : {".rtc", ".savefs"}) {
        const auto path = game.SaveBase() + other;
        Write(path, {2, 3, 5});
        assert(!game.OpenForContinue(api, launch) && Read(path) == std::vector<std::uint8_t>({2, 3, 5}));
        assert(fs::remove(path));
    }
    assert(host.frames == frames_before && Read(manual) == manual_bytes);

    assert(game.InspectOptions(api, launch) && Read(checkpoint) == exact_frame);
    const auto restore_identity = game.InspectSnapshotIdentity(api, launch);
    assert(restore_identity && Read(checkpoint) == exact_frame);
    assert(BatterySnapshot::Restore(game.SaveBase(), BatterySnapshot::Phase::after, *restore_identity) ==
           BatterySnapshot::RestoreResult::restored);
    assert(Read(battery) == actual_battery && !fs::exists(checkpoint) && !game.OpenForContinue(api, launch));

    assert(game.Open(api, launch));
    frame(1u << RETRO_DEVICE_ID_JOYPAD_A, 34);
    assert(input() == 1 && game.SaveRamForExit() && game.SaveFrameResume() == Resume::SaveResult::saved && game.Close());
    assert(fs::exists(checkpoint));
    assert(game.Open(api, launch) && !fs::exists(checkpoint) && !game.CanUndoLoadState());
    frame(0, 30); // FCEUmm may seed RAM before the diagnostic initializes it.
    assert(input() == 0);
    assert(game.LoadState(9) && input() == 0 && game.Close() && Read(manual) == manual_bytes);
    assert(!game.OpenForContinue(api, launch));
    std::cout << "PASS: FCEUmm exact frame Continue, failed-save gating, game/core/profile and live-save binding, manual slots, same-byte restore and fresh Play\n";
}

static void CheckResumeFileCollection(const fs::path& root) {
    namespace Resume = Nightshade::Retro::FrameResume;
    const auto save = (root / "fixture-persisted-saves").string();
    const auto checkpoint = save + ".snapshots/frame-resume";
    const std::array<std::uint8_t, 3> state{5, 9, 2};
    const std::array<std::uint8_t, 1> progress{4};
    const auto bytes = std::vector<std::uint8_t>{4, 9, 12};
    Resume::Identity identity{ {{}, BatterySnapshot::ScopeDigest("collective", "sample-profile")}, {} };
    identity.game.content[0] = 7;
    identity.core[0] = 9;
    BatterySnapshot::Members members{};
    for (std::size_t i = 0; i < members.size(); ++i) {
        Write(save + BatterySnapshot::extensions[i], bytes);
        members[i] = {bytes.size(), BatterySnapshot::RestoreDetail::HashBytes(bytes)};
    }
    assert(Resume::Publish(save, identity, members, state, progress));
    const auto previous = Read(checkpoint);
    fs::create_directory(checkpoint + ".pending");
    assert(!Resume::Publish(save, identity, members, state, progress) && Read(checkpoint) == previous);
    fs::remove(checkpoint + ".pending");
    unsigned applied = 0;
    const auto apply = [&](auto core, auto payload) {
        ++applied;
        assert(std::equal(core.begin(), core.end(), state.begin(), state.end()));
        assert(std::equal(payload.begin(), payload.end(), progress.begin(), progress.end()));
        assert(!Resume::Forget(save)); // The reader holds the same per-save lock through application.
        return true;
    };
    assert(Resume::Load(save, identity, members, apply) == Resume::LoadResult::restored && applied == 1);
    for (const auto* extension : BatterySnapshot::extensions) {
        const auto member = save + extension;
        Write(member, {4, 9, 13});
        assert(Resume::Load(save, identity, members, apply) == Resume::LoadResult::mismatch && applied == 1);
        Write(member, bytes);
    }
    assert(Resume::Forget(save) && !fs::exists(checkpoint));
    for (const auto* extension : BatterySnapshot::extensions) assert(Read(save + extension) == bytes);
    std::cout << "PASS: checkpoint staging and retained previous state, independent SRAM/RTC/collection digests, locked apply\n";
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--write-archive-fixtures") {
        const fs::path directory = argv[2];
        fs::create_directories(directory);
        Write((directory / "diagnostic.nes").string(), Test::DiagnosticNES());
        return 0;
    }
    assert(argc == 3 || argc == 4);
    void* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!library) { std::cerr << dlerror() << '\n'; return 1; }
    Api api;
#define BIND(name) api.name = reinterpret_cast<decltype(api.name)>(dlsym(library, "retro_" #name)); assert(api.name)
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment); BIND(set_video_refresh);
    BIND(set_audio_sample); BIND(set_audio_sample_batch); BIND(set_input_poll); BIND(set_input_state);
    BIND(get_system_info); BIND(get_system_av_info); BIND(set_controller_port_device);
    BIND(load_game); BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    const fs::path base = argv[2];
    fs::create_directories(base / "bios");
    Launch launch{(base / "diagnostic.nes").string(), "nightshade-system:nes:test:diagnostic.nes",
        "fceumm", "e0f3086a8104f8fbbe49a2615b10401504a9533f", (base / "bios").string(),
        (base / "saves/player-one").string(), {{"fceumm_overscan", "disabled"},
        {"fceumm_overscan_h_left", "0"}, {"fceumm_overscan_h_right", "0"},
        {"fceumm_overscan_v_top", "0"}, {"fceumm_overscan_v_bottom", "0"}}};
    const auto diagnostic = Test::DiagnosticNES();
    Write(launch.game_path, diagnostic);
    launch.compatibility_report = true;
    std::string battery;
    std::vector<std::uint8_t> stored;
    TestHost host;
    Test::CheckInspection(api, launch);
    {
        Session session(host);
        if (!session.Open(api, launch)) { std::cerr << session.Error() << '\n'; return 1; }
        const auto identity = session.ReportContent();
        self_update_sha256 content_hash;
        self_update_sha256_start(&content_hash);
        self_update_sha256_add(&content_hash, diagnostic.data(), diagnostic.size());
        Nightshade::Compatibility::Digest expected{};
        self_update_sha256_finish(&content_hash, expected.data());
        assert(identity && identity->kind == Nightshade::Compatibility::ContentKind::game_bytes && identity->digest == expected);
        for (unsigned i = 0; i < 120; ++i) assert(session.Run());
        assert(host.frames > 100 && host.samples > 30000 && host.video_sum && host.audio_sum);
        auto* work = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        auto* ram = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
        assert(work && ram && work[2] == 0 && ram[1] == 0);
        assert(session.SaveState(0));
        host.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_A;
        for (unsigned i = 0; i < 3; ++i) assert(session.Run());
        assert(work[2] == 1 && ram[1] == 1);
        assert(session.LoadState(0));
        work = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        assert(work[2] == 0);
        assert(session.SaveRam());
        battery = session.SaveBase() + ".srm";
        stored = Read(battery);
        assert(stored.size() == api.get_memory_size(RETRO_MEMORY_SAVE_RAM));
        Write(battery + ".pending", {5,6});
        assert(!session.SaveRam() && Read(battery) == stored);
        fs::remove(battery + ".pending");
        assert(session.Close() && !session.ReportContent());
    }
    {
        Session session(host);
        assert(session.Open(api, launch));
        assert(std::memcmp(api.get_memory_data(RETRO_MEMORY_SAVE_RAM), stored.data(), stored.size()) == 0);
        assert(session.LoadState(0));
        assert(session.Run());
        assert(session.Close());
    }
    Write(battery, {7,8});
    {
        Session session(host);
        assert(!session.Open(api, launch));
        assert(Read(battery) == std::vector<std::uint8_t>({7,8}));
        launch.save_directory = (base / "saves/player-two").string();
        assert(session.Open(api, launch));
        assert(!session.LoadState(0));
        assert(session.Run() && session.Close());
        assert(Read(battery) == std::vector<std::uint8_t>({7,8}));
    }
    {
        TestHost disk_host;
        auto disk_launch = launch;
        disk_launch.game_path = (base / "diagnostic.fds").string();
        disk_launch.game_key = "nightshade-system:fds:test:diagnostic.fds";
        disk_launch.save_directory = (base / "saves/player-one/fds").string();
        Write(disk_launch.game_path, Test::DiagnosticFDS());
        Session session(disk_host);
        assert(!session.Open(api, disk_launch)); // missing BIOS is a recoverable failure
        Write((base / "bios/disksys.rom").string(), Test::DiagnosticFDSBios());
        if (!session.Open(api, disk_launch)) { std::cerr << session.Error() << '\n'; return 1; }
        const auto pulse = [&](unsigned button) {
            disk_host.buttons = 1u << button; assert(session.Run());
            disk_host.buttons = 0; assert(session.Run());
        };
        for (unsigned i = 0; i < 30; ++i) assert(session.Run());
        auto* work = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        assert(work && disk_host.video_sum && disk_host.audio_sum);
        const auto initial_status = work[2];
        pulse(RETRO_DEVICE_ID_JOYPAD_R);
        assert((work[2] & 1) != (initial_status & 1)); // actual emulated disk-status register
        if (!(work[2] & 1)) pulse(RETRO_DEVICE_ID_JOYPAD_R); // eject before changing sides
        pulse(RETRO_DEVICE_ID_JOYPAD_L);
        assert(std::any_of(disk_host.messages.begin(), disk_host.messages.end(), [](const auto& s) {
            return s.find("Side B Selected") != s.npos;
        }));
        pulse(RETRO_DEVICE_ID_JOYPAD_R);
        assert(!(work[2] & 1));
        assert(session.SaveState(0));
        pulse(RETRO_DEVICE_ID_JOYPAD_R); assert(work[2] & 1);
        assert(session.LoadState(0));
        assert(session.Run()); work = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        assert(!(work[2] & 1));
        auto* disk = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
        assert(disk && api.get_memory_size(RETRO_MEMORY_SAVE_RAM) >= 2*65500);
        disk[128] = 0x7c; // simulate a game's changed disk byte; the source image stays untouched
        assert(session.SaveRam()); const auto saved_disk = Read(session.SaveBase()+".srm");
        assert(session.Close());
        assert(Read(disk_launch.game_path) == Test::DiagnosticFDS());
        assert(session.Open(api, disk_launch));
        assert(std::memcmp(api.get_memory_data(RETRO_MEMORY_SAVE_RAM), saved_disk.data(), saved_disk.size()) == 0);
        assert(session.Run() && session.Close());
        std::cout << "PASS: FDS original diagnostic BIOS, disk insertion/ejection/side change, state restoration, disk-save reload and unchanged source image\n";

        disk_launch.settings_directory = (base / "fds-playback-config").string();
        assert(session.InspectOptions(api, disk_launch) && !session.TimeControlsEnabled());
        assert(session.SaveOption("nightshade_time_controls", "on"));
        assert(session.Open(api, disk_launch) && session.TimeControlsEnabled());
        for (unsigned frame = 0; frame < 32; ++frame) assert(session.Run());
        const auto status = [&] {
            const auto* memory = static_cast<const std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
            return memory[2] & 1;
        };
        const auto input = [&] {
            const auto* memory = static_cast<const std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
            return memory[3];
        };
        const auto before_disk = status();
        const auto before_audio = disk_host.samples;
        assert(input() == 0);
        disk_host.buttons = (1u << RETRO_DEVICE_ID_JOYPAD_R) | (1u << RETRO_DEVICE_ID_JOYPAD_A);
        assert(session.Run(Playback::fast_forward));
        disk_host.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_A;
        for (unsigned frame = 0; frame < 3; ++frame) assert(session.Run(Playback::slow_motion));
        assert(status() != before_disk && input() == 1 && disk_host.samples == before_audio);
        disk = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
        disk[128] = 0x95;
        const auto presented = disk_host.frames;
        assert(session.RewindFrame() && disk_host.frames == presented + 1 && disk_host.samples == before_audio);
        assert(status() == before_disk && input() == 0);
        disk = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
        assert(disk[128] == saved_disk[128]);
        disk_host.buttons = 0;
        assert(session.Run() && status() == before_disk && input() == 0);
        assert(Read(session.SaveBase() + ".srm") == saved_disk);
        assert(Read(disk_launch.game_path) == Test::DiagnosticFDS());
        assert(session.Close());
        std::cout << "PASS: FDS opt-in playback, emulated disk insertion, controller and disk-byte rewind, and unchanged source media\n";
    }
    {
        TestHost zip_host;
        Test::CheckZip(api, zip_host, launch, "diagnostic.nes", Test::DiagnosticNES());
        if (argc == 4) Test::Check7z(api, zip_host, launch, fs::path(argv[3]) / "diagnostic.nes.7z");
    }
    CheckFrameResume(api, launch, base);
    CheckResumeFileCollection(base);
    CheckHdPack(api, launch, base);
    dlclose(library);
    std::cout << "PASS: FCEUmm NES CPU/video/audio/input, state restore, battery reload, failed-save preservation, profile isolation and repeat launch\n";
}
