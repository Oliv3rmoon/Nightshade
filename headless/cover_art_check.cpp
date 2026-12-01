// SPDX-License-Identifier: GPL-3.0-or-later
#include "cover_art.h"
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
    std::puts("cover art: PNG/JPEG/TGA, bounded decode, cancellation, persistent copy, aspect/alpha, atomic failure, retry and automatic restore PASS");
}
