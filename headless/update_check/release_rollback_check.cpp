// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "release_rollback.hpp"

#include <cassert>
#include <filesystem>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <openssl/evp.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {
using namespace Nightshade::ReleaseTransaction;
constexpr std::string_view app_title = "PPSA99008";
constexpr std::string_view prior = "01.000.000";
constexpr std::string_view installed = "02.000.000";

void put(const fs::path& file, std::string_view value) {
    fs::create_directories(file.parent_path());
    std::ofstream output(file, std::ios::binary);
    output << value;
    output.close();
    assert(output);
}

std::string read(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    assert(input);
    return {std::istreambuf_iterator<char>(input), {}};
}

struct Open {
    int fd;
    explicit Open(const fs::path& dir) : fd(open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)) {
        assert(fd >= 0);
    }
    ~Open() { close(fd); }
    Open(const Open&) = delete;
    Open& operator=(const Open&) = delete;
};

using Signature = std::array<unsigned char, 64>;

struct Receipt {
    std::string text;
    Signature signature;
    operator SignedManifest() const { return {text, signature}; }
};

class Signer {
public:
    explicit Signer(unsigned char identity) : private_key_(make(identity), EVP_PKEY_free) {
        std::size_t bytes = key.size();
        assert(private_key_ && EVP_PKEY_get_raw_public_key(private_key_.get(), key.data(), &bytes) == 1);
        assert(bytes == key.size());
    }
    Receipt sign(std::string text) const {
        Receipt result{std::move(text), {}};
        std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
        assert(context && EVP_DigestSignInit(context.get(), nullptr, nullptr, nullptr, private_key_.get()) == 1);
        std::size_t bytes = result.signature.size();
        assert(EVP_DigestSign(context.get(), result.signature.data(), &bytes,
                              reinterpret_cast<const unsigned char*>(result.text.data()), result.text.size()) == 1);
        assert(bytes == result.signature.size());
        return result;
    }
    PublisherKey key{};

private:
    static EVP_PKEY* make(unsigned char identity) {
        // A disposable, deterministic key only for synthetic installations.
        PublisherKey seed{};
        seed.front() = identity;
        return EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, nullptr, seed.data(), seed.size());
    }
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> private_key_;
};

struct Fixture {
    fs::path target, store;
    Receipt live, backup;
    explicit Fixture(const fs::path& root, const Signer& signer) : target(root / "Nightshade"), store(root / "store") {
        put(target / "boot", "old boot image");
        put(target / "images" / "case.png", "old picture");
        put(target / "retained", "old-only managed file");
        put(store / "staged" / "boot", "new boot image");
        put(store / "staged" / "images" / "case.png", "new picture");
        put(store / "staged" / "addon", "new resource");
        const Open previous(target), replacement(store / "staged");
        auto previous_manifest = BuildRollbackManifest(previous.fd, app_title, prior);
        auto replacement_manifest = BuildRollbackManifest(replacement.fd, app_title, installed);
        assert(!previous_manifest.empty() && !replacement_manifest.empty());
        assert(BuildRollbackManifest(previous.fd, app_title, prior) == previous_manifest);
        assert(BuildRollbackManifest(previous.fd, "?PSA99008", prior).empty());
        assert(BuildRollbackManifest(previous.fd, app_title, "1.0.0").empty());
        backup = signer.sign(std::move(previous_manifest));
        live = signer.sign(std::move(replacement_manifest));
        put(target / "profiles" / "player", "saved controls");
    }
    void install() const {
        const Open app(target), storage(store);
        assert(Install(app.fd, storage.fd, prior, installed) == Result::complete);
    }
    RollbackOffer check(const PublisherKey& key) const {
        const Open app(target), storage(store);
        return CheckSignedRollback(app.fd, storage.fd, app_title, installed, key, live, backup);
    }
    Result apply(const PublisherKey& key, std::string_view confirmed = prior) const {
        const Open app(target), storage(store);
        return ApplySignedRollback(app.fd, storage.fd, app_title, installed, confirmed, key, live, backup);
    }
    void verify(bool new_release) const {
        assert(read(target / "profiles" / "player") == "saved controls");
        assert(read(target / "boot") == (new_release ? "new boot image" : "old boot image"));
        assert(read(target / "images" / "case.png") == (new_release ? "new picture" : "old picture"));
        assert(read(target / "retained") == "old-only managed file");
        assert(fs::exists(target / "addon") == new_release);
    }
};
} // namespace

