// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "phone_server.h"

#include "phone_store.h"
#include "service_origin.h"
#include "../systems/directory_fd.h"
#include "../systems/file_stamp.h"

#include <sys/socket.h>
#if defined(PS5_NATIVE) && defined(SOCK_CLOEXEC)
// The console SDK declares the flag but its libraries export accept, not accept4.
#undef SOCK_CLOEXEC
#endif
#include <httplib.h>
#include <nlohmann/json.hpp>
#include <openssl/crypto.h>
#include <openssl/rand.h>

#include <arpa/inet.h>
#include <array>
#include <atomic>
#include <charconv>
#include <fcntl.h>
#include <stdexcept>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>

namespace Nightshade::PhoneTransfer {
namespace {
constexpr const char* kSessionPath = "/v1/session";
constexpr std::string_view kRoute = "/v1/transfer/";
using Http = httplib::Server;
using Json = nlohmann::json;

void Reply(httplib::Response& response, const Result& result) {
    response.status = result.status;
    response.set_content(Json{{"offset", result.offset}, {"complete", result.complete},
                              {"message", result.message}}.dump(), "application/json");
}

std::string LoadPage(const std::string& directory, const char* name) {
    int error = 0;
    const int folder = Systems::OpenDirectoryNoLinks(directory, error, Systems::DirectoryRootAliases::darwin_temporary);
    if (folder < 0) throw std::runtime_error("The transfer page folder is unavailable.");
    struct Close { int fd; ~Close() { if (fd >= 0) ::close(fd); } } location{folder};
    const Close file{::openat(folder, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)};
    struct stat status{};
    if (file.fd < 0 || ::fstat(file.fd, &status) != 0 || !S_ISREG(status.st_mode) ||
        status.st_size < 1 || status.st_size > (64 << 10))
        throw std::runtime_error("A transfer page file is unavailable.");
    std::string content(static_cast<std::size_t>(status.st_size), '\0');
    for (std::size_t position = 0; position < content.size();) {
        const auto count = ::read(file.fd, content.data() + position, content.size() - position);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) throw std::runtime_error("A transfer page file could not be read.");
        position += static_cast<std::size_t>(count);
    }
    return content;
}

bool LocalAddress(const std::string& text) {
    in_addr numeric{};
    if (::inet_pton(AF_INET, text.c_str(), &numeric) != 1) return false;
    const auto address = ntohl(numeric.s_addr);
    return address == 0x7f000001 || (address & 0xff000000) == 0x0a000000 ||
           (address & 0xfff00000) == 0xac100000 || (address & 0xffff0000) == 0xc0a80000;
}

std::string PairingCode() {
    std::array<unsigned char, 32> bytes{};
    if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1)
        throw std::runtime_error("The transfer pairing code could not be generated.");
    const char* digits = "0123456789abcdef";
    std::string code;
    for (const auto byte : bytes) {
        code.push_back(digits[byte >> 4]);
        code.push_back(digits[byte & 15]);
    }
    return code;
}

bool HeaderIs(const httplib::Request& request, const char* name, std::string_view value) {
    return request.get_header_value_count(name) == 1 && request.get_header_value(name) == value;
}

std::string Extensions(const Systems::Descriptor& system) {
    auto labels = Json::array();
    auto remaining = system.extensions;
    while (!remaining.empty()) {
        remaining.remove_prefix(1);
        const auto end = remaining.find('|');
        if (end == remaining.npos) break;
        labels.push_back("." + std::string(remaining.substr(0, end)));
        remaining.remove_prefix(end);
    }
    return Json{{"system", system.name}, {"extensions", std::move(labels)},
                {"max_bytes", kMaxGame}, {"chunk_bytes", kChunkBytes}}.dump();
}
} // namespace

