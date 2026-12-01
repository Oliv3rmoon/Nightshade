// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "phone_server.h"

#include "phone_store.h"
#include "phone_save_receiver.h"
#include "service_origin.h"
#include "../recent_frames.h"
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
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <fcntl.h>
#include <stdexcept>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace Nightshade::PhoneTransfer {
namespace {
constexpr const char* kSessionPath = "/v1/session";
constexpr std::string_view kRoute = "/v1/transfer/";
constexpr std::size_t kMaxFrames = 8;
using Http = httplib::Server;
using Json = nlohmann::json;

void Reply(httplib::Response& response, const Result& result) {
    response.status = result.status;
    response.set_content(Json{{"offset", result.offset}, {"complete", result.complete},
                              {"message", result.message}}.dump(), "application/json");
}

std::string ReadRegular(const std::string& directory, const char* name, std::size_t limit, bool single_link) {
    int error = 0;
    const int folder = Systems::OpenDirectoryNoLinks(directory, error, Systems::DirectoryRootAliases::darwin_temporary);
    if (folder < 0) return {};
    struct Close { int fd; ~Close() { if (fd >= 0) ::close(fd); } } location{folder};
    const Close file{::openat(folder, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)};
    struct stat status{};
    if (file.fd < 0 || ::fstat(file.fd, &status) != 0 || !S_ISREG(status.st_mode) ||
        (single_link && status.st_nlink != 1) || status.st_size < 1 ||
        static_cast<std::uintmax_t>(status.st_size) > limit) return {};
    std::string content(static_cast<std::size_t>(status.st_size), '\0');
    for (std::size_t position = 0; position < content.size();) {
        const auto count = ::read(file.fd, content.data() + position, content.size() - position);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return {};
        position += static_cast<std::size_t>(count);
    }
    return content;
}

std::string LoadPage(const std::string& directory, const char* name) {
    auto content = ReadRegular(directory, name, 64u << 10, false);
    if (content.empty()) throw std::runtime_error("A transfer page file is unavailable.");
    return content;
}

std::string ReadExport(const std::string& filename, std::size_t limit) {
    if (filename.empty()) return {};
    const std::filesystem::path path(filename);
    return ReadRegular(path.parent_path().string(), path.filename().c_str(), limit, true);
}

std::string ExportFrame(const std::string& filename) {
    using namespace RecentFrames;
    constexpr unsigned char tga_header[18]{0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        kWidth & 255, kWidth >> 8, kHeight & 255, kHeight >> 8, 24, 0x20};
    const auto image = ReadExport(filename, kImageBytes);
    if (image.size() != kImageBytes || std::memcmp(image.data(), tga_header, sizeof(tga_header)) != 0) return {};

    // Both formats store BGR triples. A negative BMP height preserves the TGA's top-first rows.
    static_assert(kWidth * 3 % 4 == 0);
    unsigned char header[54]{'B', 'M'};
    constexpr auto pixel_bytes = kImageBytes - sizeof(tga_header);
    const auto put = [&](unsigned at, std::uint32_t value) {
        for (unsigned i = 0; i < 4; ++i) header[at + i] = static_cast<unsigned char>(value >> (8 * i));
    };
    put(2, sizeof(header) + pixel_bytes);
    put(10, sizeof(header));
    put(14, 40);
    put(18, kWidth);
    put(22, 0u - kHeight);
    header[26] = 1;
    header[28] = 24;
    put(34, pixel_bytes);
    std::string output(reinterpret_cast<const char*>(header), sizeof(header));
    output.append(image, sizeof(tga_header), pixel_bytes);
    return output;
}

std::string ExportMilestones(const std::string& filename) {
    constexpr std::string_view milestones[]{"session_start", "GPU_PROBE_COMPLETE", "core_constructed",
        "core_initialized", "game_loaded", "nro_loaded", "cpu_manager_ready", "shortcut_return_to_menu",
        "guest_exit_callback", "guest_fault", "stream_lost", "game_capture_shutdown", "game_observation_complete",
        "core_shutdown", "core_destroyed", "HEADLESS_COMPLETE"};
    constexpr std::string_view mark = "\tPASS";
    const auto log = ReadExport(filename, 64u << 10);
    std::string selected;
    std::string_view remaining = log;
    for (auto end = remaining.find('\n'); end != remaining.npos; end = remaining.find('\n')) {
        const auto line = remaining.substr(0, end);
        remaining.remove_prefix(end + 1);
        if (!line.ends_with(mark)) continue;
        const auto milestone = line.substr(0, line.size() - mark.size());
        if (std::find(std::begin(milestones), std::end(milestones), milestone) != std::end(milestones)) {
            selected.append(line);
            selected.push_back('\n');
        }
    }
    return selected;
}

struct Download {
    std::string label, filename, content_type, body;
};

std::vector<Download> CaptureDownloads(const ServerConfig& config) {
    std::vector<Download> downloads;
    for (std::size_t i = 0; i < config.recent_frames.size() && i < kMaxFrames; ++i) {
        auto body = ExportFrame(config.recent_frames[i]);
        if (body.empty()) continue;
        const auto number = std::to_string(downloads.size() + 1);
        downloads.push_back({"Screenshot " + number, "nightshade-screenshot-" + number + ".bmp",
                             "image/bmp", std::move(body)});
    }
    if (auto log = ExportMilestones(config.milestones_file); !log.empty()) {
        downloads.push_back({"Run log", "nightshade-run.tsv", "text/tab-separated-values; charset=utf-8", std::move(log)});
    }
    return downloads;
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

std::string Session(const Systems::Descriptor& system, const std::vector<Download>& downloads,
                    bool accept_uploads, bool accept_save_import, const std::string& game) {
    auto labels = Json::array();
    auto remaining = accept_uploads ? system.extensions : std::string_view{};
    while (!remaining.empty()) {
        remaining.remove_prefix(1);
        const auto end = remaining.find('|');
        if (end == remaining.npos) break;
        labels.push_back("." + std::string(remaining.substr(0, end)));
        remaining.remove_prefix(end);
    }
    auto files = Json::array();
    for (std::size_t i = 0; i < downloads.size(); ++i)
        files.push_back({{"id", i}, {"label", downloads[i].label}, {"name", downloads[i].filename}});
    if (accept_save_import) labels.push_back(".nsbackup");
    return Json{{"system", system.name}, {"extensions", std::move(labels)},
                {"max_bytes", accept_save_import ? kMaxSaveBackup : kMaxGame},
                {"chunk_bytes", kChunkBytes}, {"downloads", std::move(files)},
                {"accept_uploads", accept_uploads}, {"accept_save_import", accept_save_import}, {"game", game}}.dump();
}
} // namespace

struct Server::Impl {
    explicit Impl(ServerConfig config)
        : directory(config.game_directory), system(Systems::Describe(config.system)),
          accept_uploads(!config.save_backup && !config.save_import) {
        if (system.system != config.system || !LocalAddress(config.address))
            throw std::runtime_error("Choose a local IPv4 address and a supported game system.");
        if (accept_uploads) {
            int error = 0;
            const int root = Systems::OpenDirectoryNoLinks(config.game_directory, error,
                                                            Systems::DirectoryRootAliases::darwin_temporary);
            if (root < 0) throw std::runtime_error("The selected game directory is unavailable.");
            ::close(root);
        }
        const bool tls = !config.certificate.empty() && !config.private_key.empty();
        if (config.certificate.empty() != config.private_key.empty() || (!tls && config.address != "127.0.0.1"))
            throw std::runtime_error("Local network transfers require a certificate and private key.");
        if (config.save_backup && config.save_import)
            throw std::runtime_error("Choose a single save operation for this pairing.");
        if (config.save_backup && (!tls || config.save_backup->bytes.empty() ||
            config.save_backup->bytes.size() > kMaxSaveBackup))
            throw std::runtime_error("Save backups require HTTPS and a verified backup within the size limit.");
        if (config.save_import && !tls)
            throw std::runtime_error("Save backup imports require HTTPS.");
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
        if (config.save_backup) {
            game = std::move(config.save_backup->game);
            downloads.push_back({"Save backup", "nightshade-save.nsbackup", "application/octet-stream",
                                 std::move(config.save_backup->bytes)});
        } else if (config.save_import) {
            game = std::move(config.save_import->game);
            save = std::make_unique<SaveReceiver>(config.save_import->identity);
        } else if (tls) {
            downloads = CaptureDownloads(config);
        }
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
            response.set_content(Session(system, downloads, accept_uploads, bool(save), game), "application/json");
        });
        network->Get("/v1/download/([0-9])", [this](const httplib::Request& request, httplib::Response& response) {
            const auto index = static_cast<std::size_t>(*request.matches[1].first - '0');
            if (index >= downloads.size()) {
                Reply(response, {404, 0, false, "This download is unavailable."});
                return;
            }
            const auto& file = downloads[index];
            response.set_header("Content-Disposition", "attachment; filename=\"" + file.filename + "\"");
            response.set_content_provider(file.body.size(), file.content_type,
                [this, index](std::size_t offset, std::size_t length, httplib::DataSink& sink) {
                    const auto& body = downloads[index].body;
                    if (offset > body.size() || length > body.size() - offset) return false;
                    const auto chunk = std::min<std::size_t>(length, 64u << 10);
                    return !stopped.load() && sink.write(body.data() + offset, chunk);
                });
        });
        if (!accept_uploads && !save) return;
        const std::string prefix = std::string(kRoute) + "([a-f0-9]{32})";
        network->Get(prefix, [this](const httplib::Request& request, httplib::Response& response) {
            Reply(response, save ? save->Status(request.matches[1]) : directory.Status(request.matches[1]));
        });
        network->Post(prefix + "/begin", [this](const httplib::Request& request, httplib::Response& response) {
            const auto metadata_needed = save ? "Send a save backup name, size, and SHA-256." :
                                                "Send a game file name, size, and SHA-256.";
            if (request.body.size() > 1024 || !HeaderIs(request, "Content-Type", "application/json")) {
                Reply(response, {400, 0, false, metadata_needed});
                return;
            }
            const auto body = Json::parse(request.body, nullptr, false);
            if (!body.is_object() || body.size() != 3 || !body.contains("name") || !body["name"].is_string() ||
                !body.contains("size") || !body["size"].is_number_unsigned() ||
                !body.contains("sha256") || !body["sha256"].is_string()) {
                Reply(response, {400, 0, false, metadata_needed});
                return;
            }
            const auto& name = body["name"].get_ref<const std::string&>();
            const auto size = body["size"].get<std::uint64_t>();
            const bool valid = save ? name.ends_with(".nsbackup") && size > 0 && size <= kMaxSaveBackup :
                                     Systems::Accepts(system.system, name) && size > 0 && size <= kMaxGame;
            if (!valid) {
                Reply(response, {422, 0, false, save ? "Choose a .nsbackup file within the save transfer limit." :
                                                     "Choose a supported game file within the transfer limit."});
                return;
            }
            const auto& digest = body["sha256"].get_ref<const std::string&>();
            Reply(response, save ? save->Begin(request.matches[1], size, digest) :
                                   directory.Begin(request.matches[1], name, size, digest));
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
            const std::span chunk{data, request.body.size()};
            Reply(response, save ? save->Append(request.matches[1], offset, chunk) :
                                   directory.Append(request.matches[1], offset, chunk));
        });
        network->Post(prefix + "/finish", [this](const httplib::Request& request, httplib::Response& response) {
            if (!request.body.empty()) {
                Reply(response, {400, 0, false, "The finish request must be empty."});
                return;
            }
            Reply(response, save ? save->Finish(request.matches[1]) : directory.Finish(request.matches[1]));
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
    const bool accept_uploads;
    std::unique_ptr<Http> network;
    std::string authority, origin, authorization;
    std::string index, script, style, game;
    std::vector<Download> downloads;
    std::unique_ptr<SaveReceiver> save;
};

Server::Server(ServerConfig config) : impl_(std::make_unique<Impl>(std::move(config))) {}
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
bool Server::HasSaveImport() const { return impl_->save && impl_->save->Ready(); }
std::string Server::TakeSaveImport() { return impl_->save ? impl_->save->Take() : std::string{}; }
void Server::Stop() {
    if (!impl_->stopped.exchange(true)) {
        impl_->directory.Cancel();
        impl_->StopWhenRunning();
    }
}

} // namespace Nightshade::PhoneTransfer
