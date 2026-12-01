// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "phone_store.h"
#include "../update_check/self_update_sha256.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <semaphore>
#include <string_view>
#include <sys/resource.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {
std::atomic<bool> watch_verification{false};
std::atomic<unsigned> verification_blocks{0};
std::binary_semaphore verification_started{0};
std::binary_semaphore verify_next_block{0};
}

// Pause at the first digest block to cancel a real Finish without a timing race.
extern "C" void phone_store_check_sha256_add(self_update_sha256*, const void*, std::size_t);
extern "C" void self_update_sha256_add(self_update_sha256* hash, const void* data, std::size_t size) {
    if (watch_verification.load() && verification_blocks.fetch_add(1) == 0) {
        verification_started.release();
        verify_next_block.acquire();
    }
    phone_store_check_sha256_add(hash, data, size);
}

namespace {
namespace fs = std::filesystem;
using namespace Nightshade::PhoneTransfer;
constexpr char kAbc[] = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
constexpr std::array<std::uint8_t, 3> abc{'a', 'b', 'c'};

void Check(Result result, int code, std::uint64_t offset = 0, bool complete = false) {
    if (result.status != code || result.offset != offset || result.complete != complete) {
        std::cerr << "Expected " << code << " at " << offset << ", got " << result.status
                  << " at " << result.offset << " with " << result.message << '\n';
        assert(false);
    }
}
std::string Digest(std::span<const std::uint8_t> data) {
    self_update_sha256 context{};
    self_update_sha256_start(&context);
    self_update_sha256_add(&context, data.data(), data.size());
    std::array<std::uint8_t, 32> bytes{};
    std::array<char, 65> text{};
    self_update_sha256_finish(&context, bytes.data());
    self_update_sha256_hex(bytes.data(), text.data());
    return text.data();
}
void Write(const fs::path& path, std::string_view data) {
    std::ofstream file(path, std::ios::binary);
    file.write(data.data(), data.size());
    assert(file.good());
}
std::vector<std::uint8_t> Read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    assert(file.good());
    return {std::istreambuf_iterator<char>(file), {}};
}
template<class Operation>
void InChild(Operation operation) {
    const auto child = ::fork();
    assert(child >= 0);
    if (child == 0) {
        operation();
        ::_exit(0);
    }
    int status = 0;
    assert(::waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
}
} // namespace

