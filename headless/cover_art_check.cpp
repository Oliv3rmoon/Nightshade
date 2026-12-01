// SPDX-License-Identifier: GPL-3.0-or-later
#include "cover_art.h"
#include "automatic_covers.h"
#include <cassert>
#include <fstream>
#include <sys/wait.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

namespace fs = std::filesystem;
using namespace Nightshade::CoverArt;
static std::vector<std::uint8_t> bytes(const std::string& file) {
    std::vector<std::uint8_t> result;
    assert(Read(file, 32u << 20, result));
    return result;
}
static void put(const std::string& file, const std::string& text) {
    std::ofstream out(file, std::ios::binary); out << text; assert(out.good());
}
namespace {
std::vector<std::uint8_t> response_bytes;
std::string request_suffix;
std::atomic<int> transfers = 0;
enum class Response { normal, oversized, corrupt, cancelled, sequenced };
Response response = Response::normal;
std::atomic<bool> transfer_cancelled = false;
std::atomic<bool> release_first_cover = false;
std::mutex cover_sequence_lock;
std::vector<std::string> cover_sequence;
}

extern "C" int remote_http_run(const remote_http_request* request, remote_http_result* result) {
    if (response == Response::sequenced) {
        assert(std::string_view(request->url).starts_with("https://covers.example/v1/covers/"));
        bool first;
        {
            const std::lock_guard lock(cover_sequence_lock);
            first = cover_sequence.empty();
            cover_sequence.emplace_back(request->url);
        }
        if (first) {
            while (!release_first_cover && !request->stop(request->user))
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    } else assert(request->url == "https://covers.example" + request_suffix);
    assert(request->https_only && request->no_redirects && request->timeout_ms > 0);
    assert(!request->authorization && !request->body && !request->idempotency_key);
    assert(request->stop && request->begin && request->sink);
    result->status = 200;
    const auto size = response == Response::oversized ?
        Nightshade::AutomaticCovers::kMaxResponse + 1 : response_bytes.size();
    const bool begin = request->begin(request->user, result->status, size);
    ++transfers;
    if (response == Response::oversized) { assert(!begin); return -1; }
    assert(begin);
    if (response == Response::cancelled) {
        while (!request->stop(request->user)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        transfer_cancelled = true;
        return -1;
    }
    if (response == Response::corrupt) {
        const std::array<std::uint8_t, 8> invalid{};
        return request->sink(request->user, invalid.data(), invalid.size()) ? 0 : -1;
    }
    return request->sink(request->user, response_bytes.data(), response_bytes.size()) ? 0 : -1;
}

static void check_automatic(const std::string& base, const std::string& png,
                            const std::vector<std::uint8_t>& original) {
    using namespace Nightshade::AutomaticCovers;
    using Nightshade::Systems::System;
    const auto cover_store = base + "/downloaded";
    const auto first = base + "/original title.gb", second = base + "/renamed title.gb";
    put(first, "Original diagnostic cartridge bytes");
    fs::copy_file(first, second);
    auto a = DescribeMedia(System::gb, first);
    const auto b = DescribeMedia(System::gb, second);
    assert(a && b);
    const auto digest = Hash(bytes(first));
    std::atomic<bool> stop = false;
    assert(Identity(*a, stop) == "gb/file-sha256/" + digest);
    assert(Identity(*a, stop) == Identity(*b, stop));
    assert(!DescribeMedia(System::gb, base + "/link.png"));
    assert(!DescribeMedia(System::switch1, first));
    for (const auto name : {"tracks.cue", "tracks.GDI", "tracks.mds", "list.m3u"}) {
        put(base + "/" + name, "descriptor data");
        assert(!DescribeMedia(System::ps1, base + "/" + name));
    }
    const auto wait_for = [](const auto& predicate) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!predicate()) {
            assert(std::chrono::steady_clock::now() < until);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    };

    response_bytes = original;
    {
        Worker disabled{"http://covers.example", cover_store};
        assert(!disabled.Enabled() && disabled.Remember("game", *a).empty());
        assert(disabled.Ready("nightshade-cover:game").empty() && transfers == 0);
    }

    std::string path;
    request_suffix = "/v1/covers/gb/file-sha256/" + digest;
    {
        Worker worker{"https://covers.example", cover_store};
        const auto ref = worker.Remember("registered-game-A", *a);
        assert(!ref.empty() && worker.Ready("nightshade-cover:unregistered").empty() && transfers == 0);
        assert(worker.Ready(ref).empty());
        wait_for([&] { path = worker.Ready(ref); return !path.empty(); });
        assert(transfers == 1 && fs::exists(path));
        pe::gfx::Image image;
        assert(pe::gfx::load_cover_image(path, &image) && image.width == 512 && image.height == 512);
        const auto custom = Set(base + "/override", "registered-game-A", png, stop);
        assert(custom.ok && Display(base + "/override", "registered-game-A", path) == custom.selection.path);
    }
    {
        Worker restarted{"https://covers.example", cover_store};
        const auto ref = restarted.Remember("registered-game-B", *b);
        wait_for([&] { return restarted.Ready(ref) == path; });
        assert(transfers == 1);
    }
    put(first, "Changed media with its original filename");
    assert(Identity(*a, stop).empty());
    a = DescribeMedia(System::switch1, first, UINT64_C(0x0123456789abcdef));
    assert(a && Identity(*a, stop) == "switch/title-id/0123456789abcdef");
    request_suffix = "/v1/covers/switch/title-id/0123456789abcdef";
    const auto switch_cache = cover_store + "/cover-" +
        Hash("https://covers.example/switch/title-id/0123456789abcdef") + ".tga";
    for (const auto test : {Response::oversized, Response::corrupt, Response::cancelled}) {
        response = test;
        const int before = transfers.load();
        {
            Worker worker{"https://covers.example", cover_store};
            const auto ref = worker.Remember("switch-file", *a);
            assert(worker.Ready(ref).empty());
            wait_for([&] { return transfers > before; });
        }
        assert(!fs::exists(switch_cache));
    }
    assert(transfer_cancelled);
    response = Response::normal;
    {
        Worker worker{"https://covers.example", cover_store};
        const auto ref = worker.Remember("switch-file", *a);
        wait_for([&] { return worker.Ready(ref) == switch_cache; });
    }
    assert(fs::exists(switch_cache) && bytes(png) == original);

    // The active request can finish. A selected queued card moves ahead of browsing work,
    // including when another selected game needs a place in the full queue.
    response = Response::sequenced;
    {
        Worker worker{"https://covers.example", base + "/priority"};
        const auto a_path = base + "/first.nup", b_path = base + "/selected.nup";
        put(a_path, "First original Switch 2 test input");
        put(b_path, "Selected original Switch 2 test input");
        const auto seed = DescribeMedia(System::switch2, a_path), target = DescribeMedia(System::switch2, b_path);
        assert(seed && target && seed->title_id == 0 && target->title_id == 0);
        const auto seed_url = "https://covers.example/v1/covers/" + Identity(*seed, stop);
        const auto target_url = "https://covers.example/v1/covers/" + Identity(*target, stop);
        assert(seed_url != target_url && target_url.starts_with("https://covers.example/v1/covers/switch2/file-sha256/"));
        const auto seed_ref = worker.Remember("system:switch2:root:first.nup", *seed);
        const auto target_ref = worker.Remember("system:switch2:root:selected.nup", *target);
        assert(worker.Ready(seed_ref).empty());
        wait_for([&] { const std::lock_guard lock(cover_sequence_lock); return cover_sequence.size() == 1; });
        std::string promoted, promoted_url;
        for (int i = 0; i < 16; ++i) {
            const auto file = base + "/background-" + std::to_string(i) + ".gb";
            put(file, "Background cartridge " + std::to_string(i));
            const auto background = DescribeMedia(System::gb, file);
            assert(background);
            const auto ref = worker.Remember(file, *background);
            assert(worker.Ready(ref).empty());
            if (i == 10) {
                promoted = ref;
                promoted_url = "https://covers.example/v1/covers/" + Identity(*background, stop);
            }
        }
        assert(worker.Ready(promoted, true).empty());
        assert(worker.Ready(target_ref, true).empty());
        assert(worker.Ready(seed_ref, true).empty()); // No duplicate lookup for active work.
        release_first_cover = true;
        wait_for([&] { const std::lock_guard lock(cover_sequence_lock); return cover_sequence.size() >= 3; });
        {
            const std::lock_guard lock(cover_sequence_lock);
            assert(cover_sequence[0] == seed_url && cover_sequence[1] == target_url && cover_sequence[2] == promoted_url);
        }
        wait_for([&] { return !worker.Ready(target_ref).empty(); });
        put(b_path, "Changed after the selected cover was ready");
        assert(worker.Ready(target_ref, true).empty() && worker.Ready(target_ref).empty());
    }
    std::puts("automatic covers: default off, on-demand background lookup, stable content identity, HTTPS, cache reuse, size bounds, cancellation and manual precedence PASS");
    std::puts("selected cover: bounded queue priority, no duplicate active request, ID-less Switch 2 and changed-file rejection PASS");
}

int main(int argc, char** argv) {
    assert(argc == 2);
    const std::string base = argv[1], store = base + "/manual", game = "system:gb:usb:Garden.gb";
    fs::create_directories(base);
    std::atomic<bool> stop{false};
    const std::vector<unsigned char> pixels{240,70,30,255, 240,70,30,255, 240,70,30,255,
                                           240,70,30,255, 240,70,30,255, 240,70,30,255};
    const auto png = base + "/cover.PNG", jpg = base + "/cover.jpeg", tga = base + "/cover.tga";
    assert(stbi_write_png(png.c_str(), 3, 2, 4, pixels.data(), 12));
    assert(stbi_write_jpg(jpg.c_str(), 3, 2, 4, pixels.data(), 90));
    assert(stbi_write_tga(tga.c_str(), 3, 2, 4, pixels.data()));
    const auto original = bytes(png);
    pe::gfx::Image image;
    for (const auto& file : {png, jpg, tga}) {
        assert(pe::gfx::load_cover_image(file, &image));
        assert(image.width == 3 && image.height == 2 && image.rgba.size() == 24);
    }
    put(base + "/bad.png", "not an image");
    assert(!pe::gfx::load_cover_image(base + "/bad.png", &image) && image.empty());
    // Ordinary oversized and unsupported inputs must be rejected without blocking the picker.
    fs::copy_file(png, base + "/too-big.png"); fs::resize_file(base + "/too-big.png", (16u << 20) + 1);
    assert(!pe::gfx::load_cover_image(base + "/too-big.png", &image));
    std::vector<unsigned char> wide(9000 * 4, 255);
    assert(stbi_write_png((base + "/too-wide.png").c_str(), 9000, 1, 4, wide.data(), 36000));
    assert(!pe::gfx::load_cover_image(base + "/too-wide.png", &image));
    std::vector<unsigned char> large(4097u * 4096u * 4, 255);
    assert(stbi_write_png((base + "/too-many-pixels.png").c_str(), 4097, 4096, 4, large.data(), 4097 * 4));
    assert(!pe::gfx::load_cover_image(base + "/too-many-pixels.png", &image));
    large.clear(); large.shrink_to_fit();
    fs::create_directory(base + "/directory.png");
    assert(!pe::gfx::load_cover_image(base + "/directory.png", &image));
    assert(::mkfifo((base + "/pipe.png").c_str(), 0600) == 0);
    assert(!pe::gfx::load_cover_image(base + "/pipe.png", &image));
    fs::create_symlink(png, base + "/link.png");
    assert(!pe::gfx::load_cover_image(base + "/link.png", &image));
    stop = true;
    assert(!pe::gfx::load_cover_image(png, &image, &stop));
    assert(!Set(store, game, png, stop).ok && !fs::exists(store));
    stop = false;
    auto first = Set(store, game, png, stop);
    assert(first.ok && first.selection.custom);
    const auto chosen = first.selection.path, index = Index(store, game);
    const auto saved = bytes(chosen), selection = bytes(index);
    assert(bytes(png) == original);
    assert(pe::gfx::load_cover_image(chosen, &image) && image.width == 512 && image.height == 512);
    assert(image.rgba[3] == 0 && image.rgba[(256 * 512 + 256) * 4 + 3] == 255);
    assert(image.rgba[(256 * 512 + 256) * 4] == 240);
    assert(Current(store, game).path == chosen);
    // Reload the selector in a new process, with no process-local state to retain it.
    const auto pid = ::fork();
    assert(pid >= 0);
    if (pid == 0) ::_exit(Current(store, game).path == chosen ? 0 : 1);
    int status = 0; assert(::waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    assert(Display(store, game, "newly-extracted-cover.tga") == chosen);
    // The imported copy remains usable after the source drive disappears.
    fs::rename(png, png + ".unplugged");
    assert(pe::gfx::load_cover_image(Display(store, game, "automatic"), &image));
    fs::rename(png + ".unplugged", png);
    assert(Set(store, game, png, stop).ok && Current(store, game).path == chosen);
    // A stale staging file must fail safely, keep the current image and permit a later retry.
    put(index + ".pending", "owned by another operation");
    assert(!Set(store, game, jpg, stop).ok);
    assert(bytes(chosen) == saved && bytes(index) == selection);
    assert(fs::exists(index + ".pending"));
    fs::remove(index + ".pending");
    assert(!Set(store, game, base + "/bad.png", stop).ok && bytes(index) == selection);
    stop = true;
    assert(!Set(store, game, "", stop).ok && bytes(index) == selection);
    stop = false;
    const auto second = Set(store, game, jpg, stop);
    assert(second.ok && second.selection.path != chosen && !fs::exists(chosen));
    // Identical basenames on another system/root have independent selections.
    const auto other = Set(store, "system:gba:sd:Garden.gb", png, stop);
    assert(other.ok && other.selection.path != second.selection.path);
    assert(Set(store, game, "", stop).ok && !Current(store, game).custom);
    assert(Display(store, game, "automatic") == "automatic");
    assert(fs::exists(other.selection.path) && !fs::exists(second.selection.path));
    assert(bytes(png) == original);
    assert(Set(store, game, png, stop).ok);
    const auto latest = Current(store, game).path;
    fs::remove(latest);
    assert(Display(store, game, "automatic") == "automatic");
    assert(Set(store, game, png, stop).ok && fs::exists(latest));
    // Invalid saved state is left intact for diagnosis, for save and reset alike.
    put(index, "{invalid");
    const auto bad = bytes(index);
    assert(!Set(store, game, jpg, stop).ok && !Set(store, game, "", stop).ok);
    assert(bytes(index) == bad && fs::exists(latest));
    put(index, R"({"schema":"nightshade-cover/1","game":"different game","image":"cover.tga"})");
    assert(!Current(store, game).error.empty() && !Set(store, game, jpg, stop).ok);
    check_automatic(base, png, original);
    std::puts("cover art: PNG/JPEG/TGA, bounded decode, cancellation, persistent copy, aspect/alpha, atomic failure, retry and automatic restore PASS");
}
