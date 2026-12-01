// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
// The production session loop/rendering/audio with only PS5 device calls replaced.
// This is host evidence; it cannot qualify the console's GPU/audio drivers.
#include "native_session.cpp"
#include "diagnostic_rom.h"
#include "diagnostic_nes.h"
#include "diagnostic_satellaview.h"
#include "diagnostic_snes.h"
#include "diagnostic_ds.h"
#include "diagnostic_gearsystem.h"
#ifdef NIGHTSHADE_CORE_BLASTEM
#include "diagnostic_genesis.h"
#endif
#ifdef NIGHTSHADE_CORE_GEOLITH
#include "diagnostic_neogeo.h"
#endif
#ifdef NIGHTSHADE_CORE_MEDNAFEN_SATURN
#include "diagnostic_saturn.h"
#endif
#ifdef NIGHTSHADE_CORE_FLYCAST
#include "diagnostic_dreamcast.h"
#endif
#include "diagnostic_gw.h"
#include "diagnostic_n64.h"
#include "diagnostic_pce.h"
#include "diagnostic_pokemini.h"
#include "diagnostic_ps1.h"
#ifdef NIGHTSHADE_CORE_PPSSPP
#include "diagnostic_psp.h"
#endif
#include "diagnostic_vs.h"
#ifdef NIGHTSHADE_CORE_MEDNAFEN_VB
#include "diagnostic_vb.h"
#endif
#include <cassert>
#include <fstream>
#include <numeric>
#include <iostream>
#include <EGL/eglext.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
#include "../remote/http.h"

namespace {
unsigned achievement_fields = 0;
std::atomic<unsigned> softcore_requests{0}, hardcore_requests{0}, achievement_awards{0};
}

namespace Eden {
std::optional<std::string> AskSystemKeyboardUtf8(const TextRequest& request, const std::atomic<bool>& stop) {
    assert(!stop.load() && request.password == (achievement_fields % 2 != 0));
    ++achievement_fields;
    return request.password ? "local-test-only" : "library-fixture";
}
} // namespace Eden

extern "C" int remote_http_run(const remote_http_request* request, remote_http_result* result) {
    assert(request && result && request->https_only && request->no_redirects);
    assert(std::string_view(request->url) == "https://retroachievements.org/dorequest.php");
    assert(std::string_view(request->user_agent).starts_with("Nightshade/"));
    const std::string_view form(request->body, request->body_size);
    std::string_view response;
    if (form.starts_with("r=login2&")) {
        response = R"({"Success":true,"User":"library-fixture","Token":"local-test-token","Score":0,"Messages":0,"Permissions":1})";
    } else if (form.starts_with("r=achievementsets&")) {
        response = R"({"Success":true,"GameId":83,"Title":"Two Oaks","ConsoleId":7,
        "ImageIconUrl":"https://media.retroachievements.org/Images/00000.png","RichPresenceGameId":83,"RichPresencePatch":"",
        "Sets":[{"AchievementSetId":52,"GameId":83,"Title":"Two Oaks","Type":"core",
        "ImageIconUrl":"https://media.retroachievements.org/Images/00000.png",
        "Achievements":[{"ID":218,"Title":"Turn the key","Description":"Press A in the original diagnostic","Flags":3,
        "Points":5,"MemAddr":"0xH0002=1","Author":"fixture-author","BadgeName":"00000","Created":10,"Modified":11}],
        "Leaderboards":[]}]})";
    } else if (form.starts_with("r=startsession&")) {
        if (form.find("&h=1&") != std::string_view::npos) ++hardcore_requests;
        else ++softcore_requests;
        response = R"({"Success":true,"ServerNow":12,"Unlocks":[],"HardcoreUnlocks":[]})";
    } else if (form.starts_with("r=awardachievement&")) {
        ++achievement_awards;
        response = R"({"Success":true,"AchievementID":218,"Score":5,"SoftcoreScore":5})";
    } else {
        assert(false);
    }
    result->status = 200;
    return request->begin(request->user, result->status, response.size()) &&
        request->sink(request->user, response.data(), response.size()) ? 0 : -1;
}
#endif

namespace {
unsigned poll_count = 0, swaps = 0, remembered = 0;
unsigned saving_frames = 0, last_saving_poll = 0;
std::atomic<std::uint64_t> audio_energy{0};
std::string output_path;
bool saving_blocked = false;
bool check_selected_cover = false, selected_cover_seen = false;
bool disk_mode = false;
bool vs_mode = false;
bool vs_coin1_seen = false, vs_coin2_seen = false;
bool satellaview_mode = false;
std::string satellaview_save_path;
std::vector<std::uint8_t> satellaview_preexisting_save;
bool snes_mode = false;
bool ds_mode = false;
bool sgb_mode = false;
bool vb_mode = false;
std::uint8_t vb_saved_frame = 0;
bool pokemini_mode = false;
std::uint8_t pokemini_saved_frame = 0;
unsigned initial_disk_status = 0;
std::vector<std::uint32_t> scripted_buttons;
bool scripted_primary_pad = false;
std::map<unsigned, std::pair<unsigned, unsigned>> scripted_touches;
std::map<unsigned, std::function<void()>> scripted_actions;
std::map<unsigned, std::string> scripted_captures;
struct MockGuestPad {
    int handle;
    bool borrowed;
    ps5::pad::Data sample;
    bool read_failed = false;
};
std::map<int, MockGuestPad> guest_devices;
std::map<int, ps5::pad::Vibration> guest_vibration;
std::vector<int> closed_guest_handles;
LoginUserIdList signed_in;
unsigned user_scans = 0;
void CheckPokeMiniSave(const std::string& directory, int expected) {
    bool found = false;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        assert(entry.path().extension() != ".eep");
        if (entry.path().extension() != ".srm") continue;
        assert(!found && std::filesystem::file_size(entry.path()) == 8192);
        assert(std::ifstream(entry.path(), std::ios::binary).get() == expected);
        found = true;
    }
    assert(found);
}
std::vector<std::uint8_t> ReadSatellaviewSave() {
    std::ifstream input(satellaview_save_path, std::ios::binary);
    assert(input.good());
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
void Capture(const std::string& name) {
    std::vector<unsigned char> pixels(1280 * 720 * 4);
    glReadPixels(0, 0, 1280, 720, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    assert(glGetError() == GL_NO_ERROR);
    const auto maximum = *std::max_element(pixels.begin(), pixels.end());
    assert(maximum == 255);
    if (name.starts_with("CT0")) {
        const bool contrast = name == "CT03-invalid-mapping-profile-fallback";
        const bool circle = name == "CT00-profile-mapping";
        const std::array<int, 3> ink = contrast ? std::array{255, 255, 255} : std::array{239, 82, 117};
        const auto ring = [&](int x, int y) {
            constexpr float scale = 2.0f / 3.0f;
            const float cx = scale * x, cy = 720 - scale * y;
            unsigned matching = 0;
            for (int row = static_cast<int>(cy) - 15; row <= static_cast<int>(cy) + 15; ++row) {
                for (int column = static_cast<int>(cx) - 15; column <= static_cast<int>(cx) + 15; ++column) {
                    const float dx = column + .5f - cx, dy = row + .5f - cy;
                    const float distance = dx * dx + dy * dy;
                    if (distance < 11.0f * 11.0f || distance > 14.0f * 14.0f) continue;
                    const auto* rgb = pixels.data() + (row * 1280 + column) * 4;
                    if (std::abs(rgb[0] - ink[0]) + std::abs(rgb[1] - ink[1]) + std::abs(rgb[2] - ink[2]) < 30)
                        ++matching;
                }
            }
            return matching;
        };
        const auto cross_pixels = ring(1429, 506), circle_pixels = ring(1456, 469);
        assert(circle ? circle_pixels > cross_pixels + 35 : cross_pixels > circle_pixels + 35);
        std::cout << "PASS: " << name << " controller highlight (Cross " << cross_pixels << ", Circle " << circle_pixels << ")\n";
    }
    if (check_selected_cover && name == "S02-pause") {
        // The native session renders its handed-off cover alongside the shared pause menu.
        const auto* cover = pixels.data() + (360 * 1280 + 1146) * 4;
        assert(cover[0] > 240 && cover[1] < 12 && cover[2] > 175 && cover[2] < 195);
        selected_cover_seen = true;
    }
    if (name == "VB01-gameplay") {
        // Check the game's three distinct bands and black sector away from overlays.
        const auto red = [&](unsigned x) { return pixels[(360 * 1280 + x) * 4]; };
        const auto first = red(190), second = red(490), third = red(790);
        assert(first > 0 && second > first && third > second && red(1090) == 0);
    }
    if (name == "PM01-gameplay") {
        // Check real LCD content in the central portion of the game viewport.
        unsigned low = 255, high = 0;
        for (unsigned y = 200; y < 520; y += 4) {
            for (unsigned x = 240; x < 1040; x += 4) {
                const unsigned green = pixels[(y * 1280 + x) * 4 + 1];
                low = std::min(low, green);
                high = std::max(high, green);
            }
        }
        assert(high > low + 24);
    }
    if (name == "SGB01-gameplay") {
        // Look for the original cartridge's two PAL01 colors inside its game area.
        bool red = false, green = false;
        for (unsigned y = 100; y < 620 && !(red && green); ++y) {
            for (unsigned x = 370; x < 910; ++x) {
                const auto* color = pixels.data() + (y * 1280 + x) * 4;
                red |= color[0] > 140 && color[1] < 100 && color[2] < 100;
                green |= color[1] > 140 && color[0] < 100 && color[2] < 100;
            }
        }
        assert(red && green);
    }
    if (name == "VS01-gameplay") {
        unsigned low = 255, high = 0;
        for (unsigned x = 500; x < 780; ++x) {
            const unsigned blue = pixels[(360 * 1280 + x) * 4 + 2];
            low = std::min(low, blue);
            high = std::max(high, blue);
        }
        assert(high > low + 60);
    }
    if (name == "BS01-gameplay") {
        const auto* center = pixels.data() + (360 * 1280 + 640) * 4;
        assert(center[2] > center[0] + 30 && center[2] > center[1] + 30);
    }
    const bool color_fixture = name.starts_with("PS1") || name.starts_with("SMS") || name.starts_with("GG") || name.starts_with("PCE");
    if (color_fixture && (name.ends_with("01-gameplay") || name.ends_with("02-controller"))) {
        const bool pressed = name.ends_with("02-controller");
        unsigned matching = 0;
        for (unsigned y = 150; y < 355; y += 4) {
            for (unsigned x = 475; x < 800; x += 4) {
                const auto* color = pixels.data() + (y * 1280 + x) * 4;
                matching += pressed ? color[1] > 130 && color[0] < 120 && color[2] < 120 :
                                      color[0] > 130 && color[1] < 110 && color[2] < 110;
            }
        }
        assert(matching > 100);
    }
    if (name == "MD01-gameplay" || name == "MD02-first-controller" || name == "MD03-second-controller" ||
        name == "SCD01-gameplay" || name == "SCD02-first-controller" ||
        name == "NG01-gameplay" || name == "NG02-first-controller" || name == "NG03-second-controller") {
        const auto count_color = [&](unsigned first, unsigned last, bool red, bool green, bool blue) {
            unsigned count = 0;
            for (unsigned y = 275; y < 450; y += 5) {
                for (unsigned x = first; x < last; x += 5) {
                    const auto* pixel = pixels.data() + (y * 1280 + x) * 4;
                    count += (red ? pixel[0] > 155 : pixel[0] < 105) &&
                             (green ? pixel[1] > 155 : pixel[1] < 105) &&
                             (blue ? pixel[2] > 155 : pixel[2] < 105);
                }
            }
            return count;
        };
        const bool first_held = name.ends_with("02-first-controller");
        const bool second_held = name.ends_with("03-second-controller");
        assert(count_color(365, 525, !first_held, first_held, false) > 100);
        assert(count_color(745, 905, second_held, second_held, !second_held) > 100);
    }
    if (name.starts_with("GW") && name != "GW04-pause") {
        const unsigned center = name == "GW02-pointer" ? 343 : name == "GW03-controller" ? 936 : 640;
        const bool locked = name == "GW03-controller" || name == "GW05-reopened";
        unsigned matching = 0;
        for (unsigned y = 358; y < 388; y += 2) {
            for (unsigned x = center - 16; x < center + 16; x += 2) {
                const auto* rgb = pixels.data() + (y * 1280 + x) * 4;
                matching += locked ? rgb[1] > 175 && rgb[2] > 120 && rgb[0] < 90 :
                                     rgb[0] > 180 && rgb[1] < 150 && rgb[2] < 100;
            }
        }
        assert(matching > 100);
    }
    if (name == "SS01-gameplay" || name == "SS02-first-controller" || name == "SS03-second-controller") {
        const auto count_color = [&](unsigned first, unsigned last, bool red, bool green, bool blue) {
            unsigned count = 0;
            for (unsigned y = first; y < last; y += 4) {
                for (unsigned x = 600; x < 680; x += 4) {
                    const auto* pixel = pixels.data() + (y * 1280 + x) * 4;
                    count += (red ? pixel[0] > 155 : pixel[0] < 105) &&
                             (green ? pixel[1] > 155 : pixel[1] < 105) &&
                             (blue ? pixel[2] > 155 : pixel[2] < 105);
                }
            }
            return count;
        };
        const bool p1 = name == "SS02-first-controller", p2 = name == "SS03-second-controller";
        assert(count_color(500, 580, !p1, p1, false) > 100);
        assert(count_color(140, 220, p2, p2, !p2) > 100);
    }
    stbi_flip_vertically_on_write(1);
    assert(stbi_write_png((output_path + "/" + name + ".png").c_str(), 1280, 720, 4, pixels.data(), 1280*4));
}
}

extern "C" {
std::int32_t sceUserServiceInitialize(void*) { return 0; }
std::int32_t sceUserServiceTerminate() { return 0; }
std::int32_t sceUserServiceGetInitialUser(std::int32_t* user) { *user = 1; return 0; }
std::int32_t sceUserServiceGetLoginUserIdList(LoginUserIdList* users) {
    ++user_scans;
    *users = signed_in;
    return 0;
}
std::int32_t scePadInit() { return 0; }
std::int32_t scePadGetHandle(std::int32_t user, std::int32_t, std::int32_t) {
    const auto pad = guest_devices.find(user);
    return pad != guest_devices.end() && pad->second.borrowed ? pad->second.handle : -1;
}
std::int32_t scePadOpen(std::int32_t user, std::int32_t, std::int32_t, const void*) {
    const auto pad = guest_devices.find(user);
    return user == 1 ? 1 : pad == guest_devices.end() ? -1 : pad->second.handle;
}
std::int32_t scePadClose(std::int32_t handle) {
    if (handle != 1) closed_guest_handles.push_back(handle);
    return 0;
}
std::int32_t scePadSetVibrationMode(std::int32_t, std::int32_t) { return 0; }
std::int32_t scePadGetControllerInformation(std::int32_t, ps5::pad::ControllerInformation* info) {
    *info={}; info->touchpad.resolution_x=1920; info->touchpad.resolution_y=942; return 0;
}
std::int32_t scePadSetVibration(std::int32_t handle, const ps5::pad::Vibration* vibration) {
    if (!guest_devices.empty()) guest_vibration[handle] = *vibration;
    return 0;
}
std::int32_t scePadReadState(std::int32_t handle, ps5::pad::Data* pad) {
    using namespace ps5::pad;
    if (!guest_devices.empty() && (!scripted_primary_pad || handle != 1)) {
        const auto found = std::find_if(guest_devices.begin(), guest_devices.end(),
            [&](const auto& entry) { return entry.second.handle == handle; });
        if (found == guest_devices.end() || found->second.read_failed) return -1;
        *pad = found->second.sample;
        return 0;
    }
    *pad = neutral_data(); pad->connected = 1;
    ++poll_count;
    if (!scripted_buttons.empty()) {
        assert(poll_count <= scripted_buttons.size());
        pad->buttons = scripted_buttons[poll_count - 1];
        if (const auto touch = scripted_touches.find(poll_count); touch != scripted_touches.end()) {
            pad->touch.count = 1;
            pad->touch.points[0].x = touch->second.first;
            pad->touch.points[0].y = touch->second.second;
        }
        if (scripted_actions.contains(poll_count)) scripted_actions.at(poll_count)();
        return 0;
    }
    if (vb_mode && poll_count >= 5 && poll_count <= 40) {
        const auto api = Nightshade::Systems::CoreApi("mednafen_vb");
        auto* ram = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == 65536);
        // The cartridge writes its marker, frame counter, and controller bits at offsets 0, 4, and 8.
        assert(ram[0] == 0x42 && ram[1] == 0x56 && ram[2] == 0x51 && ram[3] == 0x4e);
        if (poll_count >= 6 && poll_count <= 9) pad->buttons = kButtonCircle;
        if (poll_count == 10) assert((ram[8] & 0x84) == 0x04);
        if (poll_count >= 13 && poll_count <= 16) pad->right_stick.x = 255;
        if (poll_count == 17) assert((ram[8] & 0x84) == 0x80);
        if (poll_count == 20) assert((ram[8] & 0x84) == 0);
        if (poll_count == 36) vb_saved_frame = ram[4];
        if (poll_count == 38) ram[4] ^= 0x80;
        if (poll_count == 40) assert(ram[4] == vb_saved_frame);
    }
    if (pokemini_mode && poll_count >= 13 && poll_count <= 45) {
        using namespace Nightshade::Retro::Test;
        const auto api = Nightshade::Systems::CoreApi("pokemini");
        auto* ram = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        auto* eeprom = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
        assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == 8192);
        assert(eeprom && api.get_memory_size(RETRO_MEMORY_SAVE_RAM) == 8192);
        assert(std::equal(kPokeMiniMarker.begin(), kPokeMiniMarker.end(), ram + kPokeMiniMarkerOffset));
        assert(ram[kPokeMiniPowerOffset] == 0);
        if (poll_count == 13) assert(eeprom[0] == (saving_blocked ? 0xa7 : 0xff));
        if (poll_count >= 14 && poll_count <= 18) pad->buttons = kButtonCircle;
        if (poll_count == 19) assert((ram[kPokeMiniKeyOffset] & kPokeMiniKeyA) == 0);
        if (poll_count == 23) assert((ram[kPokeMiniKeyOffset] & kPokeMiniKeyA) == kPokeMiniKeyA);
        if (poll_count == 25) eeprom[0] = saving_blocked ? 0xb8 : 0xa7;
        if (poll_count == 36) pokemini_saved_frame = ram[kPokeMiniFrameOffset];
        if (poll_count == 38) ram[kPokeMiniFrameOffset] ^= 0x80;
        if (poll_count == 40) assert(ram[kPokeMiniFrameOffset] == pokemini_saved_frame);
        if (poll_count == 45) {
            assert(ram[kPokeMiniFrameOffset] == pokemini_saved_frame && eeprom[0] == 0xb8);
            CheckPokeMiniSave(output_path + "/saves", 0xa7);
        }
    }
    if (sgb_mode && poll_count == 25) {
        retro_system_av_info av{};
        Nightshade::Systems::CoreApi("mgba").get_system_av_info(&av);
        assert(av.geometry.base_width == 256 && av.geometry.base_height == 224);
    }
    if (vs_mode && poll_count >= 8 && poll_count <= 40) {
        using namespace Nightshade::Retro::Test;
        const auto api = Nightshade::Systems::CoreApi("mesen");
        auto* ram = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == 2048);
        assert(std::equal(kVsMarker.begin(), kVsMarker.end(), ram + kVsMarkerOffset));
        assert((ram[kVsPort1] & 0x18) == 0x08 && ram[kVsPort2] == 0); // DIP 1 saved in the prelaunch UI
        const auto coins = ram[kVsPort1] & kVsCoinMask;
        if (poll_count == 8) { vs_coin1_seen = vs_coin2_seen = false; assert(!coins); }
        if (poll_count >= 9 && poll_count <= 16) pad->buttons = kButtonL2;
        if (poll_count >= 10 && poll_count <= 18) {
            assert((coins & kVsCoin2) == 0);
            vs_coin1_seen |= coins == kVsCoin1;
        }
        if (poll_count >= 19 && poll_count <= 26) pad->buttons = kButtonR2;
        if (poll_count >= 20 && poll_count <= 28) {
            assert((coins & kVsCoin1) == 0);
            vs_coin2_seen |= coins == kVsCoin2;
        }
        if (poll_count == 29) assert(!coins && vs_coin1_seen && vs_coin2_seen);
        if (poll_count == 38) ram[kVsStateByte] = 0x75;
        if (poll_count == 40) assert(ram[kVsStateByte] == 0);
    }
    if (satellaview_mode && poll_count >= 10 && poll_count <= 40) {
        using namespace Nightshade::Retro::Test;
        const auto api = Nightshade::Systems::CoreApi("mesens");
        auto* ram = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == 128 * 1024);
        assert(ram[kSatellaviewPackMarker] == kSatellaviewPackValue);
        assert(ram[kSatellaviewFlashBefore] == (saving_blocked ? kSatellaviewFlashPressed : 0xff));
        if (poll_count == 10) assert(ram[kSatellaviewPsRamMarker] == kSatellaviewPsRamValue);
        if (poll_count >= 12 && poll_count <= 16) pad->buttons = kButtonCircle;
        if (poll_count == 15 || poll_count == 16) assert(ram[2] == 1);
        if (poll_count == 22) {
            assert(ram[2] == 0 && ram[kSatellaviewPsRamMarker] == kSatellaviewPsRamPressed);
            assert(ram[kSatellaviewFlashAfter] == kSatellaviewFlashPressed);
        }
        if (poll_count == 38) ram[0x1fec] = 0xad;
        if (poll_count == 40) assert(ram[0x1fec] == 0);
    }
    if (ds_mode && poll_count >= 5 && poll_count <= 28) {
        const auto api = Nightshade::Systems::CoreApi("melondsds");
        const auto* ram = static_cast<const std::uint32_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        const auto value = [&](unsigned offset) { assert(ram); return ram[(0xff000+offset)/4]; };
        if (poll_count >= 5 && poll_count <= 7) pad->buttons = kButtonCircle;
        if (poll_count == 7) assert(value(12) & 1);
        if (poll_count >= 9 && poll_count <= 12) {
            pad->touch.count=1; pad->touch.points[0].x=320; pad->touch.points[0].y=235;
        }
        if (poll_count == 12) assert(value(0)==1 && value(4)>500 && value(4)<850 && value(8)>600 && value(8)<950);
        if (poll_count == 15) pad->buttons = kButtonR3;
        if (poll_count == 18) { retro_system_av_info av{}; api.get_system_av_info(&av); assert(av.geometry.base_width==512 && av.geometry.base_height==192); }
        if (poll_count >= 20 && poll_count <= 23) {
            pad->touch.count=1; pad->touch.points[0].x=1440; pad->touch.points[0].y=706;
        }
        if (poll_count == 23) assert(value(0)==1 && value(4)>2800 && value(4)<3300 && value(8)>2100 && value(8)<2500);
        if (poll_count >= 24 && poll_count <= 28) { pad->buttons=kButtonR2; pad->right_stick.x=0; }
        if (poll_count == 28) assert(value(0)==1 && value(4)<2800);
    }
    if (disk_mode && (poll_count == 30 || poll_count == 47 || poll_count == 60 || poll_count == 72)) {
        auto* ram = static_cast<std::uint8_t*>(Nightshade::Systems::CoreApi("fceumm").get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        assert(ram);
        if (poll_count == 30) initial_disk_status = ram[2] & 1;
        else assert((ram[2] & 1) == (poll_count == 60 ? initial_disk_status : 1 - initial_disk_status));
    }
    if (poll_count == 31) pad->buttons = kButtonTouchPad | kButtonL1;
    if (poll_count == 33 || poll_count == 37 || poll_count == 41) pad->buttons = kButtonDown;
    if (poll_count == 35 || poll_count == 39 || (!disk_mode && poll_count == 43)) pad->buttons = kButtonCross;
    if (disk_mode) {
        if (poll_count == 43 || poll_count == 50 || poll_count == 62) pad->buttons = kButtonDown;
        if (poll_count == 56 || poll_count == 68 || poll_count == 74) pad->buttons = kButtonUp;
        if (poll_count == 48 || poll_count == 54 || poll_count == 60 || poll_count == 66 || poll_count == 72)
            pad->buttons = kButtonTouchPad | kButtonL1;
        if (poll_count == 45 || poll_count == 52 || poll_count == 58 || poll_count == 64 || poll_count == 70 || poll_count == 76)
            pad->buttons = kButtonCross;
    }
    // In the failure case, the save-and-return action must retain the session.
    if (saving_blocked && poll_count == (disk_mode ? 78 : 45)) {
        Capture(pokemini_mode ? "PM04-save-error-preserves-session" : vb_mode ? "VB04-save-error-preserves-session" : vs_mode ? "VS04-save-error-preserves-session" : satellaview_mode ? "BS04-save-error-preserves-session" : ds_mode ? "DS04-save-error-preserves-session" :
            snes_mode ? "SN04-save-error-preserves-session" : "S04-save-error-preserves-session");
        if (satellaview_mode) assert(ReadSatellaviewSave() == satellaview_preexisting_save);
        for (const auto& entry : std::filesystem::directory_iterator(output_path + "/saves"))
            if (entry.path().extension() == ".pending") std::filesystem::remove(entry.path());
    }
    if (saving_blocked && poll_count == (disk_mode ? 80 : 47)) pad->buttons = kButtonCross;
    assert(poll_count < 100); // a broken return-to-library path cannot hang the check
    return 0;
}
int sceAudioOutInit() { return 0; }
int sceAudioOutOpen(int, int, int, unsigned, unsigned, unsigned) { return 1; }
int sceAudioOutOutput(int, const void* samples) {
    const auto* data = static_cast<const std::int16_t*>(samples);
    if (data) for (unsigned i = 0; i < 512; ++i) audio_energy += std::abs(static_cast<int>(data[i]));
    std::this_thread::sleep_for(std::chrono::microseconds(5333));
    return 0;
}
int sceAudioOutClose(int) { return 0; }
int sceKernelUsleep(unsigned us) { std::this_thread::sleep_for(std::chrono::microseconds(us)); return 0; }
}