int main(int argc, char** argv) {
    assert(argc == 2);
    const fs::path scratch = argv[1];
    const Signer publisher(1), unrelated(2);
    {
        const Fixture example(scratch / "signed", publisher);
        assert(example.check(publisher.key).result == Result::unavailable);
        assert(!fs::exists(example.store / "lock"));
        example.install();
        const auto offer = example.check(publisher.key);
        assert(offer.result == Result::complete && offer.previous_version == prior);
        example.verify(true);
        assert(example.check(unrelated.key).result == Result::unauthenticated);
        assert(example.apply(unrelated.key) == Result::unauthenticated);
        assert(example.apply(publisher.key, "00.900.000") == Result::unavailable);
        const Open app(example.target), storage(example.store);
        assert(CheckSignedRollback(app.fd, storage.fd, "PPSA99009", installed, publisher.key,
                                   example.live, example.backup).result == Result::unauthenticated);
        assert(CheckSignedRollback(app.fd, storage.fd, app_title, prior, publisher.key,
                                   example.live, example.backup).result == Result::unauthenticated);
        assert(CheckSignedRollback(app.fd, storage.fd, app_title, installed, publisher.key,
                                   example.live, example.live).result == Result::unavailable);
        assert(flock(app.fd, LOCK_EX | LOCK_NB) == 0);
        assert(example.check(publisher.key).result == Result::busy);
        assert(example.apply(publisher.key) == Result::busy);
        assert(flock(app.fd, LOCK_UN) == 0);
        fs::create_directory(example.store / "preparing");
        assert(example.check(publisher.key).result == Result::recovery_required);
        assert(example.apply(publisher.key) == Result::recovery_required);
        assert(fs::exists(example.store / "preparing"));
        assert(Recover(app.fd, storage.fd) == Result::complete);
        example.verify(true);
        assert(example.apply(publisher.key) == Result::complete);
        example.verify(false);
        assert(example.apply(publisher.key) == Result::unavailable);
        assert(CheckSignedRollback(app.fd, storage.fd, app_title, prior, publisher.key,
                                   example.backup, example.live).result == Result::unavailable);
    }
    {
        Fixture example(scratch / "changed", publisher);
        example.install();
        const auto approved = example.check(publisher.key);
        assert(approved.result == Result::complete);
        const auto old = example.backup;
        example.backup.signature[4] ^= 1;
        assert(example.check(publisher.key).result == Result::unauthenticated);
        assert(example.apply(publisher.key, approved.previous_version) == Result::unauthenticated);
        example.backup = publisher.sign(old.text + old.text.substr(old.text.find("boot\t")));
        assert(example.check(publisher.key).result == Result::unauthenticated);
        example.backup = publisher.sign(old.text.substr(0, old.text.size() - 1));
        assert(example.apply(publisher.key) == Result::unauthenticated);
        auto mismatched = old.text;
        const auto first_digest = mismatched.find('\t') + 1;
        mismatched[first_digest] = mismatched[first_digest] == 'a' ? 'b' : 'a';
        example.backup = publisher.sign(std::move(mismatched));
        assert(example.apply(publisher.key) == Result::unauthenticated);
        example.backup = old;
        const auto stored = example.store / "previous" / "saved" / "boot";
        put(stored, "edited backup");
        assert(example.apply(publisher.key, approved.previous_version) == Result::changed);
        put(stored, "old boot image");
        put(example.target / "retained", "edited retained release file");
        assert(example.check(publisher.key).result == Result::changed);
        put(example.target / "retained", "old-only managed file");
        put(example.store / "previous" / "saved" / "extra", "untracked file");
        assert(example.apply(publisher.key, approved.previous_version) == Result::changed);
        assert(read(example.store / "previous" / "saved" / "extra") == "untracked file");
        fs::remove(example.store / "previous" / "saved" / "extra");
        const auto boot = example.target / "boot";
        const auto mode = fs::status(boot).permissions();
        fs::permissions(boot, mode ^ fs::perms::owner_exec);
        assert(example.apply(publisher.key, approved.previous_version) == Result::changed);
        fs::permissions(boot, mode);
        const auto journal = example.store / "previous" / "release";
        auto corrupted = read(journal);
        const auto entry = corrupted.find("boot\t");
        const auto hash = corrupted.find('\t', entry + 5) + 1;
        corrupted[hash] = corrupted[hash] == '0' ? '1' : '0';
        put(journal, corrupted);
        assert(example.apply(publisher.key, approved.previous_version) == Result::unauthenticated);
        example.verify(true);
    }
    std::cout << "PASS: pinned Ed25519 rollback receipts, exact app and previous revision, read-only preview, "
                 "live and backup integrity, lock and recovery checks, and preserved player data\n";
}