struct Server::Impl {
    explicit Impl(const ServerConfig& config)
        : directory(config.game_directory), system(Systems::Describe(config.system)) {
        if (system.system != config.system || !LocalAddress(config.address))
            throw std::runtime_error("Choose a local IPv4 address and a supported game system.");
        int error = 0;
        const int root = Systems::OpenDirectoryNoLinks(config.game_directory, error,
                                                        Systems::DirectoryRootAliases::darwin_temporary);
        if (root < 0) throw std::runtime_error("The selected game directory is unavailable.");
        ::close(root);
        const bool tls = !config.certificate.empty() && !config.private_key.empty();
        if (config.certificate.empty() != config.private_key.empty() || (!tls && config.address != "127.0.0.1"))
            throw std::runtime_error("Local network transfers require a certificate and private key.");
        const auto host = config.hostname.empty() ? config.address : config.hostname;
        if (host.find(':') != host.npos || host.find('/') != host.npos ||
            Network::HttpsOrigin("https://" + host).empty())
            throw std::runtime_error("Choose a valid transfer hostname.");
        if (tls) {
#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
            const auto regular_pem = [](const std::string& path) {
                const auto stamp = Systems::FileStamp::Read(path);
                return stamp && stamp->size > 0 && stamp->size <= (256u << 10);
            };
            if (!regular_pem(config.certificate) || !regular_pem(config.private_key))
                throw std::runtime_error("Use readable certificate and private-key PEM files.");
            network = std::make_unique<httplib::SSLServer>(config.certificate.c_str(), config.private_key.c_str());
#else
            throw std::runtime_error("This build does not have TLS server support.");
#endif
        } else {
            network = std::make_unique<Http>();
        }
        if (!network->is_valid()) throw std::runtime_error("The transfer certificate or socket is unavailable.");
        authorization = "Bearer " + PairingCode();
        index = LoadPage(config.page_directory, "index.html");
        script = LoadPage(config.page_directory, "transfer.js");
        style = LoadPage(config.page_directory, "transfer.css");
        ConfigureRoutes();
        int port = config.port;
        if (port == 0) port = network->bind_to_any_port(config.address);
        else if (!network->bind_to_port(config.address, port)) port = -1;
        if (port <= 0 || port > 65535) throw std::runtime_error("The transfer listener could not bind.");
        authority = host;
        if (port != (tls ? 443 : 80)) authority += ":" + std::to_string(port);
        origin = (tls ? "https://" : "http://") + authority;
    }