namespace pe::ps5 {
Display::~Display() { close(); }
bool Display::open(int, int) {
    width_ = 1280; height_ = 720;
    display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint major, minor, count;
    if (!eglInitialize(display_, &major, &minor) || !eglBindAPI(EGL_OPENGL_API)) return false;
    const EGLint attributes[]{EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    EGLConfig config;
    if (!eglChooseConfig(display_, attributes, &config, 1, &count) || !count) return false;
    const EGLint surface[]{EGL_WIDTH, width_, EGL_HEIGHT, height_, EGL_NONE};
    surface_ = eglCreatePbufferSurface(display_, config, surface);
    const EGLint context[]{EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 5,
        EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    context_ = eglCreateContext(display_, config, EGL_NO_CONTEXT, context);
    return context_ != EGL_NO_CONTEXT && eglMakeCurrent(display_, surface_, surface_, context_);
}
bool Display::swap() {
    glFinish(); assert(glGetError() == GL_NO_ERROR); ++swaps;
    if (!scripted_buttons.empty()) {
        if (scripted_captures.contains(poll_count)) Capture(scripted_captures.at(poll_count));
        return true;
    }
#ifdef NIGHTSHADE_CORE_FCEUMM
    const bool first_attempt = poll_count == (disk_mode ? 76 : 43);
    const bool retry = saving_blocked && poll_count == (disk_mode ? 80 : 47);
    if ((first_attempt || retry) && last_saving_poll != poll_count) {
        last_saving_poll = poll_count;
        ++saving_frames;
        bool saved_ram = false, staged_save = false;
        for (const auto& entry : std::filesystem::directory_iterator(output_path + "/saves")) {
            saved_ram |= entry.path().extension() == ".srm";
            staged_save |= entry.path().extension() == ".pending";
        }
        assert(saved_ram == saving_blocked && staged_save == (saving_blocked && first_attempt));
        Capture(retry ? "SV03-saving-retry" : saving_blocked ? "SV02-saving-before-failure" : "SV01-saving-before-write");
    }
#endif
    if (vb_mode) {
        if (poll_count == 25) Capture("VB01-gameplay");
        if (poll_count == 32) Capture("VB02-pause");
        if (poll_count == 40) Capture("VB03-restored-state");
        return true;
    }
    if (pokemini_mode) {
        if (poll_count == 25) Capture("PM01-gameplay");
        if (poll_count == 32) Capture("PM02-pause");
        if (poll_count == 40) Capture("PM03-restored-state");
        return true;
    }
    if (vs_mode) {
        if (poll_count == 25) Capture("VS01-gameplay");
        if (poll_count == 32) Capture("VS02-pause");
        if (poll_count == 40) Capture("VS03-restored-state");
        return true;
    }
    if (satellaview_mode) {
        if (poll_count == 25) Capture("BS01-gameplay");
        if (poll_count == 32) Capture("BS02-pause");
        if (poll_count == 40) Capture("BS03-restored-state");
        return true;
    }
    if (poll_count == 25) Capture(sgb_mode ? "SGB01-gameplay" : ds_mode ? "DS01-gameplay" : snes_mode ? "SN01-gameplay" : "S01-gameplay");
    if (poll_count == 32) Capture(ds_mode ? "DS02-pause" : snes_mode ? "SN02-pause" : "S02-pause");
    if (poll_count == 40) Capture(ds_mode ? "DS03-restored-state" : snes_mode ? "SN03-restored-state" : "S03-restored-state");
    if (disk_mode && poll_count == 44) Capture("F01-disk-actions");
    if (disk_mode && poll_count == 71) Capture("F02-disk-feedback");
    return true;
}
void Display::close() {
    if (display_ == EGL_NO_DISPLAY) return;
    eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (context_ != EGL_NO_CONTEXT) eglDestroyContext(display_, context_);
    if (surface_ != EGL_NO_SURFACE) eglDestroySurface(display_, surface_);
    eglTerminate(display_);
    display_ = EGL_NO_DISPLAY; context_ = EGL_NO_CONTEXT; surface_ = EGL_NO_SURFACE;
}
}

namespace {
void CheckLocalControllers() {
    using namespace ps5::pad;
    using Nightshade::Systems::NativeHost;
    using Nightshade::Retro::JoypadPorts;
    using Clock = std::chrono::steady_clock;
    const auto now = Clock::now();
    const auto sample = [](std::uint32_t buttons) {
        auto pad = neutral_data();
        pad.connected = 1;
        pad.buttons = buttons;
        return pad;
    };
    guest_devices = {{1, {1, true, sample(kButtonCircle)}},
                     {2, {22, true, sample(kButtonCross | kButtonTouchPad | kButtonL1)}},
                     {3, {33, false, sample(kButtonSquare)}},
                     {4, {44, false, sample(kButtonTriangle)}}};
    guest_devices.at(2).sample.right_stick.x = 255;
    signed_in = {{1, 2, 2, 3}};
    const auto buttons = [](NativeHost& host, unsigned port) {
        return host.Input(port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_MASK);
    };
    const auto bit = [](unsigned id) { return static_cast<std::int16_t>(1u << id); };
    {
        NativeHost host;
        host.initial_user = 1;
        host.pad_handle = 1;
        host.joypad_ports = JoypadPorts("melondsds");
        host.ReadPad();
        assert(user_scans == 0 && buttons(host, 0) == bit(RETRO_DEVICE_ID_JOYPAD_A));
        assert(buttons(host, 1) == 0 && !host.Rumble(1, RETRO_RUMBLE_WEAK, 65535));
    }
    {
        NativeHost host;
        host.initial_user = 1;
        host.pad_handle = 1;
        host.joypad_ports = JoypadPorts("mupen64plus_next");
        host.ReadPad();
        assert(user_scans == 1 && host.pad.buttons == kButtonCircle);
        assert(buttons(host, 0) == bit(RETRO_DEVICE_ID_JOYPAD_A));
        assert(buttons(host, 1) == (bit(RETRO_DEVICE_ID_JOYPAD_B) | bit(RETRO_DEVICE_ID_JOYPAD_L) |
                                    bit(RETRO_DEVICE_ID_JOYPAD_SELECT)));
        assert(buttons(host, 2) == bit(RETRO_DEVICE_ID_JOYPAD_Y));
        assert(!buttons(host, 3) && !buttons(host, 4));
        host.mapping = Eden::Assign(host.profile_mapping, Eden::game_a, Eden::pad_cross);
        assert(buttons(host, 0) == bit(RETRO_DEVICE_ID_JOYPAD_B));
        assert(buttons(host, 1) & bit(RETRO_DEVICE_ID_JOYPAD_B));
        assert(!(buttons(host, 1) & bit(RETRO_DEVICE_ID_JOYPAD_A)));
        host.mapping = host.profile_mapping;
        assert(host.Input(1, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X) == 32767);
        assert(!host.Input(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X));
        assert(host.Rumble(1, RETRO_RUMBLE_WEAK, 65535) && guest_vibration[22].small_motor == 255);
        assert(host.Rumble(2, RETRO_RUMBLE_STRONG, 65535) && guest_vibration[33].large_motor == 255);
        assert(!guest_vibration[22].large_motor && !guest_vibration[33].small_motor);
        host.Pause(true);
        assert(!buttons(host, 0) && !buttons(host, 1) && !buttons(host, 2));
        assert(!guest_vibration[22].small_motor && !guest_vibration[33].large_motor);
        host.paused = false;
        guest_devices.at(2).sample.connected = 0;
        host.ReadGuestPads(now);
        assert(!buttons(host, 1) && !host.Rumble(1, RETRO_RUMBLE_WEAK, 65535));
        assert(!host.Input(1, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X));
        assert(buttons(host, 2) == bit(RETRO_DEVICE_ID_JOYPAD_Y));
        guest_devices.at(2).sample.connected = 1;
        host.ReadGuestPads(now);
        assert(buttons(host, 1) & bit(RETRO_DEVICE_ID_JOYPAD_B));
        signed_in = {{4, 2, 3, 1}};
        host.ReadGuestPads(now + std::chrono::seconds(2));
        assert(buttons(host, 1) & bit(RETRO_DEVICE_ID_JOYPAD_B));
        assert(buttons(host, 2) == bit(RETRO_DEVICE_ID_JOYPAD_Y));
        assert(buttons(host, 3) == bit(RETRO_DEVICE_ID_JOYPAD_X));
        signed_in = {{4, 3, 1, -1}};
        host.ReadGuestPads(now + std::chrono::seconds(3));
        assert(!buttons(host, 1) && buttons(host, 2) == bit(RETRO_DEVICE_ID_JOYPAD_Y));
        assert(buttons(host, 3) == bit(RETRO_DEVICE_ID_JOYPAD_X));
        assert(closed_guest_handles.empty()); // borrowed handle 22 belongs to the launcher
        signed_in = {{4, 3, 2, 1}};
        guest_devices.at(3).read_failed = true;
        host.ReadGuestPads(now + std::chrono::seconds(3));
        assert(!buttons(host, 2) && closed_guest_handles == std::vector<int>{33});
        guest_devices.at(3).read_failed = false;
        host.ReadGuestPads(now + std::chrono::seconds(4));
        assert(buttons(host, 1) & bit(RETRO_DEVICE_ID_JOYPAD_B));
        assert(buttons(host, 2) == bit(RETRO_DEVICE_ID_JOYPAD_Y));
    }
    assert((closed_guest_handles == std::vector<int>{33, 33, 44}));
    {
        NativeHost host;
        host.initial_user = 1;
        host.pad_handle = 1;
        host.joypad_ports = JoypadPorts("swanstation");
        signed_in = {{1, 2, 3, 4}};
        host.ReadPad();
        assert(buttons(host, 1) & bit(RETRO_DEVICE_ID_JOYPAD_B));
        assert(!buttons(host, 2) && !host.Rumble(2, RETRO_RUMBLE_WEAK, 65535));
    }
    signed_in = {};
    guest_devices.clear();
    guest_vibration.clear();
    closed_guest_handles.clear();
    std::cout << "PASS: single-player and bounded local controller slots, isolated inputs and rumble, sign-out and reconnect\n";
}
}

int main(int argc, char** argv) {
#ifdef NIGHTSHADE_CORE_MEDNAFEN_PCE
    assert(argc == 4 || (argc == 5 && std::string_view(argv[4]) == "--pce-disc"));
    const bool optical = argc == 5;
#elif defined(NIGHTSHADE_CORE_PPSSPP)
    assert(argc == 5);
#else
    assert(argc == 4);
#endif
    CheckLocalControllers();
    output_path = argv[2];
#ifndef NIGHTSHADE_CORE_PPSSPP
    std::filesystem::create_directories(output_path + "/saves");
#endif
#ifdef NIGHTSHADE_CORE_MUPEN64PLUS_NEXT
    const std::string system = "n64", core = "mupen64plus_next";
    const auto rom = Nightshade::Retro::Test::DiagnosticN64();
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::n64));
#elif defined(NIGHTSHADE_CORE_FCEUMM)
    const std::string system = argv[3], core = "fceumm";
    disk_mode = system == "fds";
    const auto rom = disk_mode ? Nightshade::Retro::Test::DiagnosticFDS() : Nightshade::Retro::Test::DiagnosticNES();
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::nes));
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::fds));
#elif defined(NIGHTSHADE_CORE_MESEN)
    const std::string system = "vs", core = "mesen";
    vs_mode = true;
    const auto rom = Nightshade::Retro::Test::DiagnosticVS();
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::vs));
#elif defined(NIGHTSHADE_CORE_MESENS)
    const std::string system = "satellaview", core = "mesens";
    satellaview_mode = true;
    const auto rom = Nightshade::Retro::Test::DiagnosticSatellaviewPack();
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::satellaview));
#elif defined(NIGHTSHADE_CORE_MELONDSDS)
    const std::string system = "ds", core = "melondsds";
    ds_mode = true;
    const auto rom = Nightshade::Retro::Test::DiagnosticDS();
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::nds));
#elif defined(NIGHTSHADE_CORE_BSNES)
    const std::string system = "snes", core = "bsnes";
    snes_mode = true;
    const auto rom = Nightshade::Retro::Test::DiagnosticSNES();
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::snes));
#elif defined(NIGHTSHADE_CORE_MEDNAFEN_VB)
    const std::string system = "virtualboy", core = "mednafen_vb";
    vb_mode = true;
    const auto rom = Nightshade::Retro::Test::DiagnosticVB();
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::virtualboy));
#elif defined(NIGHTSHADE_CORE_POKEMINI)
    const std::string system = "pokemini", core = "pokemini";
    pokemini_mode = true;
    const auto rom = Nightshade::Retro::Test::DiagnosticPokeMini();
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::pokemini));
#elif defined(NIGHTSHADE_CORE_SWANSTATION)
    const std::string system = "ps1", core = "swanstation";
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::ps1));
#elif defined(NIGHTSHADE_CORE_GEARSYSTEM)
    const std::string system = argv[3], core = "gearsystem";
    assert(system == "mastersystem" || system == "gamegear");
    const bool handheld = system == "gamegear";
    const auto rom = Nightshade::Retro::Test::DiagnosticGearsystem(handheld);
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::mastersystem));
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::gamegear));
#elif defined(NIGHTSHADE_CORE_MEDNAFEN_PCE)
    const std::string system = "pcengine", core = "mednafen_pce";
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::pcengine));
#elif defined(NIGHTSHADE_CORE_GW)
    const std::string system = "gamewatch", core = "gw";
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::gamewatch));
#elif defined(NIGHTSHADE_CORE_BLASTEM)
    const std::string system = argv[3], core = "blastem";
    assert(system == "genesis" || system == "segacd");
    const bool sega_cd = system == "segacd";
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::genesis));
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::segacd));
#elif defined(NIGHTSHADE_CORE_GEOLITH)
    const std::string system = "neogeo", core = "geolith";
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::neogeo));
#elif defined(NIGHTSHADE_CORE_MEDNAFEN_SATURN)
    const std::string system = "saturn", core = "mednafen_saturn";
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::saturn));
#elif defined(NIGHTSHADE_CORE_FLYCAST)
    const std::string system = "dreamcast", core = "flycast";
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::dreamcast));
#elif defined(NIGHTSHADE_CORE_PPSSPP)
    const std::string system = "psp", core = "ppsspp";
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::psp));
#else
    const std::string system = argv[3], core = "mgba";
    sgb_mode = system == "sgb";
    const auto rom = sgb_mode ? Nightshade::Retro::Test::DiagnosticSGB() : Nightshade::Retro::Test::DiagnosticGB();
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::gb));
    assert(Nightshade::Systems::NativeCoreIncluded(Nightshade::Systems::System::sgb));
