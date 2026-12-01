// SPDX-License-Identifier: GPL-3.0-or-later
// What the launcher screens ask of the app, answered from the console: the games folder,
// the settings file, Eden's metadata reader.
#pragma once

#include "backup.h"
#include "mods.h"
#include "pe/ui/services.hpp"
#include "remote/remote.h"
#include "systems/file_stamp.h"
#include "systems/library_roots.h"
#include "systems/probe_cache.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace Nightshade::AutomaticCovers { class Worker; }
namespace Nightshade::PhoneTransfer { class Server; struct ServerConfig; }

class EdenServices final : public pe::ui::Services {
public:
    // launch_error: why the game chosen last time did not start (empty: nothing to report).
    explicit EdenServices(std::string launch_error, Eden::Multiplayer::RoomClient& rooms,
                          Eden::GraphicsRecovery::Offer graphics_retry = {});
    // Downloads from the download sources stop while a game runs (the menu is gone then).
    ~EdenServices() override;

    pe::ui::Home home() override;
    std::string clock() override;
    unsigned controllers() override;
    void vibration_pulse(int percent) override;
    std::string version() override;

    std::vector<pe::ui::Game> games() override;
    std::chrono::seconds library_refresh_interval() override { return std::chrono::seconds{20}; }
    std::string game_path(const std::string& file) override;
    bool game_exists(const std::string& file) override;
    std::string game_launch_problem(const std::string& file) override;
    std::string system_settings_problem(const std::string& file) override;
    bool take_update(pe::ui::UpdateOffer* offer) override;
    std::string update_source() override;
    bool start_update() override;
    pe::ui::UpdateStatus update_status() override;
    void cancel_update() override;
    bool apply_update() override;
    void finish_update() override;
    std::vector<pe::ui::AppState> apps() override;
    void refresh_apps(bool releases) override;
    bool install_app(int app, std::string* reason) override;
    pe::ui::AppJob app_job() override;
    void cancel_app() override;
    void finish_app() override;
    pe::ui::AppOpen open_app(int app, std::string* reason) override;
    void refresh_backup() override;
    pe::ui::BackupStatus backup_status() override;
    bool start_backup(int drive, std::string* reason) override;
    void cancel_backup() override;
    void finish_backup() override;
    bool docked(std::uint64_t title_id) override;
    bool set_docked(std::uint64_t title_id, bool docked) override;
    pe::ui::GameSettings game_settings(std::uint64_t title_id) override;
    bool set_game_settings(std::uint64_t title_id, const pe::ui::GameSettings& settings) override;

    pe::ui::Preferences preferences() override;
    bool set_preferences(const pe::ui::Preferences& preferences) override;
    const std::vector<std::string>& resolution_labels() override;
    const std::vector<std::string>& resolution_keys() override;
    const std::vector<std::string>& filter_labels() override;
    const std::vector<std::string>& astc_labels() override;
    const std::vector<std::string>& post_processing_labels() override;
    int post_processing_shared() override;
    int frame_gen_state() override;
    int mihawkgen_state() override;
    const std::vector<std::string>& language_labels() override;
    std::string language_region(int language) override;
    std::string setup_details() override;
    std::string crash_reports_folder() override;

    std::vector<std::string> wallpapers() override;
    std::vector<std::string> wallpaper_folders() override;
    std::string wallpaper_file(const std::string& name) override;
    std::vector<pe::ui::CoverEntry> cover_locations(const pe::ui::Game& game) override;
    pe::ui::CoverFolder cover_folder(const std::string& folder, const std::atomic<bool>& stop) override;
    pe::ui::CoverChange cover_selection(const std::string& file) override;
    pe::ui::CoverChange change_cover(const std::string& file, const std::string& source, const std::atomic<bool>& stop) override;

    bool folders(const std::string& directory, std::vector<std::string>* names) override;
    pe::ui::FolderInfo folder_info(const std::string& directory) override;
    std::string files_folder() override;
    std::string saved_files_folder() override;
    std::string default_files_folder() override;
    bool set_files_folder(const std::string& directory) override;
    std::string games_folder() override;
    int filesystem_access() override;
    pe::ui::SystemSetup system_setup(Nightshade::Systems::System system) override;
    bool phone_transfer_available() override { return phone_transfer_configured_; }
    pe::ui::PhoneTransferSession start_phone_transfer(Nightshade::Systems::System, const std::string&) override;
    bool phone_save_transfer_available(Nightshade::Systems::System) override;
    pe::ui::PhoneTransferSession start_phone_save_transfer(const std::string&, bool) override;
    bool phone_save_import_ready() override;
    std::pair<bool, std::string> apply_phone_save_import() override;
    void stop_phone_transfer() override;
    std::vector<Nightshade::Systems::Root> managed_game_folders(Nightshade::Systems::System system) override;
    Nightshade::Systems::DiscoveryResult discover_game_folders(
        Nightshade::Systems::System system, const std::string& directory, const std::atomic<bool>& stop) override;
    bool change_game_folder(Nightshade::Systems::System system, const std::string& directory,
                            bool add, std::string& error) override;

