// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "release_transaction.hpp"

#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {
unsigned stop_at = 0, checkpoint = 0;
}

namespace Nightshade::ReleaseTransaction {
void release_transaction_test_checkpoint() {
    if (++checkpoint == stop_at) std::_Exit(77);
}
}

namespace {
using namespace Nightshade::ReleaseTransaction;

void write(const fs::path& file, const char* text) {
    fs::create_directories(file.parent_path());
    std::ofstream output(file);
    assert(output << text);
    output.close();
    assert(output);
}

std::string read(const fs::path& file) {
    std::ifstream input(file);
    assert(input);
    return {std::istreambuf_iterator<char>(input), {}};
}

struct Open {
    int file;
    explicit Open(const fs::path& dir) : file(open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW)) {
        assert(file >= 0);
    }
    ~Open() { close(file); }
    Open(const Open&) = delete;
    Open& operator=(const Open&) = delete;
};

struct Fixture {
    fs::path target, store;
    Fixture(const fs::path& base) : target(base / "game"), store(base / "store") {
        write(target / "bin", "old executable");
        write(target / "resources" / "nested" / "art", "old art");
        write(target / "resources" / "old-only", "old resource");
        write(target / "settings" / "profile", "owned by player");
        write(store / "staged" / "bin", "new executable");
        write(store / "staged" / "resources" / "nested" / "art", "new art");
        write(store / "staged" / "addon", "new managed file");
    }
    Result install() const {
        const Open app(target), storage(store);
        return Install(app.file, storage.file, "01.000.000", "02.000.000");
    }
    Result rollback(std::string_view expected = "02.000.000") const {
        const Open app(target), storage(store);
        return Rollback(app.file, storage.file, expected);
    }
    Result recover() const {
        const Open app(target), storage(store);
        return Recover(app.file, storage.file);
    }
    void verify(bool new_version) const {
        assert(read(target / "settings" / "profile") == "owned by player");
        assert(read(target / "bin") == (new_version ? "new executable" : "old executable"));
        assert(read(target / "resources" / "nested" / "art") == (new_version ? "new art" : "old art"));
        assert(fs::exists(target / "addon") == new_version);
        assert(fs::exists(target / "resources" / "old-only") != new_version);
        if (new_version) assert(read(target / "addon") == "new managed file");
        else assert(read(target / "resources" / "old-only") == "old resource");
    }
    void settled() const {
        for (const auto* name : {"preparing", "pending", "committed", "retired", "clearing"})
            assert(!fs::exists(store / name));
    }
};

template<typename Action>
bool crash_after(unsigned at, Action action) {
    const auto child = fork();
    assert(child >= 0);
    if (child == 0) {
        stop_at = at;
        checkpoint = 0;
        std::_Exit(action() == Result::complete ? 0 : 1);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status) && (WEXITSTATUS(status) == 77 || WEXITSTATUS(status) == 0));
    return WEXITSTATUS(status) == 77;
}

} // namespace