#endif
#ifdef NIGHTSHADE_CORE_SWANSTATION
    const std::string filename = "diagnostic.cue";
    const auto rom_path = Nightshade::Retro::Test::WritePs1DiagnosticDisc(output_path).string();
#elif defined(NIGHTSHADE_CORE_MEDNAFEN_PCE)
    const std::string filename = optical ? "diagnostic.cue" : "diagnostic.pce";
    const auto rom_path = output_path + "/" + filename;
    if (optical) Nightshade::Retro::Test::WritePceDiagnosticDisc(output_path);
    else Nightshade::Retro::Test::PceFixture::Write(rom_path, Nightshade::Retro::Test::DiagnosticPce(false));
#elif defined(NIGHTSHADE_CORE_GW)
    const std::string filename(Nightshade::Retro::Test::kGwFixtureName);
    const auto rom_path = output_path + "/" + filename;
    Nightshade::Retro::Test::WriteGwFixture(rom_path);
#elif defined(NIGHTSHADE_CORE_BLASTEM)
    const auto cartridge = std::filesystem::path(output_path) / "diagnostic.md";
    const auto media = sega_cd ? Nightshade::Retro::Test::WriteGenesisDisc(std::filesystem::path(output_path) / "disc") : cartridge;
    const std::string filename = media.filename().string(), rom_path = media.string();
    if (!sega_cd) Nightshade::Retro::Test::GenesisFixture::Write(cartridge, Nightshade::Retro::Test::DiagnosticGenesis());
#elif defined(NIGHTSHADE_CORE_GEOLITH)
    const auto cartridge = Nightshade::Retro::Test::WriteNeoGeoCartridge(std::filesystem::path(output_path) / "games");
    const auto filename = cartridge.filename().string(), rom_path = cartridge.string();
#elif defined(NIGHTSHADE_CORE_MEDNAFEN_SATURN)
    const auto disc = Nightshade::Retro::Test::WriteSaturnDisc(std::filesystem::path(output_path) / "disc");
    const auto filename = disc.filename().string(), rom_path = disc.string();
#elif defined(NIGHTSHADE_CORE_FLYCAST)
    const auto executable = Nightshade::Retro::Test::WriteDreamcastElf(std::filesystem::path(output_path) / "games");
    const auto filename = executable.filename().string(), rom_path = executable.string();
#elif defined(NIGHTSHADE_CORE_PPSSPP)
    const std::string filename = "signal-garden.ELF";
    const auto rom_path = output_path + "/" + filename;
    std::filesystem::copy_file(argv[4], rom_path);
#else
#ifdef NIGHTSHADE_CORE_GEARSYSTEM
    const std::string filename = handheld ? "diagnostic.gg" : "diagnostic.sms";
#else
    const auto filename = "diagnostic." + (sgb_mode ? "gb" : vs_mode ? "nes" : satellaview_mode ? "bs" : pokemini_mode ? "min" : vb_mode ? "vb" : ds_mode ? "nds" : snes_mode ? "sfc" : system);
#endif
    const auto rom_path = output_path + "/" + filename;
    { std::ofstream file(rom_path, std::ios::binary); file.write(reinterpret_cast<const char*>(rom.data()), rom.size()); }
