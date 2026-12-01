// SPDX-License-Identifier: GPL-3.0-or-later
#include "eden_services.h"
#include "systems/battery_restore.h"
#include "../game_collections_store.h"
#include "systems/native_session.h"
#include "pe/core/file.hpp"

#include "assets_dir.h"
#include "crash_report.h"
#include "diagnostics.h"
#include "multiplayer_logging.h"
#include "network/room.h"
#include "metadata_bridge.h"
#include "mods.h"
#include "profiles.h"
#include "update_notice.h"
#include "apps.h"
#include "game_name.h"
#include "loose_addons.h"
#include "game_files.h"
#include "library_file.h"
#include "native_directory.h"
#include "reshade_folder.h"
#include "pe/core/strings.hpp"
#include "radio_input.h"
#include "remote/backends.h"
#include "remote/remote.h"
#include "remote/save_sync.h"
#include "save_sync_config.h"
#include "version.h"
#include "wallpapers.h"
#include "cover_art.h"
#include "automatic_covers.h"
#include "remote/phone_server.h"
#include "recent_frames.h"
#include "video_core/post_processing/fx_preset.h"
#include "../system_keyboard.h"
#include "common/string_util.h"

#include <algorithm>
#include <stdexcept>
#include <cctype>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <exception>
#include <fcntl.h>
#include <filesystem>
#include <initializer_list>
#include <map>
#include <sys/stat.h>
#include <unistd.h>

namespace {

using pe::fill;
using pe::tr;

std::string SystemEngineProblem(Nightshade::Systems::System system) {
    if (Nightshade::Systems::NativeCoreIncluded(system))
        return {};
    return std::string(Nightshade::Systems::Describe(system).short_name) +
           " engine is not included in this development build yet.";
}

bool IsFile(const std::string& path) {
    struct stat info {};
    return stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode);
}

// A game's update and DLC: "Update 1.2.0, 2 DLC"; brief leaves the word out ("v1.2.0, 2 DLC") for
// places with little room.
std::string AddOnSummary(uint64_t title_id, bool brief = false) {
    char update[64]{};
    unsigned dlc = 0;
    eden_game_addons(title_id, update, sizeof(update), &dlc);
    std::string text;
    if (update[0]) text = brief ? (update[0] == 'v' ? std::string{update} : "v" + std::string{update}) :
                                  fill(tr("Update {0}"), {update});
    if (dlc) text += (text.empty() ? "" : ", ") + fill(tr("{0} DLC"), {std::to_string(dlc)});
    return text;
}

// The language a game will use for the chosen one (Settings > Language), and a note when the game
// does not offer the choice and falls back to another language.
struct GameLanguage {
    std::string label;
    std::string note;
};
GameLanguage LanguageFor(const std::string& path, uint64_t title_id, int choice) {
    const int chosen = Eden::kLanguageSettings[choice];
    const int used = eden_game_language(path.c_str(), Eden::AssetsPath("keys").c_str(), title_id, chosen);
    GameLanguage result{tr(Eden::kLanguageLabels[choice]), {}};
    if (used == chosen) return result;
    result.label = tr("Another language");
    for (std::size_t i = 0; i < std::size(Eden::kLanguageSettings); ++i)
        if (Eden::kLanguageSettings[i] == used) result.label = tr(Eden::kLanguageLabels[i]);
    result.note = fill(tr("{0} not available"), {tr(Eden::kLanguageLabels[choice])});
    return result;
}

// Why a game did not start, as headless/main.cpp reports it. The reasons that are whole sentences
// are shown in the player's language; the others carry codes and file names and stay as they are.
// (tools/launcher/strings.py checks that main.cpp still says these.)
constexpr const char* kLaunchErrors[] = {
    TR("Selected ROM is no longer available"),
    TR("PS5 controller initialization failed"),
    TR("Graphics backend initialization failed. Try another backend in Settings; see stderr.log and eden_log.txt for "
       "driver details."),
    TR("The game ran out of graphics memory. Lower the resolution in Settings, Video (or in the game's own settings) "
       "and start it again."),
};
std::string LaunchError(const std::string& reason) {
    std::string text = reason;
    for (const char* known : kLaunchErrors)
        if (reason == known) text = tr(known);
    // "Details:" follows it: a reason without its own full stop gets one.
    if (!text.empty() && text.back() != '.' && text.back() != '!' && text.back() != '?') text += '.';
    return text;
}

// Names of the subfolders (folders = true) or regular files in path, sorted without regard
// to case. Unlike ReadNativeDirectory, an odd entry is skipped rather than failing the
// folder: the Game files browser walks the whole console filesystem.
std::vector<std::string> ListEntries(const std::string& path, bool folders, bool& ok,
        const std::atomic<bool>* stop = nullptr, std::size_t maximum = SIZE_MAX, bool* limited = nullptr) {
    ok = false;
    std::vector<std::string> names;
    const int fd = open(path.c_str(), O_RDONLY | O_DIRECTORY);
    if (fd < 0) return names;
    std::vector<char> buffer(65536);
    std::size_t visited = 0;
    for (;;) {
        if (stop && stop->load()) break;
        const int count = sceKernelGetdents(fd, buffer.data(), static_cast<int>(buffer.size()));
        if (count == 0) { ok = true; break; }
        if (count < 0 || count > static_cast<int>(buffer.size())) break;
        for (std::size_t offset = 0; offset + offsetof(dirent, d_name) < static_cast<std::size_t>(count);) {
            uint16_t length;
            uint8_t type;
            std::memcpy(&length, buffer.data() + offset + offsetof(dirent, d_reclen), sizeof(length));
            std::memcpy(&type, buffer.data() + offset + offsetof(dirent, d_type), sizeof(type));
            if (length <= offsetof(dirent, d_name) || offset + length > static_cast<std::size_t>(count)) break;
            const char* name = buffer.data() + offset + offsetof(dirent, d_name);
            const std::string entry(name, strnlen(name, length - offsetof(dirent, d_name)));
            offset += length;
            if (entry.empty() || entry == "." || entry == "..") continue;
            if (++visited > maximum) { if (limited) *limited = true; ok = true; break; }
            if (stop && (stop->load() || type == DT_LNK)) continue;
            bool is_folder = type == DT_DIR, is_file = type == DT_REG;
            if (type == DT_UNKNOWN || type == DT_LNK) {
                struct stat info {};
                const std::string full = path == "/" ? "/" + entry : path + "/" + entry;
                if (stat(full.c_str(), &info) != 0) continue;
                is_folder = S_ISDIR(info.st_mode);
                is_file = S_ISREG(info.st_mode);
            }
            if (folders ? is_folder : is_file) names.push_back(entry);
        }
        if (visited > maximum) break;
    }
    close(fd);
    const auto lower = [](std::string text) {
        for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text;
    };
    std::sort(names.begin(), names.end(), [&](const std::string& a, const std::string& b) {
        return lower(a) < lower(b);
    });
    return names;
}

std::string JoinPath(const std::string& directory, const std::string& name) {
    return directory == "/" ? "/" + name : directory + "/" + name;
}

// Files in directory with one of the (lower-case) extensions; -1 when it cannot be read.
int CountFiles(const std::string& directory, std::initializer_list<const char*> extensions) {
    bool ok = false;
    int count = 0;
    for (const auto& name : ListEntries(directory, false, ok)) {
        std::string lower = name;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (const char* extension : extensions)
            if (lower.size() > std::strlen(extension) && lower.ends_with(extension)) { ++count; break; }
    }
    return ok ? count : -1;
}

// The games in a roms folder: its game files (game_files.h), and its game folders (one level down, issue
// 168) that hold one, each one game with its update and DLC beside it; -1 when it cannot be read. Counting the files in roms/ alone, a game files folder
// whose games were all in game folders read "0 games" in Settings > Game files.
// Homebrew (an NRO) is one each, wherever it is. The advanced files are counted by their names
// alone (what an NCA holds takes keys to read): a game folder with any, an unpacked ExeFS or NCAs
// is one game; directly in roms/, each NSO, NAX and KIP is one, and NCAs (an NSP unpacked there)
// are one together.
int CountGames(const std::string& roms) {
    const auto rom = [](const std::string& name) { return Eden::IsGameFile(name) || Eden::IsProgramFile(name); };
    const auto nca = [](const std::string& name) { return Eden::EndsWithNoCase(name, ".nca"); };
    bool ok = false;
    int count = 0;
    bool ncas = false;
    for (const std::string& name : ListEntries(roms, false, ok)) {
        if (!Eden::ValidRomPath(name)) continue;
        if (nca(name)) ncas = true;
        else count += rom(name) || Eden::IsHomebrewFile(name);
    }
    if (!ok) return -1;
    count += ncas;
    bool listed = false;
    for (const std::string& folder : ListEntries(roms, true, listed)) {
        if (folder.empty() || folder[0] == '.') continue;
        bool read = false;
        const auto files = ListEntries(JoinPath(roms, folder), false, read);
        const bool exefs = std::find(files.begin(), files.end(), "main") != files.end() &&
                           std::find(files.begin(), files.end(), "main.npdm") != files.end();
        count += exefs || std::any_of(files.begin(), files.end(), [&](const std::string& name) {
            return rom(name) && Eden::ValidRomPath(folder + "/" + name);
        });
        count += static_cast<int>(std::count_if(files.begin(), files.end(), [&](const std::string& name) {
            return Eden::IsHomebrewFile(name) && Eden::ValidRomPath(folder + "/" + name);
        }));
    }
    return count;
}

// A title from the file's name: without its extension and the tags dumps carry
// ("Name [0100...][v0]", "Name (USA)"). An unpacked ExeFS ("Game/main") is named by its folder.
std::string CleanTitle(const std::string& filename) {
    const std::string base = Eden::IsExeFsMain(filename)
        ? std::filesystem::path(filename).parent_path().filename().string()
        : std::filesystem::path(filename).stem().string();
    std::string title = base;
    if (title.rfind("[Game] ", 0) == 0) title.erase(0, 7);
    if (const auto tag = title.find_first_of("[("); tag != std::string::npos && tag > 0) title.erase(tag);
    while (!title.empty() && (title.back() == ' ' || title.back() == '_' || title.back() == '-')) title.pop_back();
    return title.empty() ? base : title;
}

// Covers are keyed by the ROM's file name, not its full path, so they survive a new game
// files folder (storage_paths.h).
std::string CoverPath(const std::string& filename) { return Eden::CoverFile(filename); }
std::string ManualCovers() { return Eden::CoversDir() + "/manual"; }
std::string SelectedCover(const std::string& filename, const std::string& automatic) {
    return Nightshade::CoverArt::Display(ManualCovers(), filename, automatic);
}

// The game's own name is kept beside its cover once the ROM has been read, so the home screen
// can name its games without opening them.
std::string NamePath(const std::string& filename) {
    char name[16]{};
    std::snprintf(name, sizeof(name), "/%08x.name", Eden::HashPath(filename));
    return Eden::CoversDir() + name;
}

std::string SavedTitle(const std::string& filename) {
    char text[513]{};
    if (std::FILE* file = std::fopen(NamePath(filename).c_str(), "rb")) {
        const std::size_t size = std::fread(text, 1, sizeof(text) - 1, file);
        std::fclose(file);
        text[size] = '\0';
    }
    return text;
}

void SaveTitle(const std::string& filename, const std::string& title) {
    if (title.empty() || SavedTitle(filename) == title) return;
    const std::string path = NamePath(filename);
    const std::string staged = path + ".new";
    std::FILE* file = std::fopen(staged.c_str(), "wb");
    if (!file) return;
    const bool written = std::fwrite(title.data(), 1, title.size(), file) == title.size();
    if (std::fclose(file) != 0 || !written || std::rename(staged.c_str(), path.c_str()) != 0)
        (void)std::remove(staged.c_str());
}

// The name kept for a game, when it is one that can be shown (game_name.h: an earlier version
// kept whatever the game's first name held), else the name its file gives.
std::string GameTitle(const std::string& filename) {
    const std::string saved = SavedTitle(filename);
    return Eden::UsableName(saved) ? Eden::PlainName(saved) : CleanTitle(filename);
}

// The cached cover of a ROM, extracted from it when missing; empty when it has none.
std::string EnsureCover(const std::string& filename, std::string* title = nullptr) {
    const std::string cover = CoverPath(filename);
    const auto selected = SelectedCover(filename, cover);
    if (Eden::FileExists(selected) && !title) return selected;
    const std::string rom = Eden::GamesPath("roms/" + filename);
    if (!Eden::FileExists(rom)) return {};
    (void)mkdir(Eden::CoversDir().c_str(), 0777);
    char extracted[513]{};
    const int metadata = eden_extract_game_metadata(rom.c_str(), Eden::AssetsPath("keys").c_str(), cover.c_str(),
                                                    extracted, sizeof(extracted));
    if (metadata & EDEN_METADATA_TITLE) {
        SaveTitle(filename, extracted);
        if (title) *title = extracted;
    }
    if (metadata & EDEN_METADATA_COVER) return SelectedCover(filename, cover);
    Eden::Report("cover", ("No cover extracted from " + filename).c_str());
    return SelectedCover(filename, Eden::FileExists(cover) ? cover : std::string{});
}

// The game a path to play it where it lies on its download source names (Remote::StreamPath):
// false for another path, or when its source no longer has it or no longer sends it so.
bool StreamedGameOf(const std::string& path, Eden::Remote::Game* game) {
    std::string source, id;
    return Eden::FilesystemAccess() && Eden::Remote::ParseStreamPath(path, &source, &id) &&
           Eden::Remote::Find(source, id, game) && game->stream;
}

// The names of the download sources, by their keys.
std::map<std::string, std::string> SourceNames() {
    std::map<std::string, std::string> names;
    if (Eden::FilesystemAccess())
        for (const Eden::Remote::SourceStatus& source : Eden::Remote::Current().sources) names[source.key] = source.name;
    return names;
}

// "6.4 GB", "512.0 MB".
std::string SizeLabel(double bytes) {
    char size[32];
    if (bytes >= 1073741824.0) std::snprintf(size, sizeof(size), "%.1f GB", bytes / 1073741824.0);
    else std::snprintf(size, sizeof(size), "%.1f MB", bytes / 1048576.0);
    return size;
}

// The folders and files in a folder, read the console's way (ListEntries).
std::vector<std::string> ListFolder(const std::string& folder) {
    bool ok = false;
    std::vector<std::string> names = ListEntries(folder, true, ok);
    for (std::string& name : ListEntries(folder, false, ok)) names.push_back(std::move(name));
    return names;
}

bool WriteCover(const std::string& encoded, const std::string& path) {
    return eden_write_cover_tga(reinterpret_cast<const unsigned char*>(encoded.data()), encoded.size(), path.c_str()) != 0;
}

// Whether a file in a game folder is an update or DLC rather than a game (eden_rom_content),
// remembered by its size and time so that each file is read once. A file that cannot be read is
// taken for a game. Called with the metadata reader held.
bool AddOnInGameFolder(const std::string& path) {
    struct Seen {
        off_t size;
        time_t modified;
        bool addon;
    };
    static std::map<std::string, Seen> seen;
    struct stat info {};
    if (stat(path.c_str(), &info) != 0) return false;
    if (const auto found = seen.find(path);
        found != seen.end() && found->second.size == info.st_size && found->second.modified == info.st_mtime)
        return found->second.addon;
    const int content = eden_rom_content(path.c_str(), Eden::AssetsPath("keys").c_str());
    const bool addon = content == EDEN_CONTENT_UPDATE || content == EDEN_CONTENT_DLC;
    seen[path] = {info.st_size, info.st_mtime, addon};
    return addon;
}