int main(int argc, char** argv) {
    assert(argc == 2);
    const fs::path root = fs::canonical(argv[1]);
    const auto stage = root / ".nightshade-upload";
    const auto id = [](char digit) { return std::string(32, digit); };
    Store store(root.string());
    Check(store.Status(id('1')), 404);
    Check(store.Append(id('1'), 0, abc), 404);
    Check(store.Finish(id('1')), 404);
    assert(!fs::exists(stage));

    constexpr std::size_t max_chunk = 1u << 20;
    std::vector<std::uint8_t> game(max_chunk + 4);
    for (std::size_t i = 0; i < game.size(); ++i) game[i] = static_cast<std::uint8_t>(i ^ (i >> 11));
    const auto sha = Digest(game);
    InChild([&] {
        Store original(root.string());
        Check(original.Begin(id('1'), "Long Game.nes", game.size(), sha), 200);
        Check(original.Append(id('1'), 0, std::span(game).first(max_chunk)), 200, max_chunk);
    });
    auto upper = sha;
    for (char& digit : upper) if (digit >= 'a' && digit <= 'f') digit -= 'a' - 'A';
    Check(store.Status(id('1')), 200, max_chunk);
    Check(store.Begin(id('1'), "Long Game.nes", game.size(), upper), 200, max_chunk);
    Check(store.Begin(id('1'), "Different.nes", game.size(), sha), 409);
    Check(store.Append(id('1'), 0, abc), 409, max_chunk);
    Check(store.Append(id('1'), max_chunk + 1, abc), 409, max_chunk);
    Check(store.Append(id('1'), max_chunk, std::span(game).first(5)), 400, max_chunk);
    Check(store.Append(id('1'), max_chunk, game), 400);
    Check(store.Finish(id('1')), 409, max_chunk);
    assert(!fs::exists(root / "Long Game.nes"));
    Check(store.Append(id('1'), max_chunk, std::span(game).last(4)), 200, game.size());
    Check(store.Finish(id('1')), 200, game.size(), true);
    Check(store.Status(id('1')), 200, game.size(), true);
    Check(store.Begin(id('1'), "Long Game.nes", game.size(), sha), 200, game.size(), true);
    Check(store.Append(id('1'), max_chunk, abc), 409, game.size(), true);
    Check(store.Finish(id('1')), 200, game.size(), true);
    assert(!fs::exists(stage / (id('1') + ".part")) && Read(root / "Long Game.nes") == game);
    std::cout << "PASS: process-restart resume, exact offsets, chunk bounds, duplicate retries and verified delivery\n";

    Check(store.Begin(id('2'), "Collision.nes", abc.size(), kAbc), 200);
    Check(store.Append(id('2'), 0, abc), 200, abc.size());
    Write(root / "Collision.nes", "owned");
    const auto owned = Read(root / "Collision.nes");
    Check(store.Finish(id('2')), 409, abc.size());
    Check(store.Begin(id('3'), "Collision.nes", abc.size(), kAbc), 409);
    assert(Read(root / "Collision.nes") == owned);
    assert(Read(stage / (id('2') + ".part")) == std::vector<std::uint8_t>(abc.begin(), abc.end()));

    Check(store.Begin(id('4'), "Bad Hash.nes", abc.size(), kAbc), 200);
    constexpr std::array<std::uint8_t, 3> wrong{'x', 'y', 'z'};
    Check(store.Append(id('4'), 0, wrong), 200, wrong.size());
    Check(store.Finish(id('4')), 422, wrong.size());
    Check(store.Status(id('4')), 200, wrong.size());
    assert(!fs::exists(root / "Bad Hash.nes"));
    std::cout << "PASS: competing destinations and wrong SHA-256 retain staged data and existing files\n";

    Check(store.Begin(id('5'), "Linked Before Exit.nes", abc.size(), kAbc), 200);
    Check(store.Append(id('5'), 0, abc), 200, abc.size());
    const auto interrupted = stage / (id('5') + ".part");
    InChild([&] { fs::create_hard_link(interrupted, root / "Linked Before Exit.nes"); });
    Check(store.Status(id('5')), 200, abc.size(), true);
    Check(store.Finish(id('5')), 200, abc.size(), true);
    assert(!fs::exists(interrupted) && Read(root / "Linked Before Exit.nes") == std::vector<std::uint8_t>(abc.begin(), abc.end()));
    std::cout << "PASS: restart recovery after atomic delivery and before the completion receipt\n";

    for (const auto* name : {"../Outside.nes", "sub/Game.nes", "sub\\Game.nes", ".hidden.nes", "bad\nname.nes", "bad.nes. "})
        Check(store.Begin(id('6'), name, abc.size(), kAbc), 400);
    Check(store.Begin("short", "Game.nes", abc.size(), kAbc), 400);
    Check(store.Finish("../outside"), 400);
    Check(store.Begin(id('6'), std::string(256, 'a'), abc.size(), kAbc), 400);
    Check(store.Begin(id('6'), "Game.nes", 0, kAbc), 400);
    Check(store.Begin(id('6'), "Game.nes", abc.size(), std::string(64, 'x')), 400);
    fs::create_symlink(root / "Collision.nes", root / "Link.nes");
    Check(store.Begin(id('6'), "Link.nes", abc.size(), kAbc), 409);
    Check(store.Begin(id('6'), "Guarded.nes", abc.size(), kAbc), 200);
    fs::create_symlink(root / "Collision.nes", stage / (id('6') + ".part"));
    Check(store.Append(id('6'), 0, abc), 500);
    assert(Read(root / "Collision.nes") == owned && fs::is_symlink(stage / (id('6') + ".part")));
    Check(store.Begin(id('7'), "Hard Link.nes", owned.size(), kAbc), 200);
    fs::create_hard_link(root / "Collision.nes", stage / (id('7') + ".part"));
    Check(store.Append(id('7'), 0, abc), 409, owned.size());
    assert(Read(root / "Collision.nes") == owned);
    fs::create_directories(root / "root-check");
    fs::create_directory_symlink(root, root / "root-check/root-link");
    Check(Store((root / "root-check/root-link").string()).Begin(id('7'), "Guard.nes", abc.size(), kAbc), 500);
    fs::create_directory_symlink(stage, root / "root-check/.nightshade-upload");
    Check(Store((root / "root-check").string()).Begin(id('7'), "Guard.nes", abc.size(), kAbc), 500);
    std::cout << "PASS: invalid names and IDs, destination/staging symlinks, unsafe hard links and safe root walking\n";

    Check(store.Begin(id('8'), "Retry Write.nes", abc.size(), kAbc), 200);
    InChild([&] {
        std::signal(SIGXFSZ, SIG_IGN);
        const rlimit limit{2, 2};
        assert(::setrlimit(RLIMIT_FSIZE, &limit) == 0);
        Store writer(root.string());
        Check(writer.Append(id('8'), 0, abc), 507);
    });
    Check(store.Status(id('8')), 200);
    Check(store.Append(id('8'), 0, abc), 200, abc.size());
    Check(store.Finish(id('8')), 200, abc.size(), true);
    std::cout << "PASS: partial-write storage failure rolls back to the acknowledged offset and resumes\n";

    Store cancelled(root.string());
    Check(cancelled.Begin(id('9'), "Resume After Stop.nes", abc.size(), kAbc), 200);
    Check(cancelled.Append(id('9'), 0, std::span(abc).first(1)), 200, 1);
    cancelled.Cancel();
    Check(cancelled.Begin(id('a'), "After Stop.nes", abc.size(), kAbc), 409);
    Check(cancelled.Append(id('9'), 1, std::span(abc).subspan(1)), 409);
    Check(cancelled.Finish(id('9')), 409);
    Check(cancelled.Status(id('9')), 200, 1);
    Check(store.Append(id('9'), 1, std::span(abc).subspan(1)), 200, abc.size());
    Check(store.Finish(id('9')), 200, abc.size(), true);
    assert(!fs::exists(stage / (id('a') + ".receipt")));

    Store verifying(root.string());
    Check(verifying.Begin(id('b'), "Stop During Verification.nes", game.size(), sha), 200);
    Check(verifying.Append(id('b'), 0, std::span(game).first(max_chunk)), 200, max_chunk);
    Check(verifying.Append(id('b'), max_chunk, std::span(game).last(4)), 200, game.size());
    watch_verification.store(true);
    Result interrupted_verification{};
    std::thread finish([&] { interrupted_verification = verifying.Finish(id('b')); });
    assert(verification_started.try_acquire_for(std::chrono::seconds{3}));
    verifying.Cancel();
    verify_next_block.release();
    finish.join();
    watch_verification.store(false);
    Check(interrupted_verification, 409, game.size());
    assert(verification_blocks.load() == 1);
    assert(!fs::exists(root / "Stop During Verification.nes"));
    Check(store.Status(id('b')), 200, game.size());
    Check(store.Finish(id('b')), 200, game.size(), true);
    assert(Read(root / "Stop During Verification.nes") == game);
    std::cout << "PASS: stop interrupts active verification and preserves accepted bytes across receiver restart\n";
}