#endif
    Nightshade::Systems::Game game;
    game.system = Nightshade::Systems::Find(system)->system;
    game.name = core == "gw" ? "Orbital Survey" : "Nightshade diagnostic cartridge";
    if (core == "geolith") game.name = "Tile Beacon";
    if (core == "mednafen_saturn") game.name = "Tidal Signal";
    if (core == "flycast") game.name = "Harbor Lights";
    if (core == "ppsspp") game.name = "Signal Garden";
    const auto key_filename = sgb_mode || vs_mode || satellaview_mode || pokemini_mode || vb_mode || system == "ps1" ||
        core == "gearsystem" || core == "mednafen_pce" || core == "gw" || core == "blastem" || core == "geolith" ||
        core == "mednafen_saturn" || core == "flycast" || core == "ppsspp" ?
        filename : "diagnostic." + system;
    Nightshade::Retro::Launch launch{rom_path, "nightshade-system:" + system + ":test:" + key_filename, core, "host-check",
        output_path + "/bios", output_path + "/saves", {{"mgba_use_bios", "OFF"}, {"mgba_gb_model", "Game Boy"}}};
    if (core == "fceumm") launch.save_profile_key = "test-owner";
    if (core == "mgba") Nightshade::Systems::ApplyMgbaDefaults(game.system, launch);
    if (system == "n64") launch.options = {{"mupen64plus-cpucore", "cached_interpreter"}};
    if (core == "gearsystem") {
        launch.options.clear();
        assert(Nightshade::Systems::NativeSetupProblem(game.system, output_path).empty());
    }
    if (core == "mednafen_pce" || core == "blastem" || core == "geolith") launch.options.clear();
    if (core == "mednafen_saturn") launch.options = {{"beetle_saturn_region", "North America"}};
    if (core == "flycast") launch.options.clear();
    if (core == "ppsspp") launch.options.clear();
    if (core == "gw") {
        launch.options.clear();
        launch.settings_directory = output_path + "/gw-settings";
    }
    if (vb_mode) launch.options.clear(); // exercise the production right-stick default
    if (vs_mode) {
        launch.options.clear();
        launch.settings_directory = output_path + "/vs-settings";
        assert(Nightshade::Systems::NativeSetupProblem(game.system, output_path).empty());
    }
    if (satellaview_mode) {
        launch.options = {{"mesen-s_ramstate", "All 0s"}};
        std::filesystem::create_directories(launch.system_directory);
        const auto firmware = Nightshade::Retro::Test::DiagnosticBsxFirmware();
        std::ofstream file(launch.system_directory + "/BS-X.bin", std::ios::binary);
        file.write(reinterpret_cast<const char*>(firmware.data()), firmware.size());
        assert(file.good());
    }
    if (pokemini_mode) {
        launch.options.clear();
        assert(Nightshade::Systems::NativeSetupProblem(game.system, output_path).empty());
        assert(!std::filesystem::exists(launch.system_directory));
    }
    if (ds_mode) {
        std::filesystem::create_directories(launch.system_directory);
        launch.options={{"melonds_console_mode","ds"}, {"melonds_sysfile_mode","builtin"},
            {"melonds_boot_mode","direct"}, {"melonds_network_mode","disabled"},
            {"melonds_screen_layout1","top-bottom"}, {"melonds_screen_gap","0"},
            {"melonds_touch_mode","auto"}, {"melonds_number_of_screen_layouts","2"},
            {"melonds_screen_layout2","left-right"}};
    }
    // Configuration is reachable with absent media/firmware and does not start gameplay,
    // write saves, emit audio or count as a recently played game.
    {
        using namespace ps5::pad;
        using namespace Nightshade::Retro;
        struct ProbeHost : Host {
            void Video(const Frame&) override { assert(false); }
            void Audio(std::span<const std::int16_t>, double) override { assert(false); }
            void PollInput() override { assert(false); }
            std::int16_t Input(unsigned, unsigned, unsigned, unsigned) override { assert(false); return 0; }
        } probe;
        auto setup = launch;
        setup.game_path += ".absent";
        setup.system_directory = output_path + "/unconfigured/bios";
        setup.save_directory = output_path + "/unconfigured/saves";
        setup.settings_directory = vs_mode ? launch.settings_directory : output_path + "/unconfigured/config";
        Session inspected(probe);
        assert(inspected.InspectOptions(Nightshade::Systems::CoreApi(core), setup));
        const auto options = inspected.Options(); assert(!options.empty());
        unsigned index = ds_mode ? 3 : 0;
        if (vs_mode) {
            const auto dip = std::find_if(options.begin(), options.end(), [](const auto& option) { return option.key == "mesen_vs_dip_1"; });
            assert(dip != options.end() && dip->next_launch == "Auto");
            index = static_cast<unsigned>(dip - options.begin());
        }
        const auto& option = options[index];
        const auto before = std::find_if(option.values.begin(), option.values.end(), [&](const auto& v) { return v.value == option.next_launch; });
        assert(before != option.values.end());
        unsigned changes = ds_mode ? 4 : 1;
        if (vs_mode) {
            const auto enabled = std::find_if(option.values.begin(), option.values.end(), [](const auto& value) { return value.value == "Enabled"; });
            assert(enabled != option.values.end());
            changes = (enabled - before + option.values.size()) % option.values.size();
        }
        const auto expected = option.values[((before - option.values.begin()) + changes) % option.values.size()].value;
        scripted_buttons = {0, 0};
        const auto tap = [&](std::uint32_t button) { scripted_buttons.push_back(button); scripted_buttons.push_back(0); };
        for (unsigned i = 0; i <= index; ++i) tap(kButtonDown);
        for (unsigned i = 0; i < changes; ++i) tap(kButtonRight);
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "AT01-settings-before-launch";
        tap(kButtonCircle);
        std::optional<Nightshade::Compatibility::Draft> report;
        const auto error = Nightshade::Systems::RunPresentedSession(game, setup, argv[1], Eden::Preferences{},
            [&] { ++remembered; return true; }, true, &report);
        assert(error.empty() && remembered == 0 && audio_energy == 0 && !report);
        assert(!std::filesystem::exists(setup.save_directory) && !std::filesystem::exists(setup.system_directory));
        assert(inspected.InspectOptions(Nightshade::Systems::CoreApi(core), setup));
        assert(inspected.Options()[index].next_launch == expected && (!ds_mode || expected == "de"));
        scripted_buttons.clear(); scripted_captures.clear();
        poll_count = swaps = 0;
        std::cout << "PASS: pre-launch settings UI, persisted choices, no game frames/audio/history/save or BIOS directories\n";
    }
    if (disk_mode) {
        const auto problem = [&] { return Nightshade::Systems::NativeSetupProblem(game.system, output_path); };
        assert(!problem().empty());
        launch.system_directory = output_path + "/systems/fds/bios";
        std::filesystem::create_directories(launch.system_directory);
        const auto path = launch.system_directory + "/disksys.rom";
        { std::ofstream file(path); file << "wrong size"; }
        assert(!problem().empty());
        const auto bios = Nightshade::Retro::Test::DiagnosticFDSBios();
        { std::ofstream file(path, std::ios::binary); file.write(reinterpret_cast<const char*>(bios.data()), bios.size()); }
        assert(problem().empty());
    }
    unsigned activity_records = 0;
    bool activity_save = false;
    std::string selected_cover;
    if (core == "mgba" && !sgb_mode) {
        selected_cover = output_path + "/selected-cover.tga";
        const std::array<std::uint8_t, 4> pixels{248, 5, 184, 255};
        assert(stbi_write_tga(selected_cover.c_str(), 1, 1, 4, pixels.data()));
        check_selected_cover = true;
    }
    const auto run = [&] {
        poll_count = swaps = 0;
        saving_frames = last_saving_poll = 0;
        const auto error = Nightshade::Systems::RunPresentedSession(game, launch, argv[1], Eden::Preferences{},
            [] { ++remembered; return true; }, false, nullptr, [&](unsigned, bool saved, std::span<const std::uint8_t> frame) {
                ++activity_records;
                activity_save = saved;
                if (core == "fceumm") {
                    assert(frame.size() == Nightshade::RecentFrames::kImageBytes && frame[2] == 2 && frame[16] == 24);
                    assert(std::any_of(frame.begin() + 18, frame.end(), [](auto byte) { return byte != 0; }));
                }
            }, false, selected_cover);
        if (!error.empty()) std::cerr << error << '\n';
        assert(error.empty() && swaps > (scripted_buttons.empty() ? 30u : 0u) && remembered > 0);
    };
#ifdef NIGHTSHADE_CORE_SWANSTATION
    {
        using namespace ps5::pad;
        using namespace Nightshade::Retro::Test;
        namespace fs = std::filesystem;
        WritePs1DiagnosticBios(fs::path(launch.system_directory) / "scph5501.bin");
        const auto api = Nightshade::Systems::CoreApi(core);
        const auto memory = [&] {
            auto* ram = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
            assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == 2 * 1024 * 1024);
            assert(ram[kPs1BootMarker] == 'N' && ram[kPs1BootMarker + 1] == 'S' &&
                   ram[kPs1BootMarker + 2] == 'D' && ram[kPs1BootMarker + 3] == '1');
            return ram;
        };
        scripted_buttons.resize(105);
        const auto button = [&](unsigned frame, std::uint32_t value) { scripted_buttons.at(frame - 1) = value; };
        scripted_actions[75] = [&] {
            assert(memory()[kPs1PadMarker] == 0x40);
            auto* card = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
            assert(card && api.get_memory_size(RETRO_MEMORY_SAVE_RAM) == 128 * 1024);
            card[0x2800] = 0x67;
            memory()[kPs1StateMarker] = 0x35;
        };
        for (unsigned frame = 77; frame < 84; ++frame) button(frame, kButtonCross);
        scripted_actions[80] = [&] { assert(memory()[kPs1PadMarker] == 0); };
        scripted_captures = {{75, "PS101-gameplay"}, {81, "PS102-controller"}, {90, "PS103-pause"}, {98, "PS104-restored-state"}};
        button(89, kButtonTouchPad | kButtonL1);
        button(91, kButtonDown);
        button(93, kButtonCross);
        button(95, kButtonDown);
        scripted_actions[95] = [&] { memory()[kPs1StateMarker] = 0x87; };
        button(97, kButtonCross);
        scripted_actions[98] = [&] { assert(memory()[kPs1StateMarker] == 0x35); };
        button(99, kButtonDown);
        button(101, kButtonCross);
        run();
        assert(poll_count == 101 && swaps > 90 && remembered == 1 && audio_energy > 10000);
        bool found_card = false, found_state = false;
        for (const auto& entry : fs::directory_iterator(launch.save_directory)) {
            const auto extension = entry.path().extension();
            if (extension == ".state0") found_state = true;
            if (extension != ".srm") continue;
            assert(!found_card && fs::file_size(entry.path()) == 128 * 1024);
            std::ifstream card(entry.path(), std::ios::binary);
            card.seekg(0x2800);
            assert(card.get() == 0x67);
            found_card = true;
        }
        assert(found_card && found_state);
        std::cout << "PASS: PlayStation production presenter disc execution, Cross, audio, pause, save/restore and memory card\n";
        return 0;
    }
#endif
#ifdef NIGHTSHADE_CORE_GEARSYSTEM
    {
        using namespace ps5::pad;
        using namespace Nightshade::Retro::Test;
        namespace fs = std::filesystem;
        const auto api = Nightshade::Systems::CoreApi(core);
        auto second_pad = neutral_data();
        second_pad.connected = 1;
        guest_devices.emplace(2, MockGuestPad{2, true, second_pad});
        signed_in = {{1, 2, -1, -1}};
        scripted_primary_pad = true;
        const auto memory = [&] {
            auto* ram = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
            assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == 0x2000);
            assert(ram[0] == 'N' && ram[1] == 'S' && ram[2] == (handheld ? 'G' : 'M') && ram[3] == '1');
            return ram;
        };
        scripted_buttons.resize(46);
        const auto hold = [&](unsigned first, unsigned last, std::uint32_t value) {
            std::fill(scripted_buttons.begin() + first - 1, scripted_buttons.begin() + last, value);
        };
        const std::string prefix = handheld ? "GG" : "SMS";
        scripted_captures = {{8, prefix + "01-gameplay"}, {12, prefix + "02-controller"},
                             {31, prefix + "03-pause"}, {39, prefix + "04-restored-state"}};
        scripted_actions[8] = [&] {
            assert(memory()[kGearPad] == 0x30);
            memory()[kGearState] = 0x35;
        };
        hold(9, 12, kButtonCross);
        scripted_actions[12] = [&] { assert(memory()[kGearPad] == 0x20); };
        scripted_actions[13] = [&] { guest_devices.at(2).sample.buttons = kButtonCross; };
        hold(16, 19, kButtonCircle);
        scripted_actions[18] = [&] {
            assert(memory()[kGearPad] == 0x10);
            assert(memory()[kGearPad2] == (handheld ? 0x0c : 0x08));
            guest_devices.at(2).sample.buttons = 0;
        };
        hold(21, 23, kButtonOptions);
        scripted_actions[23] = [&] { assert(memory()[kGearStart] == (handheld ? 0 : 1)); };
        hold(24, 24, kButtonTouchPad);
        hold(26, 26, kButtonCreate);
        scripted_actions[29] = [&] {
            assert(memory()[kGearState] == 0x35 && memory()[kGearStart] == (handheld ? 0x80 : 1));
            assert(memory()[kGearPad2] == 0x0c);
        };
        hold(30, 30, kButtonTouchPad | kButtonL1);
        hold(32, 32, kButtonDown);
        hold(34, 34, kButtonCross);
        hold(36, 36, kButtonDown);
        scripted_actions[36] = [&] { memory()[kGearState] = 0x87; };
        hold(38, 38, kButtonCross);
        scripted_actions[39] = [&] { assert(memory()[kGearState] == 0x35); };
        hold(40, 40, kButtonDown);
        hold(42, 42, kButtonCross);
        run();
        assert(poll_count == 42 && swaps >= 40 && remembered == 1 && audio_energy > 10000);
        bool found_save = false, found_state = false;
        for (const auto& entry : fs::directory_iterator(launch.save_directory)) {
            const auto extension = entry.path().extension();
            if (extension == ".state0") found_state = true;
            if (extension != ".srm") continue;
            assert(!found_save && fs::file_size(entry.path()) == kGearBatterySize);
            std::ifstream save(entry.path(), std::ios::binary);
            save.seekg(kGearBattery);
            assert(save.get() == GearSaveValue(handheld));
            found_save = true;
        }
        assert(found_save && found_state);
        std::cout << "PASS: " << (handheld ? "Game Gear" : "Master System")
                  << " production presenter video, Buttons 1/2, " << (handheld ? "Start" : "Pause NMI")
                  << (handheld ? ", neutral P2" : ", isolated P2")
                  << ", audio, pause menu, state restore, and cartridge battery write\n";
        return 0;
    }
#endif
#ifdef NIGHTSHADE_CORE_MEDNAFEN_PCE
    {
        using namespace ps5::pad;
        using namespace Nightshade::Retro::Test;
        namespace fs = std::filesystem;
        if (optical) PceFixture::Write(fs::path(launch.system_directory) / "syscard3.pce", DiagnosticPce(true));
        const auto api = Nightshade::Systems::CoreApi(core);
        const auto memory = [&] {
            auto* ram = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
            assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= 8192);
            assert(ram[0] == 'N' && ram[1] == 'P' && ram[2] == (optical ? 'D' : 'H') && ram[3] == '1');
            if (optical) assert(std::memcmp(ram + kPceDiscMarker, "CD01", 4) == 0);
            return ram;
        };
        scripted_buttons.resize(102);
        const auto button = [&](unsigned frame, std::uint32_t value) { scripted_buttons.at(frame - 1) = value; };
        const std::string prefix = optical ? "PCECD" : "PCE";
        scripted_captures = {{64, prefix + "01-gameplay"}, {70, prefix + "02-controller"},
                             {84, prefix + "03-pause"}, {92, prefix + "04-restored-state"}};
        scripted_actions[64] = [&] {
            assert(memory()[kPcePad] == 0x0f);
            memory()[kPceState] = 0x35;
        };
        for (unsigned frame = 66; frame <= 71; ++frame) button(frame, kButtonCross);
        scripted_actions[70] = [&] { assert(memory()[kPcePad] == 0x0d); };
        for (unsigned frame = 73; frame <= 76; ++frame) button(frame, kButtonCircle);
        scripted_actions[76] = [&] { assert(memory()[kPcePad] == 0x0e); };
        for (unsigned frame = 78; frame <= 81; ++frame) button(frame, kButtonOptions);
        scripted_actions[81] = [&] { assert(memory()[kPcePad] == 0x07); };
        button(83, kButtonTouchPad | kButtonL1);
        button(85, kButtonDown);
        button(87, kButtonCross);
        button(89, kButtonDown);
        scripted_actions[89] = [&] { memory()[kPceState] = 0x87; };
        button(91, kButtonCross);
        scripted_actions[92] = [&] { assert(memory()[kPceState] == 0x35); };
        button(93, kButtonDown);
        button(95, kButtonCross);
        run();
        assert(poll_count == 95 && swaps >= 90 && remembered == 1 && audio_energy > 10000);
        bool found_save = false, found_state = false;
        for (const auto& entry : fs::directory_iterator(launch.save_directory)) {
            const auto extension = entry.path().extension();
            if (extension == ".state0") found_state = true;
            if (extension != ".srm") continue;
            assert(!found_save && fs::file_size(entry.path()) == kPceBatterySize);
            std::ifstream save(entry.path(), std::ios::binary);
            save.seekg(kPceBattery);
            assert(save.get() == PceSaveValue(optical));
            found_save = true;
        }
        assert(found_save && found_state);
        std::cout << "PASS: PC Engine " << (optical ? "CD sector read and CD-DA" : "HuCard PSG")
                  << ", production presenter video, I/II/Run, audio, pause, state restore, and BRAM write\n";
        return 0;
    }