// Whether homebrew or an advanced file (game_files.h) is one Eden can start, as its loader for that
// kind identifies it (eden_program_kind): an NCA that holds no program (the other NCAs of an NSP
// unpacked into a folder) or that no key reads is not listed. Remembered by the file's size and time
// and those of the keys, so that each file is read once. Called with the metadata reader held.
bool StartableProgram(const std::string& path) {
    struct Seen {
        off_t size;
        time_t modified;
        time_t keys;
        bool startable;
    };
    static std::map<std::string, Seen> seen;
    struct stat info {};
    if (stat(path.c_str(), &info) != 0) return false;
    struct stat keys {};
    (void)stat(Eden::AssetsPath("keys/prod.keys").c_str(), &keys);
    if (const auto found = seen.find(path); found != seen.end() && found->second.size == info.st_size &&
                                            found->second.modified == info.st_mtime && found->second.keys == keys.st_mtime)
        return found->second.startable;
    const bool startable = eden_program_kind(path.c_str(), Eden::AssetsPath("keys").c_str()) != EDEN_PROGRAM_NONE;
    seen[path] = {info.st_size, info.st_mtime, keys.st_mtime, startable};
    return startable;
}

// The games in roms/, by their paths in it: its NSP, XCI, NSZ and XCZ files, and those in its game
// folders (one level down, issue 168) that hold a game and not its update or DLC. Directly in
// roms/, a file whose name says an update or DLC (loose_addons.h) and that holds one is its game's,
// not a game. Beside them, the same way, homebrew and the advanced files Eden can start, and the
// unpacked ExeFS of a game folder as its main ("Game/main", main.npdm beside it). Called with the
// metadata reader held.
std::vector<std::string> GameFiles() {
    const std::string roms = Eden::GamesPath("roms");
    const auto rom = [&](const std::string& name, const std::string& file) {
        return Eden::IsGameFile(name) ||
               ((Eden::IsHomebrewFile(name) || Eden::IsProgramFile(name)) && StartableProgram(JoinPath(roms, file)));
    };
    std::vector<std::string> files;
    bool ok = false;
    for (const std::string& name : ListEntries(roms, false, ok))
        if (Eden::ValidRomPath(name) && rom(name, name) &&
            !(Eden::LooseAddOns::AddOn(name) && AddOnInGameFolder(JoinPath(roms, name))))
            files.push_back(name);
    for (const std::string& folder : ListEntries(roms, true, ok)) {
        if (folder.empty() || folder[0] == '.') continue;
        bool listed = false;
        const std::vector<std::string> names = ListEntries(JoinPath(roms, folder), false, listed);
        for (const std::string& name : names) {
            const std::string file = folder + "/" + name;
            if (Eden::ValidRomPath(file) && rom(name, file) &&
                !(Eden::IsGameFile(name) && AddOnInGameFolder(JoinPath(roms, file))))
                files.push_back(file);
        }
        const std::string exefs = folder + "/main";
        if (std::find(names.begin(), names.end(), "main") != names.end() &&
            std::find(names.begin(), names.end(), "main.npdm") != names.end() && Eden::ValidRomPath(exefs) &&
            StartableProgram(JoinPath(roms, exefs)))
            files.push_back(exefs);
    }
    return files;
}

// The game folder of a game in one (the path of its folder in roms/), else empty.
std::string GameFolderOf(const std::string& file) {
    const auto slash = file.find('/');
    return slash == std::string::npos ? std::string{} : Eden::GamesPath("roms/" + file.substr(0, slash));
}

int CountInstalledGames() { return static_cast<int>(GameFiles().size()); }

// The labels of a setting, in the player's language (tools/launcher/strings.py lists them).
template <std::size_t N>
std::vector<std::string> Labels(const char* const (&values)[N]) {
    std::vector<std::string> labels;
    for (const char* value : values) labels.emplace_back(tr(value));
    return labels;
}

// What is missing from the setup, as metadata_bridge.cpp words it, in the player's language. Each
// message is one of these texts, with a folder or a code where it says {0}.
std::string SetupMessage(const std::string& english) {
    static constexpr const char* kMessages[] = {
        TR("Missing or empty keys/prod.keys in {0}."),
        TR("prod.keys could not supply an NCA header key. Replace it with a valid key dump."),
        TR("Cannot read firmware/ in {0}. Install extracted firmware NCAs."),
        TR("A firmware NCA cannot be read. Reinstall the firmware dump."),
        TR("Firmware NCA validation failed (code {0}). Check that firmware and prod.keys are compatible."),
        TR("No firmware NCAs found in {0}."),
        TR("Firmware SystemVersion data is missing or unreadable. Install a complete firmware dump."),
        TR("Setup validation failed. Check that firmware and key files are readable and valid."),
    };
    for (const std::string_view pattern : kMessages) {
        const std::size_t hole = pattern.find("{0}");
        if (hole == std::string_view::npos) {
            if (english == pattern) return tr(english);
            continue;
        }
        const std::string_view before = pattern.substr(0, hole);
        const std::string_view after = pattern.substr(hole + 3);
        if (english.size() >= before.size() + after.size() && english.starts_with(before) &&
            english.ends_with(after))
            return fill(tr(std::string(pattern)),
                        {std::string_view{english}.substr(before.size(),
                                                           english.size() - before.size() - after.size())});
    }
    return english;
}

} // namespace

namespace {
// The PS5's users: who is in front, who is signed in, and their names.
struct LoginUsers {
    int id[4];
};
extern "C" int sceUserServiceInitialize(const void* parameters);
extern "C" int sceUserServiceGetForegroundUser(int* user);
extern "C" int sceUserServiceGetLoginUserIdList(LoginUsers* list);
extern "C" int sceUserServiceGetUserName(int user, char* name, std::size_t size);

// The names a profile can take: the signed-in PS5 users', then "Player 1" to "Player 8".
std::vector<std::string> ProfileNames() {
    std::vector<std::string> names;
    LoginUsers users{{-1, -1, -1, -1}};
    if (sceUserServiceGetLoginUserIdList(&users) >= 0) {
        for (const int user : users.id) {
            char name[17]{};
            if (user < 0 || sceUserServiceGetUserName(user, name, sizeof(name)) < 0 || name[0] == '\0') continue;
            if (std::find(names.begin(), names.end(), name) == names.end()) names.emplace_back(name);
        }
    }
    for (int number = 1; number <= static_cast<int>(Eden::Profiles::kMax); ++number) {
        const std::string name = "Player " + std::to_string(number);
        if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
    }
    return names;
}

// save-sync.json follows the profiles: an entry for each, in their order, with their names
// (save_sync_config.h). Only with filesystem access, where the remote config folder is.
void KeepSaveSyncFile(const std::vector<Eden::Profiles::Profile>& profiles) {
    if (!Eden::FilesystemAccess() || profiles.empty()) return;
    std::vector<Eden::SaveSync::Owner> owners;
    for (const auto& profile : profiles) owners.push_back({profile.Key(), profile.name});
    if (!Eden::SaveSync::Reconcile(owners))
        Eden::Report("save sync", "save-sync.json is not readable as JSON: it is left as it is");
}

// ---- save sync ----

std::string SyncFolder() { return Eden::ConfigFile("remote") + "/save-sync"; }
// The games whose save data is still to be synced after they were played, by profile.
std::string PendingFile() { return SyncFolder() + "/pending.json"; }

// A field of a JSON object as text; empty when it is not there or no text (save-sync.json and
// sources.json are edited by hand).
std::string TextOf(const nlohmann::json& object, const char* key) {
    if (!object.is_object()) return {};
    const auto found = object.find(key);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string{};
}
std::string TextOf(const Eden::SaveSync::Json& object, const char* key) {
    if (!object.is_object()) return {};
    const auto found = object.find(key);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string{};
}

// A profile's entry in save-sync.json when it names a backend: what syncs its save data.
struct SyncSetup {
    std::string type;
    nlohmann::json settings;
    bool automatic = true;
};
bool SyncSetupOf(const std::string& profile, SyncSetup* setup) {
    if (!Eden::FilesystemAccess() || profile.empty()) return false;
    const Eden::SaveSync::Config config = Eden::SaveSync::Read();
    const Eden::SaveSync::Entry* entry = config.readable ? Eden::SaveSync::Find(config, profile) : nullptr;
    if (entry == nullptr || entry->type.empty()) return false;
    setup->type = entry->type;
    setup->settings = nlohmann::json::parse(entry->settings.dump(), nullptr, false);
    setup->automatic = config.automatic;
    return true;
}

// The names in a save folder (SaveArchive::Lister): false when it cannot be read whole.
bool ListSaveFolder(const std::string& folder, std::vector<std::string>* names) {
    bool ok = false;
    *names = ListEntries(folder, true, ok);
    if (!ok) return false;
    std::vector<std::string> files = ListEntries(folder, false, ok);
    names->insert(names->end(), files.begin(), files.end());
    return ok;
}

std::vector<std::pair<std::string, std::string>> ReadPending() {
    std::vector<std::pair<std::string, std::string>> pending;
    std::string text;
    if (!Eden::Settings::ReadFile(PendingFile(), text)) return pending;
    const nlohmann::json list = nlohmann::json::parse(text, nullptr, false);
    if (!list.is_array()) return pending;
    for (const nlohmann::json& item : list)
        if (!TextOf(item, "profile").empty() && !TextOf(item, "file").empty())
            pending.emplace_back(TextOf(item, "profile"), TextOf(item, "file"));
    return pending;
}

void WritePending(const std::vector<std::pair<std::string, std::string>>& pending) {
    if (pending.empty()) {
        (void)std::remove(PendingFile().c_str());
        return;
    }
    nlohmann::json list = nlohmann::json::array();
    for (const auto& [profile, file] : pending) list.push_back({{"profile", profile}, {"file", file}});
    std::error_code ignored;
    std::filesystem::create_directories(SyncFolder(), ignored);
    (void)Eden::Settings::WriteFile(PendingFile(), list.dump(2) + "\n");
}

// The servers a profile can be paired with: the download sources whose kind of server can pair,
// with what their entry in save-sync.json starts from (the type, the address, the platform).
struct PairSource {
    std::string name;
    std::string address;
    nlohmann::json settings;
    const Eden::Remote::Pairing* pairing = nullptr;
};
std::vector<PairSource> PairSources() {
    std::vector<PairSource> list;
    std::string text;
    if (!Eden::FilesystemAccess() || !Eden::Settings::ReadFile(Eden::ConfigFile("remote") + "/sources.json", text))
        return list;
    const nlohmann::json document = nlohmann::json::parse(text, nullptr, false);
    if (!document.is_object() || !document.contains("sources") || !document["sources"].is_array()) return list;
    for (const nlohmann::json& source : document["sources"]) {
        if (!source.is_object()) continue;
        // sources.json is written by hand: a field that is no text is not there.
        const std::string type = TextOf(source, "type");
        const std::string url = TextOf(source, "url");
        const Eden::Remote::Backend* backend = Eden::Remote::FindBackend(type);
        if (url.empty() || backend == nullptr || backend->saves == nullptr || backend->pairing == nullptr) continue;
        PairSource item;
        item.name = TextOf(source, "name").empty() ? type : TextOf(source, "name");
        item.address = url;
        item.settings = {{"type", type}, {"url", url}};
        if (source.contains("platform")) item.settings["platform"] = source["platform"];
        item.pairing = backend->pairing;
        list.push_back(std::move(item));
    }
    return list;
}

std::string CurrentProfile(int user) {
    const auto who = Eden::Profiles::Resolve(user);
    return who.profiles.empty() ? std::string{} : who.profiles[static_cast<std::size_t>(who.current)].Key();
}

std::string ProfileName(const std::string& key) {
    for (const auto& profile : Eden::Profiles::Read())
        if (profile.Key() == key) return profile.name;
    return {};
}
} // namespace

Eden::Multiplayer::Snapshot EdenServices::room_status() { return rooms_.GetSnapshot(); }
Eden::Multiplayer::RoomDirectory EdenServices::public_rooms(const std::atomic<bool>& stop) {
    return Eden::Multiplayer::FetchRoomDirectory(Network::network_version, stop);
}
Eden::Multiplayer::Connection EdenServices::room_connection() {
    auto result = Eden::LoadRoomConnection();
    if (result.nickname.empty()) result.nickname = "PlayerPS5";
    return result;
}
bool EdenServices::connect_room(const Eden::Multiplayer::Connection& connection) {
    if (!Eden::SaveRoomConnection(connection)) return false;
    return rooms_.Connect(connection);
}
void EdenServices::remember_room(const Eden::Multiplayer::Connection& connection, bool private_room) {
    if (private_room) {
        (void)Eden::SaveRoomConnection(connection);
        return;
    }
    auto saved = Eden::LoadRoomConnection();
    if (saved.nickname == connection.nickname) return;
    saved.nickname = connection.nickname;
    (void)Eden::SaveRoomConnection(saved);
}
bool EdenServices::connect_public_room(const Eden::Multiplayer::Connection& connection) {
    remember_room(connection, false);
    return rooms_.Connect(connection);
}
void EdenServices::leave_room() { rooms_.Leave(); }
bool EdenServices::can_launch_game() {
    const auto phase = rooms_.GetSnapshot().phase;
    return phase == Eden::Multiplayer::Phase::Idle || phase == Eden::Multiplayer::Phase::Connected;
}
// The session that starts next takes it (headless/main.cpp, Eden::SafeLaunch::Begin).
void EdenServices::arm_safe_launch(std::uint64_t title_id, const std::string& file) {
    const auto mode = graphics_retry_.For(file, title_id);
    Eden::SafeLaunch::Arm(title_id, mode, mode == Eden::GraphicsRecovery::Mode::none ? std::string{} : game_path(file));
}
std::optional<std::string> EdenServices::room_text(int field, const std::string& initial,
                                                const std::atomic<bool>& stop) {
    if (field < 0 || field > 3) return std::nullopt;
    const char16_t* titles[]{u"Room address", u"UDP port", u"Nickname", u"Room password"};
    const std::size_t limits[]{253, 5, 20, 128};
    Eden::TextRequest request;
    request.title = titles[field];
    request.initial = Common::UTF8ToUTF16(initial);
    request.max_length = limits[field];
    request.numbers = field == 1;
    request.password = field == 3;
    const auto answer = Eden::AskSystemKeyboard(request, stop);
    if (answer.outcome == Eden::TextOutcome::unavailable)
        throw std::runtime_error("The system keyboard is unavailable");
    if (answer.outcome != Eden::TextOutcome::accepted) return std::nullopt;
    return Common::UTF16ToUTF8(answer.text);
}

std::optional<std::int64_t> EdenServices::ask_seed(std::int64_t current, const std::atomic<bool>& stop) {
    Eden::TextRequest request;
    request.title = u"RNG seed";
    request.initial = Common::UTF8ToUTF16(current >= 0 ? std::to_string(current) : std::string{});
    request.max_length = 10;  // 4294967295
    request.numbers = true;
    const auto answer = Eden::AskSystemKeyboard(request, stop);
    if (answer.outcome == Eden::TextOutcome::unavailable)
        throw std::runtime_error("The system keyboard is unavailable");
    if (answer.outcome != Eden::TextOutcome::accepted) return std::nullopt;
    return Eden::RngSeedFromText(Common::UTF16ToUTF8(answer.text));
}

std::optional<std::string> EdenServices::ask_search(const std::string& current, const std::atomic<bool>& stop) {
    Eden::TextRequest request;
    request.title = u"Search games";
    request.initial = Common::UTF8ToUTF16(current);
    request.max_length = 64;
    const auto answer = Eden::AskSystemKeyboard(request, stop);
    if (answer.outcome == Eden::TextOutcome::unavailable)
        throw std::runtime_error("The system keyboard is unavailable");
    if (answer.outcome != Eden::TextOutcome::accepted) return std::nullopt;
    return Common::UTF16ToUTF8(answer.text);
}

// The Library's favorites (Nightshade's layout): {"games": [file, ...]} in the config folder.
static std::string FavoritesFile() { return Eden::ConfigFile("favorites.json"); }

std::vector<std::string> EdenServices::favorites() {
    std::vector<std::string> files;
    std::string text;
    if (!Eden::Settings::ReadFile(FavoritesFile(), text)) return files;
    const auto document = Eden::Settings::Json::parse(text, nullptr, false);
    if (!document.is_object() || !document.contains("games") || !document.at("games").is_array()) return files;
    for (const auto& entry : document.at("games"))
        if (entry.is_string() && !entry.get<std::string>().empty()) files.push_back(entry.get<std::string>());
    return files;
}

