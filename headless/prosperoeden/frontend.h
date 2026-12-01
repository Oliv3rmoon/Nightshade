#pragma once

#include <string>
#include "../multiplayer.h"
#include "../compatibility_report.h"

std::string SelectProsperoEdenGame(Eden::Multiplayer::RoomClient& rooms, const std::string& launch_error = {},
                                 bool* system_settings = nullptr,
                                 std::optional<Nightshade::Compatibility::Draft> report = {}, bool* resume_frame = nullptr,
                                 std::string* selected_cover = nullptr);