#endif
#ifdef NIGHTSHADE_CORE_GW
    {
        using namespace ps5::pad;
        using namespace Nightshade::Retro::Test;
        namespace fs = std::filesystem;
        auto guest_pad = neutral_data();
        guest_pad.connected = 1;
        guest_devices.emplace(2, MockGuestPad{2, true, guest_pad});
        signed_in = {{1, 2, -1, -1}};
        scripted_primary_pad = true;
        scripted_buttons.resize(35);
        const auto button = [&](unsigned frame, std::uint32_t value) { scripted_buttons.at(frame - 1) = value; };
        scripted_touches[7] = {512, 450};
        scripted_actions[11] = [&] { guest_devices.at(2).sample.buttons = kButtonRight; };
        scripted_actions[16] = [&] { guest_devices.at(2).sample.buttons = 0; };
        for (unsigned frame = 17; frame <= 20; ++frame) button(frame, kButtonCross);
        button(25, kButtonTouchPad | kButtonL1);
        button(27, kButtonDown);
        button(29, kButtonCross);
        scripted_captures = {{4, "GW01-gameplay"}, {9, "GW02-pointer"}, {21, "GW03-controller"}, {26, "GW04-pause"}};
        run();
        assert(poll_count == 29 && remembered == 1 && audio_energy > 10000);
        bool saved = false;
        for (const auto& entry : fs::directory_iterator(launch.save_directory)) {
            const auto extension = entry.path().extension();
            assert(extension != ".state0");
            if (extension != ".srm") continue;
            std::ifstream file(entry.path(), std::ios::binary);
            const std::string bytes{std::istreambuf_iterator<char>(file), {}};
            assert(!saved && bytes.find(kGwSaveKey) != std::string::npos);
            saved = true;
        }
        assert(saved);
        guest_devices.clear();
        signed_in = {};
        scripted_touches.clear();
        scripted_actions.clear();
        scripted_buttons.assign(15, 0);
        button(8, kButtonTouchPad | kButtonL1);
        button(10, kButtonDown);
        button(12, kButtonCross);
        scripted_captures = {{6, "GW05-reopened"}};
        run();
        assert(poll_count == 12 && remembered == 2);
        launch.save_directory = output_path + "/second-profile/saves";
        launch.settings_directory = output_path + "/second-profile/settings";
        scripted_captures = {{6, "GW06-isolated"}};
        run();
        assert(poll_count == 12 && remembered == 3);
        std::cout << "PASS: Orbital Survey production presenter video, touch pointer, two players, audio, save menu and profile reload\n";
        return 0;
    }
#endif
#ifdef NIGHTSHADE_CORE_BLASTEM
    {
        using namespace ps5::pad;
        using namespace Nightshade::Retro::Test;
        namespace fs = std::filesystem;
        const auto api = Nightshade::Systems::CoreApi(core);
        const auto check_saves = [&] {
            bool found_save = false, found_state = false;
            for (const auto& entry : fs::directory_iterator(launch.save_directory)) {
                const auto extension = entry.path().extension();
                if (extension == ".state0") found_state = true;
                if (extension != ".srm") continue;
                assert(!found_save && fs::file_size(entry.path()) == kGenesisSaveSize);
                std::ifstream save(entry.path(), std::ios::binary);
                save.seekg(kGenesisSave);
                assert(save.get() == kGenesisSaveValue);
                found_save = true;
            }
            assert(found_save && found_state);
        };
        if (sega_cd) {
            const auto bios = fs::path(launch.system_directory) / "bios_CD_U.bin";
            GenesisFixture::Write(bios, DiagnosticGenesis(true));
            constexpr unsigned ready = 75; // allow the test firmware to spin up and read its disc sector
            scripted_buttons.resize(ready + 22);
            const auto button = [&](unsigned frame, std::uint32_t value) { scripted_buttons.at(frame - 1) = value; };
            scripted_actions[ready] = [&] {
                const auto* ram = api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
                assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == 0x10000);
                assert(GenesisWorkWord(ram, kGenesisDiscProgress) == 0x1004);
                assert(GenesisWorkWord(ram, kGenesisDiscMarker) == 0x4e51);
                assert(GenesisWorkWord(ram, kGenesisDiscMarker + 2) == 0x4344);
                assert(GenesisWorkWord(ram, kGenesisDiscProgress + 2) == 1);
                assert(GenesisWorkWord(ram, kGenesisDiscProgress + 4) == 2);
            };
            scripted_captures = {{ready, "SCD01-gameplay"}, {ready + 6, "SCD02-first-controller"}, {ready + 10, "SCD03-pause"}};
            for (unsigned next = ready + 2; next <= ready + 6; ++next) button(next, kButtonCross);
            button(ready + 9, kButtonTouchPad | kButtonL1);
            button(ready + 11, kButtonDown);
            button(ready + 13, kButtonCross); // save state
            button(ready + 15, kButtonDown);
            button(ready + 17, kButtonDown);
            button(ready + 19, kButtonCross); // save game and return
            run();
            assert(poll_count == ready + 19 && remembered == 1 && audio_energy > 10000);
            check_saves();
            std::cout << "PASS: Sega CD production presenter, two tracks, disc sector read, video, input, audio, save state and backup RAM\n";
            return 0;
        }
        auto guest_pad = neutral_data();
        guest_pad.connected = 1;
        guest_devices.emplace(2, MockGuestPad{2, true, guest_pad});
        signed_in = {{1, 2, -1, -1}};
        scripted_primary_pad = true;
        const auto memory = [&] {
            auto* ram = api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
            assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= 0x10000);
            assert(GenesisWorkWord(ram, kGenesisMarker) == 0x4e53);
            assert(GenesisWorkWord(ram, kGenesisMarker + 2) == 0x4d44);
            return ram;
        };
        const auto pads = [&](std::uint16_t first, std::uint16_t second) {
            const auto* ram = memory();
            assert(GenesisWorkWord(ram, kGenesisPad1) == first);
            assert(GenesisWorkWord(ram, kGenesisPad2) == second);
        };
        scripted_buttons.resize(48);
        const auto button = [&](unsigned frame, std::uint32_t value) { scripted_buttons.at(frame - 1) = value; };
        scripted_actions[14] = [&] { pads(0x10, 0x10); SetGenesisWorkWord(memory(), kGenesisState, 0x35); };
        for (unsigned frame = 16; frame <= 20; ++frame) button(frame, kButtonCross);
        scripted_actions[20] = [&] { pads(0, 0x10); };
        scripted_actions[22] = [&] { guest_devices.at(2).sample.buttons = kButtonCross; };
        scripted_actions[27] = [&] { pads(0x10, 0); guest_devices.at(2).sample.buttons = 0; };
        scripted_actions[30] = [&] { pads(0x10, 0x10); };
        button(32, kButtonTouchPad | kButtonL1);
        button(34, kButtonDown);
        button(36, kButtonCross);
        button(38, kButtonDown);
        scripted_actions[38] = [&] { SetGenesisWorkWord(memory(), kGenesisState, 0x87); };
        button(40, kButtonCross);
        scripted_actions[41] = [&] { assert(GenesisWorkWord(memory(), kGenesisState) == 0x35); };
        button(42, kButtonDown);
        button(44, kButtonCross);
        scripted_captures = {{14, "MD01-gameplay"}, {20, "MD02-first-controller"},
                             {26, "MD03-second-controller"}, {33, "MD04-pause"}};
        run();
        assert(poll_count == 44 && remembered == 1 && audio_energy > 10000);
        check_saves();
        assert(!fs::exists(launch.system_directory));
        std::cout << "PASS: Genesis / Mega Drive production presenter, independent pads, audio, pause, state restore and battery save\n";
        return 0;
    }
#endif
#ifdef NIGHTSHADE_CORE_GEOLITH
    {
        using namespace ps5::pad;
        using namespace Nightshade::Retro::Test;
        namespace fs = std::filesystem;
        WriteNeoGeoAesBios(launch.system_directory);
        auto guest_pad = neutral_data();
        guest_pad.connected = 1;
        guest_devices.emplace(2, MockGuestPad{2, true, guest_pad});
        signed_in = {{1, 2, -1, -1}};
        scripted_primary_pad = true;
        const auto api = Nightshade::Systems::CoreApi(core);
        const auto memory = [&] {
            auto* ram = api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
            assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == kNeoGeoWorkRamSize);
            assert(NeoGeoWorkWord(ram, kNeoGeoMarker) == kNeoGeoMarkerFirst);
            assert(NeoGeoWorkWord(ram, kNeoGeoMarker + 2) == kNeoGeoMarkerSecond);
            return ram;
        };
        const auto pads = [&](std::uint16_t first, std::uint16_t second) {
            const auto* ram = memory();
            assert(NeoGeoWorkWord(ram, kNeoGeoPad1) == first);
            assert(NeoGeoWorkWord(ram, kNeoGeoPad2) == second);
        };
        constexpr unsigned ready = 18;
        scripted_buttons.resize(ready + 33);
        const auto button = [&](unsigned frame, std::uint32_t value) { scripted_buttons.at(frame - 1) = value; };
        scripted_actions[ready] = [&] {
            pads(kNeoGeoPadReleased, kNeoGeoPadReleased);
            SetNeoGeoWorkWord(memory(), kNeoGeoState, 0x3542);
            auto* card = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
            assert(card && api.get_memory_size(RETRO_MEMORY_SAVE_RAM) == 2048);
            card[21] = 0x6d;
        };
        for (unsigned frame = ready + 2; frame <= ready + 6; ++frame) button(frame, kButtonCross);
        scripted_actions[ready + 6] = [&] { pads(kNeoGeoPadPressed, kNeoGeoPadReleased); };
        scripted_actions[ready + 8] = [&] { guest_devices.at(2).sample.buttons = kButtonCross; };
        scripted_actions[ready + 13] = [&] {
            pads(kNeoGeoPadReleased, kNeoGeoPadPressed);
            guest_devices.at(2).sample.buttons = 0;
        };
        button(ready + 18, kButtonTouchPad | kButtonL1);
        button(ready + 20, kButtonDown);
        button(ready + 22, kButtonCross);
        button(ready + 24, kButtonDown);
        scripted_actions[ready + 24] = [&] { SetNeoGeoWorkWord(memory(), kNeoGeoState, 0x9584); };
        button(ready + 26, kButtonCross);
        scripted_actions[ready + 27] = [&] { assert(NeoGeoWorkWord(memory(), kNeoGeoState) == 0x3542); };
        button(ready + 28, kButtonDown);
        button(ready + 30, kButtonCross);
        scripted_captures = {{ready, "NG01-gameplay"}, {ready + 6, "NG02-first-controller"},
                             {ready + 12, "NG03-second-controller"}, {ready + 19, "NG04-pause"}};
        run();
        assert(poll_count == ready + 30 && remembered == 1);
        bool found_save = false, found_state = false;
        for (const auto& entry : fs::directory_iterator(launch.save_directory)) {
            if (entry.path().extension() == ".state0") found_state = true;
            if (entry.path().extension() != ".srm") continue;
            assert(!found_save && fs::file_size(entry.path()) == 2048);
            std::ifstream save(entry.path(), std::ios::binary);
            save.seekg(21);
            assert(save.get() == 0x6d);
            found_save = true;
        }
        assert(found_save && found_state);
        std::cout << "PASS: Neo Geo AES production presenter, independent pads, pause, state restore and memory card\n";
        return 0;
    }
#endif
#ifdef NIGHTSHADE_CORE_MEDNAFEN_SATURN
    {
        using namespace ps5::pad;
        using namespace Nightshade::Retro::Test;
        namespace fs = std::filesystem;
        WriteSaturnBios(launch.system_directory);
        auto guest_pad = neutral_data();
        guest_pad.connected = 1;
        guest_devices.emplace(2, MockGuestPad{2, true, guest_pad});
        signed_in = {{1, 2, -1, -1}};
        scripted_primary_pad = true;
        const auto api = Nightshade::Systems::CoreApi(core);
        const auto memory = [&] {
            auto* ram = api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
            assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == kSaturnWorkRamSize);
            assert(SaturnWorkWord(ram, kSaturnMarker) == 0x4e53);
            assert(SaturnWorkWord(ram, kSaturnMarker + 2) == 0x5353);
            return ram;
        };
        const auto pads = [&](std::uint16_t p1, std::uint16_t p2) {
            const auto* ram = memory();
            assert(SaturnWorkWord(ram, kSaturnPad1) == p1);
            assert(SaturnWorkWord(ram, kSaturnPad2) == p2);
        };
        constexpr unsigned ready = 120;
        scripted_buttons.resize(ready + 33);
        const auto button = [&](unsigned frame, std::uint32_t value) { scripted_buttons.at(frame - 1) = value; };
        scripted_actions[ready] = [&] {
            pads(4, 4);
            const auto* ram = memory();
            assert(SaturnWorkWord(ram, kSaturnDiscProgress) == 0x1003);
            assert(SaturnWorkWord(ram, kSaturnToc) == 0x4100 && SaturnWorkWord(ram, kSaturnToc + 2) == kSaturnDataFad);
            assert(SaturnWorkWord(ram, kSaturnToc + 4) == 0x0100 && SaturnWorkWord(ram, kSaturnToc + 6) == kSaturnAudioFad);
            SetSaturnWorkWord(memory(), kSaturnState, 0x3542);
        };
        for (unsigned frame = ready + 2; frame <= ready + 6; ++frame) button(frame, kButtonCross);
        scripted_actions[ready + 6] = [&] { pads(0, 4); };
        scripted_actions[ready + 8] = [&] { guest_devices.at(2).sample.buttons = kButtonCross; };
        scripted_actions[ready + 13] = [&] { pads(4, 0); guest_devices.at(2).sample.buttons = 0; };
        button(ready + 18, kButtonTouchPad | kButtonL1);
        button(ready + 20, kButtonDown);
        button(ready + 22, kButtonCross);
        button(ready + 24, kButtonDown);
        scripted_actions[ready + 24] = [&] { SetSaturnWorkWord(memory(), kSaturnState, 0x9584); };
        button(ready + 26, kButtonCross);
        scripted_actions[ready + 27] = [&] { assert(SaturnWorkWord(memory(), kSaturnState) == 0x3542); };
        button(ready + 28, kButtonDown);
        button(ready + 30, kButtonCross);
        scripted_captures = {{ready, "SS01-gameplay"}, {ready + 6, "SS02-first-controller"},
                             {ready + 12, "SS03-second-controller"}, {ready + 19, "SS04-pause"}};
        run();
        assert(poll_count == ready + 30 && remembered == 1 && audio_energy > 10000);
        bool found_save = false, found_state = false;
        for (const auto& entry : fs::directory_iterator(launch.save_directory)) {
            if (entry.path().extension() == ".state0") found_state = true;
            if (entry.path().extension() != ".srm") continue;
            assert(!found_save && fs::file_size(entry.path()) == kSaturnBramSize);
            std::ifstream save(entry.path(), std::ios::binary);
            save.seekg(kSaturnSaveByte);
            assert(save.get() == kSaturnSaveValue);
            found_save = true;
        }
        assert(found_save && found_state);
        std::cout << "PASS: Sega Saturn production presenter, original CD audio and TOC, independent pads, state restore and backup RAM\n";
        return 0;
    }