    std::vector<pe::ui::Profile> profiles() override;
    std::string profile_key(int index) override;
    bool choose_profile(int index) override;
    int add_profile() override;
    bool rename_profile(int index, int step) override;
    bool remove_profile(int index) override;

    bool save_transfer_available() override;
    pe::ui::SaveSource save_import_source(std::uint64_t title_id) override;
    bool save_import(std::uint64_t title_id, std::string* message) override;
    bool save_export(std::uint64_t title_id, std::string* message) override;

    std::vector<pe::ui::Mod> mods(std::uint64_t title_id) override;
    bool set_mod_enabled(std::uint64_t title_id, const std::string& name, bool enabled) override;
    bool set_cheat_enabled(std::uint64_t title_id, const std::string& mod, const std::string& cheat,
                           bool enabled) override;
    bool mods_enabled(std::uint64_t title_id) override;
    bool set_mods_enabled(std::uint64_t title_id, bool enabled) override;
    std::string mods_folder(std::uint64_t title_id) override;
    bool make_mods_folder(std::uint64_t title_id) override;
    std::vector<pe::ui::GameCheat> cheats(std::uint64_t title_id) override;
    bool cheats_enabled(std::uint64_t title_id) override;
    bool set_cheats_enabled(std::uint64_t title_id, bool enabled) override;
    std::string cheats_folder(std::uint64_t title_id) override;

    pe::ui::Sources sources() override;
    void refresh_sources() override;
    bool download(const pe::ui::Game& game, int source, bool first) override;
    bool cancel_download(const std::string& file) override;
    std::vector<pe::ui::Download> downloads() override;
    bool delete_game(const pe::ui::Game& game, std::string* message) override;

    bool save_sync_wanted(const std::string& file) override;
    void start_save_sync(const std::string& file, bool before) override;
    pe::ui::SaveSync save_sync() override;
    void choose_save_data(pe::ui::SaveChoice choice) override;
    void end_save_sync() override;
    void stop_save_sync() override;
    void will_play(const std::string& file) override;

    pe::ui::SaveSyncSetup save_sync_setup() override;
    std::vector<pe::ui::PairServer> pair_servers() override;
    bool start_pairing(int profile, int server) override;
    pe::ui::PairingStatus pairing() override;
    void cancel_pairing() override;
    bool unlink_profile(int profile) override;

    std::string launch_cover(const std::string& file, const std::string& listed) override;
    std::string ready_cover(const std::string& reference) override;
    bool load_image(const std::string& path, pe::gfx::Image* image) override;