int main(int argc, char** argv) {
    assert(argc == 2);
    const fs::path scratch = argv[1];
    {
        const Fixture example(scratch / "simple");
        assert(example.rollback() == Result::unavailable);
        assert(example.install() == Result::complete);
        example.verify(true);
        assert(read(example.store / "previous" / "saved" / "bin") == "old executable");
        assert(read(example.store / "previous" / "release").find("01.000.000\n02.000.000\n") != std::string::npos);
        const Open app(example.target), storage(example.store);
        assert(Install(app.file, storage.file, "02.000.000", "01.000.000") == Result::unavailable);
        assert(Install(app.file, storage.file, "02.000.000", "02.000.000") == Result::unavailable);
        assert(Install(app.file, storage.file, "02.000.000", "2.0.0") == Result::unavailable);
        assert(example.rollback("03.000.000") == Result::unavailable);
        example.verify(true);
        assert(example.rollback() == Result::complete);
        example.verify(false);
        assert(example.rollback("01.000.000") == Result::complete);
        example.verify(true);
        example.settled();
    }
    // Each exit follows a real rename and directory sync in the implementation.
    // The committed marker follows the five entry moves.
    unsigned install_interruptions = 0, rollback_interruptions = 0;
    for (unsigned at = 1; at <= 12; ++at) {
        const Fixture example(scratch / ("install-" + std::to_string(at)));
        if (!crash_after(at, [&] { return example.install(); })) break;
        ++install_interruptions;
        for (int retry = 0; retry < 2; ++retry) assert(example.recover() == Result::complete);
        example.verify(at >= 7);
        if (at < 7) assert(read(example.store / "staged" / "bin") == "new executable");
        example.settled();
    }
    assert(install_interruptions == 8);
    for (unsigned at = 1; at <= 12; ++at) {
        const Fixture example(scratch / ("rollback-" + std::to_string(at)));
        assert(example.install() == Result::complete);
        if (!crash_after(at, [&] { return example.rollback(); })) break;
        ++rollback_interruptions;
        for (int retry = 0; retry < 2; ++retry) assert(example.recover() == Result::complete);
        example.verify(at < 7);
        example.settled();
    }
    assert(rollback_interruptions == 9);

    unsigned recovery_interruptions = 0;
    for (unsigned at = 1; at <= 8; ++at) {
        const Fixture example(scratch / ("recover-" + std::to_string(at)));
        assert(crash_after(6, [&] { return example.install(); }));
        if (!crash_after(at, [&] { return example.recover(); })) break;
        ++recovery_interruptions;
        assert(example.recover() == Result::complete);
        example.verify(false);
        example.settled();
    }
    assert(recovery_interruptions == 6);
    {
        const Fixture example(scratch / "live-changed");
        assert(example.install() == Result::complete);
        write(example.target / "addon", "player edited this");
        assert(example.rollback() == Result::changed);
        assert(read(example.target / "addon") == "player edited this");
        assert(read(example.target / "bin") == "new executable");
        example.settled();
    }
    {
        const Fixture example(scratch / "saved-changed");
        assert(example.install() == Result::complete);
        write(example.store / "previous" / "saved" / "resources" / "nested" / "art", "modified backup");
        assert(example.rollback() == Result::changed);
        example.verify(true);
        example.settled();
    }
    {
        const Fixture example(scratch / "foreign-path");
        assert(example.install() == Result::complete);
        const Fixture unrelated(scratch / "unrelated");
        const Open app(unrelated.target), storage(example.store);
        assert(Rollback(app.file, storage.file, "02.000.000") == Result::unavailable);
        unrelated.verify(false);
        example.verify(true);
    }
    {
        const Fixture example(scratch / "linked-staging");
        const auto source = example.target / "settings" / "profile";
        const auto destination = example.store / "staged" / "resources" / "link";
        fs::create_symlink(source, destination);
        assert(example.install() == Result::changed);
        fs::remove(destination);
        fs::create_hard_link(source, destination);
        assert(example.install() == Result::changed);
        example.verify(false);
        example.settled();
    }
    {
        const Fixture example(scratch / "previous-preserved");
        assert(example.install() == Result::complete);
        write(example.store / "staged" / "bin", "latest executable");
        write(example.store / "staged" / "addon", "latest addon");
        assert(crash_after(4, [&] {
            const Open app(example.target), storage(example.store);
            return Install(app.file, storage.file, "02.000.000", "03.000.000");
        }));
        assert(example.recover() == Result::complete);
        example.verify(true);
        assert(example.rollback() == Result::complete);
        example.verify(false);
    }
    {
        const Fixture example(scratch / "reserved-file");
        write(example.store / "preparing", "retain unexpected file");
        assert(example.install() == Result::recovery_required);
        assert(read(example.store / "preparing") == "retain unexpected file");
        example.verify(false);
    }
    {
        const Fixture example(scratch / "store-permissions");
        assert(chmod(example.store.c_str(), 0777) == 0);
        assert(example.install() == Result::unavailable);
        example.verify(false);
        example.settled();
    }
    {
        const Fixture example(scratch / "busy");
        assert(example.install() == Result::complete);
        const int lock = open((example.store / "lock").c_str(), O_RDWR | O_NOFOLLOW);
        assert(lock >= 0 && flock(lock, LOCK_EX | LOCK_NB) == 0);
        assert(example.rollback() == Result::busy);
        assert(close(lock) == 0);
        const Open app(example.target);
        assert(flock(app.file, LOCK_EX | LOCK_NB) == 0);
        assert(example.rollback() == Result::busy);
        assert(flock(app.file, LOCK_UN) == 0);
        example.verify(true);
        assert(example.rollback() == Result::complete);
        example.verify(false);
    }

    std::cout << "PASS: release manifests, scoped rollback, " << install_interruptions << " interrupted updates, "
              << rollback_interruptions << " interrupted rollbacks, and " << recovery_interruptions
              << " interrupted recoveries; changed-file, link, wrong-target and concurrent update rejection\n";
}