#endif
#ifdef NIGHTSHADE_CORE_FLYCAST
    {
        using namespace ps5::pad;
        using namespace Nightshade::Retro::Test;
        namespace fs = std::filesystem;
        assert(Nightshade::Systems::NativeSetupProblem(game.system, output_path, rom_path).empty());
        assert(!Nightshade::Systems::NativeSetupProblem(game.system, output_path, "Disc.GDI").empty());
        assert(!fs::exists(launch.system_directory));
        auto guest_pad = neutral_data();
        guest_pad.connected = 1;
        guest_devices.emplace(2, MockGuestPad{2, true, guest_pad});
        signed_in = {{1, 2, -1, -1}};
        scripted_primary_pad = true;
        const auto api = Nightshade::Systems::CoreApi(core);
        const auto memory = [&] {
            auto* ram = api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
            assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == kDreamcastWorkRamSize);
            assert(DreamcastWorkWord(ram, kDreamcastMarker) == kDreamcastMarkerValue);
            return ram;
        };
        const auto pads = [&](std::uint32_t p1, std::uint32_t p2) {
            const auto* ram = memory();
            assert(DreamcastWorkWord(ram, kDreamcastPad1) == p1);
            assert(DreamcastWorkWord(ram, kDreamcastPad2) == p2);
        };
        using Pixel = std::array<std::uint8_t, 4>;
        const auto panels = [] {
            std::array<Pixel, 2> colors{};
            glReadPixels(640, 540, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, colors[0].data());
            glReadPixels(640, 180, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, colors[1].data());
            return colors;
        };
        std::array<Pixel, 2> idle{};
        constexpr unsigned ready = 110;
        scripted_buttons.resize(ready + 39);
        const auto button = [&](unsigned frame, std::uint32_t value) { scripted_buttons.at(frame - 1) = value; };
        scripted_actions[ready] = [&] {
            pads(kDreamcastPadReleased, kDreamcastPadReleased);
            idle = panels();
            assert(idle[0] != idle[1]);
            SetDreamcastWorkWord(memory(), kDreamcastState, 0x3542);
        };
        for (unsigned frame = ready + 2; frame <= ready + 10; ++frame) button(frame, kButtonCross);
        scripted_actions[ready + 10] = [&] {
            pads(kDreamcastPadPressed, kDreamcastPadReleased);
            const auto held = panels();
            assert(held[0] != idle[0] && held[1] == idle[1]);
        };
        scripted_actions[ready + 12] = [&] { guest_devices.at(2).sample.buttons = kButtonCross; };
        scripted_actions[ready + 20] = [&] {
            pads(kDreamcastPadReleased, kDreamcastPadPressed);
            const auto held = panels();
            assert(held[0] == idle[0] && held[1] != idle[1]);
            guest_devices.at(2).sample.buttons = 0;
        };
        button(ready + 23, kButtonTouchPad | kButtonL1);
        button(ready + 25, kButtonDown);
        button(ready + 27, kButtonCross);
        button(ready + 29, kButtonDown);
        scripted_actions[ready + 29] = [&] { SetDreamcastWorkWord(memory(), kDreamcastState, 0x9584); };
        button(ready + 31, kButtonCross);
        scripted_actions[ready + 32] = [&] { assert(DreamcastWorkWord(memory(), kDreamcastState) == 0x3542); };
        button(ready + 34, kButtonDown);
        button(ready + 36, kButtonCross);
        scripted_captures = {{ready, "DC01-gameplay"}, {ready + 10, "DC02-first-controller"},
                             {ready + 18, "DC03-second-controller"}, {ready + 24, "DC04-pause"}};
        run();
        assert(poll_count == ready + 36 && remembered == 1);
        unsigned states = 0;
        for (const auto& entry : fs::directory_iterator(launch.save_directory)) {
            assert(entry.path().extension() == ".state0");
            ++states;
        }
        assert(states == 1 && !fs::exists(launch.system_directory));
        scripted_actions.clear();
        scripted_captures.clear();
        scripted_buttons.assign(40, 0);
        scripted_actions[26] = [&] {
            pads(kDreamcastPadReleased, kDreamcastPadReleased);
            assert(DreamcastWorkWord(memory(), kDreamcastState) == 0);
        };
        button(28, kButtonTouchPad | kButtonL1);
        button(30, kButtonUp);
        button(32, kButtonUp);
        button(34, kButtonCross);
        run();
        assert(poll_count == 34 && remembered == 2);
        std::cout << "PASS: Dreamcast homebrew without external firmware, hardware video, two pads, state restore and relaunch\n";
        return 0;
    }
#endif
#ifdef NIGHTSHADE_CORE_PPSSPP
    {
        using namespace ps5::pad;
        using namespace Nightshade::Retro::Test;
        namespace fs = std::filesystem;
        assert(Nightshade::Systems::Describe(game.system).status == Nightshade::Systems::Status::planned);
        assert(Nightshade::Systems::NativeSetupProblem(game.system, output_path, rom_path).empty());
        assert(!Nightshade::Systems::NativeSetupProblem(game.system, output_path, "Game.PBP").empty());
        scripted_primary_pad = true;
        const auto api = Nightshade::Systems::CoreApi(core);
        const auto marker = [&](PspMarker word) {
            const auto* ram = api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
            assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= kPspMinimumWorkRamSize);
            assert(PspWorkMarker(ram, PspMarker::ready) == kPspMarkerValue);
            return PspWorkMarker(ram, word);
        };
        using Pixel = std::array<std::uint8_t, 4>;
        const auto beacon = [] {
            Pixel pixel{};
            glReadPixels(640, 380, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
            return pixel;
        };
        Pixel idle{};
        constexpr unsigned ready = 35;
        scripted_buttons.resize(ready + 25);
        const auto button = [&](unsigned frame, std::uint32_t value) { scripted_buttons.at(frame - 1) = value; };
        scripted_actions[ready] = [&] {
            assert(marker(PspMarker::beacons) == 0 && marker(PspMarker::x) == 240);
            idle = beacon();
            assert(idle[0] || idle[1] || idle[2]);
        };
        for (unsigned frame = ready + 2; frame <= ready + 8; ++frame) button(frame, kButtonCross);
        scripted_actions[ready + 8] = [&] {
            assert((marker(PspMarker::buttons) & 0x4000) && marker(PspMarker::beacons) == 1);
            assert(beacon() != idle);
        };
        for (unsigned frame = ready + 11; frame <= ready + 17; ++frame) button(frame, kButtonRight);
        scripted_actions[ready + 17] = [&] {
            assert((marker(PspMarker::buttons) & 0x20) && marker(PspMarker::x) > 240);
        };
        button(ready + 20, kButtonTouchPad | kButtonL1);
        button(ready + 22, kButtonDown);
        button(ready + 24, kButtonCross);
        scripted_captures = {{ready, "PSP01-gameplay"}, {ready + 8, "PSP02-cross"}, {ready + 21, "PSP03-pause"}};
        run();
        assert(poll_count == ready + 24 && remembered == 1 && audio_energy > 10000);
        assert(!fs::exists(launch.save_directory) && !fs::exists(launch.system_directory));
        std::cout << "PASS: PSP production presenter, ELF-only setup, software video, mapped input, audio and storage-free return\n";
        return 0;
    }
#endif
    run();
    if (check_selected_cover) {
        assert(selected_cover_seen);
        std::cout << "PASS: the selected cover reached the rendered native pause menu\n";
        check_selected_cover = false;
    }
    assert(poll_count == (disk_mode ? 76 : 43) && audio_energy > 10000);
    if (core == "fceumm") assert(saving_frames == 1);
    if (sgb_mode) std::cout << "PASS: Super Game Boy palette and bordered gameplay use the production launch defaults\n";
    if (vs_mode) std::cout << "PASS: VS. System cabinet coin slots, prelaunch DIP settings and state restoration\n";
    if (satellaview_mode) std::cout << "PASS: Satellaview mapped pack code, PSRAM and flash, A input and state restoration\n";
    if (vb_mode) std::cout << "PASS: Virtual Boy framebuffer bands, A, right stick as second D-pad, and restored cartridge RAM\n";
    {
        Nightshade::Systems::CoreActivity activity;
        assert(activity.Phase(true, false) == 0);
        activity.Frame();
        const std::int16_t loud[]{32767, 32767}; activity.Audio(loud);
        assert(activity.Phase(true, false) > 0 && activity.Glow(true, false) > .4f);
        assert(activity.Phase(false, false) == 0 && activity.Phase(true, true) == 0);
        assert(activity.Glow(false, false) == .18f && activity.Glow(true, true) == .18f);
        std::cout << "PASS: core art responds to actual frame/audio signals; pause and reduced motion remain static\n";
    }
    bool found_state = false, found_save = false;
    std::filesystem::path live_save;
    for (const auto& entry : std::filesystem::directory_iterator(output_path + "/saves")) {
        if (entry.path().extension() == ".state0") found_state = true;
        if (entry.path().extension() == (snes_mode || satellaview_mode ? ".savefs" : ".srm")) {
            found_save = true;
            live_save = entry.path();
            if (satellaview_mode) {
                satellaview_save_path = entry.path().string();
                satellaview_preexisting_save = ReadSatellaviewSave();
                assert(!satellaview_preexisting_save.empty());
            }
            std::ofstream guard(entry.path().string() + ".pending"); guard << "existing staged save";
        }
    }
    assert(found_state && found_save);
    if (core == "fceumm") {
        const auto read = [](const std::filesystem::path& path) {
            std::ifstream file(path, std::ios::binary);
            assert(file.good());
            return std::vector<char>(std::istreambuf_iterator<char>(file), {});
        };
        auto directory = live_save;
        directory.replace_extension(".snapshots");
        const auto before = read(directory / "before");
        const auto after = read(directory / "after");
        const auto saved = read(live_save);
        using Nightshade::Retro::BatterySnapshot::Detail::Header;
        assert(before.size() == Header{}.size());
        assert(after.size() >= Header{}.size() + saved.size() && !saved.empty());
        assert(std::string_view(before.data(), 8) == "NSBATTS2" && std::string_view(after.data(), 8) == "NSBATTS2");
        assert(std::equal(saved.begin(), saved.end(), after.begin() + Header{}.size()));
        std::cout << "PASS: verified before-play absence and after-save snapshot match the real core's saved bytes\n";
    }
    saving_blocked = true;
    run();
    assert(poll_count == (disk_mode ? 80 : 47) && remembered == 2);
    if (core == "fceumm") {
        assert(activity_records == 2 && activity_save);
        std::cout << "PASS: each successful save and return records one completed play session\n";
    }
    if (core == "fceumm") {
        assert(saving_frames == 2);
        std::cout << "PASS: Saving frame presented before writes and displayed again before successful retry\n";
        using namespace ps5::pad;
        const auto read = [](const std::filesystem::path& path) {
            std::ifstream file(path, std::ios::binary);
            assert(file.good());
            return std::vector<char>(std::istreambuf_iterator<char>(file), {});
        };
        const auto saved = read(live_save);
        assert(!saved.empty());
        auto changed = saved;
        changed.front() ^= 1;
        {
            std::ofstream file(live_save, std::ios::binary | std::ios::trunc);
            assert(file.write(changed.data(), changed.size()));
        }
        auto snapshots = live_save;
        snapshots.replace_extension(".snapshots");
        const auto before = read(snapshots / "before");
        const auto after = read(snapshots / "after");
        bool restored_exactly = false, recovered_exactly = false;
        scripted_buttons.assign(2, 0);
        const auto tap = [&](std::uint32_t button) {
            scripted_buttons.push_back(button);
            scripted_buttons.push_back(0);
        };
        const auto next = [&](std::function<void()> check) {
            scripted_actions[static_cast<unsigned>(scripted_buttons.size()) + 1] = std::move(check);
            scripted_buttons.push_back(0);
        };
        const auto capture = [&](const char* name) {
            scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = name;
        };
        tap(kButtonSquare); tap(kButtonDown); tap(kButtonCross);
        capture("SV04-restore-confirmation");
        tap(kButtonCircle);
        next([&] {
            assert(read(live_save) == changed);
            assert(!std::filesystem::exists(snapshots / "recovery"));
        });
        tap(kButtonCross); tap(kButtonCross);
        capture("SV05-snapshot-restored");
        const auto check_recovery = [&](const std::vector<char>& expected) {
            const auto recovery = read(snapshots / "recovery");
            using Nightshade::Retro::BatterySnapshot::Detail::Header;
            assert(recovery.size() >= Header{}.size() + expected.size());
            assert(std::equal(expected.begin(), expected.end(), recovery.begin() + Header{}.size()));
            assert(read(snapshots / "before") == before && read(snapshots / "after") == after);
        };
        next([&] {
            assert(read(live_save) == saved);
            check_recovery(changed);
            restored_exactly = true;
        });
        tap(kButtonDown); tap(kButtonCross); tap(kButtonCross);
        capture("SV06-previous-save-recovered");
        next([&] {
            assert(read(live_save) == changed);
            check_recovery(saved);
            recovered_exactly = true;
        });
        tap(kButtonCircle); tap(kButtonCircle);
        const auto previous_audio = audio_energy.load();
        poll_count = swaps = 0;
        const auto error = Nightshade::Systems::RunPresentedSession(game, launch, argv[1], Eden::Preferences{},
            [] { ++remembered; return true; }, true);
        if (!error.empty()) std::cerr << error << '\n';
        assert(error.empty() && restored_exactly && recovered_exactly);
        assert(remembered == 2 && previous_audio == audio_energy && swaps > 5);
        scripted_buttons.clear(); scripted_actions.clear(); scripted_captures.clear();
        std::cout << "PASS: prelaunch confirmation and cancellation, byte-exact save restore and recovery, no history or audio\n";
    }
    if (pokemini_mode) {
        const auto first_save_directory = launch.save_directory;
        CheckPokeMiniSave(first_save_directory, 0xb8);
        saving_blocked = false;
        launch.save_directory = output_path + "/separate-profile/saves";
        run();
        assert(poll_count == 43 && remembered == 3);
        CheckPokeMiniSave(launch.save_directory, 0xa7);
        CheckPokeMiniSave(first_save_directory, 0xb8);
        std::cout << "PASS: Pokémon Mini FreeBIOS, LCD content, A input, restored work RAM, and profile-isolated EEPROM without core sidecars\n";
    }
    if (ds_mode) {
        using namespace ps5::pad;
        using namespace Nightshade::Retro;
        saving_blocked = false;
        launch.settings_directory = output_path + "/config";
        struct ProbeHost : Host {
            void Video(const Frame&) override {}
            void Audio(std::span<const std::int16_t>, double) override {}
            void PollInput() override {}
            std::int16_t Input(unsigned, unsigned, unsigned, unsigned) override { return 0; }
        } probe;
        const auto api = Nightshade::Systems::CoreApi(core);
        Session session(probe); assert(session.Open(api, launch));
        const auto options = session.Options();
        const auto gap = std::find_if(options.begin(), options.end(), [](const auto& option) { return option.key == "melonds_screen_gap"; });
        assert(gap != options.end() && gap->next_launch == "0" && gap->values.size() > 1);
        const auto choice = std::find_if(gap->values.begin(), gap->values.end(), [](const auto& value) { return value.value == "0"; });
        assert(choice != gap->values.end());
        const auto next_gap = gap->values[(choice - gap->values.begin() + 1) % gap->values.size()].value;
        assert(std::stoi(next_gap) > 0);
        assert(session.ResetOptions());
        const auto config_file = session.OptionsFile();
        const auto read_config = [&] { std::ifstream f(config_file); nlohmann::json j; f >> j; return j; };
        const auto original_config = read_config();
        assert(session.Close());
        const auto wait = [&](unsigned frames) { scripted_buttons.insert(scripted_buttons.end(), frames, 0); };
        const auto tap = [&](std::uint32_t button) { scripted_buttons.push_back(button); scripted_buttons.push_back(0); };
        const auto check_next = [&](std::function<void()> check) { scripted_actions[static_cast<unsigned>(scripted_buttons.size()) + 1] = std::move(check); wait(1); };
        wait(30); tap(kButtonTouchPad | kButtonL1); tap(kButtonUp); tap(kButtonCross);
        // Category shortcuts work from the Back row and from the final category.
        tap(kButtonL1); tap(kButtonR1); tap(kButtonCircle); tap(kButtonCross);
        for (unsigned i = 0; i <= static_cast<unsigned>(gap - options.begin()); ++i) tap(kButtonDown);
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "DS05-game-settings";
        check_next([&] { std::ofstream guard(config_file + ".pending"); guard << "interrupted settings save"; });
        tap(kButtonRight);
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "DS06-settings-save-error";
        check_next([&] { assert(read_config() == original_config); std::filesystem::remove(config_file + ".pending"); });
        tap(kButtonRight);
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "DS07-settings-saved";
        check_next([&] {
            assert(read_config()["values"]["melonds_screen_gap"] == next_gap);
            retro_system_av_info av{}; api.get_system_av_info(&av); assert(av.geometry.base_height == 384);
        });
        tap(kButtonCircle); tap(kButtonUp); tap(kButtonCross);
        run(); assert(remembered == 3);
        // The real DS core reads the saved option on the next launch and changes its geometry.
        assert(session.Open(api, launch));
        for (unsigned i = 0; i < 3; ++i) assert(session.Run());
        assert(session.AV().geometry.base_height == 384 + static_cast<unsigned>(std::stoi(next_gap)));
        assert(session.SaveOption("melonds_console_mode", "dsi"));
        assert(session.Close());
        // Missing DSi firmware causes a real load failure; reset and retry from the recovery UI.
        scripted_buttons.clear(); scripted_actions.clear(); scripted_captures.clear();
        wait(2); scripted_captures[2] = "DS08-launch-recovery";
        tap(kButtonDown); tap(kButtonCross); tap(kButtonUp); tap(kButtonCross);
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "DS09-reset-confirmation";
        tap(kButtonCross);
        check_next([&] { assert(read_config()["values"].empty()); });
        tap(kButtonCircle); tap(kButtonUp); tap(kButtonCross); wait(20);
        check_next([&] {
            assert(remembered == 4 && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == (4u << 20));
            retro_system_av_info av{}; api.get_system_av_info(&av); assert(av.geometry.base_height == 384);
        });
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "DS10-recovered-gameplay";
        tap(kButtonTouchPad | kButtonL1); tap(kButtonDown); tap(kButtonDown); tap(kButtonDown); tap(kButtonCross);
        run(); assert(remembered == 4);
        std::cout << "PASS: controller settings navigation, failed-write retry, next-launch DS geometry, failed-load settings reset and successful retry\n";
    }