bool EdenServices::set_favorite(const std::string& file, bool favorite) {
    std::vector<std::string> files = favorites();
    const auto at = std::find(files.begin(), files.end(), file);
    if (favorite == (at != files.end())) return true;
    if (favorite) files.push_back(file);
    else files.erase(at);
    Eden::Settings::Json document = Eden::Settings::Json::object();
    document["games"] = files;
    return Eden::Settings::WriteFile(FavoritesFile(),
        document.dump(2, ' ', false, Eden::Settings::Json::error_handler_t::replace) + "\n");
}

std::optional<std::vector<Nightshade::Collections::Group>> EdenServices::collections() {
    return Eden::GameCollections::Load();
}

Nightshade::Collections::Result EdenServices::create_collection(const std::string& name, const std::string& first_game) {
    return Eden::GameCollections::Create(name, first_game);
}

Nightshade::Collections::Result EdenServices::set_collection_membership(const std::string& name, const std::string& game, bool included) {
    return Eden::GameCollections::SetMembership(name, game, included);
}

std::optional<std::string> EdenServices::ask_collection_name(const std::atomic<bool>& stop) {
    Eden::TextRequest request;
    request.title = u"Collection name";
    request.max_length = 32;
    const auto answer = Eden::AskSystemKeyboard(request, stop);
    if (answer.outcome == Eden::TextOutcome::unavailable)
        throw std::runtime_error("The system keyboard is unavailable");
    if (answer.outcome != Eden::TextOutcome::accepted) return std::nullopt;
    return Common::UTF16ToUTF8(answer.text);
}

EdenServices::EdenServices(std::string launch_error, Eden::Multiplayer::RoomClient& rooms,
                           Eden::GraphicsRecovery::Offer graphics_retry)
    : rooms_(rooms), launch_error_(std::move(launch_error)), graphics_retry_(std::move(graphics_retry)) {
    (void)mkdir(Eden::ConfigDir().c_str(), 0777);
    // The folder the wallpapers are put in (docs/WALLPAPERS.md), so it exists to be filled.
    (void)mkdir(Eden::WallpapersDir().c_str(), 0777);
    // Back up to USB: the data folder, less what the games folder keeps there, to /mnt/usb0 to 7.
    {
        Eden::Backup::Setup backup;
        backup.data = Eden::kDataDir;
        backup.games = Eden::GamesDir();
        backup.drives = Eden::Backup::UsbDrives();
        backup.version = Eden::kAppVersion;
        backup.access = Eden::FilesystemAccess();
        backup.platform = Eden::Backup::Native();
        backup_ = std::make_unique<Eden::Backup::Worker>(std::move(backup));
    }
    // Who is playing (profiles.h): the profile this PS5 user chose last, else the one chosen last.
    (void)sceUserServiceInitialize(nullptr); // already done by the controller code: refused, harmless
    if (sceUserServiceGetForegroundUser(&user_) < 0) user_ = -1;
    const auto who = Eden::Profiles::Resolve(user_);
    if (!who.profiles.empty())
        Eden::Report("profile", (who.profiles[static_cast<std::size_t>(who.current)].name + " (" +
                                 std::to_string(who.current + 1) + " of " + std::to_string(who.profiles.size()) +
                                 ")").c_str());
    KeepSaveSyncFile(who.profiles);
    setup_ = eden_startup_error();
    if (Eden::FilesystemAccess()) {
        library_roots_ = Nightshade::Systems::ReadLibraryRoots(Eden::kDataDir);
        phone_transfer_configured_ = Eden::FileExists(Eden::ConfigFile("phone-transfer.json"));
        const auto cover_origin = Nightshade::Network::ConfiguredOrigin(Eden::ConfigFile("cover-service.txt"));
        if (!cover_origin.empty())
            automatic_covers_ = std::make_unique<Nightshade::AutomaticCovers::Worker>(
                cover_origin, Eden::CoversDir() + "/automatic");
        if (!library_roots_.error.empty()) Eden::Report("systems", library_roots_.error.c_str());
    }
    Eden::Report("setup", setup_.empty() ? "Keys and firmware startup checks passed" : setup_.c_str());
    // A games folder of its own that is not there (a USB drive not plugged in): the Library finds no
    // games in it, and no download goes there, which would make its folders on the console's own
    // storage instead.
    const bool games_there = Eden::GamesDir() == Eden::AssetsDir() || Eden::DirectoryExists(Eden::GamesDir());
    if (!games_there)
        Eden::Report("games folder", ("Not found: " + Eden::GamesDir() + " (\"games_folder\"); no games are listed "
                                      "from it and downloads wait until it is there").c_str());
    // The download sources' games and the download queue (remote/remote.h): only with filesystem access,
    // where the game files folder can be written.
    if (Eden::FilesystemAccess() && games_there)
        Eden::Remote::Start({Eden::ConfigFile("remote"), Eden::CoversDir(), Eden::GamesPath("roms"),
                             Eden::GamesPath("updates"), Eden::GamesPath(".remote-downloads")},
                            WriteCover, ListFolder);
    // The games played since their save data was last synced after them.
    if (Eden::FilesystemAccess()) {
        std::vector<SyncJob> jobs;
        for (const auto& [profile, file] : ReadPending()) jobs.push_back({profile, file});
        if (!jobs.empty()) StartSync(std::move(jobs), false);
    }
}

EdenServices::~EdenServices() {
    stop_phone_transfer();
    if (phone_transfer_thread_.joinable()) phone_transfer_thread_.join();
    automatic_covers_.reset();
    if (Eden::FilesystemAccess()) Eden::Remote::Stop();
    {
        const std::lock_guard lock(sync_lock_);
        sync_stop_ = true;
    }
    sync_changed_.notify_all();
    if (sync_thread_.joinable()) sync_thread_.join();
    pair_stop_ = true;
    if (pair_thread_.joinable()) pair_thread_.join();
}

std::string EdenServices::CoverFor(const std::string& file, const std::string& local,
                                   Nightshade::Systems::System system, const std::string& path, std::uint64_t title_id) {
    auto selected = SelectedCover(file, local);
    if (!selected.empty() || !automatic_covers_) return selected;
    if (auto media = Nightshade::AutomaticCovers::DescribeMedia(system, path, title_id))
        return automatic_covers_->Remember(file, std::move(*media));
    return {};
}

pe::ui::Home EdenServices::home() {
    const std::lock_guard lock(bridge_);
    const auto roots = LibraryRootsSnapshot();
    pe::ui::Home home;
    // Access to the library is independent of any one console's firmware. Launch checks
    // each game separately, so missing Switch keys cannot hide a Game Boy library.
    home.setup_ready = Eden::FilesystemAccess();
    if (!Eden::FilesystemAccess()) {
        // No data is kept anywhere else (storage_paths.h): say so, and start nothing.
        home.status = fill(tr("Nightshade could not get access to the console's storage, so it cannot read your settings, saves and games. Nothing was changed. Close Nightshade and open it again. (Code {0})"),
                           {std::to_string(Eden::FilesystemAccessStatus())});
    } else if (!setup_.empty() && launch_error_.empty()) {
        home.status = fill(tr("Setup required: {0} Open Settings, Game files to choose the folder that holds your "
                              "keys, firmware and roms folders (or add the files to {1}), then reopen Nightshade."),
                           {SetupMessage(setup_), Eden::AssetsDir()});
    } else if (launch_error_.starts_with(Eden::Crash::kNotice)) {
        // The previous run ended with a crash report (headless/crash_report.h).
        home.status = fill(tr("Nightshade stopped because of an error. A report was saved to {0}."),
                           {launch_error_.substr(Eden::Crash::kNotice.size())});
        home.launch_failed = true;
    } else if (!launch_error_.empty()) {
        home.status = fill(tr("Game could not start: {0} Details: {1}"),
                           {LaunchError(launch_error_), Eden::LogFile("stderr.log")});
        home.launch_failed = true;
    }

    const auto exists = [&](const std::string& file) {
        if (Nightshade::Systems::IsSystemKey(file))
            return home.setup_ready && Nightshade::Systems::Resolve(file, roots.roots).has_value();
        return game_exists(file);
    };
    home.last_file = Eden::LoadLastGame();
    // A game no longer in the game files folder is not offered: the most recent one that is
    // takes its place (or none).
    if (!home.last_file.empty() && !exists(home.last_file)) {
        home.last_file.clear();
        for (const auto& name : Eden::LoadRecentGames()) {
            if (exists(name)) {
                home.last_file = name;
                break;
            }
        }
    }
    const std::string last_path = Eden::GamesPath("roms/" + home.last_file);
    home.last_exists = !home.last_file.empty() && exists(home.last_file);
    const bool system_game = Nightshade::Systems::IsSystemKey(home.last_file);
    if (system_game) {
        if (const auto game = Nightshade::Systems::Resolve(home.last_file, roots.roots)) {
            home.last_title = game->name;
            home.last_cover = CoverFor(home.last_file, game->cover, game->system, game->path);
            home.last_caption = std::string(Nightshade::Systems::Describe(game->system).name);
        }
    } else if (!home.last_file.empty()) {
        std::string title = GameTitle(home.last_file);
        std::string cover = SelectedCover(home.last_file, CoverPath(home.last_file));
        bool has_cover = Eden::FileExists(cover);
        if (home.last_exists && setup_.empty() && home.setup_ready && !has_cover) {
            cover = EnsureCover(home.last_file, &title);
            has_cover = !cover.empty();
        }
        home.last_title = title;
        home.last_caption = home.last_exists ? tr("Last game opened") :
                                               tr("ROM missing from the game files folder");
        home.last_caption_warning = !home.last_exists;
        if (has_cover) home.last_cover = cover;
    }
    // The last game's update and DLC and the language it will use; when it does not offer the
    // chosen one, the caption says so.
    if (!system_game && home.setup_ready && setup_.empty() && home.last_exists) {
        eden_scan_addons(Eden::GamesPath("updates").c_str(), Eden::GamesPath("roms").c_str(),
                         Eden::AssetsPath("keys").c_str());
        const uint64_t title_id = eden_game_title_id(last_path.c_str());
        const GameLanguage language = LanguageFor(last_path, title_id, Eden::PreferencesFor(title_id).language);
        home.last_title_id = title_id;
        if (home.last_cover.empty())
            home.last_cover = CoverFor(home.last_file, {}, Nightshade::Systems::System::switch1, last_path, title_id);
        home.last_addons = AddOnSummary(title_id);
        home.last_language = language.label;
        if (!language.note.empty()) {
            home.last_caption = language.note;
            home.last_caption_warning = true;
        }
    }

    if (home.launch_failed && home.setup_ready && setup_.empty()) {
        if (!graphics_retry_.graphics_failure) {
            if (home.last_exists && home.last_title_id != 0) home.safe_launch_file = home.last_file;
        } else if (graphics_retry_.mode != Eden::GraphicsRecovery::Mode::none && exists(graphics_retry_.file)) {
            const auto game_path = Eden::GamesPath("roms/" + graphics_retry_.file);
            home.graphics_retry = graphics_retry_.For(graphics_retry_.file, eden_game_title_id(game_path.c_str()));
            if (home.graphics_retry != Eden::GraphicsRecovery::Mode::none) home.safe_launch_file = graphics_retry_.file;
        }
    }
    auto history = Eden::LoadRecentGames();
    if (history.empty() && home.last_exists) {
        if (!Eden::SaveRecentGame(home.last_file))
            Eden::Report("history", "Could not seed recent games from last played game");
        history.push_back(home.last_file);
    }
    const auto profile_key = home.setup_ready ? CurrentProfile(user_) : std::string{};
    const auto profile = Eden::Settings::Load(Eden::SettingsFile());
    const auto frames = Eden::ConfigFile("recent-frames");
    for (const auto& name : history) {
        const auto activity = Eden::ReadRecentActivity(profile, name);
        if (Nightshade::Systems::IsSystemKey(name)) {
            if (const auto game = Nightshade::Systems::Resolve(name, roots.roots))
                home.recents.push_back({name, game->name, CoverFor(name, game->cover, game->system, game->path), game->system,
                                        activity.seconds, activity.last_exit_saved,
                                        Nightshade::RecentFrames::Current(frames, profile_key, name),
                                        Nightshade::Systems::HasNativeFrameResume(game->system, profile_key, name)});
        } else if (IsFile(Eden::GamesPath("roms/" + name))) {
            home.recents.push_back({name, GameTitle(name), EnsureCover(name), Nightshade::Systems::System::switch1,
                                    activity.seconds, false, Nightshade::RecentFrames::Current(frames, profile_key, name)});
        }
    }
    const int installed = CountInstalledGames();
    home.system_status = fill(installed == 1 ? tr("{0} game installed") : tr("{0} games installed"),
                              {std::to_string(installed)}) +
        "  /  " + (home.setup_ready && setup_.empty() ? tr("Firmware ready") : tr("Setup required"));
    if (!roots.error.empty()) home.status = roots.error;
    return home;
}

std::string EdenServices::clock() {
    const std::time_t now = std::time(nullptr);
    char label[32]{};
    if (const std::tm* local = std::localtime(&now))
        (void)std::strftime(label, sizeof(label), "%H:%M", local);
    return label;
}

unsigned EdenServices::controllers() { return radio_input_controllers(); }
void EdenServices::vibration_pulse(int percent) {
    if (percent > 0) radio_input_pulse(static_cast<unsigned>(percent));
}

std::string EdenServices::version() {
    // "01.000.040" reads as v1.000.040.
    const char* text = Eden::kAppVersion;
    while (text[0] == '0' && text[1] != '.' && text[1] != '\0') ++text;
    return std::string("v") + text;
}