    Eden::Multiplayer::Snapshot room_status() override;
    Eden::Multiplayer::RoomDirectory public_rooms(const std::atomic<bool>& stop) override;
    Eden::Multiplayer::Connection room_connection() override;
    bool connect_room(const Eden::Multiplayer::Connection&) override;
    bool connect_public_room(const Eden::Multiplayer::Connection&) override;
    void remember_room(const Eden::Multiplayer::Connection&, bool private_room) override;
    void leave_room() override;
    std::optional<std::string> room_text(int, const std::string&, const std::atomic<bool>&) override;
    std::optional<std::int64_t> ask_seed(std::int64_t, const std::atomic<bool>&) override;
    std::optional<std::string> ask_search(const std::string&, const std::atomic<bool>&) override;
    std::vector<std::string> favorites() override;
    bool set_favorite(const std::string& file, bool favorite) override;
    std::optional<std::vector<Nightshade::Collections::Group>> collections() override;
    Nightshade::Collections::Result create_collection(const std::string&, const std::string&) override;
    Nightshade::Collections::Result set_collection_membership(const std::string&, const std::string&, bool) override;
    std::optional<std::string> ask_collection_name(const std::atomic<bool>&) override;
    bool can_launch_game() override;
    void arm_safe_launch(std::uint64_t title_id, const std::string& file) override;
private:
    Nightshade::Systems::LibraryRoots LibraryRootsSnapshot();
    std::mutex system_roots_lock_;
    Nightshade::Systems::LibraryRoots library_roots_;
    // Post-processing: the presets as the menu lists them, and a name's place among them.
    // The presets for the general settings and the game whose settings were read last (title_id,
    // kept for the next calls without one).
    void ReadPostPresets(std::optional<std::uint64_t> title_id = std::nullopt);
    std::uint64_t post_title_ = 0;
    int post_shared_ = 1;
    int PostPresetIndex(const std::string& name) const;
    std::string PostPresetName(int index) const;
    std::vector<std::string> post_presets_;
    Eden::Multiplayer::RoomClient& rooms_;
    int user_ = -1; // the PS5 user in front when the menu opened (negative: unknown)
    std::string launch_error_;
    Eden::GraphicsRecovery::Offer graphics_retry_;
    std::string setup_; // what is missing from keys and firmware; empty when ready
    std::string CoverFor(const std::string& file, const std::string& local,
                         Nightshade::Systems::System system, const std::string& path, std::uint64_t title_id = 0);
    std::unique_ptr<Nightshade::AutomaticCovers::Worker> automatic_covers_;
    bool phone_transfer_configured_ = false;
    pe::ui::PhoneTransferSession OpenPhoneTransfer(Nightshade::PhoneTransfer::ServerConfig, const std::string& label);
    std::atomic<bool> phone_transfer_finished_ = true;
    std::shared_ptr<Nightshade::PhoneTransfer::Server> phone_receiver_;
    std::string phone_save_game_, phone_save_profile_;
    std::thread phone_transfer_thread_;
    std::mutex bridge_; // Eden's metadata reader keeps state between calls: one caller at a time
    Nightshade::Systems::ProbeCache library_probes_; // under bridge_
    bool library_probes_loaded_ = false;
    std::mutex discovery_probes_lock_;
    Nightshade::Systems::ProbeCache discovery_probes_;
    bool discovery_probes_loaded_ = false;
    // Each game's own folder in roms/ by its title ID, as the Library last found it (issue 168).
    Eden::Mods::Places ModPlaces(std::uint64_t title_id);
    std::mutex game_folders_lock_;
    std::map<std::uint64_t, std::string> game_folders_;
    // Previous scan's self-contained Switch metadata, used only with bridge_ held.
    struct SwitchMetadata {
        Nightshade::Systems::FileStamp stamp;
        std::string title;
        std::uint64_t title_id = 0;
        bool wrote_cover = false;
    };
    std::map<std::string, SwitchMetadata> switch_metadata_;
    std::map<std::string, std::optional<Nightshade::Systems::FileStamp>> switch_metadata_keys_;
    // The download sources' games as titles (Remote::Titles), read again when their lists changed:
    // the menu asks for its downloads four times a second.
    std::vector<Eden::Remote::Title> Titles();
    // The key of the title a source's game is in, without copying the titles.
    std::string TitleKeyOf(const std::string& source, const std::string& id);
    void RefreshTitles(); // with titles_lock_ held
    std::mutex titles_lock_;
    std::vector<Eden::Remote::Title> titles_;
    std::uint64_t titles_generation_ = 0;

    // The save sync (remote/save_sync.h): one at a time, on a thread of its own. Before a game
    // starts it syncs that game; after one ended, every game still waiting for that (pending.json).
    struct SyncJob {
        std::string profile; // its ID
        std::string file;    // the game's file in roms/
    };
    void StartSync(std::vector<SyncJob> jobs, bool before);
    std::thread sync_thread_;
    std::mutex sync_lock_;
    std::condition_variable sync_changed_;
    pe::ui::SaveSync sync_;
    std::optional<pe::ui::SaveChoice> sync_choice_;
    std::atomic<bool> sync_stop_{false};

    // A pairing (Settings > Save sync), on a thread of its own: it asks the server for a code and
    // then whether it was approved, until it was, or the code expired, or it is cancelled.
    std::thread pair_thread_;
    std::mutex pair_lock_;
    pe::ui::PairingStatus pair_;
    std::chrono::steady_clock::time_point pair_until_;
    std::atomic<bool> pair_stop_{false};

    // Settings > Diagnostics > Back up to USB (backup.h), on a thread of its own; a backup that runs
    // when the menu goes stops, and what it wrote is removed.
    std::unique_ptr<Eden::Backup::Worker> backup_;
};