#ifdef NIGHTSHADE_CORE_FCEUMM
    if (!disk_mode) {
        using namespace ps5::pad;
        const auto api = Nightshade::Systems::CoreApi("fceumm");
        const auto marker = [&]() -> std::uint8_t& {
            auto* ram = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
            assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == 2048);
            return ram[0x7e0];
        };
        auto undo_launch = launch;
        undo_launch.save_directory = output_path + "/undo-profile/saves";
        Eden::Preferences prefs;
        std::swap(prefs.menu_bind[Eden::menu_secondary], prefs.menu_bind[Eden::menu_settings]);
        scripted_buttons.assign(14, 0);
        const auto tap = [&](std::uint32_t button) { scripted_buttons.push_back(button); scripted_buttons.push_back(0); };
        const auto next = [&](std::function<void()> check) {
            scripted_actions[static_cast<unsigned>(scripted_buttons.size()) + 1] = std::move(check);
            scripted_buttons.push_back(0);
        };
        tap(kButtonTouchPad | kButtonL1);
        next([&] { marker() = 0x3b; });
        tap(kButtonTriangle);
        next([&] { assert(marker() == 0x3b); });
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "UN01-undo-unavailable";
        tap(kButtonDown); tap(kButtonCross);
        next([&] { marker() = 0x95; });
        tap(kButtonDown); tap(kButtonCross);
        next([&] { assert(marker() == 0x3b); });
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "UN02-undo-available";
        tap(kButtonRight); tap(kButtonCross);
        tap(kButtonSquare);
        next([&] { assert(marker() == 0x3b); });
        tap(kButtonTriangle);
        next([&] { assert(marker() == 0x95); marker() = 0x58; });
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "UN03-state-undone";
        tap(kButtonTriangle);
        next([&] { assert(marker() == 0x58); });
        tap(kButtonDown); tap(kButtonCross);
        poll_count = swaps = 0;
        unsigned undo_history = 0;
        const auto error = Nightshade::Systems::RunPresentedSession(game, undo_launch, argv[1], prefs,
            [&] { ++undo_history; return true; });
        if (!error.empty()) std::cerr << error << '\n';
        assert(error.empty() && undo_history == 1 && swaps > 30);
        std::cout << "PASS: rendered pause menu Undo, remapped shortcut, state slots and exact single-use restoration\n";

        auto resume_launch = launch;
        resume_launch.save_directory = output_path + "/frame-resume-profile/saves";
        resume_launch.settings_directory = output_path + "/frame-resume-profile/config";
        const auto resume_base = Nightshade::Retro::SaveBaseFor(resume_launch.save_directory, resume_launch.game_key);
        const auto battery = resume_base + ".srm";
        unsigned resume_history = 0, completed = 0;
        std::optional<Nightshade::Compatibility::Draft> resume_report;
        const auto run_frame_choice = [&](bool resume) {
            poll_count = swaps = 0;
            return Nightshade::Systems::RunPresentedSession(game, resume_launch, argv[1], Eden::Preferences{},
                [&] { ++resume_history; return true; }, false, &resume_report,
                [&](unsigned, bool saved, std::span<const std::uint8_t> frame) {
                    assert(saved && !frame.empty());
                    ++completed;
                }, resume);
        };
        const auto resume_script = [&](std::function<void()> check) {
            scripted_buttons.assign(14, 0);
            scripted_actions.clear();
            scripted_captures.clear();
            scripted_actions[2] = std::move(check); // Poll 1 opens the host before the core is loaded.
            tap(kButtonTouchPad | kButtonL1);
            tap(kButtonDown); tap(kButtonDown); tap(kButtonDown);
            tap(kButtonCross);
        };
        assert(!Nightshade::Retro::FrameResume::Exists(resume_base));
        resume_script([&] { assert(marker() != 0x7a); });
        scripted_actions[16] = [&] { marker() = 0x7a; };
        assert(run_frame_choice(false).empty() && completed == 1 && resume_history == 1);
        assert(Nightshade::Retro::FrameResume::Exists(resume_base));
        resume_script([&] { assert(marker() == 0x7a); });
        scripted_captures[13] = "RS01-resumed-gameplay";
        assert(run_frame_choice(true).empty() && completed == 2 && resume_history == 2);

        auto saved_region = resume_launch.options;
        resume_launch.options["fceumm_region"] = "PAL";
        const auto settings_failure = run_frame_choice(true);
        assert(settings_failure.find("settings or save changed") != std::string::npos &&
               poll_count == 1 && swaps == 0 && completed == 2 && resume_history == 2 && !resume_report);
        resume_launch.options = std::move(saved_region);
        {
            std::fstream save(battery, std::ios::in | std::ios::out | std::ios::binary);
            assert(save);
            save.seekp(0x5e);
            save.put('Z');
            assert(save);
        }
        const auto resume_failure = run_frame_choice(true);
        assert(resume_failure.find("Choose Play") != std::string::npos &&
               poll_count == 1 && swaps == 0 && completed == 2 && resume_history == 2 && !resume_report);
        assert(Nightshade::Retro::FrameResume::Exists(resume_base));
        auto written_byte = [&] {
            std::ifstream save(battery, std::ios::binary);
            save.seekg(0x5e);
            return save.get();
        };
        assert(written_byte() == 'Z');
        resume_script([&] {
            assert(marker() != 0x7a);
            assert(!Nightshade::Retro::FrameResume::Exists(resume_base));
        });
        assert(run_frame_choice(false).empty() && completed == 3 && resume_history == 3 && written_byte() == 'Z');
        std::cout << "PASS: classic presenter saves its frame on return, resumes before poll, rejects changed settings and saves, and allows explicit fresh Play\n";

        auto picture_launch = launch;
        picture_launch.settings_directory = output_path + "/picture-profile/config";
        picture_launch.save_directory = output_path + "/picture-profile/saves";
        unsigned picture_history = 0;
        const auto begin_picture_script = [&] {
            scripted_buttons.assign(16, 0);
            scripted_actions.clear();
            scripted_captures.clear();
        };
        const auto show_picture = [&](bool settings_only = false) {
            poll_count = swaps = 0;
            const auto result = Nightshade::Systems::RunPresentedSession(game, picture_launch, argv[1], Eden::Preferences{},
                [&] { ++picture_history; return true; }, settings_only);
            if (!result.empty()) std::cerr << result << '\n';
            assert(result.empty());
        };
        const auto choose_scaling = [&] { tap(kButtonUp); tap(kButtonUp); tap(kButtonRight); };
        begin_picture_script();
        choose_scaling(); // Back wraps to Reset, then the last option is Picture scaling.
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "PX01-picture-settings";
        tap(kButtonCircle);
        show_picture(true);
        assert(picture_history == 0 && !std::filesystem::exists(picture_launch.save_directory));

        const auto check_pixels = [&](bool integer) {
            std::array<std::uint8_t, 1280 * 4> row{};
            glReadPixels(0, 360, 1280, 1, GL_RGBA, GL_UNSIGNED_BYTE, row.data());
            assert(glGetError() == GL_NO_ERROR);
            const auto pixel = [&](unsigned x) { return row.data() + x * 4; };
            const auto blank = [&](unsigned x) {
                const auto* color = pixel(x);
                return color[0] == 3 && color[1] == 3 && color[2] == 5;
            };
            unsigned left = 0, right = 1280;
            while (left < right && blank(left)) ++left;
            while (right > left && blank(right - 1)) --right;
            retro_system_av_info av{};
            api.get_system_av_info(&av);
            const auto& geometry = av.geometry;
            const auto bounds = Nightshade::Retro::IntegerFrameBounds(geometry.base_width, geometry.base_height, 1280, 720);
            assert(bounds);
            if (integer) {
                assert(left == bounds->x && right == bounds->x + bounds->width);
                const unsigned step = bounds->width / geometry.base_width;
                assert(step == 3);
                bool patterned = false;
                for (unsigned x = left; x < right; x += step) {
                    for (unsigned sub = 1; sub < step; ++sub) assert(std::equal(pixel(x), pixel(x) + 4, pixel(x + sub)));
                    patterned |= !std::equal(pixel(x), pixel(x) + 4, pixel(left));
                }
                assert(patterned);
            } else {
                const auto fit = static_cast<unsigned>(std::round(std::min(1280.0f, 720 * geometry.aspect_ratio)));
                assert(std::abs(static_cast<int>(right - left) - static_cast<int>(fit)) <= 1);
                assert(std::abs(static_cast<int>(left + right) - 1280) <= 1);
            }
        };
        begin_picture_script();
        next([&] { check_pixels(true); });
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "PX02-integer-gameplay";
        tap(kButtonTouchPad | kButtonL1); tap(kButtonUp); tap(kButtonCross);
        choose_scaling(); // Save Fit through the pause menu, for the next launch.
        tap(kButtonCircle); tap(kButtonCircle);
        next([&] { check_pixels(true); });
        tap(kButtonTouchPad | kButtonL1); tap(kButtonUp); tap(kButtonCross);
        show_picture();
        assert(picture_history == 1);

        begin_picture_script();
        next([&] { check_pixels(false); });
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "PX03-fit-gameplay";
        tap(kButtonTouchPad | kButtonL1);
        tap(kButtonDown); tap(kButtonDown); tap(kButtonDown); tap(kButtonCross);
        show_picture();
        assert(picture_history == 2);
        std::cout << "PASS: picture scaling prelaunch and pause menus, integer pixel readback, and next-launch Fit\n";

        picture_launch.settings_directory = output_path + "/filter-profile/config";
        picture_launch.save_directory = output_path + "/filter-profile/saves";
        using Patch = std::array<std::uint8_t, 96 * 96 * 4>;
        const auto picture_sample = [&](Patch& sample, const char* capture) {
            begin_picture_script();
            next([&] {
                glReadPixels(592, 312, 96, 96, GL_RGBA, GL_UNSIGNED_BYTE, sample.data());
                assert(glGetError() == GL_NO_ERROR);
            });
            scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = capture;
            tap(kButtonTouchPad | kButtonL1);
            tap(kButtonDown); tap(kButtonDown); tap(kButtonDown); tap(kButtonCross);
            show_picture();
        };
        Patch original_pixels{}, crt_pixels{}, lcd_pixels{};
        picture_sample(original_pixels, "PX07-filter-off");
        const auto choose_filter = [&] { tap(kButtonUp); tap(kButtonUp); tap(kButtonUp); tap(kButtonRight); };
        begin_picture_script();
        choose_filter();
        tap(kButtonCircle);
        show_picture(true);
        picture_sample(crt_pixels, "PX08-crt-scanlines");
        begin_picture_script();
        choose_filter();
        tap(kButtonCircle);
        show_picture(true);
        picture_sample(lcd_pixels, "PX09-lcd-grid");
        const auto changes = [](const Patch& a, const Patch& b) {
            return std::inner_product(a.begin(), a.end(), b.begin(), 0u, std::plus<>{},
                [](int original, int filtered) { return static_cast<unsigned>(std::abs(original - filtered)); });
        };
        assert(changes(original_pixels, crt_pixels) > 200 && changes(original_pixels, lcd_pixels) > 200 &&
               changes(crt_pixels, lcd_pixels) > 200);
        std::cout << "PASS: distinct CRT scanlines and LCD grid reach the real classic GPU display after choosing them in Settings\n";

        const auto before_defaults_history = picture_history;
        picture_launch.settings_directory = output_path + "/system-default-profile/config";
        picture_launch.save_directory = output_path + "/system-default-profile/saves";
        picture_launch.save_profile_key = "system-default-profile";
        const auto first_picture_game = picture_launch;
        begin_picture_script();
        tap(kButtonTriangle); // Mapped Settings opens the system scope.
        choose_scaling();
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "PX04-system-defaults";
        tap(kButtonCircle); tap(kButtonCircle);
        show_picture(true);
        assert(picture_history == before_defaults_history && !std::filesystem::exists(picture_launch.save_directory));

        auto second_identity = Nightshade::Systems::ParseKey(picture_launch.game_key).value();
        second_identity.relative = "sibling" + std::filesystem::path(picture_launch.game_path).extension().string();
        picture_launch.game_key = Nightshade::Systems::Key(second_identity);
        picture_launch.game_path = output_path + "/" + second_identity.relative;
        std::filesystem::copy_file(first_picture_game.game_path, picture_launch.game_path);
        begin_picture_script();
        next([&] { check_pixels(true); });
        tap(kButtonTouchPad | kButtonL1);
        tap(kButtonDown); tap(kButtonDown); tap(kButtonDown); tap(kButtonCross);
        show_picture();
        assert(picture_history == before_defaults_history + 1);

        begin_picture_script();
        choose_scaling(); // Override the inherited Integer setting for this game.
        tap(kButtonTriangle); tap(kButtonUp); // Reset only the system scope.
        tap(kButtonCross); tap(kButtonCross);
        tap(kButtonCircle); tap(kButtonCircle);
        show_picture(true);
        assert(picture_history == before_defaults_history + 1);
        Nightshade::Systems::NativeHost inspect_host;
        Nightshade::Retro::Session inspect(inspect_host);
        assert(inspect.InspectOptions(api, first_picture_game));
        assert(!inspect.IntegerScaling() && inspect.Options().back().inherits_system_default);
        assert(inspect.InspectOptions(api, picture_launch));
        assert(!inspect.IntegerScaling() && !inspect.Options().back().inherits_system_default);
        std::cout << "PASS: System defaults menu, inherited integer pixels on a second game, and factory reset preserving the override\n";

        auto controls_launch = launch;
        controls_launch.settings_directory = output_path + "/controls-profile/config";
        controls_launch.save_directory = output_path + "/controls-profile/saves";
        const auto show_controls = [&](const Eden::Preferences& prefs = {}) {
            poll_count = swaps = 0;
            const auto result = Nightshade::Systems::RunPresentedSession(game, controls_launch, argv[1], prefs, [] { return true; });
            if (!result.empty()) std::cerr << result << '\n';
            assert(result.empty());
        };
        const auto assert_a_on = [&](std::uint32_t button, std::uint8_t expected) {
            scripted_buttons.insert(scripted_buttons.end(), 4, button);
            scripted_actions[static_cast<unsigned>(scripted_buttons.size())] = [&, expected] {
                const auto* ram = static_cast<const std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
                assert(ram && ram[2] == expected); // DiagnosticNES() exposes the in-ROM controller reading.
            };
            scripted_buttons.push_back(0);
        };
        const auto open_mapping = [&] { tap(kButtonTouchPad | kButtonL1); tap(kButtonTriangle); };
        const auto resume_from_mapping = [&] { tap(kButtonCircle); tap(kButtonCircle); };
        const auto save_and_return = [&] {
            tap(kButtonTouchPad | kButtonL1);
            tap(kButtonDown); tap(kButtonDown); tap(kButtonDown); tap(kButtonCross);
        };
        std::filesystem::path map_config, map_pending;
        const auto read_mapping = [&] {
            std::ifstream input(map_config);
            nlohmann::json document;
            input >> document;
            return document;
        };
        begin_picture_script();
        assert_a_on(kButtonCross, 0);
        assert_a_on(kButtonCircle, 1);
        open_mapping();
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "CT00-profile-mapping";
        tap(kButtonLeft); // A moves from Circle to Cross, and B moves to Circle.
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "CT01-live-mapping";
        next([&] {
            for (const auto& entry : std::filesystem::directory_iterator(controls_launch.settings_directory))
                if (entry.path().extension() == ".json") map_config = entry.path();
            assert(!map_config.empty());
            assert(read_mapping()["player_one_mapping"] == (nlohmann::json{{"a", "cross"}, {"b", "circle"}}));
            map_pending = map_config.string() + ".pending";
            std::ofstream guard(map_pending);
            guard << "interrupted mapping write";
        });
        tap(kButtonRight);
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "CT02-mapping-write-rejected";
        next([&] {
            assert(read_mapping()["player_one_mapping"]["a"] == "cross");
            assert(std::filesystem::remove(map_pending));
        });
        resume_from_mapping();
        assert_a_on(kButtonCross, 1);
        assert_a_on(kButtonCircle, 0);
        save_and_return();
        show_controls();

        begin_picture_script();
        assert_a_on(kButtonCross, 1); // compatible JSON reloaded in a fresh emulation session
        open_mapping();
        tap(kButtonSquare);
        next([&] { assert(!read_mapping().contains("player_one_mapping")); });
        resume_from_mapping();
        assert_a_on(kButtonCross, 0);
        assert_a_on(kButtonCircle, 1);
        save_and_return();
        show_controls();

        auto malformed = read_mapping();
        malformed["player_one_mapping"] = {{"a", "cross"}};
        malformed["values"] = {{"fceumm_nospritelimit", "enabled"}, {"nightshade_picture_scale", "integer"}};
        { std::ofstream file(map_config); file << malformed.dump(); assert(file.good()); }
        begin_picture_script();
        assert_a_on(kButtonCross, 0);
        assert_a_on(kButtonCircle, 1);
        open_mapping();
        tap(kButtonDown);
        scripted_captures[static_cast<unsigned>(scripted_buttons.size())] = "CT03-invalid-mapping-profile-fallback";
        tap(kButtonSquare);
        next([&] {
            const auto repaired = read_mapping();
            assert(!repaired.contains("player_one_mapping") && repaired.at("values") == malformed.at("values"));
        });
        resume_from_mapping();
        save_and_return();
        Eden::Preferences accessible;
        accessible.high_contrast = accessible.large_text = accessible.reduce_motion = true;
        show_controls(accessible);
        std::cout << "PASS: classic live pause remapping, durable failed-write rollback, relaunch, profile reset and malformed mapping repair\n";
    }