    void ConfigureRoutes() {
        network->set_address_family(AF_INET)
            .set_read_timeout(8).set_write_timeout(8).set_keep_alive_max_count(4)
            .set_payload_max_length(kChunkBytes)
            .set_default_headers({{"Cache-Control", "no-store"}, {"Referrer-Policy", "no-referrer"},
                                  {"X-Content-Type-Options", "nosniff"},
                                  {"Content-Security-Policy", "default-src 'none'; script-src 'self'; style-src 'self'; connect-src 'self'; form-action 'none'; frame-ancestors 'none'; base-uri 'none'"}});
        network->new_task_queue = [this] {
            if (stopped.load()) StopWhenRunning();
            return new httplib::ThreadPool(2, 2, 8);
        };
        network->set_error_handler([](const httplib::Request&, httplib::Response& response) {
            if (!response.body.empty()) return;
            const char* message = response.status == 413 ? "The transfer chunk is too large." : "Transfer request failed.";
            Reply(response, {response.status, 0, false, message});
        });
        network->set_pre_request_handler([this](const httplib::Request& request, httplib::Response& response) {
            if (stopped.load()) {
                Reply(response, {409, 0, false, "This transfer session is closing."});
                return Http::HandlerResponse::Handled;
            }
            if (HostAuthorized(request)) return Http::HandlerResponse::Unhandled;
            Reply(response, {403, 0, false, "This is not the transfer address."});
            return Http::HandlerResponse::Handled;
        });
        network->set_pre_routing_handler([this](const httplib::Request& request, httplib::Response& response) {
            if (!request.path.starts_with("/v1/")) return Http::HandlerResponse::Unhandled;
            const auto token = request.get_header_value("Authorization");
            if (request.get_header_value_count("Authorization") == 1 && token.size() == authorization.size() &&
                CRYPTO_memcmp(token.data(), authorization.data(), token.size()) == 0) return Http::HandlerResponse::Unhandled;
            Reply(response, {401, 0, false, "Enter the pairing code shown by Nightshade."});
            return Http::HandlerResponse::Handled;
        });
        network->Get("/", [this](const httplib::Request&, httplib::Response& response) {
            response.set_content(index, "text/html; charset=utf-8");
        });
        network->Get("/transfer.js", [this](const httplib::Request&, httplib::Response& response) {
            response.set_content(script, "text/javascript; charset=utf-8");
        });
        network->Get("/transfer.css", [this](const httplib::Request&, httplib::Response& response) {
            response.set_content(style, "text/css; charset=utf-8");
        });
        network->Get(kSessionPath, [this](const httplib::Request&, httplib::Response& response) {
            response.set_content(Extensions(system), "application/json");
        });
        const std::string prefix = std::string(kRoute) + "([a-f0-9]{32})";
        network->Get(prefix, [this](const httplib::Request& request, httplib::Response& response) {
            Reply(response, directory.Status(request.matches[1]));
        });
        network->Post(prefix + "/begin", [this](const httplib::Request& request, httplib::Response& response) {
            if (request.body.size() > 1024 || !HeaderIs(request, "Content-Type", "application/json")) {
                Reply(response, {400, 0, false, "Send a game file name, size, and SHA-256."});
                return;
            }
            const auto body = Json::parse(request.body, nullptr, false);
            if (!body.is_object() || body.size() != 3 || !body.contains("name") || !body["name"].is_string() ||
                !body.contains("size") || !body["size"].is_number_unsigned() ||
                !body.contains("sha256") || !body["sha256"].is_string()) {
                Reply(response, {400, 0, false, "Send a game file name, size, and SHA-256."});
                return;
            }
            const auto& name = body["name"].get_ref<const std::string&>();
            const auto size = body["size"].get<std::uint64_t>();
            if (!Systems::Accepts(system.system, name) || size < 1 || size > kMaxGame) {
                Reply(response, {422, 0, false, "Choose a supported game file within the transfer limit."});
                return;
            }
            Reply(response, directory.Begin(request.matches[1], name, size, body["sha256"].get_ref<const std::string&>()));
        });
        network->Post(prefix + "/append", [this](const httplib::Request& request, httplib::Response& response) {
            const auto text = request.get_header_value("Upload-Offset");
            std::uint64_t offset = 0;
            const auto position = std::from_chars(text.data(), text.data() + text.size(), offset);
            if (request.get_header_value_count("Upload-Offset") != 1 || position.ec != std::errc{} ||
                position.ptr != text.data() + text.size() ||
                !HeaderIs(request, "Content-Type", "application/octet-stream")) {
                Reply(response, {400, 0, false, "The transfer chunk needs a valid byte position."});
                return;
            }
            const auto* data = reinterpret_cast<const std::uint8_t*>(request.body.data());
            Reply(response, directory.Append(request.matches[1], offset, {data, request.body.size()}));
        });
        network->Post(prefix + "/finish", [this](const httplib::Request& request, httplib::Response& response) {
            if (!request.body.empty()) {
                Reply(response, {400, 0, false, "The finish request must be empty."});
                return;
            }
            Reply(response, directory.Finish(request.matches[1]));
        });
    }

    bool HostAuthorized(const httplib::Request& request) const {
        return HeaderIs(request, "Host", authority) &&
            (request.get_header_value_count("Origin") == 0 || HeaderIs(request, "Origin", origin));
    }

    void StopWhenRunning() {
        if (network->is_running() && !stop_sent.exchange(true)) network->stop();
    }

    std::atomic<bool> entered = false;
    std::atomic<bool> stopped = false;
    std::atomic<bool> stop_sent = false;
    Store directory;
    Systems::Descriptor system;
    std::unique_ptr<Http> network;
    std::string authority, origin, authorization;
    std::string index, script, style;
};

Server::Server(const ServerConfig& config) : impl_(std::make_unique<Impl>(config)) {}
Server::~Server() {
    Stop();
    // A bound socket still needs the library's request-loop teardown when an
    // owner couldn't start its worker thread.
    if (!impl_->entered) {
        try { (void)Serve(); } catch (...) {}
    }
}
std::string Server::Url() const { return impl_->origin + "/#" + impl_->authorization.substr(7); }
bool Server::Serve() {
    if (impl_->entered.exchange(true)) return false;
    return impl_->network->listen_after_bind();
}
void Server::Stop() {
    if (!impl_->stopped.exchange(true)) {
        impl_->directory.Cancel();
        impl_->StopWhenRunning();
    }
}

} // namespace Nightshade::PhoneTransfer