std::vector<pe::ui::Game> EdenServices::games() {
    // The launcher reads the list beside its menu (pe/ui/library.cpp), so the metadata reader
    // is used by one thread at a time.
    const std::lock_guard lock(bridge_);
    std::vector<pe::ui::Game> games;
    (void)mkdir(Eden::ConfigDir().c_str(), 0777);
    (void)mkdir(Eden::CoversDir().c_str(), 0777);
    // Without a roms folder there are still the download sources' games.
    const std::vector<std::string> files = GameFiles();
    using Nightshade::Systems::FileStamp;
    const auto keys_dir = Eden::AssetsPath("keys");
    const auto key_stamps = [&] {
        decltype(switch_metadata_keys_) stamps;
        // These are the input files the existing Eden key manager consults.
        // Observe their identities without reading or retaining key bytes.
        for (const char* name : {"prod.keys", "prod.keys_autogenerated", "dev.keys", "dev.keys_autogenerated",
                                 "title.keys", "title.keys_autogenerated", "console.keys", "console.keys_autogenerated"}) {
            const auto path = keys_dir + "/" + name;
            stamps.emplace(path, FileStamp::Read(path, true));
        }
        return stamps;
    };
    auto keys = key_stamps();
    // A change to any key input invalidates the previous metadata pass.
    const bool reuse_metadata = keys == switch_metadata_keys_;
    decltype(switch_metadata_) seen_metadata;
    constexpr std::size_t kMaxCachedMetadata = 4096;
    eden_scan_addons(Eden::GamesPath("updates").c_str(), Eden::GamesPath("roms").c_str(), keys_dir.c_str());
    // The download sources' games, each title once: one that is on the console can be downloaded
    // again, and is deleted from the console in its settings.
    const std::vector<Eden::Remote::Title> titles = Titles();
    const std::map<std::string, std::string> names = SourceNames();
    std::vector<bool> local(titles.size(), false);
    const auto sources_of = [&](const Eden::Remote::Title& title) {
        std::vector<std::string> sources;
        for (const Eden::Remote::Game& game : title.games)
            sources.push_back(names.contains(game.source) ? names.at(game.source) : game.source);
        return sources;
    };
    for (const std::string& file : files) {
        // NSP, XCI, NSZ, XCZ, NRO; "NSO (advanced)" and the like for the advanced files (game_files.h).
        std::string format = Eden::LibraryFormat(file);
        if (Eden::IsAdvancedFile(file)) format = fill(tr("{0} (advanced)"), {format});
        const std::string path = Eden::GamesPath("roms/" + file);
        const auto stamp = FileStamp::Read(path, true);
        if (!stamp) continue;
        pe::ui::Game game;
        game.name = CleanTitle(file);
        game.format = format;
        game.size = SizeLabel(static_cast<double>(stamp->size));
        game.file = file;
        const std::string cover = CoverPath(file);
        // NCA/NAX and unpacked ExeFS metadata can depend on neighboring files.
        const bool cacheable = Eden::IsGameFile(file) || Eden::IsHomebrewFile(file) ||
                               Eden::EndsWithNoCase(file, ".kip") || Eden::EndsWithNoCase(file, ".nso");
        // A game whose data cannot be read is still listed, by its file name.
        try {
            const auto previous = cacheable && reuse_metadata ? switch_metadata_.find(path) : switch_metadata_.end();
            if (previous != switch_metadata_.end() && previous->second.stamp == *stamp &&
                (!previous->second.wrote_cover || Eden::FileExists(cover))) {
                if (!previous->second.title.empty()) game.name = previous->second.title;
                game.title_id = previous->second.title_id;
                if (seen_metadata.size() < kMaxCachedMetadata)
                    seen_metadata.emplace(path, std::move(previous->second));
            } else {
                char title[513]{};
                // The cover is replaced in one step: the menu may be loading the old one right now.
                const std::string staged = cover + ".new";
                const int metadata = eden_extract_game_metadata(path.c_str(), keys_dir.c_str(), staged.c_str(), title, sizeof(title));
                if (metadata & EDEN_METADATA_TITLE) {
                    game.name = title;
                    SaveTitle(file, game.name);
                }
                const bool wrote_cover = (metadata & EDEN_METADATA_COVER) && std::rename(staged.c_str(), cover.c_str()) == 0;
                if (wrote_cover) game.cover = cover;
                else (void)std::remove(staged.c_str());
                game.title_id = eden_game_title_id(path.c_str());
                if (cacheable && seen_metadata.size() < kMaxCachedMetadata && (metadata || game.title_id) &&
                    (wrote_cover || !(metadata & EDEN_METADATA_COVER)) && FileStamp::Read(path, true) == stamp) {
                    seen_metadata.emplace(path, SwitchMetadata{*stamp, (metadata & EDEN_METADATA_TITLE) ? title : "",
                                                               game.title_id, wrote_cover});
                }
            }
            if (const std::string folder = GameFolderOf(file); game.title_id && !folder.empty()) {
                const std::lock_guard folders(game_folders_lock_);
                game_folders_[game.title_id] = folder;
            }
            // The game's own language (Library > Game settings > Language) or Settings > Language.
            const GameLanguage language = LanguageFor(path, game.title_id, Eden::PreferencesFor(game.title_id).language);
            game.addons = AddOnSummary(game.title_id);
            game.addons_short = AddOnSummary(game.title_id, true);
            game.language = language.label;
            game.language_note = language.note;
        } catch (const std::exception& error) {
            Eden::Report("library", (file + ": " + error.what()).c_str());
        }
        game.cover = CoverFor(file, game.cover.empty() && Eden::FileExists(cover) ? cover : game.cover,
                              Nightshade::Systems::System::switch1, path, game.title_id);
        games.push_back(std::move(game));
    }
    if (key_stamps() == keys) {
        switch_metadata_keys_ = std::move(keys);
        switch_metadata_ = std::move(seen_metadata);
    } else {
        switch_metadata_keys_.clear();
        switch_metadata_.clear();
    }
    // The games on the console, for other homebrew to read (library_file.h): a forwarder maker
    // lists them with their names and covers.
    if (Eden::FilesystemAccess()) {
        std::vector<Eden::LibraryFile::Game> listed;
        for (const pe::ui::Game& game : games) {
            const std::string cover = game.cover;
            listed.push_back({game.file, Eden::GamesPath("roms/" + game.file), game.name, game.title_id,
                              Eden::FileExists(cover) ? cover : std::string{}});
        }
        if (!Eden::LibraryFile::Write(std::string{Eden::kDataDir} + "/library.json",
                                      Eden::LibraryFile::Text(Eden::AssetsDir(), listed)))
            Eden::Report("library", "Could not write library.json");
    }
    // Which games of the console a title is: by title ID, by name or by file (Remote::SameAsLocal).
    for (pe::ui::Game& game : games) {
        const std::string normal_name = Eden::Remote::NormalName(game.name);
        for (std::size_t i = 0; i < titles.size(); ++i)
            if (std::any_of(titles[i].games.begin(), titles[i].games.end(), [&](const Eden::Remote::Game& entry) {
                    return Eden::Remote::SameAsLocal(entry, game.title_id, normal_name, game.file);
                })) {
                game.sources = sources_of(titles[i]);
                game.key = titles[i].key;
                local[i] = true;
                break;
            }
    }
    // The titles that are not on the console (yet); one that is shows as above.
    for (std::size_t i = 0; i < titles.size(); ++i) {
        if (local[i]) continue;
        const Eden::Remote::Game& entry = titles[i].games.front();
        pe::ui::Game game;
        game.name = entry.name.empty() ? CleanTitle(entry.file) : entry.name;
        game.format = entry.file.size() > 4 ? entry.file.substr(entry.file.size() - 3) : std::string{};
        std::transform(game.format.begin(), game.format.end(), game.format.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        game.size = entry.size > 0 ? SizeLabel(static_cast<double>(entry.size)) : std::string{"-"};
        game.file = entry.file;
        // The first source's cover, or another one's when it has none.
        for (const Eden::Remote::Game& other : titles[i].games)
            if (game.cover.empty()) game.cover = other.cover;
        game.sources = sources_of(titles[i]);
        game.key = titles[i].key;
        game.remote = true;
        // Played where it lies, when one of its sources sends it so ("stream": true).
        game.stream = Eden::Remote::StreamPathOf(titles[i]);
        games.push_back(std::move(game));
    }
    // Other consoles are explicitly assigned to roots: do not ask Eden to identify them,
    // merge them with Switch download sources, or export them as Switch forwarders.
    if (Eden::FilesystemAccess()) {
        const auto roots = LibraryRootsSnapshot();
        const std::string cache = Eden::ConfigDir() + "/library-probes.txt";
        if (!library_probes_loaded_) {
            (void)library_probes_.load(cache);
            library_probes_loaded_ = true;
        }
        const auto library = Nightshade::Systems::Scan(roots.roots, {}, &library_probes_);
        if (library_probes_.dirty()) (void)library_probes_.save(cache);
        using Nightshade::Systems::System;
        std::map<System, std::string> firmware_checks;
        for (const auto& entry : library.games) {
            pe::ui::Game game;
            game.name = entry.name;
            game.format = entry.format;
            game.size = entry.folder ? std::string{} : SizeLabel(static_cast<double>(entry.bytes));
            game.file = entry.key;
            game.cover = CoverFor(entry.key, entry.cover, entry.system, entry.path);
            game.system = entry.system;
            game.launch_problem = SystemEngineProblem(entry.system);
            if (game.launch_problem.empty()) game.launch_problem =
                Nightshade::Systems::NativeMediaProblem(entry.system, entry.path, entry.folder);
            if (game.launch_problem.empty() && Nightshade::Systems::NativeFirmwareRequired(entry.system, entry.path)) {
                auto [check, inserted] = firmware_checks.try_emplace(entry.system);
                if (inserted) check->second = Nightshade::Systems::NativeFirmwareProblem(entry.system, Eden::kDataDir, entry.path);
                game.launch_problem = check->second;
            }
            games.push_back(std::move(game));
        }
        for (const auto& issue : library.issues) {
            // Empty default folders are ordinary. Limits and unreadable configured folders
            // remain in the diagnostics instead of being reported as a successful full scan.
            if (issue.problem != Nightshade::Systems::Problem::inaccessible ||
                Eden::DirectoryExists(issue.path))
                Eden::Report("systems", (issue.path + ": " + issue.detail).c_str());
        }
    }
    std::sort(games.begin(), games.end(),
              [](const pe::ui::Game& a, const pe::ui::Game& b) { return a.name < b.name; });
    return games;
}

std::string EdenServices::game_path(const std::string& file) {
    // The system key is a typed launch request, never a Switch ROM path.
    if (Nightshade::Systems::IsSystemKey(file))
        return game_launch_problem(file).empty() ? file : std::string{};
    // A game played where it lies is started by its path as it is (headless/streamed_game.h).
    Eden::Remote::Game streamed;
    if (StreamedGameOf(file, &streamed)) return file;
    return Eden::GamesPath("roms/" + file);
}

bool EdenServices::take_update(pe::ui::UpdateOffer* offer) {
    Eden::UpdateNotice::Offer found;
    if (!Eden::UpdateNotice::Take(&found)) return false;
    offer->version = found.version;
    offer->size = found.size;
    offer->installable = found.installable;
    offer->notes = found.notes;
    offer->notes_truncated = found.notes_truncated;
    offer->test_build = found.test_build;
    offer->title = found.title;
    return true;
}

std::string EdenServices::update_source() { return Eden::UpdateNotice::Source(); }

bool EdenServices::start_update() { return Eden::UpdateNotice::Begin(); }

pe::ui::UpdateStatus EdenServices::update_status() {
    const Eden::UpdateNotice::Progress progress = Eden::UpdateNotice::Poll();
    pe::ui::UpdateStatus status;
    status.phase = static_cast<pe::ui::UpdatePhase>(progress.phase);  // the same order
    status.done = progress.done;
    status.total = progress.total;
    status.error = progress.error;
    return status;
}

void EdenServices::cancel_update() { Eden::UpdateNotice::Cancel(); }

bool EdenServices::apply_update() { return Eden::UpdateNotice::Apply(); }

void EdenServices::finish_update() { Eden::UpdateNotice::Finish(); }

// Settings > Apps (apps.h).
std::vector<pe::ui::AppState> EdenServices::apps() { return Eden::Apps::List(); }

void EdenServices::refresh_apps(bool releases) { Eden::Apps::Refresh(releases); }

bool EdenServices::install_app(int app, std::string* reason) { return Eden::Apps::Install(app, reason); }

pe::ui::AppJob EdenServices::app_job() { return Eden::Apps::Poll(); }

void EdenServices::cancel_app() { Eden::Apps::Cancel(); }

void EdenServices::finish_app() { Eden::Apps::Finish(); }

pe::ui::AppOpen EdenServices::open_app(int app, std::string* reason) { return Eden::Apps::Open(app, reason); }

// Settings > Diagnostics > Back up to USB (backup.h): /data/prosperoeden to a USB drive.
void EdenServices::refresh_backup() { backup_->Refresh(); }

pe::ui::BackupStatus EdenServices::backup_status() { return backup_->Status(); }

bool EdenServices::start_backup(int drive, std::string* reason) { return backup_->Start(drive, reason); }

void EdenServices::cancel_backup() { backup_->Cancel(); }

void EdenServices::finish_backup() { backup_->Finish(); }

std::vector<pe::ui::Profile> EdenServices::profiles() {
    const auto who = Eden::Profiles::Resolve(user_);
    std::vector<pe::ui::Profile> list;
    for (std::size_t index = 0; index < who.profiles.size(); ++index)
        list.push_back({who.profiles[index].name, static_cast<int>(index) == who.current});
    return list;
}

std::string EdenServices::profile_key(int index) {
    const auto who=Eden::Profiles::Resolve(user_);
    return index>=0 && index<static_cast<int>(who.profiles.size()) ? who.profiles[index].Key() : std::string{};
}

bool EdenServices::choose_profile(int index) {
    if (rooms_.GetSnapshot().phase != Eden::Multiplayer::Phase::Idle) return false;
    const auto who = Eden::Profiles::Resolve(user_);
    if (index < 0 || index >= static_cast<int>(who.profiles.size())) return false;
    const auto& profile = who.profiles[static_cast<std::size_t>(index)];
    if (!Eden::Profiles::Choose(profile, user_)) return false;
    Eden::Report("profile", ("Now playing: " + profile.name).c_str());
    return true;
}

int EdenServices::add_profile() {
    auto list = Eden::Profiles::Read();
    if (list.empty() || list.size() >= Eden::Profiles::kMax) return -1;
    // A signed-in PS5 user's name when no profile has it yet, else the next "Player" name.
    std::string name = Eden::Profiles::FreeName(list);
    for (const std::string& candidate : ProfileNames()) {
        if (std::none_of(list.begin(), list.end(), [&](const auto& p) { return p.name == candidate; })) {
            name = candidate;
            break;
        }
    }
    list.push_back(Eden::Profiles::Make(name));
    if (!Eden::Profiles::Write(list)) return -1;
    // It starts with the settings of whoever made it; from then on they are its own.
    (void)Eden::Profiles::Seed(list.back());
    KeepSaveSyncFile(list);
    Eden::Report("profile", ("Added: " + name).c_str());
    return static_cast<int>(list.size()) - 1;
}

bool EdenServices::rename_profile(int index, int step) {
    auto list = Eden::Profiles::Read();
    if (index < 0 || index >= static_cast<int>(list.size())) return false;
    auto& profile = list[static_cast<std::size_t>(index)];
    // The names nobody else has; this profile's own name keeps its place among them.
    std::vector<std::string> names;
    for (const std::string& name : ProfileNames()) {
        const bool taken = std::any_of(list.begin(), list.end(), [&](const auto& other) {
            return &other != &profile && other.name == name;
        });
        if (!taken) names.push_back(name);
    }
    if (names.empty()) return false;
    const auto at = std::find(names.begin(), names.end(), profile.name);
    const int count = static_cast<int>(names.size());
    const int from = at == names.end() ? (step > 0 ? -1 : 0) : static_cast<int>(at - names.begin());
    profile.name = names[static_cast<std::size_t>(((from + step) % count + count) % count)];
    if (!Eden::Profiles::Write(list)) return false;
    KeepSaveSyncFile(list);
    return true;
}

bool EdenServices::remove_profile(int index) {
    const auto who = Eden::Profiles::Resolve(user_);
    auto list = who.profiles;
    if (list.size() < 2 || index < 0 || index >= static_cast<int>(list.size()) || index == who.current) return false;
    const std::string name = list[static_cast<std::size_t>(index)].name;
    const auto gone = list[static_cast<std::size_t>(index)];
    list.erase(list.begin() + index);
    if (!Eden::Profiles::Write(list)) return false;
    (void)Eden::Profiles::Forget(gone);
    KeepSaveSyncFile(list);
    // Its save data stays where it is (nand/user/save/.../<ID>): removing a name destroys nothing.
    Eden::Report("profile", ("Removed from the list: " + name + " (its save data stays on the console)").c_str());
    return true;
}

bool EdenServices::game_exists(const std::string& file) {
    if (Nightshade::Systems::IsSystemKey(file))
        return Eden::FilesystemAccess() && Nightshade::Systems::Resolve(file, LibraryRootsSnapshot().roots).has_value();
    // A game played where it lies: while its source has it and sends it so.
    Eden::Remote::Game streamed;
    if (StreamedGameOf(file, &streamed)) return true;
    return Eden::ValidRomPath(file) && IsFile(Eden::GamesPath("roms/" + file));
}

std::string EdenServices::game_launch_problem(const std::string& file) {
    if (!Eden::FilesystemAccess()) return "Console storage is not accessible. Reopen Nightshade after enabling access.";
    if (!Nightshade::Systems::IsSystemKey(file))
        return setup_.empty() ? std::string{} : SetupMessage(setup_);
    const auto roots = LibraryRootsSnapshot();
    const auto game = Nightshade::Systems::Resolve(file, roots.roots);
    if (!game) return roots.error.empty() ?
        "This game's drive or file is unavailable. Reconnect the drive and refresh the Library." : roots.error;
    if (const auto problem = SystemEngineProblem(game->system); !problem.empty()) return problem;
    return Nightshade::Systems::NativeSetupProblem(game->system, Eden::kDataDir, game->path, game->folder);
}

std::string EdenServices::system_settings_problem(const std::string& file) {
    if (!Eden::FilesystemAccess()) return "Console storage is not accessible. Reopen Nightshade after enabling access.";
    const auto roots = LibraryRootsSnapshot();
    const auto game = Nightshade::Systems::Resolve(file, roots.roots);
    if (!game) return roots.error.empty() ?
        "This game's drive or file is unavailable. Reconnect the drive and refresh the Library." : roots.error;
    return SystemEngineProblem(game->system);
}

bool EdenServices::docked(std::uint64_t title_id) { return Eden::LoadGameDocked(title_id); }

bool EdenServices::set_docked(std::uint64_t title_id, bool docked) {
    return Eden::SaveGameDocked(title_id, docked);
}

static_assert(pe::ui::kGameButtons == Eden::kGameButtons && pe::ui::kPadButtons == Eden::kPadButtons &&
              pe::ui::kDefaultMapping == Eden::kDefaultMapping, "the launcher's button mapping differs");
static_assert(std::tuple_size_v<decltype(pe::ui::GameSettings::performance)> == Eden::kPerformanceSwitches);
static_assert(std::size(pe::ui::kSpeedLimitPercents) == std::size(Eden::kSpeedLimitPercent) &&
                  pe::ui::kSpeedLimitPercents[0] == Eden::kSpeedLimitPercent[0] &&
                  pe::ui::kSpeedLimitPercents[1] == Eden::kSpeedLimitPercent[1] &&
                  pe::ui::kSpeedLimitPercents[2] == Eden::kSpeedLimitPercent[2] &&
                  pe::ui::kSpeedLimitPercents[3] == Eden::kSpeedLimitPercent[3] &&
                  pe::ui::kSpeedLimitPercents[4] == Eden::kSpeedLimitPercent[4],
              "the launcher's speed limits differ");

pe::ui::GameSettings EdenServices::game_settings(std::uint64_t title_id) {
    const Eden::GameSettings saved = Eden::LoadGameSettings(title_id);
    pe::ui::GameSettings result;
    result.renderer = saved.renderer;
    result.resolution = saved.resolution;
    result.filter = saved.upscaling_filter;
    result.astc = saved.astc_textures;
    result.refresh = saved.refresh;
    result.hud = saved.hud;
    result.hud_size = saved.hud_size;
    result.hud_corner = saved.hud_corner;
    result.frame_gen = saved.frame_gen;
    result.frame_gen_method = saved.frame_gen_method;
    result.frame_gen_target = saved.frame_gen_target;
    result.frame_gen_multiplier = saved.frame_gen_multiplier;
    ReadPostPresets(title_id);
    result.post_processing = saved.post_processing ? PostPresetIndex(*saved.post_processing) : -1;
    result.volume = saved.volume;
    result.mute = saved.mute;
    result.vibration = saved.vibration;
    result.language = saved.language;
    result.controller = saved.controller;
    result.own_mapping = saved.own_mapping;
    result.mapping = saved.mapping;
    result.performance = saved.performance;
    result.rng_seed = saved.rng_seed;
    result.speed_limit = saved.speed_limit;
    result.memory_layout = saved.memory_layout;
    return result;
}

bool EdenServices::set_game_settings(std::uint64_t title_id, const pe::ui::GameSettings& settings) {
    Eden::GameSettings value;
    value.renderer = settings.renderer;
    value.resolution = settings.resolution;
    value.upscaling_filter = settings.filter;
    value.astc_textures = settings.astc;
    value.refresh = settings.refresh;
    value.hud = settings.hud;
    value.hud_size = settings.hud_size;
    value.hud_corner = settings.hud_corner;
    value.frame_gen = settings.frame_gen;
    value.frame_gen_method = settings.frame_gen_method;
    value.frame_gen_target = settings.frame_gen_target;
    value.frame_gen_multiplier = settings.frame_gen_multiplier;
    if (settings.post_processing >= 0) {
        ReadPostPresets(title_id);
        value.post_processing = PostPresetName(settings.post_processing);
    }
    value.volume = settings.volume;
    value.mute = settings.mute;
    value.vibration = settings.vibration;
    value.language = settings.language;
    value.controller = settings.controller;
    value.own_mapping = settings.own_mapping;
    value.mapping = settings.mapping;
    value.performance = settings.performance;
    value.rng_seed = settings.rng_seed;
    value.speed_limit = settings.speed_limit;
    value.memory_layout = settings.memory_layout;
    const bool saved = Eden::SaveGameSettings(title_id, value);
    if (!saved) Eden::Report("settings", "Could not write game settings");
    return saved;
}

pe::ui::Preferences EdenServices::preferences() {
    const Eden::Preferences saved = Eden::LoadPreferences();
    pe::ui::Preferences result;
    result.hud = saved.hud;
    result.hud_size = saved.hud_size;
    result.hud_corner = saved.hud_corner;
    result.hud_colors = saved.hud_colors;
    result.hud_fields = saved.hud_fields;
    result.volume = saved.volume;
    result.mute = saved.mute;
    result.detailed_logging = saved.detailed_logging;
    result.immediate_logs = saved.immediate_logs;
    result.renderer = saved.backend == Eden::GraphicsBackend::OpenGL ? 0 : 1;
    result.resolution = saved.resolution;
    result.filter = saved.upscaling_filter;
    result.astc = saved.astc_textures;
    result.refresh = saved.refresh;
    result.output = saved.output;
    result.frame_gen = saved.frame_gen;
    result.frame_gen_method = saved.frame_gen_method;
    result.frame_gen_target = saved.frame_gen_target;
    result.frame_gen_multiplier = saved.frame_gen_multiplier;
    ReadPostPresets();
    result.post_processing = PostPresetIndex(saved.post_processing);
    result.vibration = saved.vibration;
    result.vibration_strength = saved.vibration_strength;
    result.language = saved.language;
    result.menu_volume = saved.menu_volume;
    result.large_text = saved.large_text;
    result.high_contrast = saved.high_contrast;
    result.reduce_motion = saved.reduce_motion;
    result.theme = saved.theme;
    result.accent = saved.accent;
    result.wallpaper = saved.wallpaper;
    result.update_notices = saved.update_notices;
    result.community_seen = saved.community_seen;
    result.test_builds = saved.test_builds;
    // Settings > Performance: the general values (settings_store.h).
    const Eden::PerformanceSettings speed = Eden::LoadPerformance(0);
    result.block_list = speed.block_list;
    result.async_shaders = speed.async_shaders;
    result.fast_gpu = speed.fast_gpu;
    result.unsafe_cpu = speed.unsafe_cpu;
    result.unsafe_dma = speed.unsafe_dma;
    result.reactive_flushing = speed.reactive_flushing;
    result.skip_invalidation = speed.skip_invalidation;
    result.compact_memory = speed.compact_memory;
    result.memory_layout = speed.memory_layout;
    result.speed_limit = speed.speed_limit;
    result.mapping = saved.mapping;
    result.menu_bind = saved.menu_bind;
    return result;
}

bool EdenServices::set_preferences(const pe::ui::Preferences& preferences) {
    Eden::Preferences value;
    value.hud = preferences.hud;
    value.hud_size = preferences.hud_size;
    value.hud_corner = preferences.hud_corner;
    value.hud_colors = preferences.hud_colors;
    value.hud_fields = preferences.hud_fields;
    value.volume = preferences.volume;
    value.mute = preferences.mute;
    value.detailed_logging = preferences.detailed_logging;
    value.immediate_logs = preferences.immediate_logs;
    value.backend = preferences.renderer == 0 ? Eden::GraphicsBackend::OpenGL : Eden::GraphicsBackend::Vulkan;
    value.resolution = preferences.resolution;
    value.upscaling_filter = preferences.filter;
    value.astc_textures = preferences.astc;
    value.refresh = preferences.refresh;
    value.output = preferences.output;
    value.frame_gen = preferences.frame_gen;
    value.frame_gen_method = preferences.frame_gen_method;
    value.frame_gen_target = preferences.frame_gen_target;
    value.frame_gen_multiplier = preferences.frame_gen_multiplier;
    value.post_processing = PostPresetName(preferences.post_processing);
    value.vibration = preferences.vibration;
    value.vibration_strength = preferences.vibration_strength;
    value.language = preferences.language;
    value.menu_volume = preferences.menu_volume;
    value.large_text = preferences.large_text;
    value.high_contrast = preferences.high_contrast;
    value.reduce_motion = preferences.reduce_motion;
    value.theme = preferences.theme;
    value.accent = preferences.accent;
    value.wallpaper = preferences.wallpaper;
    value.update_notices = preferences.update_notices;
    value.community_seen = preferences.community_seen;
    value.test_builds = preferences.test_builds;
    value.mapping = preferences.mapping;
    value.menu_bind = preferences.menu_bind;
    Eden::PerformanceSettings speed = Eden::LoadPerformance(0);
    speed.block_list = preferences.block_list;
    speed.async_shaders = preferences.async_shaders;
    speed.fast_gpu = preferences.fast_gpu;
    speed.unsafe_cpu = preferences.unsafe_cpu;
    speed.unsafe_dma = preferences.unsafe_dma;
    speed.reactive_flushing = preferences.reactive_flushing;
    speed.skip_invalidation = preferences.skip_invalidation;
    speed.compact_memory = preferences.compact_memory;
    // One of the layouts, whatever reached the launcher: a value outside them would make the whole
    // save fail, and with it every other setting on the page (settings_store.h's SavePerformance).
    speed.memory_layout = std::clamp(preferences.memory_layout, 0,
                                     static_cast<int>(std::size(Eden::kMemoryLayoutKeys)) - 1);
    speed.speed_limit = std::clamp(preferences.speed_limit, 0,
                                   static_cast<int>(std::size(Eden::kSpeedLimitKeys)) - 1);
    const bool saved = Eden::SavePreferences(value) && Eden::SavePerformance(0, speed);
    if (!saved) Eden::Report("settings", "Could not write preferences");
    if (saved) Eden::Multiplayer::SetDetailedLogging(value.detailed_logging);
    return saved;
}

const std::vector<std::string>& EdenServices::resolution_labels() {
    static const std::vector<std::string> labels = Labels(Eden::kResolutionLabels);
    return labels;
}

const std::vector<std::string>& EdenServices::resolution_keys() {
    static const std::vector<std::string> labels = Labels(Eden::kResolutionKeys);
    return labels;
}

// The library is the user's own copy from Lossless Scaling: <user folder>/lossless/Lossless.dll.
int EdenServices::frame_gen_state() {
#ifdef EDEN_PS5_FRAMEGEN
    return Eden::FileExists(Eden::UserDir() + "/lossless/Lossless.dll") ? 2 : 1;
#else
    return 0;
#endif
}

// MihawkGen weights: <user folder>/mihawkgen/network.fgw, or bundled in the app.
int EdenServices::mihawkgen_state() {
#ifdef EDEN_PS5_MIHAWKGEN
    if (Eden::FileExists(Eden::UserDir() + "/mihawkgen/network.fgw")) return 2;
    if (Eden::FileExists(Eden::AppDir() + "/mihawkgen/network.fgw")) return 2;
    return 1;
#else
    return 0;
#endif
}

const std::vector<std::string>& EdenServices::filter_labels() {
    static const std::vector<std::string> labels = Labels(Eden::kUpscalingFilterLabels);
    return labels;
}

void EdenServices::ReadPostPresets(std::optional<std::uint64_t> title_id) {
    // Eden writes its bundled presets into post_presets the first time, then lists that folder:
    // "Off", then those. A game in its own folder adds the presets of that folder's reshade/
    // (reshade_folder.h) after them. So an index means the same preset in the general settings and
    // in a game's (the general settings read again while a game's are open keep the game's list),
    // and the general settings offer the shared ones only (post_processing_shared).
    if (title_id) post_title_ = *title_id;
    const auto names = [](std::vector<std::string>& list) {
        for (const auto& preset : VideoCore::GetFxPresetCatalog())
            if (!preset.name.empty() && Eden::ValidPostProcessing(preset.name) &&
                std::find(list.begin() + 1, list.end(), preset.name) == list.end())
                list.push_back(preset.name);
    };
    (void)Eden::Reshade::SetGameFolder({});
    VideoCore::ReloadFxPresetCatalog();
    post_presets_ = {tr("Off")};
    names(post_presets_);
    post_shared_ = static_cast<int>(post_presets_.size());
    const std::string folder = post_title_ ? ModPlaces(post_title_).game_folder : std::string{};
    if (Eden::Reshade::SetGameFolder(folder)) {
        VideoCore::ReloadFxPresetCatalog();
        names(post_presets_);
    }
}

int EdenServices::post_processing_shared() {
    if (post_presets_.empty()) ReadPostPresets();
    return post_shared_;
}

// "" (off) is 0; a name the console has no preset of any more reads as off.
int EdenServices::PostPresetIndex(const std::string& name) const {
    for (std::size_t i = 1; i < post_presets_.size(); ++i)
        if (post_presets_[i] == name) return static_cast<int>(i);
    return 0;
}

std::string EdenServices::PostPresetName(int index) const {
    return index > 0 && index < static_cast<int>(post_presets_.size()) ? post_presets_[index] : std::string{};
}

const std::vector<std::string>& EdenServices::post_processing_labels() {
    if (post_presets_.empty()) ReadPostPresets();
    return post_presets_;
}

const std::vector<std::string>& EdenServices::astc_labels() {
    static const std::vector<std::string> labels = Labels(Eden::kAstcTextureLabels);
    return labels;
}

const std::vector<std::string>& EdenServices::language_labels() {
    static const std::vector<std::string> labels = Labels(Eden::kLanguageLabels);
    return labels;
}

std::string EdenServices::language_region(int language) {
    static constexpr const char* kRegions[] = {TR("Japan"), TR("USA"), TR("Europe"), TR("Australia"), TR("China"),
                                               TR("Korea"), TR("Taiwan")};
    if (language < 0 || language >= int(std::size(Eden::kLanguageRegions))) return {};
    return tr(kRegions[Eden::kLanguageRegions[language]]);
}

std::string EdenServices::crash_reports_folder() { return Eden::LogsDir(); }

std::string EdenServices::setup_details() {
    return setup_.empty() ?
        tr("Keys and firmware: startup checks passed. Game-specific compatibility is checked at launch.") :
        SetupMessage(setup_);
}

std::vector<pe::ui::CoverEntry> EdenServices::cover_locations(const pe::ui::Game& game) {
    std::string folder = Eden::GamesPath("roms");
    if (const auto system = Nightshade::Systems::Resolve(game.file, LibraryRootsSnapshot().roots))
        folder = system->folder ? system->path : std::filesystem::path(system->path).parent_path().string();
    return {{"Game folder", folder, true}, {"USB 0", "/mnt/usb0", true}, {"USB 1", "/mnt/usb1", true},
            {"Nightshade data", Eden::kDataDir, true}, {"All folders", "/", true}};
}
pe::ui::CoverFolder EdenServices::cover_folder(const std::string& directory, const std::atomic<bool>& stop) {
    pe::ui::CoverFolder result;
    if (!Eden::FilesystemAccess() || !Eden::ValidAssetsDir(directory)) {
        result.error = "This cover folder is unavailable."; return result;
    }
    bool ok = false;
    const auto folders = ListEntries(directory, true, ok, &stop, 2048, &result.limited);
    if (!ok || stop.load()) { result.error = stop.load() ? "Folder scan cancelled." : "This folder cannot be opened. Reconnect its drive and retry."; return result; }
    const auto files = ListEntries(directory, false, ok, &stop, 2048, &result.limited);
    if (!ok || stop.load()) { result.error = stop.load() ? "Folder scan cancelled." : "This folder could not be read completely. Retry the scan."; return result; }
    if (directory != "/") result.entries.push_back({"Parent folder", std::filesystem::path(directory).parent_path().string(), true});
    for (const auto& name : folders) result.entries.push_back({name, JoinPath(directory, name), true});
    for (const auto& name : files) if (Nightshade::CoverArt::ImageName(name)) result.entries.push_back({name, JoinPath(directory, name), false});
    if (result.entries.size() > 256) { result.entries.resize(256); result.limited = true; }
    return result;
}
pe::ui::CoverChange EdenServices::cover_selection(const std::string& file) {
    const auto selected = Nightshade::CoverArt::Current(ManualCovers(), file);
    return {selected.error.empty(), selected.path, selected.error, selected.custom};
}
pe::ui::CoverChange EdenServices::change_cover(const std::string& file, const std::string& source, const std::atomic<bool>& stop) {
    if (!Eden::FilesystemAccess()) return {false, {}, "Console storage is not accessible.", false};
    const auto changed = Nightshade::CoverArt::Set(ManualCovers(), file, source, stop);
    auto path = changed.selection.path;
    if (changed.ok && !changed.selection.custom) {
        if (Nightshade::Systems::IsSystemKey(file)) {
            if (const auto game = Nightshade::Systems::Resolve(file, LibraryRootsSnapshot().roots))
                path = CoverFor(file, game->cover, game->system, game->path);
        } else if (Eden::FileExists(CoverPath(file))) {
            path = CoverPath(file);
        } else if (automatic_covers_) {
            const std::lock_guard lock(bridge_);
            const auto rom = Eden::GamesPath("roms/" + file);
            path = CoverFor(file, {}, Nightshade::Systems::System::switch1, rom, eden_game_title_id(rom.c_str()));
        }
    }
    return {changed.ok, path, changed.selection.error, changed.selection.custom};
}

bool EdenServices::folders(const std::string& directory, std::vector<std::string>* names) {
    bool ok = false;
    *names = ListEntries(directory, true, ok);
    return ok;
}

// The wallpapers (wallpapers.h): the game files folder's wallpapers/, which a player can fill on a PC
// with the rest of that folder, then the data folder's.
std::vector<std::string> EdenServices::wallpaper_folders() {
    return Eden::Wallpapers::Folders(Eden::AssetsDir(), Eden::WallpapersDir());
}

std::vector<std::string> EdenServices::wallpapers() {
    return Eden::Wallpapers::Names(
        Eden::Wallpapers::List(wallpaper_folders(), [](const std::string& folder, std::vector<std::string>* files) {
            bool ok = false;
            *files = ListEntries(folder, false, ok);
            return ok;
        }));
}

std::string EdenServices::wallpaper_file(const std::string& name) {
    return Eden::Wallpapers::Find(wallpaper_folders(), name, [](const std::string& path) { return IsFile(path); });
}

pe::ui::FolderInfo EdenServices::folder_info(const std::string& directory) {
    pe::ui::FolderInfo info;
    info.keys = Eden::FileExists(JoinPath(directory, "keys/prod.keys"));
    info.firmware = CountFiles(JoinPath(directory, "firmware"), {".nca"});
    info.games = CountGames(JoinPath(directory, "roms"));
    return info;
}

std::string EdenServices::files_folder() { return Eden::AssetsDir(); }
std::string EdenServices::saved_files_folder() { return Eden::LoadSavedAssetsDir(); }
std::string EdenServices::games_folder() { return Eden::GamesDir(); }
std::string EdenServices::default_files_folder() { return Eden::kDefaultAssetsDir; }

bool EdenServices::set_files_folder(const std::string& directory) {
    const bool saved = Eden::SaveAssetsDir(directory);
    if (!saved) Eden::Report("settings", "Could not write the game files folder");
    return saved;
}

int EdenServices::filesystem_access() { return Eden::FilesystemAccessStatus(); }

Nightshade::Systems::LibraryRoots EdenServices::LibraryRootsSnapshot() {
    const std::lock_guard lock(system_roots_lock_);
    return library_roots_;
}

pe::ui::SystemSetup EdenServices::system_setup(Nightshade::Systems::System system) {
    using namespace Nightshade::Systems;
    pe::ui::SystemSetup result;
    result.engine_available = Describe(system).status != Status::planned &&
        (system == System::switch1 || NativeCoreIncluded(system));
    if (!Eden::FilesystemAccess()) {
        result.storage_problem = fill(tr("Nightshade could not get access to the console's storage, so it cannot read "
                                         "your settings, saves and games. Nothing was changed. Close Nightshade and "
                                         "open it again. (Code {0})"),
                                      {std::to_string(Eden::FilesystemAccessStatus())});
        return result;
    }
    const auto add_folder = [&](const std::string& path) {
        bool readable = false;
        (void)ListEntries(path, false, readable, nullptr, 0);
        result.folders.push_back({path, readable});
    };
    if (system == System::switch1) {
        add_folder(Eden::GamesPath("roms"));
        result.firmware = setup_details();
        result.firmware_problem = !setup_.empty();
        if (result.firmware_problem && setup_.find(Eden::AssetsDir()) == std::string::npos)
            result.firmware += "\n" + Eden::AssetsPath("keys/prod.keys") + "  /  " + Eden::AssetsPath("firmware");
        return result;
    }
    const auto roots = LibraryRootsSnapshot();
    result.storage_problem = roots.error;
    for (const auto& root : roots.roots)
        if (root.system == system) add_folder(root.path);
    if (result.engine_available) {
        result.firmware = NativeSetupProblem(system, Eden::kDataDir);
        result.firmware_problem = !result.firmware.empty();
        if (!result.firmware_problem)
            result.firmware = NativeFirmwareRequired(system) ?
                tr("Firmware ready") : tr("No required firmware");
    }
    return result;
}

pe::ui::PhoneTransferSession EdenServices::start_phone_transfer(Nightshade::Systems::System system,
                                                                const std::string& selected_folder) {
    if (!phone_transfer_configured_ || !Eden::FilesystemAccess())
        return {{}, {}, tr("Not set up")};
    if (phone_receiver_ || !phone_transfer_finished_.load())
        return {{}, {}, tr("Try again")};
    auto folder = selected_folder;
    if (system == Nightshade::Systems::System::switch1) {
        folder = Eden::GamesPath("roms");
    } else {
        const auto roots = LibraryRootsSnapshot();
        const auto match = std::find_if(roots.roots.begin(), roots.roots.end(), [&](const auto& root) {
            return root.system == system && (selected_folder.empty() || root.path == selected_folder);
        });
        if (match == roots.roots.end()) return {{}, {}, tr("This folder cannot be opened.")};
        folder = match->path;
    }
    Nightshade::PhoneTransfer::ServerConfig config;
    config.system = system;
    config.game_directory = folder;
    return OpenPhoneTransfer(std::move(config), folder);
}

bool EdenServices::phone_save_transfer_available(Nightshade::Systems::System system) {
    using namespace Nightshade::Systems;
    return phone_transfer_configured_ && Describe(system).engine == Engine::libretro && NativeCoreIncluded(system);
}

pe::ui::PhoneTransferSession EdenServices::start_phone_save_transfer(const std::string& key, bool import) {
    using namespace Nightshade::Systems;
    const auto identity = ParseKey(key);
    if (!identity || !phone_save_transfer_available(identity->system) || !Eden::FilesystemAccess())
        return {{}, {}, tr("Not set up")};
    if (phone_receiver_ || !phone_transfer_finished_.load())
        return {{}, {}, tr("Try again")};
    try {
        const auto game = Resolve(key, LibraryRootsSnapshot().roots);
        const auto profile = Eden::Profiles::SettingsValue(Eden::Settings::LoadWhole(Eden::SettingsFile()),
                                                           "/profiles/current");
        if (!game || profile.empty())
            return {{}, {}, import ? tr("Not set up") : tr("This game has no save to export yet.")};
        Nightshade::PhoneTransfer::ServerConfig config;
        config.system = game->system;
        if (!import) {
            auto bytes = ReadNativeSaveBackup(*game, profile, Nightshade::PhoneTransfer::kMaxSaveBackup);
            if (bytes.empty()) return {{}, {}, tr("This game has no save to export yet.")};
            config.save_backup = Nightshade::PhoneTransfer::SaveBackup{game->name, std::move(bytes)};
            return OpenPhoneTransfer(std::move(config), game->name);
        }
        const auto target = InspectNativeSaveTarget(*game, profile);
        if (!target) return {{}, {}, tr("Not set up")};
        const auto profiles = Eden::Profiles::Read();
        const auto index = Eden::Profiles::IndexOf(profiles, profile);
        if (index < 0) return {{}, {}, tr("Not set up")};
        config.save_import = Nightshade::PhoneTransfer::SaveImport{game->name, target->identity};
        auto game_key = key;
        auto player = profile;
        auto pairing = OpenPhoneTransfer(std::move(config), game->name + " · " + profiles[index].name);
        if (!pairing.url.empty()) {
            phone_save_game_ = std::move(game_key);
            phone_save_profile_ = std::move(player);
        }
        return pairing;
    } catch (const std::exception&) {
        return {{}, {}, tr("Connection failed")};
    }
}

bool EdenServices::phone_save_import_ready() {
    return phone_receiver_ && phone_receiver_->HasSaveImport();
}

std::pair<bool, std::string> EdenServices::apply_phone_save_import() {
    using namespace Nightshade::Systems;
    using namespace Nightshade::Retro::BatterySnapshot;
    if (!phone_save_import_ready()) return {false, tr("Nothing to import")};
    auto backup = phone_receiver_->TakeSaveImport();
    const auto game_key = std::move(phone_save_game_);
    const auto player = std::move(phone_save_profile_);
    stop_phone_transfer();
    try {
        if (!Eden::FilesystemAccess() || backup.empty() || player.empty())
            return {false, tr("Import failed. The current save is unchanged.")};
        const auto current = Eden::Profiles::SettingsValue(Eden::Settings::LoadWhole(Eden::SettingsFile()),
                                                           "/profiles/current");
        if (player != current)
            return {false, tr("Import failed. The current save is unchanged.")};
        const auto game = Resolve(game_key, LibraryRootsSnapshot().roots);
        const auto target = game ? InspectNativeSaveTarget(*game, player) : std::nullopt;
        if (!target) return {false, tr("Import failed. The current save is unchanged.")};
        switch (RestoreBackup(target->base, target->identity, backup)) {
        case RestoreResult::restored: return {true, tr("Imported.")};
        case RestoreResult::invalid_snapshot:
        case RestoreResult::snapshot_changed: return {false, tr("Import failed. The current save is unchanged.")};
        case RestoreResult::live_conflict: return {false, "The current save changed. The restore stopped."};
        case RestoreResult::journal_pending:
            return {false, "The restore is incomplete. Nightshade checks it before the next launch."};
        default: break;
        }
    } catch (const std::exception&) {}
    return {false, tr("Try again")};
}

pe::ui::PhoneTransferSession EdenServices::OpenPhoneTransfer(Nightshade::PhoneTransfer::ServerConfig config,
                                                             const std::string& label) {
    if (phone_receiver_ || !phone_transfer_finished_.load())
        return {{}, {}, tr("Try again")};
    if (phone_transfer_thread_.joinable()) phone_transfer_thread_.join();
    std::vector<std::uint8_t> config_bytes;
    if (!Nightshade::CoverArt::Read(Eden::ConfigFile("phone-transfer.json"), 2048, config_bytes))
        return {{}, {}, tr("Not set up")};
    try {
        const auto json = nlohmann::json::parse(config_bytes);
        config.page_directory = Eden::AppFile("ui/phone");
        config.address = json.at("address").get<std::string>();
        config.hostname = json.value("hostname", std::string{});
        if (const auto port = json.find("port"); port != json.end()) {
            if (!port->is_number_unsigned() || port->get<std::uint64_t>() > 65535)
                return {{}, {}, tr("Not set up")};
            config.port = port->get<std::uint16_t>();
        }
        config.certificate = Eden::ConfigFile("phone-transfer.crt");
        config.private_key = Eden::ConfigFile("phone-transfer.key");
        const bool receive_save = config.save_import.has_value();
        if (!config.save_backup && !receive_save) {
            config.milestones_file = Eden::LogFile("result.tsv");
            const auto profile = CurrentProfile(user_);
            const auto frames = Eden::ConfigFile("recent-frames");
            for (const auto& game : Eden::LoadRecentGames()) {
                auto frame = Nightshade::RecentFrames::Current(frames, profile, game);
                if (!frame.empty()) config.recent_frames.push_back(std::move(frame));
            }
        }
        auto receiver = std::make_shared<Nightshade::PhoneTransfer::Server>(std::move(config));
        pe::ui::PhoneTransferSession pairing{receiver->Url(), label, {}, receive_save};
        phone_transfer_finished_ = false;
        phone_transfer_thread_ = std::thread([receiver, this] {
            try { (void)receiver->Serve(); } catch (...) {}
            phone_transfer_finished_ = true;
        });
        phone_receiver_ = std::move(receiver);
        return pairing;
    } catch (const std::exception&) {
        phone_transfer_finished_ = true;
        return {{}, {}, tr("Connection failed")};
    }
}

void EdenServices::stop_phone_transfer() {
    phone_save_game_.clear();
    phone_save_profile_.clear();
    if (phone_receiver_) {
        phone_receiver_->Stop();
        phone_receiver_.reset();
    }
}

std::vector<Nightshade::Systems::Root> EdenServices::managed_game_folders(Nightshade::Systems::System system) {
    auto managed = LibraryRootsSnapshot().managed;
    std::erase_if(managed, [system](const auto& root) { return root.system != system; });
    return managed;
}

Nightshade::Systems::DiscoveryResult EdenServices::discover_game_folders(
    Nightshade::Systems::System system, const std::string& directory, const std::atomic<bool>& stop) {
    if (!Eden::FilesystemAccess()) return {{}, "Console storage is not accessible.", false};
    const auto roots = LibraryRootsSnapshot();
    if (!roots.error.empty()) return {{}, roots.error, false};
    Nightshade::Systems::ScanOptions options;
    options.stop = &stop;
    const std::lock_guard lock(discovery_probes_lock_);
    const std::string cache = Eden::ConfigDir() + "/discovery-probes.txt";
    if (!discovery_probes_loaded_) {
        (void)discovery_probes_.load(cache);
        discovery_probes_loaded_ = true;
    }
    const auto found = Nightshade::Systems::SuggestGameFolders(system, directory, roots.roots, options, &discovery_probes_);
    if (!stop.load() && discovery_probes_.dirty()) (void)discovery_probes_.save(cache);
    return found;
}

bool EdenServices::change_game_folder(Nightshade::Systems::System system, const std::string& directory,
                                     bool add, std::string& error) {
    if (!Eden::FilesystemAccess()) {
        error = "Console storage is not accessible.";
        return false;
    }
    const std::lock_guard lock(system_roots_lock_);
    const bool changed = Nightshade::Systems::ChangeLibraryRoot(Eden::kDataDir, system, directory, add, error);
    // A durability error after rename can still leave the new config visible on disk.
    library_roots_ = Nightshade::Systems::ReadLibraryRoots(Eden::kDataDir);
    if (error.empty()) error = library_roots_.error;
    return changed && error.empty();
}

#ifdef EDEN_SAVE_IMPORT
// Save transfer (ryujinx_saves.h): a save comes in from save-import/<title ID>/ or a Ryujinx data
// folder in ryujinx/, and goes out to save-export/, all next to roms/.
bool EdenServices::save_transfer_available() { return true; }

pe::ui::SaveSource EdenServices::save_import_source(std::uint64_t title_id) {
    switch (eden_save_import_source(title_id)) {
    case EDEN_SAVE_FOLDER: return pe::ui::SaveSource::folder;
    case EDEN_SAVE_RYUJINX: return pe::ui::SaveSource::ryujinx;
    default: return pe::ui::SaveSource::none;
    }
}

bool EdenServices::save_import(std::uint64_t title_id, std::string* message) {
    char backup[256]{};
    switch (eden_save_import(title_id, backup, sizeof(backup))) {
    case EDEN_SAVE_DONE:
        *message = backup[0] ? tr("Imported. The save it replaced was backed up.") : tr("Imported.");
        return true;
    case EDEN_SAVE_NOTHING: {
        char title[17]{};
        std::snprintf(title, sizeof(title), "%016llX", static_cast<unsigned long long>(title_id));
        *message = fill(tr("To import, copy a Ryujinx folder to ryujinx/ or a save to save-import/{0}/, next to roms/."),
                        {title});
        return false;
    }
    case EDEN_SAVE_NO_USER:
        *message = tr("Start any game once before importing a save.");
        return false;
    default:
        *message = tr("Import failed. The current save is unchanged.");
        return false;
    }
}

bool EdenServices::save_export(std::uint64_t title_id, std::string* message) {
    char folder[256]{};
    switch (eden_save_export(title_id, folder, sizeof(folder))) {
    case EDEN_SAVE_DONE: {
        // The end of the path tells it apart: save-export/<title ID>-<date>-<time>.
        const std::string path = folder;
        const std::size_t name = path.rfind("save-export/");
        *message = fill(tr("Exported to {0}."), {name == std::string::npos ? path : path.substr(name)});
        return true;
    }
    case EDEN_SAVE_NOTHING:
        *message = tr("This game has no save to export yet.");
        return false;
    default:
        *message = tr("Export failed. Check that the game files folder can be written.");
        return false;
    }
}
#else
bool EdenServices::save_transfer_available() { return false; }
pe::ui::SaveSource EdenServices::save_import_source(std::uint64_t) { return pe::ui::SaveSource::none; }
bool EdenServices::save_import(std::uint64_t, std::string*) { return false; }
bool EdenServices::save_export(std::uint64_t, std::string*) { return false; }
#endif

// Where a game's mods are (headless/mods.h): the game files folder's mods/ and cheats/, and the
// game's own folder in roms/ when the Library found it in one.
Eden::Mods::Places EdenServices::ModPlaces(std::uint64_t title_id) {
    Eden::Mods::Places places{Eden::AssetsPath("mods"), Eden::AssetsPath("cheats"), {}};
    const std::lock_guard lock(game_folders_lock_);
    if (const auto found = game_folders_.find(title_id); found != game_folders_.end()) places.game_folder = found->second;
    return places;
}

// Mods (headless/mods.h): what a game has, which of them are switched off and which cheats are
// chosen (settings_store.h).
std::vector<pe::ui::Mod> EdenServices::mods(std::uint64_t title_id) {
    std::vector<pe::ui::Mod> result;
    const auto off = Eden::LoadDisabledMods(title_id);
    const auto chosen = Eden::LoadChosenCheats(title_id);
    for (const Eden::Mods::Mod& mod : Eden::Mods::List(ModPlaces(title_id), title_id)) {
        std::string kind;
        const auto add = [&kind](const char* text) {
            if (!kind.empty()) kind += ", ";
            kind += tr(text);
        };
        if (mod.kinds & Eden::Mods::kCode) add(TR("Patch"));
        if (mod.kinds & Eden::Mods::kFiles) add(TR("Files"));
        if (mod.kinds & Eden::Mods::kCheats) add(TR("Cheats"));
        result.push_back({mod.name, kind, std::find(off.begin(), off.end(), mod.name) == off.end(), {},
                          Eden::Mods::CheatsOnly(mod)});
        for (const auto& cheat : mod.cheats)
            result.back().cheats.push_back(
                {cheat.name, std::find(chosen.begin(), chosen.end(), cheat.id) != chosen.end()});
    }
    return result;
}

// Every cheat of a game (headless/mods.h), whichever of its mods holds it.
std::vector<pe::ui::GameCheat> EdenServices::cheats(std::uint64_t title_id) {
    std::vector<pe::ui::GameCheat> result;
    for (const auto& item : Eden::Mods::CheatItems(Eden::Mods::List(ModPlaces(title_id), title_id),
                                                   Eden::LoadDisabledMods(title_id), Eden::LoadChosenCheats(title_id),
                                                   Eden::LoadCheatsOff(title_id)))
        result.push_back({item.mod, item.name, item.on});
    return result;
}

// A cheat is switched where its kind keeps it: chosen among its mod's several, its mod's own
// switch for a mod of one cheat alone, or on its own beside a mod's patches or files.
bool EdenServices::set_cheat_enabled(std::uint64_t title_id, const std::string& name, const std::string& cheat,
                                     bool enabled) {
    using Switch = Eden::Mods::CheatItem::Switch;
    bool saved = false;
    const auto mods = Eden::Mods::List(ModPlaces(title_id), title_id);
    for (const auto& item : Eden::Mods::CheatItems(mods, {}, {}, {})) {
        if (item.mod != name || item.name != cheat) continue;
        if (item.by == Switch::mod) {
            saved = Eden::SaveModEnabled(title_id, name, enabled);
        } else if (item.by == Switch::own) {
            saved = Eden::SaveCheatOff(title_id, Eden::Cheats::Key(name, cheat), !enabled);
        } else {
            for (const Eden::Mods::Mod& mod : mods)
                if (mod.name == name)
                    saved = Eden::SaveChosenCheats(
                        title_id, Eden::Mods::ChooseCheat(mod, cheat, enabled, Eden::LoadChosenCheats(title_id)));
        }
        break;
    }
    if (!saved) Eden::Report("settings", "Could not write the game's cheats");
    return saved;
}

bool EdenServices::cheats_enabled(std::uint64_t title_id) { return Eden::LoadCheatsEnabled(title_id); }

bool EdenServices::set_cheats_enabled(std::uint64_t title_id, bool enabled) {
    const bool saved = Eden::SaveCheatsEnabled(title_id, enabled);
    if (!saved) Eden::Report("settings", "Could not write the game's cheats switch");
    return saved;
}

// A game in its own folder keeps its cheat files there; any other, in cheats/<title ID>/.
std::string EdenServices::cheats_folder(std::uint64_t title_id) {
    if (const std::string folder = ModPlaces(title_id).game_folder; !folder.empty())
        return "roms/" + std::filesystem::path(folder).filename().string() + "/cheats/";
    return "cheats/" + Eden::Mods::TitleName(title_id) + "/";
}

bool EdenServices::set_mod_enabled(std::uint64_t title_id, const std::string& name, bool enabled) {
    const bool saved = Eden::SaveModEnabled(title_id, name, enabled);
    if (!saved) Eden::Report("settings", "Could not write the game's mods");
    return saved;
}

bool EdenServices::mods_enabled(std::uint64_t title_id) { return Eden::LoadModsEnabled(title_id); }

bool EdenServices::set_mods_enabled(std::uint64_t title_id, bool enabled) {
    const bool saved = Eden::SaveModsEnabled(title_id, enabled);
    if (!saved) Eden::Report("settings", "Could not write the game's mods switch");
    return saved;
}

// A game in its own folder keeps its mods there; any other, in mods/<title ID>/.
std::string EdenServices::mods_folder(std::uint64_t title_id) {
    if (const std::string folder = ModPlaces(title_id).game_folder; !folder.empty())
        return "roms/" + std::filesystem::path(folder).filename().string() + "/mods/";
    return "mods/" + Eden::Mods::TitleName(title_id) + "/";
}

bool EdenServices::make_mods_folder(std::uint64_t title_id) {
    if (const std::string folder = ModPlaces(title_id).game_folder; !folder.empty())
        return mkdir((folder + "/mods").c_str(), 0777) == 0 || errno == EEXIST;
    const std::string root = Eden::AssetsPath("mods");
    if (!Eden::Mods::TitleFolder(root, title_id).empty()) return true;
    (void)mkdir(root.c_str(), 0777);
    return mkdir(Eden::Mods::TitleFolderToCreate(root, title_id).c_str(), 0777) == 0;
}

pe::ui::Sources EdenServices::sources() {
    pe::ui::Sources sources;
    sources.setup_file = Eden::ConfigFile("remote/sources.json");
    if (!Eden::FilesystemAccess()) {
        sources.error = "Download sources need filesystem access";
        return sources;
    }
    const Eden::Remote::Status status = Eden::Remote::Current();
    sources.configured = status.configured;
    sources.error = status.error;
    sources.generation = status.generation;
    sources.ftp_port = status.ftp_port;
    for (const Eden::Remote::SourceStatus& source : status.sources)
        sources.list.push_back({source.name, source.address, source.refreshing, source.online, source.error,
                                static_cast<int>(source.games)});
    return sources;
}

void EdenServices::refresh_sources() {
    if (Eden::FilesystemAccess()) Eden::Remote::Refresh();
}

std::vector<Eden::Remote::Title> EdenServices::Titles() {
    if (!Eden::FilesystemAccess()) return {};
    const std::lock_guard lock(titles_lock_);
    RefreshTitles();
    return titles_;
}

void EdenServices::RefreshTitles() {
    const std::uint64_t generation = Eden::Remote::Current().generation;
    if (generation != titles_generation_) {
        titles_ = Eden::Remote::Titles();
        titles_generation_ = generation;
    }
}

std::string EdenServices::TitleKeyOf(const std::string& source, const std::string& id) {
    const std::lock_guard lock(titles_lock_);
    RefreshTitles();
    for (const Eden::Remote::Title& title : titles_)
        for (const Eden::Remote::Game& game : title.games)
            if (game.source == source && game.id == id) return title.key;
    return {};
}

bool EdenServices::download(const pe::ui::Game& game, int source, bool first) {
    // The title on its sources, in the order of Game::sources.
    for (const Eden::Remote::Title& title : Titles())
        if (title.key == game.key && source >= 0 && source < static_cast<int>(title.games.size()))
            return Eden::Remote::Enqueue(title.games[static_cast<std::size_t>(source)].source,
                                         title.games[static_cast<std::size_t>(source)].id, first);
    return false;
}

bool EdenServices::cancel_download(const std::string& key) {
    if (!Eden::FilesystemAccess()) return false;
    for (const Eden::Remote::Title& title : Titles())
        if (title.key == key)
            for (const Eden::Remote::Game& game : title.games)
                if (Eden::Remote::Cancel(game.source, game.id)) return true;
    return false;
}

std::vector<pe::ui::Download> EdenServices::downloads() {
    std::vector<pe::ui::Download> list;
    if (!Eden::FilesystemAccess()) return list;
    // Asked four times a second: nothing more is read while the queue is empty.
    const std::vector<Eden::Remote::Download> queue = Eden::Remote::Downloads();
    if (queue.empty()) return list;
    const std::map<std::string, std::string> names = SourceNames();
    for (const Eden::Remote::Download& entry : queue) {
        pe::ui::Download download;
        static_assert(static_cast<int>(pe::ui::DownloadState::verifying) == static_cast<int>(Eden::Remote::State::verifying) &&
                      static_cast<int>(pe::ui::DownloadState::failed) == static_cast<int>(Eden::Remote::State::failed));
        download.state = static_cast<pe::ui::DownloadState>(entry.state); // the same order
        download.done = entry.done;
        download.total = entry.total;
        download.rate = entry.rate;
        download.error = entry.error;
        download.source = names.contains(entry.source) ? names.at(entry.source) : entry.source;
        Eden::Remote::Game game;
        if (Eden::Remote::Find(entry.source, entry.id, &game)) {
            download.name = game.name.empty() ? CleanTitle(game.file) : game.name;
            download.file = game.file;
            download.cover = game.cover;
        } else {
            download.name = entry.id;
        }
        // Its title: the game as the Library lists it.
        download.key = TitleKeyOf(entry.source, entry.id);
        list.push_back(std::move(download));
    }
    return list;
}

bool EdenServices::delete_game(const pe::ui::Game& game, std::string* message) {
    if (!Eden::FilesystemAccess() || game.sources.empty() || game.remote || !Eden::ValidRomPath(game.file))
        return false;
    const std::lock_guard lock(bridge_);
    const std::string rom = Eden::GamesPath("roms/" + game.file);
    // The game, what came with it from its sources, and every update and DLC of it in updates/
    // (also one put there by hand), found by the title IDs the files hold.
    std::vector<std::string> files{rom};
    for (const Eden::Remote::Title& title : Titles())
        if (title.key == game.key)
            for (const Eden::Remote::Game& entry : title.games)
                for (std::string& path : Eden::Remote::Files(entry.source, entry.id)) files.push_back(std::move(path));
    const std::uint64_t title_id = game.title_id ? game.title_id : eden_game_title_id(rom.c_str());
    const std::string folder = GameFolderOf(game.file);
    (void)eden_game_addon_files(title_id, Eden::GamesPath("updates").c_str(),
                                folder.empty() ? nullptr : folder.c_str(), Eden::AssetsPath("keys").c_str(),
                                [](void* user, const char* path) {
                                    static_cast<std::vector<std::string>*>(user)->emplace_back(path);
                                },
                                &files);
    // And those beside a game directly in roms/ (loose_addons.h) that hold an update or DLC.
    if (folder.empty())
        for (std::string& path : Eden::LooseAddOns::FilesOf(Eden::GamesPath("roms"), title_id))
            if (AddOnInGameFolder(path)) files.push_back(std::move(path));
    std::sort(files.begin(), files.end());
    files.erase(std::unique(files.begin(), files.end()), files.end());
    int deleted = 0;
    std::uint64_t bytes = 0;
    std::string kept;
    for (const std::string& path : files) {
        struct stat info {};
        if (stat(path.c_str(), &info) != 0) continue;
        if (std::remove(path.c_str()) == 0) {
            ++deleted;
            bytes += static_cast<std::uint64_t>(info.st_size);
        } else if (kept.empty()) {
            kept = path;
        }
    }
    // A game folder left empty goes too (one that still holds anything stays).
    if (!folder.empty()) (void)rmdir(folder.c_str());
    // The Library reads its list again: the game is on its sources only now.
    Eden::Remote::Changed();
    if (!kept.empty()) {
        *message = fill(tr("Could not delete {0}."), {kept});
        return false;
    }
    *message = fill(deleted == 1 ? tr("Deleted 1 file ({0}). Save data and settings are kept.") :
                                   tr("Deleted {1} files ({0}). Save data and settings are kept."),
                    {SizeLabel(static_cast<double>(bytes)), std::to_string(deleted)});
    return true;
}

std::string EdenServices::launch_cover(const std::string& file, const std::string& listed) {
    if (!Eden::FilesystemAccess() || file.empty()) return {};
    if (auto manual = SelectedCover(file, {}); !manual.empty()) return manual;

    using Nightshade::Systems::System;
    using namespace Nightshade::AutomaticCovers;
    const auto first = [&](std::string reference) {
        if (automatic_covers_ && reference.starts_with(kReference)) automatic_covers_->Ready(reference, true);
        return reference;
    };
    if (Nightshade::Systems::IsSystemKey(file)) {
        const auto game = Nightshade::Systems::Resolve(file, LibraryRootsSnapshot().roots);
        return game ? first(CoverFor(file, game->cover, game->system, game->path)) : std::string{};
    }
    Eden::Remote::Game streamed;
    if (StreamedGameOf(file, &streamed)) return streamed.cover;
    if (!Eden::ValidRomPath(file)) return {};
    const auto embedded = CoverPath(file);
    if (IsFile(embedded)) return embedded;
    if (!automatic_covers_) return {};
    if (listed == std::string(kReference) + file) return first(listed);

    // A foreground choice never waits for the library scanner or reparses ROM metadata.
    const auto path = Eden::GamesPath("roms/" + file);
    std::uint64_t title_id = 0;
    {
        const std::unique_lock lock(bridge_, std::try_to_lock);
        if (!lock.owns_lock()) return {};
        const auto found = switch_metadata_.find(path);
        if (found != switch_metadata_.end() && Nightshade::Systems::FileStamp::Read(path, true) == found->second.stamp)
            title_id = found->second.title_id;
    }
    return title_id ? first(CoverFor(file, {}, System::switch1, path, title_id)) : std::string{};
}

std::string EdenServices::ready_cover(const std::string& reference) {
    if (!reference.starts_with(Nightshade::AutomaticCovers::kReference)) return reference;
    return automatic_covers_ ? automatic_covers_->Ready(reference) : std::string{};
}

bool EdenServices::load_image(const std::string& reference, pe::gfx::Image* image) {
    const auto path = ready_cover(reference);
    if (path.empty()) {
        *image = {};
        return false;
    }
    // Covers have full paths; the launcher's own art is named from its ui folder.
    return pe::gfx::load_cover_image(!path.empty() && path[0] == '/' ? path : Eden::AppFile("ui/" + path), image);
}

// ---- save sync ----

bool EdenServices::save_sync_wanted(const std::string& file) {
    if (Nightshade::Systems::IsSystemKey(file)) return false; // never pass another console to the Switch save service
    SyncSetup setup;
    return !file.empty() && SyncSetupOf(CurrentProfile(user_), &setup) && setup.automatic;
}

void EdenServices::start_save_sync(const std::string& file, bool before) {
    if (before) {
        StartSync({{CurrentProfile(user_), file}}, true);
        return;
    }
    std::vector<SyncJob> jobs;
    for (const auto& [profile, pending] : ReadPending())
        if (pending == file) jobs.push_back({profile, pending});
    StartSync(std::move(jobs), false);
}

void EdenServices::StartSync(std::vector<SyncJob> jobs, bool before) {
    if (sync_thread_.joinable()) {
        {
            const std::lock_guard lock(sync_lock_);
            if (sync_.stage == pe::ui::SaveSyncStage::working || sync_.stage == pe::ui::SaveSyncStage::conflict) return;
        }
        sync_thread_.join();
    }
    // What each needs, read here; its title ID on the thread: Eden's reader takes one caller at a
    // time, and the menu's scan of the games can hold it a while.
    struct Work {
        SyncJob job;
        Eden::Remote::SyncGame game;
        SyncSetup setup;
        bool syncs = false;
        std::string profile_name;
    };
    std::vector<Work> work;
    for (SyncJob& job : jobs) {
        Work item;
        item.job = std::move(job);
        item.game.file = item.job.file;
        item.game.name = GameTitle(item.job.file);
        // A game played where it lies: as its source has it, with the title ID the source knows
        // (without one there is nothing to sync, as for a game no longer on the console).
        if (Eden::Remote::Game streamed; StreamedGameOf(item.job.file, &streamed)) {
            item.game.file = streamed.file;
            item.game.name = streamed.name.empty() ? CleanTitle(streamed.file) : streamed.name;
            item.game.title_id = streamed.title_id.empty() ? 0 : std::strtoull(streamed.title_id.c_str(), nullptr, 16);
        }
        // Turned off (save-sync.json's "auto"): neither before a game nor what waits from after one.
        item.syncs = SyncSetupOf(item.job.profile, &item.setup) && item.setup.automatic;
        item.profile_name = ProfileName(item.job.profile);
        work.push_back(std::move(item));
    }
    if (work.empty()) return;
    {
        const std::lock_guard lock(sync_lock_);
        sync_ = {};
        sync_.stage = pe::ui::SaveSyncStage::working;
        sync_.before = before;
        sync_.game = work.front().game.name;
        sync_.profile = work.front().profile_name;
        sync_choice_.reset();
    }
    sync_stop_ = false;
    sync_thread_ = std::thread([this, work = std::move(work), before] {
        pe::ui::SaveSync last;
        last.stage = pe::ui::SaveSyncStage::done;
        last.before = before;
        for (Work item : work) {
            if (sync_stop_) break;
            if (const std::string path = Eden::GamesPath("roms/" + item.job.file); item.syncs && Eden::FileExists(path)) {
                const std::lock_guard lock(bridge_);
                item.game.title_id = eden_game_title_id(path.c_str());
            }
            {
                const std::lock_guard lock(sync_lock_);
                sync_.game = item.game.name;
                sync_.profile = item.profile_name;
                sync_.stage = pe::ui::SaveSyncStage::working;
            }
            Eden::Remote::SyncResult result;
            if (!item.syncs || item.game.title_id == 0) {
                // The profile no longer syncs, or the game is gone: nothing left to do for it.
                result.outcome = Eden::Remote::SyncOutcome::same;
            } else {
                const std::string& profile = item.job.profile;
                const std::string title = Eden::Remote::TitleFolder(item.game.title_id);
                Eden::Remote::SyncPlaces places;
                places.save = Eden::UserDir() + "/nand/user/save/0000000000000000/" + profile + "/" + title;
                places.store = SyncFolder() + "/" + profile;
                places.work = places.store + "/work";
                places.backups = std::string{Eden::kDataDir} + "/backup/save-sync/" + profile;
                places.lister = ListSaveFolder;
                result = Eden::Remote::SyncSaveData(
                    item.setup.type, item.setup.settings, item.game, places,
                    [this](const Eden::Remote::SavePlan& plan, const Eden::Remote::LocalSave& local) {
                        std::unique_lock lock(sync_lock_);
                        sync_.stage = pe::ui::SaveSyncStage::conflict;
                        sync_.console_time = local.updated;
                        sync_.server_time = plan.remote_updated;
                        sync_.server_device = plan.remote_device;
                        sync_choice_.reset();
                        sync_changed_.wait(lock, [this] { return sync_choice_.has_value() || sync_stop_.load(); });
                        sync_.stage = pe::ui::SaveSyncStage::working;
                        const pe::ui::SaveChoice choice = sync_choice_.value_or(pe::ui::SaveChoice::neither);
                        return choice == pe::ui::SaveChoice::console ? Eden::Remote::SyncChoice::console :
                               choice == pe::ui::SaveChoice::server  ? Eden::Remote::SyncChoice::server :
                                                                       Eden::Remote::SyncChoice::neither;
                    },
                    [this] { return sync_stop_.load(); });
                const std::string url = TextOf(item.setup.settings, "url");
                last.server = result.user.empty() ? url : result.user + " @ " + url;
                Eden::Report("save sync", (item.game.name + " (" + item.profile_name + "): " +
                                           (result.outcome == Eden::Remote::SyncOutcome::failed ? result.message :
                                            result.outcome == Eden::Remote::SyncOutcome::uploaded ? "uploaded" :
                                            result.outcome == Eden::Remote::SyncOutcome::downloaded ? "downloaded" :
                                            result.outcome == Eden::Remote::SyncOutcome::kept ? "conflict left as it is" :
                                            result.outcome == Eden::Remote::SyncOutcome::no_game ? "the server does not have the game" :
                                                                                                    "already in step"))
                                              .c_str());
            }
            // After a game: done with it unless it failed (then it is tried again on the next start),
            // or the menu closed in the middle (a conflict not answered is not an answer).
            if (!before && result.outcome != Eden::Remote::SyncOutcome::failed && !sync_stop_) {
                auto pending = ReadPending();
                std::erase(pending, std::pair{item.job.profile, item.job.file});
                WritePending(pending);
            }
            last.game = item.game.name;
            last.profile = item.profile_name;
            if (result.outcome == Eden::Remote::SyncOutcome::failed) {
                last.stage = pe::ui::SaveSyncStage::failed;
                last.error = result.message;
                last.too_old = result.too_old;
                last.server_version = result.version;
                last.needed_version = result.needed;
            } else if (last.stage != pe::ui::SaveSyncStage::failed) {
                last.outcome = result.outcome == Eden::Remote::SyncOutcome::uploaded   ? pe::ui::SaveSyncOutcome::uploaded :
                               result.outcome == Eden::Remote::SyncOutcome::downloaded ? pe::ui::SaveSyncOutcome::downloaded :
                               result.outcome == Eden::Remote::SyncOutcome::kept       ? pe::ui::SaveSyncOutcome::kept :
                               result.outcome == Eden::Remote::SyncOutcome::no_game    ? pe::ui::SaveSyncOutcome::no_game :
                                                                                         pe::ui::SaveSyncOutcome::same;
            }
        }
        const std::lock_guard lock(sync_lock_);
        sync_ = last;
    });
}

pe::ui::SaveSync EdenServices::save_sync() {
    const std::lock_guard lock(sync_lock_);
    return sync_;
}

void EdenServices::choose_save_data(pe::ui::SaveChoice choice) {
    {
        const std::lock_guard lock(sync_lock_);
        sync_choice_ = choice;
    }
    sync_changed_.notify_all();
}

void EdenServices::end_save_sync() {
    const std::lock_guard lock(sync_lock_);
    if (sync_.stage == pe::ui::SaveSyncStage::done || sync_.stage == pe::ui::SaveSyncStage::failed) sync_ = {};
}

void EdenServices::stop_save_sync() {
    {
        const std::lock_guard lock(sync_lock_);
        sync_stop_ = true;
    }
    sync_changed_.notify_all();
}

void EdenServices::will_play(const std::string& file) {
    if (!save_sync_wanted(file)) return;
    auto pending = ReadPending();
    const std::pair<std::string, std::string> job{CurrentProfile(user_), file};
    if (std::find(pending.begin(), pending.end(), job) == pending.end()) pending.push_back(job);
    WritePending(pending);
}

// ---- Settings > Save sync ----

pe::ui::SaveSyncSetup EdenServices::save_sync_setup() {
    pe::ui::SaveSyncSetup setup;
    setup.file = Eden::SaveSync::File();
    if (!Eden::FilesystemAccess()) return setup;
    const auto who = Eden::Profiles::Resolve(user_);
    const Eden::SaveSync::Config config = Eden::SaveSync::Read();
    if (!config.readable) setup.error = config.error;
    setup.automatic = config.automatic;
    for (std::size_t index = 0; index < who.profiles.size(); ++index) {
        const auto& profile = who.profiles[index];
        pe::ui::SaveSyncProfile item;
        item.name = profile.name;
        item.current = static_cast<int>(index) == who.current;
        const Eden::SaveSync::Entry* entry = config.readable ? Eden::SaveSync::Find(config, profile.Key()) : nullptr;
        item.linked = entry != nullptr && !entry->type.empty();
        if (item.linked) {
            const std::string url = TextOf(entry->settings, "url");
            const std::string user = TextOf(entry->settings, "__server_user");
            item.server = user.empty() ? url : user + " @ " + url;
            const Eden::Remote::Backend* backend = Eden::Remote::FindBackend(entry->type);
            if (backend == nullptr || backend->saves == nullptr)
                item.note = "Unknown type \"" + entry->type + "\" in save-sync.json";
        }
        setup.profiles.push_back(std::move(item));
    }
    return setup;
}

std::vector<pe::ui::PairServer> EdenServices::pair_servers() {
    std::vector<pe::ui::PairServer> list;
    for (const PairSource& source : PairSources()) list.push_back({source.name, source.address});
    return list;
}

bool EdenServices::start_pairing(int profile_index, int server_index) {
    {
        const std::lock_guard lock(pair_lock_);
        if (pair_.stage == pe::ui::PairingStage::asking || pair_.stage == pe::ui::PairingStage::waiting) return false;
    }
    if (pair_thread_.joinable()) pair_thread_.join();
    const auto profiles = Eden::Profiles::Read();
    const std::vector<PairSource> sources = PairSources();
    if (profile_index < 0 || profile_index >= static_cast<int>(profiles.size()) || server_index < 0 ||
        server_index >= static_cast<int>(sources.size()))
        return false;
    const auto profile = profiles[static_cast<std::size_t>(profile_index)];
    const PairSource source = sources[static_cast<std::size_t>(server_index)];
    {
        const std::lock_guard lock(pair_lock_);
        pair_ = {};
        pair_.stage = pe::ui::PairingStage::asking;
        pair_.profile = profile.name;
        pair_.server = source.name;
    }
    pair_stop_ = false;
    KeepSaveSyncFile(profiles); // the profile's entry is there to be filled in
    pair_thread_ = std::thread([this, key = profile.Key(), name = profile.name, source] {
        const std::string folder = SyncFolder() + "/" + key;
        const auto fail = [&](std::string error, bool denied = false, bool expired = false) {
            const std::lock_guard lock(pair_lock_);
            pair_.stage = pe::ui::PairingStage::failed;
            pair_.error = std::move(error);
            pair_.denied = denied;
            pair_.expired = expired;
            Eden::Report("save sync", ("pairing " + name + " with " + source.name + ": " +
                                       (denied ? "denied" : expired ? "expired" : pair_.error)).c_str());
        };
        Eden::Remote::PairingStart start;
        std::string error;
        const auto stopped = [this] { return pair_stop_.load(); };
        if (!source.pairing->start(source.settings, folder, &start, &error, stopped)) {
            if (pair_stop_) {
                const std::lock_guard lock(pair_lock_);
                pair_ = {};
                return;
            }
            return fail(error);
        }
        if (pair_stop_) {
            const std::lock_guard lock(pair_lock_);
            pair_ = {};
            return;
        }
        {
            const std::lock_guard lock(pair_lock_);
            pair_.stage = pe::ui::PairingStage::waiting;
            pair_.code = start.user_code;
            pair_.address = start.address;
            pair_until_ = std::chrono::steady_clock::now() + std::chrono::seconds(start.expires_in);
        }
        int interval = start.interval;
        for (;;) {
            // Waits the interval, looking now and then whether it is cancelled.
            for (int tenth = 0; tenth < interval * 10; ++tenth) {
                if (pair_stop_) {
                    const std::lock_guard lock(pair_lock_);
                    pair_ = {};
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            if (std::chrono::steady_clock::now() > pair_until_) return fail({}, false, true);
            start.interval = interval; // slow_down adds to the interval used so far
            const Eden::Remote::PairingResult result = source.pairing->poll(source.settings, folder, start, stopped);
            // Cancelled while it asked: not linked, whatever the answer.
            if (pair_stop_) {
                const std::lock_guard lock(pair_lock_);
                pair_ = {};
                return;
            }
            switch (result.state) {
            case Eden::Remote::PairingState::pending:
                interval = std::max(1, result.interval);
                continue;
            case Eden::Remote::PairingState::denied:
                return fail({}, true);
            case Eden::Remote::PairingState::expired:
                return fail({}, false, true);
            case Eden::Remote::PairingState::failed:
                return fail(result.error);
            case Eden::Remote::PairingState::approved: {
                Eden::SaveSync::Json fields = Eden::SaveSync::Json::parse(result.entry.dump());
                if (!result.user.empty()) fields["__server_user"] = result.user;
                if (!Eden::SaveSync::SetEntry(key, fields)) return fail("save-sync.json cannot be written");
                const std::lock_guard lock(pair_lock_);
                pair_.stage = pe::ui::PairingStage::done;
                pair_.user = result.user;
                Eden::Report("save sync", ("paired " + name + " with " + source.name + " as " + result.user).c_str());
                return;
            }
            }
        }
    });
    return true;
}

pe::ui::PairingStatus EdenServices::pairing() {
    const std::lock_guard lock(pair_lock_);
    pe::ui::PairingStatus status = pair_;
    if (status.stage == pe::ui::PairingStage::waiting)
        status.seconds_left = static_cast<int>(std::max<std::int64_t>(
            0, std::chrono::duration_cast<std::chrono::seconds>(pair_until_ - std::chrono::steady_clock::now()).count()));
    return status;
}

void EdenServices::cancel_pairing() {
    pair_stop_ = true;
    const std::lock_guard lock(pair_lock_);
    if (pair_.stage == pe::ui::PairingStage::done || pair_.stage == pe::ui::PairingStage::failed) pair_ = {};
}

bool EdenServices::unlink_profile(int profile_index) {
    const auto profiles = Eden::Profiles::Read();
    if (profile_index < 0 || profile_index >= static_cast<int>(profiles.size())) return false;
    const auto& profile = profiles[static_cast<std::size_t>(profile_index)];
    const bool unlinked = Eden::SaveSync::SetEntry(profile.Key(), Eden::SaveSync::Json::object());
    if (unlinked) Eden::Report("save sync", ("unlinked " + profile.name).c_str());
    return unlinked;
}