#endif
#ifdef NIGHTSHADE_CORE_FCEUMM
    if (game.system == Nightshade::Systems::System::nes) {
        using namespace ps5::pad;
        using namespace Nightshade;
        // Extend the original cartridge with a vblank counter in work RAM.
        auto program = Retro::Test::DiagnosticNES();
        constexpr std::uint8_t tail[]{0xad, 0x16, 0x40, 0x29, 1, 0x85, 2, 0x8d, 1, 0x60, 0x4c};
        const auto end = program.begin() + 16 + 0x100;
        auto jump = std::search(program.begin() + 16, end, std::begin(tail), std::end(tail));
        assert(jump != end);
        jump += sizeof(tail);
        const std::uint8_t loop[]{0xa9, 0x80, 0x8d, 0, 0x20, 0x4c, jump[0], jump[1]};
        const std::uint8_t interrupt[]{0xe6, 0x10, 0x40}; // INC $10; RTI
        std::copy(std::begin(loop), std::end(loop), program.begin() + 16 + 0x110);
        std::copy(std::begin(interrupt), std::end(interrupt), program.begin() + 16 + 0x100);
        jump[0] = 0x10; jump[1] = 0x81;
        program[16 + 0x3ffa] = 0; program[16 + 0x3ffb] = 0x81;

        auto timed = launch;
        const auto api = Systems::CoreApi(timed.core_id);
        timed.game_path = output_path + "/playback.nes";
        auto identity = Systems::ParseKey(timed.game_key).value();
        identity.relative = "playback.nes";
        timed.game_key = Systems::Key(identity);
        timed.settings_directory = output_path + "/playback/config";
        timed.save_directory = output_path + "/playback/saves";
        std::ofstream(timed.game_path, std::ios::binary).write(reinterpret_cast<const char*>(program.data()), program.size());
        Systems::NativeHost inspector;
        Retro::Session options(inspector);
        assert(options.InspectOptions(api, timed) && options.SaveOption("nightshade_time_controls", "on"));
        Eden::Preferences tuned;
        tuned.mapping = Eden::Assign(tuned.mapping, Eden::game_a, Eden::pad_r2);

        poll_count = swaps = 0;
        scripted_buttons.assign(100, 0);
        scripted_actions.clear();
        scripted_touches.clear();
        const auto hold = [&](unsigned first, unsigned last, std::uint32_t buttons) {
            std::fill(scripted_buttons.begin() + first - 1, scripted_buttons.begin() + last, buttons);
        };
        const auto ram = [&] {
            return static_cast<const std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        };
        std::uint8_t frame = 0;
        auto timestamp = Systems::Clock::now();
        scripted_actions[40] = [&] { frame = ram()[0x10]; };
        scripted_actions[48] = [&] {
            assert(std::uint8_t(ram()[0x10] - frame) == 8);
            frame = ram()[0x10];
        };
        hold(48, 55, kButtonTouchPad | kButtonR2);
        hold(56, 57, kButtonR2);
        scripted_actions[56] = [&] { assert(std::uint8_t(ram()[0x10] - frame) == 16 && ram()[2] == 0); };
        scripted_actions[58] = [&] { assert(ram()[2] == 0); };
        hold(59, 61, kButtonR2);
        scripted_actions[62] = [&] { assert(ram()[2] == 1); };
        hold(63, 70, kButtonTouchPad | kButtonL2);
        scripted_actions[63] = [&] { frame = ram()[0x10]; timestamp = Systems::Clock::now(); };
        scripted_actions[71] = [&] {
            assert(std::uint8_t(ram()[0x10] - frame) == 8);
            assert(Systems::Clock::now() - timestamp >= std::chrono::milliseconds(240));
        };
        hold(72, 75, kButtonTouchPad | kButtonLeft);
        scripted_actions[72] = [&] { frame = ram()[0x10]; };
        scripted_actions[76] = [&] { assert(std::uint8_t(frame - ram()[0x10]) >= 12); };
        hold(78, 78, kButtonTouchPad | kButtonL1 | kButtonR2);
        hold(79, 83, kButtonTouchPad | kButtonR2);
        scripted_actions[79] = [&] { frame = ram()[0x10]; };
        scripted_actions[84] = [&] { assert(ram()[0x10] == frame); };
        hold(85, 85, kButtonCircle);
        scripted_actions[89] = [&] { assert(std::uint8_t(ram()[0x10] - frame) == 3); };
        hold(91, 91, kButtonTouchPad | kButtonL1);
        hold(93, 93, kButtonDown); hold(95, 95, kButtonDown); hold(97, 97, kButtonDown);
        hold(99, 99, kButtonCross);
        scripted_captures = {{52, "TC01-fast-forward"}, {66, "TC02-slow-motion"}, {74, "TC03-rewind"}};
        const auto message = Systems::RunPresentedSession(game, timed, argv[1], tuned, [] { return true; });
        if (!message.empty()) std::cerr << message << '\n';
        assert(message.empty() && poll_count == 99);
        std::cout << "PASS: FCEUmm held speed and rewind, exact forward frame counts, slow-motion pacing and pause priority\n";
    }
#endif
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    {
        using namespace ps5::pad;
        namespace fs = std::filesystem;
        auto achievement_launch = launch;
        achievement_launch.settings_directory = output_path + "/achievements/config";
        achievement_launch.save_directory = output_path + "/achievements/cancelled/saves";
        std::optional<Nightshade::Compatibility::Draft> report;
        const auto play_settings = [&] {
            poll_count = swaps = 0;
            const auto error = Nightshade::Systems::RunPresentedSession(game, achievement_launch, argv[1], Eden::Preferences{},
                [] { ++remembered; return true; }, true, &report);
            if (!error.empty()) std::cerr << error << '\n';
            assert(error.empty());
        };
        const auto prior = remembered;
        scripted_actions.clear(); scripted_captures.clear(); scripted_touches.clear();
        scripted_buttons = {0, 0, kButtonR3, 0, kButtonCircle, 0, kButtonCircle, 0};
        play_settings();
        assert(achievement_fields == 0 && !softcore_requests && !hardcore_requests && remembered == prior && !report);
        assert(!fs::exists(achievement_launch.save_directory));

        for (const bool hardcore : {false, true}) {
            achievement_launch.save_directory = output_path + (hardcore ? "/achievements/hardcore/saves" : "/achievements/softcore/saves");
            scripted_buttons.assign(96, 0);
            scripted_actions.clear();
            const auto press = [&](unsigned frame, std::uint32_t button) { scripted_buttons.at(frame - 1) = button; };
            press(3, kButtonR3);
            if (hardcore) press(5, kButtonRight);
            press(9, kButtonCross);
            for (unsigned frame = 48; frame <= 52; ++frame) press(frame, kButtonCircle);
            scripted_actions[65] = [&] {
                assert(remembered == prior + (hardcore ? 2 : 1));
                assert(softcore_requests == 1 && hardcore_requests == unsigned(hardcore));
                assert(achievement_awards == (hardcore ? 2u : 1u));
            };
            press(70, kButtonTouchPad | kButtonL1);
            press(72, kButtonDown);
            press(74, kButtonCross);
            if (!hardcore) {
                press(76, kButtonDown);
                press(78, kButtonDown);
                press(80, kButtonCross);
            }
            scripted_captures = {{4, hardcore ? "RA03-hardcore-mode" : "RA01-softcore-mode"},
                                 {71, hardcore ? "RA04-hardcore-menu" : "RA02-softcore-menu"}};
            play_settings();
            assert(report && report->system == game.system &&
                   report->content.kind == Nightshade::Compatibility::ContentKind::game_bytes);
            const auto payload = Nightshade::Compatibility::Encode(*report, "01.500.000", Nightshade::Compatibility::Outcome::played);
            assert(!payload.empty() && payload.find(achievement_launch.save_profile_key) == std::string::npos &&
                   payload.find(achievement_launch.game_path) == std::string::npos);
            assert(poll_count == (hardcore ? 74 : 80));
            bool found_state = false;
            for (const auto& entry : fs::directory_iterator(achievement_launch.save_directory)) {
                if (entry.path().extension() != ".state0") continue;
                std::ifstream state(entry.path(), std::ios::binary);
                std::array<char, 8> header{};
                assert(state.read(header.data(), header.size()) && std::string_view(header.data(), header.size()) == "NSSTATE2");
                found_state = true;
            }
            assert(found_state == !hardcore);
        }
        assert(achievement_fields == 4);
        std::cout << "PASS: prelaunch achievement consent, masked keyboard, local award exchange, Softcore state and Hardcore gating\n";
    }
#endif
    std::cout << "PASS: real core, rendered gameplay/pause, stereo output, state save/restore, repeat session, failed-save retry, return to library\n";
}
